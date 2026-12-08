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
 * One divergence remains, recorded in docs/algorithm-provenance.md: the source computes
 * the moments in HSV where this code uses the raw RGB channels. That is deliberate and
 * separate -- the source's formulas are known here only through a rank-4 restatement, so
 * the colour space is not changed on the strength of it.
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
    if (!ctx || !out_digest) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    if (!ctx->image.is_loaded) {
        return PH_ERR_EMPTY_IMAGE;
    }

    if (ctx->image.width <= 0 || ctx->image.height <= 0) {
        return PH_ERR_EMPTY_IMAGE;
    }

    /* With fewer than 3 channels every moment would be computed from the same
     * byte, yielding three identical channels under a PH_SUCCESS. Refuse, and do it
     * before touching out_digest so a failed call leaves the caller's buffer alone. */
    if (ctx->image.channels < 3) {
        return PH_ERR_REQUIRES_COLOR;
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

static void sums_scalar(const uint8_t *p, size_t num_pixels, size_t ch,
                        raw_sums_t s[PH_COLOR_CHANNELS]) {
    for (size_t i = 0; i < num_pixels; i++, p += ch) {
        for (int c = 0; c < PH_COLOR_CHANNELS; c++) {
            const uint32_t v = p[c], sq = v * v;
            s[c].s1 += v;
            s[c].s2 += sq;
            s[c].s3 += sq * v; /* at most 255^3, within uint32_t */
        }
    }
}

/* The vector paths take 16 pixels a block, one 16-byte vector per channel, and add into
 * 32-bit lanes: acc[0] S1, acc[1] S2, acc[2] and acc[3] S3, where S3 = acc[2] + 256 *
 * acc[3] if v^3 is split as v * (low byte of v^2) + 256 * v * (high byte). After
 * PH_MOMENT_BLOCKS blocks the lanes are added into the 64-bit sums, before they can wrap:
 * a lane grows by at most 4 * 255^2 = 260100 a block (16384 blocks: 4.26e9 < 2^32), or by
 * 4 * 255^3 = 6.6e7 where it adds whole cubes, as plain NEON does into acc[2], leaving
 * acc[3] zero (64 blocks: 4.24e9). */
#if defined(__ARM_NEON)
#    include <arm_neon.h>
typedef uint32x4_t lanes_t;

#    if defined(__ARM_FEATURE_DOTPROD)
#        define PH_MOMENT_BLOCKS 16384

static inline void accumulate(uint8x16_t v, lanes_t acc[4]) {
    uint16x8_t sq_lo = vmull_u8(vget_low_u8(v), vget_low_u8(v));
    uint16x8_t sq_hi = vmull_u8(vget_high_u8(v), vget_high_u8(v));
    /* val[0]: the low bytes of v^2, val[1]: the high bytes, both in v's lane order. */
    uint8x16x2_t sq = vuzpq_u8(vreinterpretq_u8_u16(sq_lo), vreinterpretq_u8_u16(sq_hi));
    acc[0] = vdotq_u32(acc[0], v, vdupq_n_u8(1));
    acc[1] = vdotq_u32(acc[1], v, v);
    acc[2] = vdotq_u32(acc[2], sq.val[0], v);
    acc[3] = vdotq_u32(acc[3], sq.val[1], v);
}
#    else
#        define PH_MOMENT_BLOCKS 64

static inline void accumulate(uint8x16_t v, lanes_t acc[4]) {
    uint16x8_t lo = vmovl_u8(vget_low_u8(v)), hi = vmovl_u8(vget_high_u8(v));
    uint16x8_t sq_lo = vmulq_u16(lo, lo), sq_hi = vmulq_u16(hi, hi);
    acc[0] = vpadalq_u16(acc[0], vaddq_u16(lo, hi));
    acc[1] = vpadalq_u16(vpadalq_u16(acc[1], sq_lo), sq_hi);
    acc[2] = vmlal_u16(acc[2], vget_low_u16(sq_lo), vget_low_u16(lo));
    acc[2] = vmlal_u16(acc[2], vget_high_u16(sq_lo), vget_high_u16(lo));
    acc[2] = vmlal_u16(acc[2], vget_low_u16(sq_hi), vget_low_u16(hi));
    acc[2] = vmlal_u16(acc[2], vget_high_u16(sq_hi), vget_high_u16(hi));
}
#    endif

static inline uint64_t lane_sum(lanes_t a) {
    uint64x2_t pairs = vpaddlq_u32(a);
    return vgetq_lane_u64(pairs, 0) + vgetq_lane_u64(pairs, 1);
}

static inline lanes_t lanes_zero(void) { return vdupq_n_u32(0); }

static inline void accumulate_block(const uint8_t *p, int channels, lanes_t acc[][4]) {
    if (channels == 3) {
        uint8x16x3_t px = vld3q_u8(p);
        for (int c = 0; c < PH_COLOR_CHANNELS; c++) {
            accumulate(px.val[c], acc[c]);
        }
    } else {
        uint8x16x4_t px = vld4q_u8(p);
        for (int c = 0; c < PH_COLOR_CHANNELS; c++) {
            accumulate(px.val[c], acc[c]);
        }
    }
}

#elif defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#    include <emmintrin.h>
typedef __m128i lanes_t;
#    define PH_MOMENT_BLOCKS 16384

/* _mm_madd_epi16 multiplies signed 16-bit lanes: every factor here is at most 255, so each
 * pair sum, at most 2 * 255^2, is exact and positive. */
static inline void accumulate(__m128i v, lanes_t acc[4]) {
    const __m128i zero = _mm_setzero_si128(), low_byte = _mm_set1_epi16(0xFF);
    __m128i lo = _mm_unpacklo_epi8(v, zero), hi = _mm_unpackhi_epi8(v, zero);
    __m128i sq_lo = _mm_mullo_epi16(lo, lo), sq_hi = _mm_mullo_epi16(hi, hi);
    /* Two 64-bit sums of at most 2040: their upper 32-bit halves stay zero. */
    acc[0] = _mm_add_epi32(acc[0], _mm_sad_epu8(v, zero));
    acc[1] = _mm_add_epi32(acc[1], _mm_add_epi32(_mm_madd_epi16(lo, lo), _mm_madd_epi16(hi, hi)));
    acc[2] =
        _mm_add_epi32(acc[2], _mm_add_epi32(_mm_madd_epi16(_mm_and_si128(sq_lo, low_byte), lo),
                                            _mm_madd_epi16(_mm_and_si128(sq_hi, low_byte), hi)));
    acc[3] = _mm_add_epi32(acc[3], _mm_add_epi32(_mm_madd_epi16(_mm_srli_epi16(sq_lo, 8), lo),
                                                 _mm_madd_epi16(_mm_srli_epi16(sq_hi, 8), hi)));
}

static inline uint64_t lane_sum(lanes_t a) {
    uint32_t l[4];
    memcpy(l, &a, sizeof(l));
    return (uint64_t)l[0] + l[1] + l[2] + l[3];
}

static inline lanes_t lanes_zero(void) { return _mm_setzero_si128(); }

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

static inline void accumulate_block(const uint8_t *p, int channels, lanes_t acc[][4]) {
    __m128i px[3];
    if (channels == 3) {
        deinterleave3(p, px);
    } else {
        deinterleave4(p, px);
    }
    for (int c = 0; c < PH_COLOR_CHANNELS; c++) {
        accumulate(px[c], acc[c]);
    }
}
#endif

#if defined(PH_MOMENT_BLOCKS)
/* The sums over the whole 16-pixel blocks at the start; returns how many pixels they
 * cover. channels is 3 or 4. */
static size_t sums_vector(const uint8_t *data, size_t num_pixels, int channels,
                          raw_sums_t s[PH_COLOR_CHANNELS]) {
    const size_t stride = 16 * ph_size(channels);
    size_t blocks = num_pixels / 16;
    const uint8_t *p = data;
    while (blocks > 0) {
        const size_t run = blocks < PH_MOMENT_BLOCKS ? blocks : PH_MOMENT_BLOCKS;
        lanes_t acc[PH_COLOR_CHANNELS][4];
        for (int c = 0; c < PH_COLOR_CHANNELS; c++) {
            for (int k = 0; k < 4; k++) {
                acc[c][k] = lanes_zero();
            }
        }
        for (size_t b = 0; b < run; b++, p += stride) {
            accumulate_block(p, channels, acc);
        }
        for (int c = 0; c < PH_COLOR_CHANNELS; c++) {
            s[c].s1 += lane_sum(acc[c][0]);
            s[c].s2 += lane_sum(acc[c][1]);
            s[c].s3 += lane_sum(acc[c][2]) + 256 * lane_sum(acc[c][3]);
        }
        blocks -= run;
    }
    return num_pixels - num_pixels % 16;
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

    /* One pass of integer power sums; S3 stays below 2^64 up to 1.1e12 pixels. */
    raw_sums_t s[PH_COLOR_CHANNELS] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
    size_t done = 0;
#if defined(PH_MOMENT_BLOCKS)
    if (channels == 3 || channels == 4) {
        done = sums_vector(data, num_pixels, channels, s);
    }
#endif
    /* `done * ch` in size_t: an int index would overflow well before num_pixels does. */
    sums_scalar(data + done * ph_size(channels), num_pixels - done, ph_size(channels), s);

    /* The central sums from the raw ones, exactly:
     *   N^2 var = N S2 - S1^2,   N^3 m3 = N^2 S3 - 3 N S1 S2 + 2 S1^3
     * Computed modulo 2^128, both are exact while |N^3 m3| <= N^3 * 255^3 < 2^127, that is
     * N below 2^34 pixels, eight times PH_MAX_SUPPORTED_PIXELS. The only rounding is in the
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
        out[c].mean = (double)s1 / nd;
        out[c].std_dev = sqrt(to_double_128(var) / (nd * nd));
        out[c].skew = ph_cbrt(to_double_128(third) / (nd * nd * nd));
    }
}
