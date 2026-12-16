/* sched_getaffinity() and CPU_COUNT() are GNU extensions; the rest of this file is ISO C
 * plus POSIX threads. Defined before any header, as feature-test macros must be. */
#if defined(__linux__) && !defined(_GNU_SOURCE)
#    define _GNU_SOURCE
#endif

#include "batch.h"

#include "context.h"
#include "hashes/hashes.h"
#include "safety.h"

/* MSVC only ships <stdatomic.h> under /std:c11 or later (VS 17.5+); the CMake
 * build gets that flag from CMAKE_C_STANDARD (see CMakeLists.txt), but a build invoking
 * cl.exe directly without it fails inside the header with a confusing
 * "cannot open source file" -- fail here instead, with a message that names
 * the actual requirement. */
#if defined(_MSC_VER) && !defined(__STDC_VERSION__)
#    error "src/batch.c requires <stdatomic.h>: build MSVC with /std:c11 or later"
#endif
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#    include <windows.h>
#else
#    include <unistd.h>
#    if defined(PH_ENABLE_THREADS)
#        include <pthread.h>
#    endif
#endif
#if defined(__linux__)
#    include <sched.h>
#endif

static int ph_flags_are_valid(uint32_t flags) {
    return flags != 0 && (flags & ~(uint32_t)PH_HASH_FLAGS_ALL) == 0;
}

_Static_assert(PH_HASH_FLAGS_COUNT <= PH_BATCH_HASHES_CAPACITY,
               "a batch item must have a slot for every uint64_t algorithm");

static void clear_hashes(uint64_t hashes[PH_BATCH_HASHES_CAPACITY]) {
    for (int i = 0; i < PH_BATCH_HASHES_CAPACITY; i++) {
        hashes[i] = 0;
    }
}

/* --- How many CPUs this process may use --------------------------------------------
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

int ph_available_cpus(void) {
    int n = 0;
#if defined(_WIN32)
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    n = si.dwNumberOfProcessors > 0 ? (int)si.dwNumberOfProcessors : 1;
    /* The process affinity mask, within the current processor group (see the note on the
     * 64-processor limit below). */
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

/* ph_compute_multi() stops at the first algorithm that fails and keeps the slots it has
 * written; an item promises every slot zero on a failure, so they are cleared here. */
static void hash_item(ph_context_t *ctx, uint32_t flags, uint64_t *hashes, ph_error_t *status) {
    *status = ph_compute_multi(ctx, flags, hashes);
    if (*status != PH_SUCCESS) {
        clear_hashes(hashes);
    }
}

static void process_file_item(ph_context_t *ctx, ph_batch_item_t *item, uint32_t flags) {
    if (!item->path) {
        clear_hashes(item->hashes);
        item->status = PH_ERR_INVALID_ARGUMENT;
        return;
    }
    ph_error_t err = ph_load_from_file(ctx, item->path);
    if (err != PH_SUCCESS) {
        clear_hashes(item->hashes);
        item->status = err;
        return;
    }
    hash_item(ctx, flags, item->hashes, &item->status);
}

static void process_buffer_item(ph_context_t *ctx, ph_batch_buffer_item_t *item, uint32_t flags) {
    if (!item->buffer || item->length == 0) {
        clear_hashes(item->hashes);
        item->status = PH_ERR_INVALID_ARGUMENT;
        return;
    }
    ph_error_t err = ph_load_from_memory(ctx, item->buffer, item->length);
    if (err != PH_SUCCESS) {
        clear_hashes(item->hashes);
        item->status = err;
        return;
    }
    hash_item(ctx, flags, item->hashes, &item->status);
}

typedef void (*ph_batch_process_fn)(ph_context_t *ctx, void *item, uint32_t flags);

/* Each run writes either compact columns or legacy items. Both paths share
 * context creation, scheduling, cancellation and progress. */
typedef struct {
    const ph_config_t *config;
    ph_batch_continue_fn should_continue;
    ph_batch_progress_fn on_progress;
    void *user_data;
    ph_batch_t *batch;
    uint8_t *items_base;
    size_t item_stride;
    uint32_t flags;
    ph_batch_process_fn process;
} ph_batch_hooks_t;

static void process_index(ph_context_t *ctx, ph_batch_t *batch, size_t index);

static void process_one(ph_context_t *ctx, const ph_batch_hooks_t *hooks, size_t i) {
    if (hooks->batch) {
        process_index(ctx, hooks->batch, i);
    } else {
        hooks->process(ctx, hooks->items_base + i * hooks->item_stride, hooks->flags);
    }
}

static ph_error_t ph_batch_create_context(const ph_batch_hooks_t *hooks, ph_context_t **out) {
    ph_error_t err = ph_create(out);
    if (err == PH_SUCCESS && hooks->config) {
        (*out)->config = *hooks->config;
    }
    return err;
}

static int ph_batch_should_stop(const ph_batch_hooks_t *hooks) {
    return hooks->should_continue && !hooks->should_continue(hooks->user_data);
}

static void process_file_item_v(ph_context_t *ctx, void *item, uint32_t flags) {
    process_file_item(ctx, item, flags);
}

static void process_buffer_item_v(ph_context_t *ctx, void *item, uint32_t flags) {
    process_buffer_item(ctx, item, flags);
}

#if defined(PH_ENABLE_THREADS)

typedef struct {
    size_t n;
    const ph_batch_hooks_t *hooks;
    /* Items are claimed in index order, so the claimed ones are always the prefix
     * [0, min(next, n)): after the join, everything from there on was never started. */
    atomic_size_t next;
    /* Items finished, for the progress callback's `done`. */
    atomic_size_t done;
    /* Set by the first worker whose should_continue returned 0; the others stop claiming. */
    atomic_int stop;
    /* Number of workers that got a context and therefore actually drained the index.
     * Zero means no item was looked at at all -- see the return contract below. */
    atomic_int workers_ready;
} ph_batch_shared_t;

static void ph_batch_worker_run(ph_batch_shared_t *shared) {
    ph_context_t *ctx = NULL;
    if (ph_batch_create_context(shared->hooks, &ctx) != PH_SUCCESS) {
        /* Leave this thread's would-be share unclaimed; other workers (if any)
         * still drain the shared index and will pick it up. Items are pre-set
         * to PH_ERR_ALLOCATION_FAILED, so nothing is left uninitialized even
         * if every worker fails to allocate a context. */
        return;
    }
    atomic_fetch_add(&shared->workers_ready, 1);

    const ph_batch_hooks_t *hooks = shared->hooks;
    for (;;) {
        if (atomic_load(&shared->stop)) {
            break;
        }
        if (ph_batch_should_stop(hooks)) {
            atomic_store(&shared->stop, 1);
            break;
        }
        size_t idx = atomic_fetch_add(&shared->next, 1);
        if (idx >= shared->n) {
            break;
        }
        process_one(ctx, hooks, idx);
        if (hooks->on_progress) {
            hooks->on_progress(atomic_fetch_add(&shared->done, 1) + 1, shared->n, hooks->user_data);
        }
    }

    ph_free(ctx);
}

#    if defined(_WIN32)
static DWORD WINAPI ph_batch_worker_win(LPVOID arg) {
    ph_batch_worker_run(arg);
    return 0;
}
#    else
static void *ph_batch_worker_pthread(void *arg) {
    ph_batch_worker_run(arg);
    return NULL;
}
#    endif

/* Known and deliberate platform split, documented on ph_hash_files().
 *
 * The Windows branch reports only the processors of the *current processor group*, which
 * the OS caps at 64. So `threads = 0` on a machine with more than 64 logical processors
 * spawns at most 64 workers here, while the POSIX branch spawns one per CPU the process
 * may use (the online count, narrowed by affinity and the cgroup quota on Linux).
 *
 * Swapping in GetActiveProcessorCount(ALL_PROCESSOR_GROUPS) would be a one-line change and
 * would make things worse, not better: a thread inherits the processor group of its creator,
 * so workers past the 64th would contend for the same 64 logical processors -- more threads,
 * more context switching, no extra parallelism. A correct fix has to place workers into
 * groups explicitly (SetThreadGroupAffinity, or InitializeProcThreadAttributeList with
 * PROC_THREAD_ATTRIBUTE_GROUP_AFFINITY), a design change that needs a >64-processor
 * Windows machine to validate; the limitation is documented instead.
 *
 * Independent of this cap, the wait below is chunked by MAXIMUM_WAIT_OBJECTS, so it is
 * correct for any worker count. */
static int ph_detect_num_cores(void) { return ph_available_cpus(); }

/* Runs the batch on `nthreads` workers. On return, *out_started is the number of items
 * that were started -- the prefix [0, *out_started) -- which is n unless the batch was
 * cancelled or no worker ever ran. */
static ph_error_t ph_batch_run_threaded(size_t n, int nthreads, const ph_batch_hooks_t *hooks,
                                        size_t *out_started) {
    *out_started = 0;
    ph_batch_shared_t shared = {
        .n = n,
        .hooks = hooks,
    };
    atomic_init(&shared.next, 0);
    atomic_init(&shared.done, 0);
    atomic_init(&shared.stop, 0);
    atomic_init(&shared.workers_ready, 0);

#    if defined(_WIN32)
    /* nthreads is clamped to n by ph_resolve_thread_count(), so on a 64-bit size_t this
     * product cannot wrap -- but on a 32-bit size_t with a huge n it can. Refuse instead
     * of allocating a wrapped-around, too-small handle array. */
    /* Spelled out rather than via a SIZE_MAX-vs-ULLONG_MAX helper: such a helper is a
     * tautology wherever the two are equal, i.e. on every 64-bit build. */
    const size_t n_threads = ph_size(nthreads);
    if (n_threads > SIZE_MAX / sizeof(HANDLE)) {
        return PH_ERR_ALLOCATION_FAILED;
    }
    HANDLE *handles = malloc(sizeof(HANDLE) * n_threads);
    if (!handles) {
        return PH_ERR_ALLOCATION_FAILED;
    }
    /* Store only handles that were actually created, packed with no gaps.
     * WaitForMultipleObjects() fails immediately with WAIT_FAILED if *any* slot in
     * the range it is given is NULL, so a NULL slot from a failed CreateThread() would
     * end the wait while other workers are still writing into items[] -- a data race
     * and a use-after-free for the caller. */
    int spawned = 0;
    for (int i = 0; i < nthreads; i++) {
        HANDLE h = CreateThread(NULL, 0, ph_batch_worker_win, &shared, 0, NULL);
        if (h) {
            handles[spawned++] = h;
        }
    }

    /* WaitForMultipleObjects() accepts at most MAXIMUM_WAIT_OBJECTS (64) handles, so
     * wait in chunks of that size instead of clamping nthreads to 64: clamping would
     * silently cap parallelism on machines with more than 64 logical processors
     * (routine on CI runners and servers), which is exactly the configuration
     * `threads = 0` is meant to exploit. Waiting on chunks one after another is safe
     * because the workers are independent: they only drain a shared atomic index and
     * never wait on each other or on us, so by the time the last chunk returns every
     * worker has terminated. */
    for (int i = 0; i < spawned;) {
        /* spawned - i > 0, and chunk ends up at most MAXIMUM_WAIT_OBJECTS (64), so the
         * conversions between DWORD and int below are exact. */
        DWORD chunk = (DWORD)(spawned - i);
        if (chunk > MAXIMUM_WAIT_OBJECTS) {
            chunk = MAXIMUM_WAIT_OBJECTS;
        }
        if (WaitForMultipleObjects(chunk, handles + i, TRUE, INFINITE) == WAIT_FAILED) {
            /* Should not happen (all handles are valid), but returning here would
             * hand the caller an array that live workers are still writing to.
             * Fall back to joining this chunk one handle at a time. */
            for (DWORD k = 0; k < chunk; k++) {
                WaitForSingleObject(handles[i + (int)k], INFINITE);
            }
        }
        i += (int)chunk;
    }

    for (int i = 0; i < spawned; i++) {
        CloseHandle(handles[i]);
    }
    free(handles);
#    else
    /* Same overflow guard as the Windows branch above. */
    /* Spelled out rather than via a SIZE_MAX-vs-ULLONG_MAX helper: such a helper is a
     * tautology wherever the two are equal, i.e. on every 64-bit build. */
    const size_t n_threads = ph_size(nthreads);
    /* LCOV_EXCL_START -- excluded from coverage: n_threads is at most the item count and the
     * core count; it cannot approach SIZE_MAX / sizeof(pthread_t). */
    if (n_threads > SIZE_MAX / sizeof(pthread_t)) {
        return PH_ERR_ALLOCATION_FAILED;
    }
    /* LCOV_EXCL_STOP */
    pthread_t *threads_arr = malloc(sizeof(pthread_t) * n_threads);
    if (!threads_arr) {
        return PH_ERR_ALLOCATION_FAILED;
    }
    int spawned = 0;
    for (int i = 0; i < nthreads; i++) {
        if (pthread_create(&threads_arr[spawned], NULL, ph_batch_worker_pthread, &shared) == 0) {
            spawned++;
        }
    }
    for (int i = 0; i < spawned; i++) {
        pthread_join(threads_arr[i], NULL);
    }
    free(threads_arr);
#    endif

    /* Nothing touched items[]: either not a single thread was created (spawned == 0), or
     * threads were created but every one of them bailed out on a failed ph_create(), so
     * none ever drained the shared index. In both cases every item is still at its pre-set
     * PH_ERR_ALLOCATION_FAILED and reporting PH_SUCCESS would tell the caller the batch is
     * done when no work was performed at all.
     *
     * Partial degradation is deliberately *not* an error: as long as one worker got a
     * context it drains the whole index by itself, so the batch still completes and the
     * per-item statuses are the full story. */
    /* LCOV_EXCL_START -- excluded from coverage: reached when no thread starts or every
     * worker's ph_create() fails, which needs failures injected into running threads --
     * the allocation shim is single-threaded. */
    if (spawned == 0 || atomic_load(&shared.workers_ready) == 0) {
        return PH_ERR_ALLOCATION_FAILED;
    }
    /* LCOV_EXCL_STOP */

    size_t claimed = atomic_load(&shared.next);
    *out_started = claimed < n ? claimed : n;
    return PH_SUCCESS;
}

#endif /* PH_ENABLE_THREADS */

static int ph_resolve_thread_count(int threads, size_t n) {
#if defined(PH_ENABLE_THREADS)
    int count = (threads == 0) ? ph_detect_num_cores() : threads;
    if (count < 1) {
        count = 1;
    }
#else
    (void)threads;
    int count = 1;
#endif
    if (ph_size(count) > n) {
        count = (int)n; /* n < count, an int */
    }
    if (count < 1) {
        count = 1;
    }
    return count;
}

/* The single-threaded path: the calling thread, one context, items in order. Same
 * *out_started contract as ph_batch_run_threaded(). */
static ph_error_t ph_batch_run_sequential(size_t n, const ph_batch_hooks_t *hooks,
                                          size_t *out_started) {
    *out_started = 0;
    ph_context_t *ctx = NULL;
    if (ph_batch_create_context(hooks, &ctx) != PH_SUCCESS) {
        return PH_ERR_ALLOCATION_FAILED;
    }
    size_t started = 0;
    while (started < n && !ph_batch_should_stop(hooks)) {
        process_one(ctx, hooks, started);
        started++;
        if (hooks->on_progress) {
            hooks->on_progress(started, n, hooks->user_data);
        }
    }
    ph_free(ctx);
    *out_started = started;
    return PH_SUCCESS;
}

static ph_error_t run_workers(size_t n, int threads, const ph_batch_hooks_t *hooks,
                              size_t *started) {
    int count = ph_resolve_thread_count(threads, n);
#if defined(PH_ENABLE_THREADS)
    if (count > 1) {
        return ph_batch_run_threaded(n, count, hooks, started);
    }
#else
    (void)count;
#endif
    return ph_batch_run_sequential(n, hooks, started);
}

/* Sets an item's status and zeroes its hashes: the pre-set value every item starts from,
 * and the final value of every item a cancellation kept from being started. */
typedef void (*ph_batch_reset_fn)(void *item, ph_error_t status);

static ph_error_t ph_hash_batch(void *items_base, size_t item_stride, size_t n, uint32_t flags,
                                const ph_batch_options_t *options, ph_batch_process_fn process,
                                ph_batch_reset_fn reset) {
    ph_batch_options_t defaults;
    ph_batch_options_init(&defaults);
    if (!options) {
        options = &defaults;
    }

    /* Validation runs before the `n == 0` shortcut: an empty batch must not swallow a
     * malformed call. `flags` and the options are checked unconditionally; `items_base` is
     * only required when there is something to dereference, so a (NULL, 0) pair -- the
     * natural spelling of an empty array -- stays a no-op success. Only the first version
     * of the options struct exists, so anything shorter is a caller error. */
    if (options->struct_size < sizeof(ph_batch_options_t) || options->threads < 0 ||
        !ph_flags_are_valid(flags)) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    if (!items_base && n > 0) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    if (n == 0) {
        return PH_SUCCESS;
    }

    /* The template's configuration is copied here, on the calling thread, so no worker
     * ever reads the caller's context. */
    ph_config_t config;
    ph_batch_hooks_t hooks = {
        .items_base = items_base,
        .item_stride = item_stride,
        .flags = flags,
        .process = process,
        .config = NULL,
        .should_continue = options->should_continue,
        .on_progress = options->on_progress,
        .user_data = options->user_data,
    };
    if (options->config) {
        config = options->config->config;
        hooks.config = &config;
    }

    /* The items as bytes, so that item i is at base + i * item_stride. */
    uint8_t *const base = items_base;
    for (size_t i = 0; i < n; i++) {
        reset(base + i * item_stride, PH_ERR_ALLOCATION_FAILED);
    }

    size_t started;
    ph_error_t err = run_workers(n, options->threads, &hooks, &started);
    if (err != PH_SUCCESS) {
        return err;
    }
    if (started == n) {
        return PH_SUCCESS;
    }
    for (size_t i = started; i < n; i++) {
        reset(base + i * item_stride, PH_ERR_CANCELLED);
    }
    return PH_ERR_CANCELLED;
}

static void reset_file_item(void *item, ph_error_t status) {
    ph_batch_item_t *i = item;
    clear_hashes(i->hashes);
    i->status = status;
}

static void reset_buffer_item(void *item, ph_error_t status) {
    ph_batch_buffer_item_t *i = item;
    clear_hashes(i->hashes);
    i->status = status;
}

PH_API ph_error_t ph_batch_options_init(ph_batch_options_t *options) {
    if (!options) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    memset(options, 0, sizeof(*options));
    options->struct_size = sizeof(*options);
    return PH_SUCCESS;
}

PH_API ph_error_t ph_hash_files_ex(ph_batch_item_t *items, size_t n, uint32_t flags,
                                   const ph_batch_options_t *options) {
    return ph_hash_batch(items, sizeof(ph_batch_item_t), n, flags, options, process_file_item_v,
                         reset_file_item);
}

PH_API ph_error_t ph_hash_buffers_ex(ph_batch_buffer_item_t *items, size_t n, uint32_t flags,
                                     const ph_batch_options_t *options) {
    return ph_hash_batch(items, sizeof(ph_batch_buffer_item_t), n, flags, options,
                         process_buffer_item_v, reset_buffer_item);
}

PH_API ph_error_t ph_hash_files(ph_batch_item_t *items, size_t n, uint32_t flags, int threads) {
    ph_batch_options_t options;
    ph_batch_options_init(&options);
    options.threads = threads;
    return ph_hash_files_ex(items, n, flags, &options);
}

PH_API ph_error_t ph_hash_buffers(ph_batch_buffer_item_t *items, size_t n, uint32_t flags,
                                  int threads) {
    ph_batch_options_t options;
    ph_batch_options_init(&options);
    options.threads = threads;
    return ph_hash_buffers_ex(items, n, flags, &options);
}

/* One allocation, partitioned into aligned status arrays, errno and packed bytes.
 * The digest template also supplies the zero padding for owning copies. */
typedef struct {
    ph_algorithm_t algorithm;
    ph_digest_t shape;
    ph_error_t *statuses;
    uint8_t *data;
} batch_column;

struct ph_batch {
    ph_config_t config;
    ph_batch_run_options_t options;
    size_t columns;
    batch_column column[PH_ALGORITHM_COUNT];
    size_t capacity;
    ph_error_t *loads;
    int *errors;
    size_t count;
    int available;
    const char *const *paths;
    const ph_batch_buffer_t *buffers;
    const ph_batch_pixels_t *pixels;
};

PH_API ph_error_t ph_compute_many(ph_context_t *ctx, const ph_algorithm_t *algorithms, size_t count,
                                  ph_digest_t *digests, ph_error_t *statuses) {
    ph_clear_last_error(ctx);
    if (!ctx || !algorithms || !count || !digests || !statuses ||
        count > SIZE_MAX / sizeof(*digests)) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__,
                       "expected nonempty input and output arrays");
    }
    if (!ph_is_loaded(ctx)) {
        return ph_fail(ctx, PH_ERR_EMPTY_IMAGE, __func__, "no image loaded");
    }
    for (size_t i = 0; i < count; i++) {
        statuses[i] = ph_compute_digest(ctx, algorithms[i], &digests[i]);
        if (statuses[i] != PH_SUCCESS) {
            memset(&digests[i], 0, sizeof(*digests));
        }
    }
    ph_clear_last_error(ctx);
    return PH_SUCCESS;
}

static const batch_column *find_column(const ph_batch_t *b, ph_algorithm_t a) {
    for (size_t j = 0; j < b->columns; j++) {
        if (b->column[j].algorithm == a) {
            return &b->column[j];
        }
    }
    return NULL;
}

PH_API ph_error_t ph_batch_run_options_init(ph_batch_run_options_t *o, size_t size) {
    if (!o || size < sizeof(*o)) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    *o = (ph_batch_run_options_t){.struct_size = sizeof(*o)};
    return PH_SUCCESS;
}

PH_API ph_error_t ph_batch_set_options(ph_batch_t *b, const ph_batch_run_options_t *o) {
    if (!b) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    if (!o) {
        return ph_batch_run_options_init(&b->options, sizeof(b->options));
    }
    if (o->struct_size < sizeof(*o) || o->threads < 0) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    b->options = *o;
    return PH_SUCCESS;
}

PH_API ph_error_t ph_batch_set_config(ph_batch_t *b, const ph_config_t *config) {
    if (!b) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    if (config) {
        ph_context_t *ctx = NULL;
        ph_error_t err = ph_create(&ctx);
        if (err != PH_SUCCESS) {
            return err;
        }
        err = ph_context_set_config(ctx, config);
        if (err == PH_SUCCESS) {
            b->config = ctx->config;
        }
        ph_free(ctx);
        if (err != PH_SUCCESS) {
            return err;
        }
    } else {
        ph_config_init_defaults(&b->config);
    }
    b->available = 0;
    for (size_t j = 0; j < b->columns; j++) {
        batch_column *c = &b->column[j];
        ph_digest_shape(&b->config, c->algorithm, &c->shape.size, &c->shape.kind);
    }
    return PH_SUCCESS;
}

PH_API ph_error_t ph_batch_create(ph_batch_t **out, const ph_algorithm_t *algorithms,
                                  size_t count) {
    if (!out) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    *out = NULL;
    if (!algorithms || !count || count > PH_ALGORITHM_COUNT) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    ph_batch_t *b = calloc(1, sizeof(*b));
    if (!b) {
        return PH_ERR_ALLOCATION_FAILED;
    }
    for (size_t j = 0; j < count; j++) {
        ph_algorithm_t a = algorithms[j];
        if (!ph_algorithm_revision(a) || find_column(b, a)) {
            free(b);
            return PH_ERR_INVALID_ARGUMENT;
        }
        batch_column *c = &b->column[b->columns++];
        c->algorithm = a;
        c->shape.algorithm = (uint8_t)a; /* validated algorithm below PH_ALGORITHM_COUNT */
        c->shape.revision = ph_algorithm_revision(a);
    }
    ph_batch_run_options_init(&b->options, sizeof(b->options));
    *out = b;
    return ph_batch_set_config(b, NULL);
}

PH_API void ph_batch_free(ph_batch_t *b) {
    if (b) {
        free(b->loads);
    }
    free(b);
}

PH_API ph_error_t ph_batch_required_bytes(const ph_batch_t *b, size_t count, size_t *bytes) {
    if (!b || !bytes) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    /* At most PH_ALGORITHM_COUNT columns of PH_DIGEST_MAX_BYTES each. */
    size_t width = sizeof(int) + (1 + b->columns) * sizeof(ph_error_t);
    for (size_t j = 0; j < b->columns; j++) {
        width += b->column[j].shape.size;
    }
    if (count > SIZE_MAX / width) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    *bytes = count * width;
    return PH_SUCCESS;
}

static void store_item(ph_context_t *ctx, ph_batch_t *b, size_t i, ph_error_t load, int os_error) {
    b->loads[i] = load;
    b->errors[i] = os_error;
    for (size_t j = 0; j < b->columns; j++) {
        batch_column *c = &b->column[j];
        ph_digest_t digest;
        ph_error_t status = load;
        if (load == PH_SUCCESS) {
            status = ph_compute_digest(ctx, c->algorithm, &digest);
        }
        c->statuses[i] = status;
        memcpy(c->data + i * c->shape.size, status == PH_SUCCESS ? digest.data : c->shape.data,
               c->shape.size);
    }
}

static void process_index(ph_context_t *ctx, ph_batch_t *b, size_t i) {
    ph_error_t load;
    if (b->paths) {
        load = ph_load_from_file(ctx, b->paths[i]);
    } else if (b->buffers) {
        load = ph_load_from_memory(ctx, b->buffers[i].data, b->buffers[i].length);
    } else {
        const ph_batch_pixels_t *p = &b->pixels[i];
        load = ph_load_from_pixels_ex(ctx, p->data, p->width, p->height, p->layout);
    }
    store_item(ctx, b, i, load, b->paths && load != PH_SUCCESS ? ph_get_last_os_error(ctx) : 0);
    if (b->options.on_item_done) {
        b->options.on_item_done(i, b->options.user_data);
    }
}

static ph_error_t run_columns(ph_batch_t *b, size_t n, const char *const *paths,
                              const ph_batch_buffer_t *buffers, const ph_batch_pixels_t *pixels) {
    if (!b) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    b->available = 0;
    const ph_batch_run_options_t *o = &b->options;
    size_t bytes;
    size_t stride = paths ? sizeof(*paths) : buffers ? sizeof(*buffers) : sizeof(*pixels);
    if ((n && !paths && !buffers && !pixels) || n > SIZE_MAX / stride ||
        ph_batch_required_bytes(b, n, &bytes) != PH_SUCCESS ||
        (o->max_result_bytes && bytes > o->max_result_bytes)) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    if (bytes > b->capacity || (o->max_result_bytes && b->capacity > o->max_result_bytes)) {
        free(b->loads);
        b->capacity = 0;
        b->loads = bytes ? malloc(bytes) : NULL;
        if (bytes && !b->loads) {
            return PH_ERR_ALLOCATION_FAILED;
        }
        b->capacity = bytes;
    }
    b->count = n;
    b->available = 1;
    if (!n) {
        return PH_SUCCESS;
    }
    _Static_assert(sizeof(ph_error_t) % _Alignof(int) == 0, "errno array alignment");
    void *tail = b->loads + n * (1 + b->columns);
    b->errors = tail;
    tail = b->errors + n;
    uint8_t *data = tail;
    for (size_t j = 0; j < b->columns; j++) {
        batch_column *c = &b->column[j];
        c->statuses = b->loads + n * (1 + j);
        c->data = data;
        data += n * c->shape.size;
    }
    b->paths = paths;
    b->buffers = buffers;
    b->pixels = pixels;
    ph_batch_hooks_t hooks = {.batch = b,
                              .config = &b->config,
                              .should_continue = o->should_continue,
                              .on_progress = o->on_progress,
                              .user_data = o->user_data};
    size_t started;
    ph_error_t err = run_workers(n, o->threads, &hooks, &started);
    b->paths = NULL;
    b->buffers = NULL;
    b->pixels = NULL;
    if (err != PH_SUCCESS) {
        b->available = 0;
        return err;
    }
    for (size_t i = started; i < n; i++) {
        store_item(NULL, b, i, PH_ERR_CANCELLED, 0);
    }
    return started == n ? PH_SUCCESS : PH_ERR_CANCELLED;
}

PH_API ph_error_t ph_batch_hash_files(ph_batch_t *b, const char *const *paths, size_t n) {
    return run_columns(b, n, paths, NULL, NULL);
}

PH_API ph_error_t ph_batch_hash_buffers(ph_batch_t *b, const ph_batch_buffer_t *buffers, size_t n) {
    return run_columns(b, n, NULL, buffers, NULL);
}

PH_API ph_error_t ph_batch_hash_pixels(ph_batch_t *b, const ph_batch_pixels_t *pixels, size_t n) {
    return run_columns(b, n, NULL, NULL, pixels);
}

PH_API ph_error_t ph_batch_load_status(const ph_batch_t *b, size_t i, int *os_error) {
    if (!b || !b->available || i >= b->count) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    if (os_error) {
        *os_error = b->errors[i];
    }
    return b->loads[i];
}

static ph_error_t copy_digest(const batch_column *c, size_t i, ph_digest_t *out) {
    if (c->statuses[i] == PH_SUCCESS) {
        *out = c->shape;
        memcpy(out->data, c->data + i * out->size, out->size);
    } else {
        memset(out, 0, sizeof(*out));
    }
    return c->statuses[i];
}

PH_API ph_error_t ph_batch_get_digest(const ph_batch_t *b, size_t i, ph_algorithm_t a,
                                      ph_digest_t *out) {
    if (!out) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    const batch_column *c = b && b->available && i < b->count ? find_column(b, a) : NULL;
    if (!c) {
        memset(out, 0, sizeof(*out));
        return PH_ERR_INVALID_ARGUMENT;
    }
    return copy_digest(c, i, out);
}

PH_API ph_error_t ph_batch_get_digests(const ph_batch_t *b, ph_algorithm_t a, ph_digest_t *out,
                                       ph_error_t *statuses, size_t capacity) {
    const batch_column *c = b && b->available ? find_column(b, a) : NULL;
    if (!c || capacity < b->count || b->count > SIZE_MAX / sizeof(*out) ||
        (b->count && (!out || !statuses))) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    for (size_t i = 0; i < b->count; i++) {
        statuses[i] = copy_digest(c, i, &out[i]);
    }
    return PH_SUCCESS;
}

PH_API ph_error_t ph_batch_get_column(const ph_batch_t *b, ph_algorithm_t a, ph_batch_column_t *out,
                                      size_t size) {
    const batch_column *c = b && b->available ? find_column(b, a) : NULL;
    if (!c || !out || size < sizeof(*out)) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    *out = (ph_batch_column_t){.struct_size = sizeof(*out),
                               .data = b->count ? c->data : NULL,
                               .statuses = b->count ? c->statuses : NULL,
                               .count = b->count,
                               .digest_size = c->shape.size,
                               .algorithm = a,
                               .kind = c->shape.kind,
                               .revision = c->shape.revision};
    return PH_SUCCESS;
}
