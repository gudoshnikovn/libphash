#ifndef PH_DETMATH_H
#define PH_DETMATH_H

/* The elementary functions the hashes evaluate: cosine and sine of a rational multiple of
 * pi, exp, log and cbrt, from FDLIBM (detmath.c).
 *
 * The platform libm is not used for them because it is not correctly rounded, and two
 * libms -- or one libm on two architectures -- return values an ulp apart for the same
 * argument; a hash built on them gives different digests for the same pixels on
 * different machines. These functions are plain IEEE double arithmetic in a fixed order,
 * so they return the same bits on every target that evaluates double without contraction
 * or excess precision, which the build enforces (detmath.c). exp, log
 * and cbrt are within an ulp of the true value, ph_cospi() and ph_sinpi() within two. */

#include <stdint.h>

/* cos(pi * p / q) and sin(pi * p / q) for q > 0. The argument is reduced onto [0, pi/4] in
 * integers, so it is exact: a multiple of pi/2 gives exactly 0 or +-1, and symmetric
 * angles give exactly opposite values. |p| and q below 2^52. */
double ph_cospi(int64_t p, int64_t q);
double ph_sinpi(int64_t p, int64_t q);

double ph_exp(double x);
double ph_log(double x);
double ph_cbrt(double x);

#endif /* PH_DETMATH_H */
