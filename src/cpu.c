/* sched_getaffinity() and CPU_COUNT() are GNU extensions; the rest of this file is ISO C
 * plus POSIX. Defined before any header, as feature-test macros must be. */
#if defined(__linux__) && !defined(_GNU_SOURCE)
#    define _GNU_SOURCE
#endif

#include "cpu.h"

#include "safety.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

#if defined(_WIN32)
#    include <windows.h>
#else
#    include <unistd.h>
#endif
#if defined(__linux__)
#    include <sched.h>
#endif

/* How many CPUs this process may use.
 *
 * Not how many the machine has: a container limited with --cpuset-cpus or --cpus, a
 * `taskset`, or a Kubernetes CPU limit leaves the machine count unchanged, and one worker
 * per host CPU there means several times the memory for no throughput (each worker holds
 * a decoded image) and throttled, ragged latency under a CFS quota. */

/* Reads a decimal integer, optionally signed, after leading white space and moves `*s`
 * past it; 0 when there is no digit or the value does not fit. Hand-written rather than
 * sscanf()/strtoll(): under _GNU_SOURCE, glibc 2.38 and later bind those to C23 variants
 * versioned GLIBC_2.38, and every binary linking libphash would then require that glibc. */
static int ph_parse_ll(const char **s, long long *out) {
    const char *p = *s;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') {
        p++;
    }
    int negative = *p == '-';
    if (*p == '-' || *p == '+') {
        p++;
    }
    if (*p < '0' || *p > '9') {
        return 0;
    }
    long long v = 0;
    for (; *p >= '0' && *p <= '9'; p++) {
        int digit = *p - '0';
        if (v > (LLONG_MAX - digit) / 10) {
            return 0;
        }
        v = v * 10 + digit;
    }
    *out = negative ? -v : v;
    *s = p;
    return 1;
}

int ph_cpu_quota_limit(const char *cpu_max) {
    if (!cpu_max) {
        return 0;
    }
    long long quota = 0, period = 0;
    /* cgroup v2 cpu.max: "<quota> <period>" or "max <period>"; v1 is read into the same
     * form by the caller. */
    if (!ph_parse_ll(&cpu_max, &quota) || !ph_parse_ll(&cpu_max, &period) || quota <= 0 ||
        period <= 0) {
        return 0;
    }
    /* Rounded up without forming quota + period - 1, which overflows near LLONG_MAX. */
    long long cpus = quota / period + (quota % period != 0);
    return cpus > INT_MAX ? INT_MAX : (int)cpus;
}

#if !defined(_WIN32)
static int ph_online_cpus(void) {
    long online = sysconf(_SC_NPROCESSORS_ONLN);
    return online > 0 ? (online > INT_MAX ? INT_MAX : (int)online) : 1;
}
#endif

#if defined(__linux__)
/* Reads at most `cap - 1` bytes of a small text file under `dir`; 1 on success. */
static int ph_read_small_file(const char *dir, const char *name, char *buf, size_t cap) {
    char path[512];
    int len = snprintf(path, sizeof(path), "%s/%s", dir, name);
    if (len < 0 || ph_size(len) >= sizeof(path)) {
        return 0;
    }
    FILE *f = fopen(path, "r");
    if (!f) {
        return 0;
    }
    size_t n = fread(buf, 1, cap - 1, f);
    fclose(f);
    buf[n] = '\0';
    return n > 0;
}

int ph_cgroup_cpu_limit(const char *root) {
    char buf[128];
    if (ph_read_small_file(root, "cpu.max", buf, sizeof(buf))) {
        return ph_cpu_quota_limit(buf); /* cgroup v2 */
    }
    char quota[64], period[64];
    if (ph_read_small_file(root, "cpu/cpu.cfs_quota_us", quota, sizeof(quota)) &&
        ph_read_small_file(root, "cpu/cpu.cfs_period_us", period, sizeof(period))) {
        /* Each file holds one number, followed by a newline. */
        quota[strcspn(quota, "\n")] = '\0';
        snprintf(buf, sizeof(buf), "%s %s", quota, period);
        return ph_cpu_quota_limit(buf); /* cgroup v1: quota -1 means none */
    }
    return 0;
}

int ph_available_cpus_at(const char *cgroup_root) {
    int n = ph_online_cpus();
    cpu_set_t set;
    if (sched_getaffinity(0, sizeof(set), &set) == 0) {
        int allowed = CPU_COUNT(&set);
        if (allowed > 0 && allowed < n) {
            n = allowed;
        }
    }
    int quota = ph_cgroup_cpu_limit(cgroup_root);
    if (quota > 0 && quota < n) {
        n = quota;
    }
    return n;
}
#endif

/* Known and deliberate platform split, documented on ph_hash_files().
 *
 * The Windows branch reports only the processors of the *current processor group*, which
 * the OS caps at 64. So `threads = 0` on a machine with more than 64 logical processors
 * spawns at most 64 workers there, while elsewhere it spawns one per CPU the process may
 * use (the online count, narrowed by affinity and the cgroup quota on Linux).
 *
 * Swapping in GetActiveProcessorCount(ALL_PROCESSOR_GROUPS) would be a one-line change and
 * would make things worse, not better: a thread inherits the processor group of its creator,
 * so workers past the 64th would contend for the same 64 logical processors -- more threads,
 * more context switching, no extra parallelism. A correct fix has to place workers into
 * groups explicitly (SetThreadGroupAffinity, or InitializeProcThreadAttributeList with
 * PROC_THREAD_ATTRIBUTE_GROUP_AFFINITY), a design change that needs a >64-processor
 * Windows machine to validate; the limitation is documented instead. */
int ph_available_cpus(void) {
    int n = 0;
#if defined(_WIN32)
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    n = si.dwNumberOfProcessors > 0 ? (int)si.dwNumberOfProcessors : 1;
    /* The process affinity mask, within the current processor group. */
    DWORD_PTR process_mask = 0, system_mask = 0;
    if (GetProcessAffinityMask(GetCurrentProcess(), &process_mask, &system_mask) &&
        process_mask != 0) {
        int allowed = 0;
        for (DWORD_PTR m = process_mask; m; m &= m - 1) {
            allowed++;
        }
        if (allowed < n) {
            n = allowed;
        }
    }
#elif defined(__linux__)
    /* The cgroup of the process, at the conventional mount point -- inside a container,
     * the container's own. */
    n = ph_available_cpus_at("/sys/fs/cgroup");
#else
    n = ph_online_cpus();
#endif
    return n > 0 ? n : 1;
}
