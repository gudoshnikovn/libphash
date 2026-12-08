/* cos/sin of a rational multiple of pi, exp, log and cbrt for the hashes (detmath.h says
 * why they are not the platform libm's).
 *
 * The polynomials and the reductions are FDLIBM's, as FreeBSD msun carries them
 * (k_cos.c 1.12, k_sin.c 1.11, e_exp.c 1.14, e_log.c 1.15, s_cbrt.c 1.17), reduced to
 * double precision and to what the hashes need: the trig kernels without the tail term
 * (the reduction here is exact, so there is none), and no floating-point exception
 * flags, which nothing here reads. Each function's accuracy is FDLIBM's: below 1 ulp for
 * exp and log, below 0.667 ulp for cbrt, and the kernels' polynomials within 2^-58 of
 * cos and sin on [-pi/4, pi/4]. Words of a double are read and written through memcpy()
 * on a uint64_t, which needs no assumption about byte order.
 *
 * Their notices, kept as required:
 *
 * k_cos.c, k_sin.c, e_log.c:
 * ====================================================
 * Copyright (C) 1993 by Sun Microsystems, Inc. All rights reserved.
 *
 * Developed at SunSoft, a Sun Microsystems, Inc. business.
 * Permission to use, copy, modify, and distribute this
 * software is freely granted, provided that this notice
 * is preserved.
 * ====================================================
 *
 * e_exp.c:
 * ====================================================
 * Copyright (C) 2004 by Sun Microsystems, Inc. All rights reserved.
 *
 * Permission to use, copy, modify, and distribute this
 * software is freely granted, provided that this notice
 * is preserved.
 * ====================================================
 *
 * s_cbrt.c:
 * ====================================================
 * Copyright (C) 1993 by Sun Microsystems, Inc. All rights reserved.
 *
 * Developed at SunPro, a Sun Microsystems, Inc. business.
 * Permission to use, copy, modify, and distribute this
 * software is freely granted, provided that this notice
 * is preserved.
 * ====================================================
 *
 * Optimized by Bruce D. Evans.
 */
#include "detmath.h"

#include <float.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

/* The same bits everywhere needs every operation rounded to double, one at a time: no
 * fused multiply-add (the build passes -ffp-contract=off; Clang and MSVC also take the
 * pragmas, GCC only the flag) and no wider intermediates (x87). */
#if defined(__clang__)
#    pragma STDC FP_CONTRACT OFF
#elif defined(_MSC_VER)
#    pragma fp_contract(off)
#endif
#if defined(FLT_EVAL_METHOD) && FLT_EVAL_METHOD != 0
#    error "detmath.c needs FLT_EVAL_METHOD == 0 (on 32-bit x86: -msse2 -mfpmath=sse)"
#endif
#if defined(_M_IX86_FP) && _M_IX86_FP < 2
#    error "detmath.c needs SSE2 double arithmetic (/arch:SSE2)"
#endif

static uint64_t bits_of(double x) {
    uint64_t u;
    memcpy(&u, &x, sizeof u);
    return u;
}

static double from_bits(uint64_t u) {
    double x;
    memcpy(&x, &u, sizeof x);
    return x;
}

static uint32_t high_word(double x) { return (uint32_t)(bits_of(x) >> 32); }

/* --- cos and sin on [-pi/4, pi/4]: k_cos.c and k_sin.c, tail y = 0 --- */

static double kernel_cos(double x) {
    static const double C1 = 4.16666666666666019037e-02, /* 0x3FA55555, 0x5555554C */
        C2 = -1.38888888888741095749e-03,                /* 0xBF56C16C, 0x16C15177 */
        C3 = 2.48015872894767294178e-05,                 /* 0x3EFA01A0, 0x19CB1590 */
        C4 = -2.75573143513906633035e-07,                /* 0xBE927E4F, 0x809C52AD */
        C5 = 2.08757232129817482790e-09,                 /* 0x3E21EE9E, 0xBDB4B1C4 */
        C6 = -1.13596475577881948265e-11;                /* 0xBDA8FAE9, 0xBE8838D4 */
    const double z = x * x;
    const double w = z * z;
    const double r = z * (C1 + z * (C2 + z * C3)) + w * w * (C4 + z * (C5 + z * C6));
    const double hz = 0.5 * z;
    const double v = 1.0 - hz;
    /* 1 - hz == v + ((1 - v) - hz) exactly, which keeps the bits v loses. */
    return v + (((1.0 - v) - hz) + z * r);
}

static double kernel_sin(double x) {
    static const double S1 = -1.66666666666666324348e-01, /* 0xBFC55555, 0x55555549 */
        S2 = 8.33333333332248946124e-03,                  /* 0x3F811111, 0x1110F8A6 */
        S3 = -1.98412698298579493134e-04,                 /* 0xBF2A01A0, 0x19C161D5 */
        S4 = 2.75573137070700676789e-06,                  /* 0x3EC71DE3, 0x57B1FE7D */
        S5 = -2.50507602534068634195e-08,                 /* 0xBE5AE5E6, 0x8A2B9CEB */
        S6 = 1.58969099521155010221e-10;                  /* 0x3DE5D93A, 0x5ACFD57C */
    const double z = x * x;
    const double w = z * z;
    const double r = S2 + z * (S3 + z * S4) + z * w * (S5 + z * S6);
    const double v = z * x;
    return x + v * (S1 + z * r);
}

/* The reduction is in integers: with t = pi * r / q, cos is even and 2pi-periodic, so
 * r folds onto [0, q] (t in [0, pi]); cos(pi - t) = -cos(t) folds it onto [0, q/2]; and
 * past pi/4 the kernel is sin(pi/2 - t). Only the last step rounds: one division and one
 * multiplication by pi, both of an argument within [0, pi/4]. */
double ph_cospi(int64_t p, int64_t q) {
    static const double PI = 3.14159265358979311600e+00; /* 0x400921FB, 0x54442D18 */
    int64_t r = p % (2 * q);
    if (r < 0) {
        r += 2 * q;
    }
    if (r > q) {
        r = 2 * q - r;
    }
    double sign = 1.0;
    if (2 * r > q) {
        sign = -1.0;
        r = q - r;
    }
    if (4 * r > q) {
        return sign * kernel_sin(PI * ((double)(q - 2 * r) / (double)(2 * q)));
    }
    return sign * kernel_cos(PI * ((double)r / (double)q));
}

double ph_sinpi(int64_t p, int64_t q) { return ph_cospi(q - 2 * p, 2 * q); }

/* --- e_exp.c --- */

double ph_exp(double x) {
    static const double o_threshold = 7.09782712893383973096e+02, /* 0x40862E42, 0xFEFA39EF */
        u_threshold = -7.45133219101941108420e+02,                /* 0xc0874910, 0xD52D3051 */
        ln2_hi = 6.93147180369123816490e-01,                      /* 0x3fe62e42, 0xfee00000 */
        ln2_lo = 1.90821492927058770002e-10,                      /* 0x3dea39ef, 0x35793c76 */
        invln2 = 1.44269504088896338700e+00,                      /* 0x3ff71547, 0x652b82fe */
        P1 = 1.66666666666666019037e-01,                          /* 0x3FC55555, 0x5555553E */
        P2 = -2.77777777770155933842e-03,                         /* 0xBF66C16C, 0x16BEBD93 */
        P3 = 6.61375632143793436117e-05,                          /* 0x3F11566A, 0xAF25DE2C */
        P4 = -1.65339022054652515390e-06,                         /* 0xBEBBBD41, 0xC5D26BF1 */
        P5 = 4.13813679705723846039e-08,                          /* 0x3E663769, 0x72BEA4D0 */
        two1023 = 8.98846567431157953865e+307,                    /* 2^1023 */
        twom1000 = 9.33263618503218878990e-302;                   /* 2^-1000 */

    const uint32_t word = high_word(x);
    const int negative = (word >> 31) != 0;
    const uint32_t hx = word & 0x7FFFFFFFu; /* high word of |x| */

    if (hx >= 0x40862E42u) { /* |x| >= 709.78...: NaN, infinities, overflow, underflow */
        if (hx >= 0x7FF00000u) {
            if (((hx & 0xFFFFFu) | (uint32_t)bits_of(x)) != 0) {
                return x + x; /* NaN */
            }
            return negative ? 0.0 : x; /* exp(+-inf) = inf, 0 */
        }
        if (x > o_threshold) {
            return HUGE_VAL;
        }
        if (x < u_threshold) {
            return 0.0;
        }
    }

    /* Reduce: x = k ln2 + r, |r| <= ln2 / 2, r = hi - lo. */
    double hi = 0.0, lo = 0.0;
    int k = 0;
    if (hx > 0x3FD62E42u) {     /* |x| > ln2 / 2 */
        if (hx < 0x3FF0A2B2u) { /* and |x| < 1.5 ln2 */
            hi = negative ? x + ln2_hi : x - ln2_hi;
            lo = negative ? -ln2_lo : ln2_lo;
            k = negative ? -1 : 1;
        } else {
            k = (int)(invln2 * x + (negative ? -0.5 : 0.5)); /* |k| <= 1075 */
            const double t = k;
            hi = x - t * ln2_hi; /* exact: ln2_hi has 32 trailing zero bits */
            lo = t * ln2_lo;
        }
        x = hi - lo;
    } else if (hx < 0x3E300000u) { /* |x| < 2^-28 */
        return 1.0 + x;
    }

    /* exp(r) = 1 + r + r c / (2 - c), c = r - r^2 (P1 + ... + P5 r^8) */
    const double t = x * x;
    const double c = x - t * (P1 + t * (P2 + t * (P3 + t * (P4 + t * P5))));
    if (k == 0) {
        return 1.0 - ((x * c) / (c - 2.0) - x);
    }
    const double y = 1.0 - ((lo - (x * c) / (2.0 - c)) - hi);
    if (k >= -1021) {
        if (k == 1024) {
            return y * 2.0 * two1023;
        }
        return y * from_bits((uint64_t)(0x3FF + k) << 52); /* y * 2^k */
    }
    return y * from_bits((uint64_t)(0x3FF + k + 1000) << 52) * twom1000; /* subnormal */
}

/* --- e_log.c --- */

double ph_log(double x) {
    static const double ln2_hi = 6.93147180369123816490e-01, /* 3fe62e42 fee00000 */
        ln2_lo = 1.90821492927058770002e-10,                 /* 3dea39ef 35793c76 */
        two54 = 1.80143985094819840000e+16,                  /* 43500000 00000000 */
        Lg1 = 6.666666666666735130e-01,                      /* 3FE55555 55555593 */
        Lg2 = 3.999999999940941908e-01,                      /* 3FD99999 9997FA04 */
        Lg3 = 2.857142874366239149e-01,                      /* 3FD24924 94229359 */
        Lg4 = 2.222219843214978396e-01,                      /* 3FCC71C5 1D8E78AF */
        Lg5 = 1.818357216161805012e-01,                      /* 3FC74664 96CB03DE */
        Lg6 = 1.531383769920937332e-01,                      /* 3FC39A09 D078C69F */
        Lg7 = 1.479819860511658591e-01;                      /* 3FC2F112 DF3E5244 */

    uint64_t b = bits_of(x);
    if (b >> 63) {                                      /* negative, or -0 */
        return (b << 1) == 0 ? -HUGE_VAL : (double)NAN; /* NAN is a float */
    }
    int k = 0;
    if ((b >> 52) == 0) { /* +0 or subnormal */
        if (b == 0) {
            return -HUGE_VAL;
        }
        k -= 54;
        x *= two54; /* scale a subnormal up */
        b = bits_of(x);
    }
    if ((b >> 52) >= 0x7FF) {
        return x + x; /* +inf, NaN */
    }

    /* x = 2^k (1 + f), sqrt(2)/2 < 1 + f < sqrt(2) */
    uint32_t hx = (uint32_t)(b >> 32);
    k += (int)(hx >> 20) - 1023;
    hx &= 0x000FFFFFu;
    const uint32_t i = (hx + 0x95F64u) & 0x100000u;
    x = from_bits(((uint64_t)(hx | (i ^ 0x3FF00000u)) << 32) | (b & 0xFFFFFFFFu));
    k += (int)(i >> 20);
    const double f = x - 1.0;
    const double dk = k;

    if ((0x000FFFFFu & (2 + hx)) < 3) {          /* -2^-20 <= f < 2^-20 */
        if (hx == 0 && (b & 0xFFFFFFFFu) == 0) { /* f == 0 */
            return k == 0 ? 0.0 : dk * ln2_hi + dk * ln2_lo;
        }
        const double R = f * f * (0.5 - 0.33333333333333333 * f);
        return k == 0 ? f - R : dk * ln2_hi - ((R - dk * ln2_lo) - f);
    }

    /* log(1 + f) = 2s + s R(s^2), s = f / (2 + f) */
    const double s = f / (2.0 + f);
    const double z = s * s;
    const double w = z * z;
    const double t1 = w * (Lg2 + w * (Lg4 + w * Lg6));
    const double t2 = z * (Lg1 + w * (Lg3 + w * (Lg5 + w * Lg7)));
    const double R = t2 + t1;
    const int32_t h = (int32_t)hx;             /* at most 0xfffff */
    if (((h - 0x6147A) | (0x6B851 - h)) > 0) { /* f not too small: the hfsq form */
        const double hfsq = 0.5 * f * f;
        return k == 0 ? f - (hfsq - s * (hfsq + R))
                      : dk * ln2_hi - ((hfsq - (s * (hfsq + R) + dk * ln2_lo)) - f);
    }
    return k == 0 ? f - s * (f - R) : dk * ln2_hi - ((s * (f - R) - dk * ln2_lo) - f);
}

/* --- s_cbrt.c --- */

double ph_cbrt(double x) {
    static const uint32_t B1 = 715094163, /* (1023-1023/3-0.03306235651)*2**20 */
        B2 = 696219795;                   /* (1023-1023/3-54/3-0.03306235651)*2**20 */
    /* |1/cbrt(x) - p(x)| < 2**-23.5 (~[-7.93e-8, 7.929e-8]). */
    static const double P0 = 1.87595182427177009643, /* 0x3ffe03e6, 0x0f61e692 */
        P1 = -1.88497979543377169875,                /* 0xbffe28e0, 0x92f02420 */
        P2 = 1.621429720105354466140,                /* 0x3ff9f160, 0x4a49d6c2 */
        P3 = -0.758397934778766047437,               /* 0xbfe844cb, 0xbee751d9 */
        P4 = 0.145996192886612446982;                /* 0x3fc2b000, 0xd4e4edd7 */

    const uint64_t b = bits_of(x);
    const uint32_t sign = (uint32_t)(b >> 32) & 0x80000000u;
    const uint32_t hx = (uint32_t)(b >> 32) ^ sign;
    if (hx >= 0x7FF00000u) {
        return x + x; /* NaN, infinities */
    }

    /* A first estimate to 5 bits: dividing the exponent field by 3. */
    double t;
    if (hx < 0x00100000u) { /* zero or subnormal */
        if ((b << 1) == 0) {
            return x; /* +-0 */
        }
        t = from_bits(0x4350000000000000u) * x; /* 2^54 x */
        const uint32_t high = high_word(t) & 0x7FFFFFFFu;
        t = from_bits((uint64_t)(sign | (high / 3 + B2)) << 32);
    } else {
        t = from_bits((uint64_t)(sign | (hx / 3 + B1)) << 32);
    }

    /* To 23 bits: cbrt(x) = t cbrt(x / t^3) ~= t P(t^3 / x). */
    double r = (t * t) * (t / x);
    t = t * ((P0 + r * (P1 + r * P2)) + ((r * r) * r) * (P3 + r * P4));

    /* Rounded away from zero to 23 bits, so t * t below is exact. */
    t = from_bits((bits_of(t) + 0x80000000u) & 0xFFFFFFFFC0000000u);

    /* One Newton step to 53 bits, error < 0.667 ulp. */
    const double s = t * t;
    r = x / s;
    const double w = t + t;
    r = (r - t) / (w + r);
    return t + t * r;
}
