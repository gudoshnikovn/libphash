/* ColorMoments -- the first three central moments of each colour channel.
 *
 * Markus Stricker, Markus Orengo, "Similarity of color images", Proc. SPIE 2420,
 * Storage and Retrieval for Image and Video Databases III, 1995, pp. 381-392,
 * doi:10.1117/12.205308.
 *
 * CAVEAT ON THE SOURCE: the paper is paywalled and no rank-1 restatement of it was
 * found. The formulas below come from N. Keen, "Color Moments", University of Edinburgh
 * CVonline course notes, 2005 -- student coursework, the weakest evidence anywhere in
 * this library's documentation. Re-check against the paper before changing anything on
 * the strength of it.
 *
 * The three moments per channel, over N pixels:
 *   mean     E = (1/N) * sum(p)
 *   std dev  s = sqrt( (1/N) * sum((p - E)^2) )
 *   skewness k = cbrt( (1/N) * sum((p - E)^3) )
 * One integer pass collects sum(p), sum(p^2) and sum(p^3) per channel, and the central
 * sums follow from them exactly in 128-bit integer arithmetic (ph_compute_moments()
 * below), so the only rounding is in the final divisions, square root and cube root.
 * cbrt() rather than pow(x, 1.0/3.0), so that a negative third moment is handled
 * correctly.
 *
 * The digest keeps all three as signed 16-bit big-endian fixed point in units of
 * 1/PH_COLOR_MOMENT_SCALE. Two signed bytes per moment, because the skewness carries a
 * sign -- the direction of the asymmetry, half of what the third moment says -- and a
 * single unsigned byte would make mirrored channel distributions identical. At this scale
 * nothing clamps and the resolution is 1/128 of a channel level.
 *
 * Revision 2 uses orthogonal opponent axes, with intensity weighted by 1/4.
 * This is a measured library choice, independent of the HSV restatement.
 */
#include "context.h"
#include "hashes/hashes.h"
#include "safety.h"

#include "detmath.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

PH_API ph_error_t ph_compute_color_moments_hash(ph_context_t *ctx, ph_digest_t *out_digest) {
    ph_clear_last_error(ctx);
    if (!ctx || !out_digest) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "output must not be NULL");
    }
    if (!ctx->image.is_loaded) {
        return ph_fail(ctx, PH_ERR_EMPTY_IMAGE, __func__, "load an image first");
    }

    if (ctx->image.width <= 0 || ctx->image.height <= 0) {
        return ph_fail(ctx, PH_ERR_EMPTY_IMAGE, __func__, "load an image first");
    }

    /* With fewer than 3 channels every moment would be computed from the same
     * byte, yielding three identical channels under a PH_SUCCESS. Refuse, and do it
     * before touching out_digest so a failed call leaves the caller's buffer alone. */
    if (ctx->image.channels < 3) {
        return ph_fail(ctx, PH_ERR_REQUIRES_COLOR, __func__,
                       "load RGB pixels with grayscale conversion disabled");
    }

    /* Nine signed 16-bit fixed-point moments: compare with ph_l2_distance(). */
    ph_digest_begin(out_digest, ctx, PH_ALGO_COLOR_MOMENTS);

    /* size_t, not int: width * height overflows int above ~46340x46340. */
    size_t num_pixels = ph_size(ctx->image.width) * ph_size(ctx->image.height);

    ph_channel_moments_t channel_moments[PH_COLOR_CHANNELS];
    ph_compute_moments(ctx->image.raw_rgb, num_pixels, ctx->image.channels, channel_moments);

    for (int c = 0; c < PH_COLOR_CHANNELS; c++) {
        const ph_channel_moments_t m = channel_moments[c];

        /* Signed fixed point, big-endian. The skewness keeps its sign; the static assert
         * on the scale in hashes/hashes.h is what guarantees the clamp below never fires for
         * an 8-bit image, so it is a bound on programmer error rather than on the data. */
        const double moments[PH_COLOR_MOMENTS] = {m.mean, m.std_dev, m.skew};
        for (int k = 0; k < PH_COLOR_MOMENTS; k++) {
            double scaled = round(moments[k] * (double)PH_COLOR_MOMENT_SCALE);
            if (scaled > INT16_MAX) {
                scaled = INT16_MAX;
            } else if (scaled < INT16_MIN) {
                scaled = INT16_MIN;
            }

            /* In int16_t range after the clamp; stored as its two's-complement bits. */
            uint16_t bits = (uint16_t)(int16_t)scaled;
            size_t at = (ph_size(c) * PH_COLOR_MOMENTS + ph_size(k)) * PH_COLOR_MOMENT_BYTES;
            out_digest->data[at + 0] = (uint8_t)(bits >> 8);
            out_digest->data[at + 1] = (uint8_t)(bits & 0xFF);
        }
    }

    return PH_SUCCESS;
}

/* The raw power sums of one channel: S1 = sum(v), S2 = sum(v^2), S3 = sum(v^3). */
typedef struct {
    uint64_t s1, s2, s3;
} raw_sums_t;

#if defined(__ARM_NEON)
#    include <arm_neon.h>

/* Two cubes of at most 1020 fit a uint32_t lane. Widen before
 * accumulating across iterations, so the same bounds as scalar apply. */
static void sums_neon(const uint8_t *data, size_t count, int channels, raw_sums_t sums[]) {
    uint64x2_t linear[3] = {0}, squares[3] = {0}, cubes[3] = {0};
    for (size_t i = 0; i < count; i += 8) {
        uint8x8_t r, g, b;
        if (channels == 3) {
            uint8x8x3_t p = vld3_u8(data);
            r = p.val[0];
            g = p.val[1];
            b = p.val[2];
        } else {
            uint8x8x4_t p = vld4_u8(data);
            r = p.val[0];
            g = p.val[1];
            b = p.val[2];
        }
        data += 8 * channels;
        const uint16x8_t rg = vaddl_u8(r, g);
        const uint16x8_t axis[] = {vaddl_u8(r, vmvn_u8(g)),
                                   vaddq_u16(rg, vshll_n_u8(vmvn_u8(b), 1)), vaddw_u8(rg, b)};
        for (int c = 0; c < 3; c++) {
            const uint32x4_t a = vmovl_u16(vget_low_u16(axis[c]));
            const uint32x4_t b_hi = vmovl_u16(vget_high_u16(axis[c]));
            const uint32x4_t aa = vmulq_u32(a, a), bb = vmulq_u32(b_hi, b_hi);
            linear[c] = vpadalq_u32(linear[c], vpaddlq_u16(axis[c]));
            squares[c] = vpadalq_u32(squares[c], vaddq_u32(aa, bb));
            cubes[c] = vpadalq_u32(cubes[c], vmlaq_u32(vmulq_u32(a, aa), b_hi, bb));
        }
    }
    for (int c = 0; c < 3; c++) {
        sums[c].s1 = vgetq_lane_u64(linear[c], 0) + vgetq_lane_u64(linear[c], 1);
        sums[c].s2 = vgetq_lane_u64(squares[c], 0) + vgetq_lane_u64(squares[c], 1);
        sums[c].s3 = vgetq_lane_u64(cubes[c], 0) + vgetq_lane_u64(cubes[c], 1);
    }
}
#elif defined(__SSE2__) || defined(_M_X64)
#    include <emmintrin.h>

/* An unaligned load; memcpy() rather than a pointer cast, which would claim an alignment
 * the pixel buffer does not have. Compilers emit one movdqu for it. */
static inline __m128i load16(const uint8_t *p) {
    __m128i v;
    memcpy(&v, p, sizeof(v));
    return v;
}

/* 16 RGB pixels, one vector per channel. Each round interleaves the low half of one
 * vector with the high half of the next; four rounds of this 48-byte shuffle leave the
 * bytes sorted by channel, in pixel order. */
static inline void deinterleave3(const uint8_t *p, __m128i out[3]) {
    __m128i a = load16(p);
    __m128i b = load16(p + 16);
    __m128i c = load16(p + 32);
    for (int round = 0; round < 4; round++) {
        __m128i x = _mm_unpacklo_epi8(a, _mm_unpackhi_epi64(b, b));
        __m128i y = _mm_unpacklo_epi8(_mm_unpackhi_epi64(a, a), c);
        __m128i z = _mm_unpacklo_epi8(b, _mm_unpackhi_epi64(c, c));
        a = x;
        b = y;
        c = z;
    }
    out[0] = a;
    out[1] = b;
    out[2] = c;
}

/* 16 RGBA pixels: channel c is byte c of every 32-bit lane, masked and packed down. */
static inline void deinterleave4(const uint8_t *p, __m128i out[3]) {
    const __m128i low_byte = _mm_set1_epi32(0xFF);
    __m128i v[4];
    for (int k = 0; k < 4; k++) {
        v[k] = load16(p + 16 * k);
    }
    for (int c = 0; c < PH_COLOR_CHANNELS; c++) {
        __m128i b[4];
        for (int k = 0; k < 4; k++) {
            b[k] = _mm_and_si128(_mm_srli_epi32(v[k], 8 * c), low_byte);
        }
        out[c] = _mm_packus_epi16(_mm_packs_epi32(b[0], b[1]), _mm_packs_epi32(b[2], b[3]));
    }
}

/* Each pair of cubes is at most 2*1020^3. Split the square at bit 16
 * and correct the high half for madd's signed low half. The two products
 * are recombined modulo 2^32 before widening the exact result. */
static inline __m128i cube_pairs(__m128i v) {
    const __m128i lo = _mm_mullo_epi16(v, v);
    const __m128i hi = _mm_sub_epi16(_mm_mulhi_epu16(v, v), _mm_srai_epi16(lo, 15));
    return _mm_add_epi32(_mm_madd_epi16(v, lo), _mm_slli_epi32(_mm_madd_epi16(v, hi), 16));
}

static inline __m128i widen_sum(__m128i v) {
    const __m128i mask = _mm_set_epi32(0, -1, 0, -1);
    return _mm_add_epi64(_mm_and_si128(v, mask), _mm_srli_epi64(v, 32));
}

static uint64_t sum_lanes(__m128i v) {
    uint64_t lane[2];
    memcpy(lane, &v, sizeof(v));
    return lane[0] + lane[1];
}

static void sums_sse2(const uint8_t *p, size_t count, int channels, raw_sums_t sums[]) {
    __m128i linear[3] = {0}, squares[3] = {0}, cubes[3] = {0};
    const __m128i zero = _mm_setzero_si128();
    for (size_t i = 0; i < count; i += 16) {
        __m128i px[3];
        if (channels == 3) {
            deinterleave3(p, px);
        } else {
            deinterleave4(p, px);
        }
        p += 16 * channels;
        __m128i axis[2][3];
        for (int half = 0; half < 2; half++) {
            const __m128i r =
                half ? _mm_unpackhi_epi8(px[0], zero) : _mm_unpacklo_epi8(px[0], zero);
            const __m128i g =
                half ? _mm_unpackhi_epi8(px[1], zero) : _mm_unpacklo_epi8(px[1], zero);
            const __m128i b =
                half ? _mm_unpackhi_epi8(px[2], zero) : _mm_unpacklo_epi8(px[2], zero);
            const __m128i rg = _mm_add_epi16(r, g);
            axis[half][0] = _mm_add_epi16(_mm_sub_epi16(r, g), _mm_set1_epi16(255));
            axis[half][1] =
                _mm_add_epi16(_mm_sub_epi16(rg, _mm_add_epi16(b, b)), _mm_set1_epi16(510));
            axis[half][2] = _mm_add_epi16(rg, b);
        }
        for (int c = 0; c < 3; c++) {
            const __m128i a = axis[0][c], b = axis[1][c];
            const __m128i sum = _mm_madd_epi16(_mm_add_epi16(a, b), _mm_set1_epi16(1));
            const __m128i sq = _mm_add_epi32(_mm_madd_epi16(a, a), _mm_madd_epi16(b, b));
            /* Four cubes still fit an unsigned lane: 4*1020^3 < 2^32. */
            const __m128i cube = _mm_add_epi32(cube_pairs(a), cube_pairs(b));
            linear[c] = _mm_add_epi64(linear[c], widen_sum(sum));
            squares[c] = _mm_add_epi64(squares[c], widen_sum(sq));
            cubes[c] = _mm_add_epi64(cubes[c], widen_sum(cube));
        }
    }
    for (int c = 0; c < 3; c++) {
        sums[c].s1 = sum_lanes(linear[c]);
        sums[c].s2 = sum_lanes(squares[c]);
        sums[c].s3 = sum_lanes(cubes[c]);
    }
}
#endif

/* Unsigned 128-bit arithmetic modulo 2^128, for the exact central moments below. A struct
 * rather than __int128, which MSVC lacks: one implementation in every build keeps every
 * build's digest the same. */
typedef struct {
    uint64_t hi, lo;
} u128_t;

static u128_t mul_64x64(uint64_t a, uint64_t b) {
#if defined(__SIZEOF_INT128__)
    const unsigned __int128 p = (unsigned __int128)a * b;
    return (u128_t){(uint64_t)(p >> 64), (uint64_t)p};
#else
    const uint64_t a_lo = a & 0xFFFFFFFFu, a_hi = a >> 32, b_lo = b & 0xFFFFFFFFu, b_hi = b >> 32;
    const uint64_t ll = a_lo * b_lo, lh = a_lo * b_hi, hl = a_hi * b_lo, hh = a_hi * b_hi;
    const uint64_t mid = (ll >> 32) + (lh & 0xFFFFFFFFu) + (hl & 0xFFFFFFFFu);
    return (u128_t){hh + (lh >> 32) + (hl >> 32) + (mid >> 32), (mid << 32) | (ll & 0xFFFFFFFFu)};
#endif
}

static u128_t mul_128x64(u128_t a, uint64_t b) {
    u128_t r = mul_64x64(a.lo, b);
    r.hi += a.hi * b;
    return r;
}

static u128_t add_128(u128_t a, u128_t b) {
    const uint64_t lo = a.lo + b.lo;
    return (u128_t){a.hi + b.hi + (lo < a.lo), lo};
}

static u128_t sub_128(u128_t a, u128_t b) {
    return (u128_t){a.hi - b.hi - (a.lo < b.lo), a.lo - b.lo};
}

/* A two's-complement 128-bit value as the nearest double. The magnitude is shifted down
 * until it fits 64 bits, every bit shifted out kept as a sticky bit 0: the 64-bit value
 * then has 11 bits below a double's 53, so its one rounding is the 128-bit value's. */
static double to_double_128(u128_t a) {
    const uint64_t negative = a.hi >> 63;
    if (negative) {
        a = sub_128((u128_t){0, 0}, a);
    }
    int shift = 0;
    uint64_t sticky = 0;
    while (a.hi) {
        sticky |= a.lo & 1u;
        a.lo = (a.lo >> 1) | (a.hi << 63);
        a.hi >>= 1;
        shift++;
    }
    const double d = ldexp((double)(a.lo | sticky), shift);
    return negative ? -d : d;
}

void ph_compute_moments(const uint8_t *data, size_t num_pixels, int channels,
                        ph_channel_moments_t out[]) {
    memset(out, 0, PH_COLOR_CHANNELS * sizeof(*out));
    if (!data || num_pixels == 0 || channels < PH_COLOR_CHANNELS) {
        return;
    }

    /* Bias the signed axes into [0,1020] for unsigned power sums. Translation
     * changes only the mean. S3 < 2^61 for at most INT_MAX pixels. Each square
     * includes the cross terms of its RGB projection before accumulation. */
    raw_sums_t s[PH_COLOR_CHANNELS] = {0};
    const int bias[] = {255, 510, 0};
    const double scale[] = {1.0 / sqrt(2.0), 1.0 / sqrt(6.0), 0.25 / sqrt(3.0)};
    size_t done = 0;
#if defined(__ARM_NEON)
    if (channels == 3 || channels == 4) {
        done = num_pixels - num_pixels % 8;
        sums_neon(data, done, channels, s);
    }
#elif defined(__SSE2__) || defined(_M_X64)
    if (channels == 3 || channels == 4) {
        done = num_pixels - num_pixels % 16;
        sums_sse2(data, done, channels, s);
    }
#endif
    for (size_t i = done; i < num_pixels; i++) {
        const uint8_t *p = data + i * ph_size(channels);
        const int rg = p[0] + p[1];
        const int axes[] = {p[0] - p[1] + bias[0], rg - 2 * p[2] + bias[1], rg + p[2]};
        for (int c = 0; c < PH_COLOR_CHANNELS; c++) {
            const uint32_t v = (uint32_t)axes[c];
            s[c].s1 += v;
            s[c].s2 += v * v;
            s[c].s3 += v * v * v;
        }
    }

    /* The central sums from the raw ones, exactly:
     *   N^2 var = N S2 - S1^2,   N^3 m3 = N^2 S3 - 3 N S1 S2 + 2 S1^3
     * Computed modulo 2^128, both are exact while |N^3 m3| <= N^3 * 1020^3 < 2^123.
     * The only rounding is in the
     * last few double operations, where a sum of deviations in double would round at every
     * pixel. */
    const uint64_t n = num_pixels;
    const double nd = (double)n;
    for (int c = 0; c < PH_COLOR_CHANNELS; c++) {
        const uint64_t s1 = s[c].s1, s2 = s[c].s2, s3 = s[c].s3;
        const u128_t s1_sq = mul_64x64(s1, s1);
        const u128_t var = sub_128(mul_64x64(n, s2), s1_sq);
        const u128_t third = add_128(sub_128(mul_128x64(mul_64x64(n, n), s3),
                                             mul_128x64(mul_128x64(mul_64x64(n, s1), s2), 3)),
                                     mul_128x64(mul_128x64(s1_sq, s1), 2));
        out[c].mean = ((double)s1 / nd - bias[c]) * scale[c];
        out[c].std_dev = sqrt(to_double_128(var) / (nd * nd)) * scale[c];
        out[c].skew = ph_cbrt(to_double_128(third) / (nd * nd * nd)) * scale[c];
    }
}
