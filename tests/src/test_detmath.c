/*
 * test_detmath.c
 *
 * The library's own cos/sin of a rational multiple of pi, exp, log and cbrt
 * (src/detmath.c), which the hashes use instead of the platform libm so that every
 * platform computes the same digests. Two properties:
 *
 *   - accuracy: close to the platform libm over sweeps of each function's domain (2 ulp
 *     for exp and log, which every libm computes within an ulp of the true value; 5 for
 *     cbrt, where glibc allows itself 4), and the exact values the integer reduction
 *     promises for cos and sin;
 *   - the same bits everywhere: a checksum over each function's results on a fixed set of
 *     arguments, compared with a committed constant. A platform that evaluates them
 *     differently -- contraction, excess precision -- fails here before it moves a hash.
 */
#include "hashes/hashes.h" /* M_PI, which strict ISO C does not declare */
#include "test_macros.h"

#include "detmath.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static uint64_t bits_of(double x) {
    uint64_t u;
    memcpy(&u, &x, sizeof u);
    return u;
}

/* Distance in ulps between two finite doubles of the same sign or zero. */
static uint64_t ulps_apart(double a, double b) {
    uint64_t ua = bits_of(a), ub = bits_of(b);
    /* Map the sign-magnitude bits onto a monotone unsigned line. */
    ua = (ua >> 63) ? ~ua : ua | 0x8000000000000000ULL;
    ub = (ub >> 63) ? ~ub : ub | 0x8000000000000000ULL;
    return ua > ub ? ua - ub : ub - ua;
}

static uint64_t fnv(uint64_t h, double x) {
    const uint64_t b = bits_of(x);
    for (int shift = 0; shift < 64; shift += 8) {
        h = (h ^ ((b >> shift) & 0xFF)) * 1099511628211ULL;
    }
    return h;
}

#define FNV_START 14695981039346656037ULL

/* A fixed pseudo-random sequence (xorshift64), the same everywhere. */
static uint64_t g_rng = 88172645463325252ULL;

static double next_unit(void) { /* [0, 1) */
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 7;
    g_rng ^= g_rng << 17;
    return (double)(g_rng >> 11) / 9007199254740992.0;
}

/* --- cos and sin of pi p / q --- */

static void test_cospi_exact_values(void) {
    const int64_t qs[] = {1, 2, 3, 7, 32, 180, 360, 4096};
    for (size_t i = 0; i < sizeof(qs) / sizeof(qs[0]); i++) {
        const int64_t q = qs[i];
        ASSERT(ph_cospi(0, q) == 1.0);
        ASSERT(ph_cospi(q, q) == -1.0);
        ASSERT(ph_cospi(2 * q, q) == 1.0);
        ASSERT(ph_cospi(-q, q) == -1.0);
        ASSERT(bits_of(ph_cospi(q, 2 * q)) == 0);     /* cos(pi/2) is +0 */
        ASSERT(bits_of(ph_cospi(3 * q, 2 * q)) == 0); /* cos(3pi/2) is +0 */
        ASSERT(ph_sinpi(q, 2 * q) == 1.0);
        ASSERT(bits_of(ph_sinpi(0, q)) == 0);
        ASSERT(bits_of(ph_sinpi(q, q)) == 0);
        for (int64_t p = -3 * q; p <= 3 * q; p++) {
            /* Even, 2pi-periodic, and cos(pi - t) = -cos(t), all exactly. */
            ASSERT(bits_of(ph_cospi(p, q)) == bits_of(ph_cospi(-p, q)));
            ASSERT(bits_of(ph_cospi(p, q)) == bits_of(ph_cospi(p + 2 * q, q)));
            ASSERT(ph_cospi(q - p, q) == -ph_cospi(p, q));
        }
    }
    /* pi/3 and pi/6 within an ulp of 1/2. */
    ASSERT(ulps_apart(ph_cospi(1, 3), 0.5) <= 1);
    ASSERT(ulps_apart(ph_sinpi(1, 6), 0.5) <= 1);
    printf("[PASS] test_cospi_exact_values\n");
}

/* Against the platform's cos(pi * p / q). That rounds pi p / q first, which moves its
 * result by up to an ulp of the argument; the bound is therefore absolute, 2 ulp of 2pi. */
static void test_cospi_matches_libm(void) {
    const double tol = 2.0 * 8.881784197001252e-16;
    const int64_t qs[] = {1, 2, 3, 5, 7, 8, 12, 31, 32, 64, 90, 180, 360, 1000, 4096, 8192};
    for (size_t i = 0; i < sizeof(qs) / sizeof(qs[0]); i++) {
        const int64_t q = qs[i];
        for (int64_t p = -2 * q; p <= 2 * q; p++) {
            const double t = M_PI * (double)p / (double)q;
            ASSERT_MSG(fabs(ph_cospi(p, q) - cos(t)) <= tol, "cos(pi %lld/%lld)", (long long)p,
                       (long long)q);
            ASSERT_MSG(fabs(ph_sinpi(p, q) - sin(t)) <= tol, "sin(pi %lld/%lld)", (long long)p,
                       (long long)q);
        }
    }
    printf("[PASS] test_cospi_matches_libm\n");
}

/* --- exp, log, cbrt --- */

static void test_exp(void) {
    ASSERT(ph_exp(0.0) == 1.0);
    ASSERT(ph_exp(-INFINITY) == 0.0);
    ASSERT(ph_exp(INFINITY) == INFINITY);
    ASSERT(isnan(ph_exp(NAN)));
    ASSERT(ph_exp(-1000.0) == 0.0);
    ASSERT(ph_exp(1000.0) == INFINITY);
    uint64_t worst = 0;
    for (int i = 0; i <= 200000; i++) {
        /* [-745, 709.7]: from the last subnormal to the largest finite result. */
        const double x = -745.0 + 1454.7 * (double)i / 200000.0;
        const uint64_t d = ulps_apart(ph_exp(x), exp(x));
        worst = d > worst ? d : worst;
    }
    for (int i = 0; i < 200000; i++) {
        const double x = -2.0 + 4.0 * next_unit(); /* the reduction's three branches */
        const uint64_t d = ulps_apart(ph_exp(x), exp(x));
        worst = d > worst ? d : worst;
    }
    ASSERT_MSG(worst <= 2, "exp is %llu ulp from libm", (unsigned long long)worst);
    printf("[PASS] test_exp (worst %llu ulp from libm)\n", (unsigned long long)worst);
}

static void test_log(void) {
    ASSERT(bits_of(ph_log(1.0)) == 0);
    ASSERT(ph_log(0.0) == -INFINITY);
    ASSERT(ph_log(-0.0) == -INFINITY);
    ASSERT(isnan(ph_log(-1.0)));
    ASSERT(ph_log(INFINITY) == INFINITY);
    ASSERT(isnan(ph_log(NAN)));
    uint64_t worst = 0;
    for (int i = 0; i < 200000; i++) {
        /* Every binade, subnormals included, and the mantissa uniform within it. */
        const double x = ldexp(1.0 + next_unit(), (int)(next_unit() * 2098.0) - 1074);
        const uint64_t d = ulps_apart(ph_log(x), log(x));
        worst = d > worst ? d : worst;
    }
    for (int i = 0; i < 200000; i++) {
        const double x = 0.5 + 1.5 * next_unit(); /* around 1, where f is small */
        const uint64_t d = ulps_apart(ph_log(x), log(x));
        worst = d > worst ? d : worst;
    }
    ASSERT_MSG(worst <= 2, "log is %llu ulp from libm", (unsigned long long)worst);
    printf("[PASS] test_log (worst %llu ulp from libm)\n", (unsigned long long)worst);
}

static void test_cbrt(void) {
    ASSERT(bits_of(ph_cbrt(0.0)) == bits_of(0.0));
    ASSERT(bits_of(ph_cbrt(-0.0)) == bits_of(-0.0));
    ASSERT(ph_cbrt(INFINITY) == INFINITY);
    ASSERT(ph_cbrt(-INFINITY) == -INFINITY);
    ASSERT(isnan(ph_cbrt(NAN)));
    ASSERT(ph_cbrt(27.0) == 3.0);
    ASSERT(ph_cbrt(-8.0) == -2.0);
    uint64_t worst = 0;
    for (int i = 0; i < 200000; i++) {
        const double m = ldexp(1.0 + next_unit(), (int)(next_unit() * 2098.0) - 1074);
        const double x = (i & 1) ? -m : m;
        const uint64_t d = ulps_apart(ph_cbrt(x), cbrt(x));
        worst = d > worst ? d : worst;
    }
    /* FDLIBM's cbrt is within an ulp of the true value, glibc's within 4. */
    ASSERT_MSG(worst <= 5, "cbrt is %llu ulp from libm", (unsigned long long)worst);
    printf("[PASS] test_cbrt (worst %llu ulp from libm)\n", (unsigned long long)worst);
}

/* --- the same bits everywhere --- */

/* Each function over a fixed set of arguments, the arguments the hashes use among them,
 * folded into one checksum per function. The constants are what every supported platform
 * computes; a different one means this platform does not evaluate the code as written. */
static void test_bit_patterns(void) {
    uint64_t trig = FNV_START, ex = FNV_START, lg = FNV_START, cb = FNV_START;
    /* Radial's angles and DCT basis, pHash's basis at every size. */
    for (int64_t i = 0; i < 180; i++) {
        trig = fnv(trig, ph_cospi(i, 180));
        trig = fnv(trig, ph_sinpi(i, 180));
    }
    for (int64_t k = 0; k < 40; k++) {
        for (int64_t i = 0; i < 180; i++) {
            trig = fnv(trig, ph_cospi((2 * i + 1) * k, 360));
        }
    }
    for (int64_t n = 1; n <= 32; n++) {
        for (int64_t i = 0; i < n; i++) {
            for (int64_t j = 0; j < n; j++) {
                trig = fnv(trig, ph_cospi(i * (2 * j + 1), 2 * n));
            }
        }
    }
    /* Gaussian taps at sigma 0.5 to 21, the mHash kernel's arguments, then a sweep. */
    for (int s = 1; s <= 42; s++) {
        const float sigma = 0.5f * (float)s;
        for (int i = 0; i <= 64; i++) {
            ex = fnv(ex, ph_exp((double)(-(float)(i * i) / (2.0f * sigma * sigma))));
        }
    }
    for (int i = 0; i <= 128; i++) {
        ex = fnv(ex, ph_exp((double)(-0.125f * (float)i)));
    }
    for (int i = 0; i <= 20000; i++) {
        ex = fnv(ex, ph_exp(-745.0 + 1454.7 * (double)i / 20000.0));
    }
    /* The gamma table's arguments, i / max, then a sweep of every binade. */
    for (int max = 1; max <= 255; max++) {
        for (int i = 1; i <= max; i++) {
            lg = fnv(lg, ph_log((double)i / (double)max));
        }
    }
    for (int e = -1074; e <= 1023; e++) {
        lg = fnv(lg, ph_log(ldexp(1.37, e)));
    }
    /* ColorMoments' skewness range, then every binade of both signs. */
    for (int i = -20000; i <= 20000; i++) {
        cb = fnv(cb, ph_cbrt(16581375.0 * (double)i / 20000.0 + 0.123));
    }
    for (int e = -1074; e <= 1023; e++) {
        cb = fnv(cb, ph_cbrt(ldexp(-1.37, e)));
    }

    printf("  checksums: trig %016llx exp %016llx log %016llx cbrt %016llx\n",
           (unsigned long long)trig, (unsigned long long)ex, (unsigned long long)lg,
           (unsigned long long)cb);
    ASSERT_UINT64_EQ(0x751D323D846FAE25ULL, trig);
    ASSERT_UINT64_EQ(0x379F716A85AD0046ULL, ex);
    ASSERT_UINT64_EQ(0xC9301981C20B1B7FULL, lg);
    ASSERT_UINT64_EQ(0xFC37ED1C0A1383F5ULL, cb);
    printf("[PASS] test_bit_patterns\n");
}

int main(void) {
    test_cospi_exact_values();
    test_cospi_matches_libm();
    test_exp();
    test_log();
    test_cbrt();
    test_bit_patterns();
    printf("ALL DETMATH TESTS PASSED\n");
    return 0;
}
