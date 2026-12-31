#include "context.h"
#include "image/image.h"
#include "safety.h"

#include "detmath.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#if defined(__ARM_NEON)
#    include <arm_neon.h>
#elif defined(__SSSE3__)
#    include <tmmintrin.h>

/* Four RGB pixels in the low twelve bytes become four RGBA groups with
 * zero alpha. maddubs then computes (r*wr + g*wg, b*wb) per pixel. */
static inline __m128i gray_pairs(__m128i pixels, __m128i weights) {
    const __m128i expand = _mm_setr_epi8(0, 1, 2, -1, 3, 4, 5, -1, 6, 7, 8, -1, 9, 10, 11, -1);
    return _mm_maddubs_epi16(_mm_shuffle_epi8(pixels, expand), weights);
}
#endif

uint8_t *ph_get_gray(ph_context_t *ctx) {
    if (ctx->image.channels == 1) {
        return ctx->image.raw_rgb;
    }
    if (!ctx->image.gray_cache && ctx->image.raw_rgb) {
        /* One byte per pixel. The size must be computed in size_t: an int product
         * wraps above ~46340x46340 and would hand malloc() a bogus (often negative,
         * i.e. huge after conversion) size while ph_to_grayscale() still writes
         * w * h bytes -- a heap overflow. */
        size_t gray_size;
        /* LCOV_EXCL_START -- excluded from coverage: one byte per pixel is no more than the
         * decoded image, which is already allocated. */
        if (!ph_safe_image_alloc_size(ph_size(ctx->image.width), ph_size(ctx->image.height), 1,
                                      &gray_size)) {
            return NULL;
        }
        /* LCOV_EXCL_STOP */
        ctx->image.gray_cache = malloc(gray_size);
        if (ctx->image.gray_cache) {
            ph_to_grayscale(ctx, ctx->image.raw_rgb, ctx->image.width, ctx->image.height,
                            ctx->image.channels, ctx->image.gray_cache);
        }
    }
    return ctx->image.gray_cache;
}

void ph_resolve_alpha(uint8_t **pixels, size_t num_pixels, int *channels, ph_alpha_mode_t mode) {
    const int in = *channels;
    if (in != 2 && in != 4) {
        return;
    }
    const int out = in - 1;
    const size_t in_px = ph_size(in), out_px = ph_size(out);
    unsigned int bg = 0;
    switch (mode) {
        case PH_ALPHA_BLEND_WHITE:
            bg = 255;
            break;
        case PH_ALPHA_BLEND_BLACK:
            bg = 0;
            break;
        case PH_ALPHA_IGNORE:
            break;
        case PH_ALPHA_BLEND_GREY:
        case PH_ALPHA_FORCE_INT32_:
        default:
            bg = 128;
            break;
    }

    /* Forward pass in place: pixel i is written at out * i and read from in * i, and
     * out < in, so no write ever lands on a byte not yet read. */
    uint8_t *px = *pixels;
    for (size_t i = 0; i < num_pixels; i++) {
        const uint8_t *s = px + i * in_px;
        uint8_t *d = px + i * out_px;
        const unsigned int a = s[out_px];
        for (size_t c = 0; c < out_px; c++) {
            /* A rounded weighted mean of two bytes: at most 255. */
            d[c] = (mode == PH_ALPHA_IGNORE)
                       ? s[c]
                       : (uint8_t)((s[c] * a + bg * (255u - a) + 127u) / 255u);
        }
    }
    *channels = out;

    uint8_t *shrunk = realloc(px, num_pixels ? num_pixels * out_px : 1);
    if (shrunk) {
        *pixels = shrunk;
    }
}

void ph_drop_gray_cache(ph_context_t *ctx) {
    free(ctx->image.gray_cache);
    ctx->image.gray_cache = NULL;
    ctx->image.area_grid_valid = 0;
}

/* Scalar tail shared by ph_to_grayscale() (after its SIMD prefix, if any) and
 * ph_to_grayscale_scalar() (the whole buffer, for the SIMD-equivalence test in
 * tests/src/test_simd_equivalence.c). */
static void grayscale_scalar_range(const uint8_t *s, uint8_t *d, size_t count, int channels,
                                   int r_w, int g_w, int b_w) {
    for (size_t i = 0; i < count; i++) {
        /* int: the weights are non-negative ints summing to PH_GRAY_WEIGHT_SCALE, so the
         * weighted sum stays small, non-negative and signed throughout, and shifted back
         * down it fits a byte. */
        int r = s[0];
        int g = s[1];
        int b = s[2];
        *d++ = (uint8_t)((r * r_w + g * g_w + b * b_w) >> PH_GRAY_WEIGHT_SHIFT);
        s += channels;
    }
}

void ph_to_grayscale_scalar(const ph_context_t *ctx, const uint8_t *src, int w, int h, int channels,
                            uint8_t *dst) {
    if (w <= 0 || h <= 0) {
        return;
    }
    size_t num_pixels = ph_size(w) * ph_size(h);

    int r_w = ctx ? ctx->config.gray_r : PH_GRAY_R;
    int g_w = ctx ? ctx->config.gray_g : PH_GRAY_G;
    int b_w = ctx ? ctx->config.gray_b : PH_GRAY_B;

    if (channels == 1) {
        memcpy(dst, src, num_pixels);
        return;
    }

    grayscale_scalar_range(src, dst, num_pixels, channels, r_w, g_w, b_w);
}

void ph_to_grayscale(const ph_context_t *ctx, const uint8_t *src, int w, int h, int channels,
                     uint8_t *dst) {
    if (w <= 0 || h <= 0) {
        return;
    }
    /* size_t, not int: w * h overflows int above ~46340x46340. */
    size_t num_pixels = ph_size(w) * ph_size(h);
    const uint8_t *s = src;
    uint8_t *d = dst;
    size_t i = 0;

    int r_w = ctx ? ctx->config.gray_r : PH_GRAY_R;
    int g_w = ctx ? ctx->config.gray_g : PH_GRAY_G;
    int b_w = ctx ? ctx->config.gray_b : PH_GRAY_B;

    // Check for 1-channel input (already grayscale)
    if (channels == 1) {
        memcpy(dst, src, num_pixels);
        return;
    }

#if defined(__ARM_NEON)
    /* Each weight is at most PH_GRAY_WEIGHT_SCALE (128), the sum of all three, so it fits
     * the 8-bit lanes vmull_u8() multiplies by. */
    if (channels == 3) {
        uint8x8_t r_weight = vdup_n_u8((uint8_t)r_w);
        uint8x8_t g_weight = vdup_n_u8((uint8_t)g_w);
        uint8x8_t b_weight = vdup_n_u8((uint8_t)b_w);

        for (; i + 8 <= num_pixels; i += 8) {
            uint8x8x3_t rgb = vld3_u8(s);
            uint16x8_t gray = vmull_u8(rgb.val[0], r_weight);
            gray = vmlal_u8(gray, rgb.val[1], g_weight);
            gray = vmlal_u8(gray, rgb.val[2], b_weight);
            uint8x8_t res = vshrn_n_u16(gray, PH_GRAY_WEIGHT_SHIFT);
            vst1_u8(d, res);
            s += 3 * 8;
            d += 8;
        }
    } else if (channels == 4) {
        uint8x8_t r_weight = vdup_n_u8((uint8_t)r_w);
        uint8x8_t g_weight = vdup_n_u8((uint8_t)g_w);
        uint8x8_t b_weight = vdup_n_u8((uint8_t)b_w);

        for (; i + 8 <= num_pixels; i += 8) {
            uint8x8x4_t rgba = vld4_u8(s);
            uint16x8_t gray = vmull_u8(rgba.val[0], r_weight);
            gray = vmlal_u8(gray, rgba.val[1], g_weight);
            gray = vmlal_u8(gray, rgba.val[2], b_weight);
            uint8x8_t res = vshrn_n_u16(gray, PH_GRAY_WEIGHT_SHIFT);
            vst1_u8(d, res);
            s += 4 * 8;
            d += 8;
        }
    }
#elif defined(__SSSE3__)
    /* The signed byte weights sum to 128, so each sum fits int16_t.
     * An individual weight of 128 needs the scalar path. */
    if (channels == 3 && r_w < 128 && g_w < 128 && b_w < 128) {
        const __m128i weights = _mm_set1_epi32(r_w | (g_w << 8) | (b_w << 16));
        for (; i + 16 <= num_pixels; i += 16) {
            __m128i a, b, c;
            memcpy(&a, s, 16);
            memcpy(&b, s + 16, 16);
            memcpy(&c, s + 32, 16);
            const __m128i lo = _mm_hadd_epi16(gray_pairs(a, weights),
                                              gray_pairs(_mm_alignr_epi8(b, a, 12), weights));
            const __m128i hi = _mm_hadd_epi16(gray_pairs(_mm_alignr_epi8(c, b, 8), weights),
                                              gray_pairs(_mm_srli_si128(c, 4), weights));
            const __m128i gray = _mm_packus_epi16(_mm_srli_epi16(lo, PH_GRAY_WEIGHT_SHIFT),
                                                  _mm_srli_epi16(hi, PH_GRAY_WEIGHT_SHIFT));
            memcpy(d, &gray, 16);
            s += 48;
            d += 16;
        }
    }
#endif

    /* Fallback for remaining pixels or other architectures */
    grayscale_scalar_range(s, d, num_pixels - i, channels, r_w, g_w, b_w);
}

/* One loop per pixel size, so the stride is a constant and the compiler vectorises it
 * where no explicit SIMD path below does. */
static void fold_scalar_range(const uint8_t *restrict s, uint8_t *restrict d, size_t count,
                              int channels) {
    if (channels == 3) {
        for (size_t i = 0; i < count; i++) {
            d[i] = (uint8_t)((PH_GRAY_R * s[3 * i] + PH_GRAY_G * s[3 * i + 1] +
                              PH_GRAY_B * s[3 * i + 2]) >>
                             PH_GRAY_WEIGHT_SHIFT);
        }
    } else {
        for (size_t i = 0; i < count; i++) {
            d[2 * i] = (uint8_t)((PH_GRAY_R * s[4 * i] + PH_GRAY_G * s[4 * i + 1] +
                                  PH_GRAY_B * s[4 * i + 2]) >>
                                 PH_GRAY_WEIGHT_SHIFT);
            d[2 * i + 1] = s[4 * i + 3];
        }
    }
}

void ph_fold_to_gray_scalar(const uint8_t *restrict src, uint8_t *restrict dst, size_t num_pixels,
                            int channels) {
    fold_scalar_range(src, dst, num_pixels, channels);
}

void ph_fold_to_gray(const uint8_t *restrict src, uint8_t *restrict dst, size_t num_pixels,
                     int channels) {
    size_t i = 0;
#if defined(__ARM_NEON)
    const uint8x8_t r_weight = vdup_n_u8(PH_GRAY_R);
    const uint8x8_t g_weight = vdup_n_u8(PH_GRAY_G);
    const uint8x8_t b_weight = vdup_n_u8(PH_GRAY_B);
    if (channels == 3) {
        for (; i + 8 <= num_pixels; i += 8) {
            uint8x8x3_t rgb = vld3_u8(src + 3 * i);
            uint16x8_t gray = vmull_u8(rgb.val[0], r_weight);
            gray = vmlal_u8(gray, rgb.val[1], g_weight);
            gray = vmlal_u8(gray, rgb.val[2], b_weight);
            vst1_u8(dst + i, vshrn_n_u16(gray, PH_GRAY_WEIGHT_SHIFT));
        }
    } else {
        for (; i + 8 <= num_pixels; i += 8) {
            uint8x8x4_t rgba = vld4_u8(src + 4 * i);
            uint16x8_t gray = vmull_u8(rgba.val[0], r_weight);
            gray = vmlal_u8(gray, rgba.val[1], g_weight);
            gray = vmlal_u8(gray, rgba.val[2], b_weight);
            uint8x8x2_t ga = {{vshrn_n_u16(gray, PH_GRAY_WEIGHT_SHIFT), rgba.val[3]}};
            vst2_u8(dst + 2 * i, ga);
        }
    }
#endif
    const size_t out_px = channels == 3 ? 1 : 2;
    fold_scalar_range(src + i * ph_size(channels), dst + i * out_px, num_pixels - i, channels);
}

/* Applied from exactly one place: ph_radial_prepare() (src/hashes/radial.c).
 * The setting lives on the context and reads as general preprocessing, but no other
 * algorithm touches it -- see the warning on ph_context_set_gamma().
 *
 * Normalises the buffer by its own maximum before the power step and rescales by
 * that same maximum after -- `out = round((in / max)^gamma * max)` -- the way pHash's own
 * radial digest does, rather than treating every buffer as if it already spanned the
 * full 0..255 range. This is what makes gamma == 1.0 an exact identity for any image,
 * not only ones that happen to touch 255: (v/max)^1 * max == v algebraically, for any
 * max > 0. The result is rounded to the nearest level: ph_exp() and ph_log() can land a
 * hair below a whole answer, and truncation would turn that into the level under it.
 * The LUT therefore depends on this call's own buffer, not only on gamma, so it is built
 * here, once per call over at most 256 entries, not once per pixel. */
void ph_apply_gamma(const ph_context_t *ctx, uint8_t *data, int w, int h) {
    if (!ctx || !data || w <= 0 || h <= 0) {
        return;
    }
    // size_t: w * h overflows int.
    size_t num_pixels = ph_size(w) * ph_size(h);

    // gamma == 1.0 (the default) is an identity transform regardless of the buffer's
    // content -- skip the scan and the LUT build entirely, the common case by far. The
    // comparison is exact on purpose: only 1.0 itself is the identity.
#if defined(__GNUC__)
#    pragma GCC diagnostic push
#    pragma GCC diagnostic ignored "-Wfloat-equal"
#endif
    if (ctx->config.gamma == 1.0f) {
        return;
    }
#if defined(__GNUC__)
#    pragma GCC diagnostic pop
#endif

    uint8_t max_val = 0;
    for (size_t i = 0; i < num_pixels; i++) {
        if (data[i] > max_val) {
            max_val = data[i];
        }
    }
    if (max_val == 0) {
        return; // an all-black buffer has nothing to normalise by; already all zero
    }

    uint8_t lut[256];
    double gamma = (double)ctx->config.gamma;
    double max_d = max_val;
    for (int i = 0; i <= max_val; i++) {
        double normalized = i / max_d;
        /* normalized^gamma, as exp(gamma log normalized): 0 -> 0 and 1 -> 1 exactly. */
        double res = ph_exp(gamma * ph_log(normalized)) * max_d;
        lut[i] = (uint8_t)((res < 0.0 ? 0.0 : res > 255.0 ? 255.0 : res) + 0.5);
    }
    for (size_t i = 0; i < num_pixels; i++) {
        data[i] = lut[data[i]];
    }
}
