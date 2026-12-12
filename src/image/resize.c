#include "context.h"
#include "image/image.h"
#include "safety.h"

#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#if defined(__ARM_NEON)
#    include <arm_neon.h>
#elif defined(__SSE2__) || defined(_M_X64)
#    include <emmintrin.h>
#endif

/* The implementation lives in src/image/stb_resize_impl.c. */
#include "../../vendor/stb_image_resize2.h"

int ph_resize_box(const uint8_t *src, int sw, int sh, uint8_t *dst, int dw, int dh) {
    if (dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0) {
        return 0;
    }
    void *result = stbir_resize(src, sw, sh, 0, dst, dw, dh, 0, STBIR_1CHANNEL, STBIR_TYPE_UINT8,
                                STBIR_EDGE_CLAMP, STBIR_FILTER_BOX);
    return result != NULL;
}

int ph_resize_mitchell(const uint8_t *src, int sw, int sh, uint8_t *dst, int dw, int dh) {
    if (dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0) {
        return 0;
    }

    void *result = stbir_resize(src, sw, sh, 0, dst, dw, dh, 0, STBIR_1CHANNEL, STBIR_TYPE_UINT8,
                                STBIR_EDGE_CLAMP, STBIR_FILTER_MITCHELL);
    return result != NULL;
}

/* Mitchell-Netravali with B = C = 1/3. */
static stbir_real mitchell(stbir_real x) {
    if (x < 0) {
        x = -x;
    }
    if (x < 1) {
        return (16 + x * x * (21 * x - 36)) / 18;
    }
    if (x < 2) {
        return (32 + x * (-60 + x * (36 - 7 * x))) / 18;
    }
    return 0;
}

/* The seven sigma-1 Gaussian samples exp(-i*i/2), i = -3..3. stb
 * normalizes each output sample and clamps the combined kernel at the edge.
 * When shrinking, one source pixel spans scale output pixels. */
static stbir_real mh_kernel(stbir_real x, stbir_real scale, void *user) {
    (void)user;
    return mitchell(x) + 0.6065306597126334 * (mitchell(x - scale) + mitchell(x + scale)) +
           0.1353352832366127 * (mitchell(x - 2 * scale) + mitchell(x + 2 * scale)) +
           0.011108996538242306 * (mitchell(x - 3 * scale) + mitchell(x + 3 * scale));
}

static stbir_real mh_support(stbir_real scale, void *user) {
    (void)user;
    return 2 + 3 * scale;
}

/* When enlarging, stb expresses distances in source pixels. */
static stbir_real mh_expand(stbir_real x, stbir_real scale, void *user) {
    (void)scale;
    return mh_kernel(x, 1, user);
}

static stbir_real mh_expand_support(stbir_real scale, void *user) {
    (void)scale;
    return mh_support(1, user);
}

int ph_mhash_resize(const uint8_t *src, int sw, int sh, uint8_t *dst, int size) {
    if (!src || !dst || sw <= 0 || sh <= 0 || size <= 0) {
        return 0;
    }
    STBIR_RESIZE resize;
    stbir_resize_init(&resize, src, sw, sh, 0, dst, size, size, 0, STBIR_1CHANNEL,
                      STBIR_TYPE_UINT8);
    return stbir_set_filter_callbacks_new(&resize, sw > size ? mh_kernel : mh_expand,
                                          sw > size ? mh_support : mh_expand_support, NULL,
                                          sh > size ? mh_kernel : mh_expand,
                                          sh > size ? mh_support : mh_expand_support, NULL) &&
           stbir_resize_extended(&resize);
}

/* Area averaging on one axis, in integer units: the axis is src_len * dst_len units long,
 * source pixel i covers [i * dst_len, (i + 1) * dst_len) and output cell k covers
 * [k * src_len, (k + 1) * src_len). Cell k takes `first` with weight w_first, every pixel
 * strictly between `first` and `last` with the full weight dst_len, and `last` (when it is
 * not `first`) with weight w_last. The weights of a cell add up to src_len. */
typedef struct {
    size_t first, last;
    uint64_t w_first, w_last;
} ph_area_span_t;

static ph_area_span_t ph_area_span(size_t k, size_t src_len, size_t dst_len) {
    /* A long panorama can have src_len * dst_len > SIZE_MAX on i686,
     * even though both images fit comfortably. Only pixel indices fit size_t. */
    const uint64_t lo = (uint64_t)k * src_len, hi = lo + src_len;
    ph_area_span_t sp;
    sp.first = (size_t)(lo / dst_len);
    sp.last = (size_t)((hi - 1) / dst_len);
    if (sp.first == sp.last) {
        sp.w_first = src_len;
        sp.w_last = 0;
    } else {
        sp.w_first = (uint64_t)(sp.first + 1) * dst_len - lo;
        sp.w_last = hi - (uint64_t)sp.last * dst_len;
    }
    return sp;
}

/* Largest total row weight a column accumulator takes before a u32 lane could overflow:
 * each source row adds its weight times at most 255. The weights of one output row add up
 * to sh, so only a strip taller than ~16.8 million rows ever flushes inside a band. */
#define PH_AREA_ACC_MAX_WEIGHT (UINT32_MAX / 255u)

/* acc[x] += w * p[x] for every x < sw. */
static void ph_area_accumulate(uint32_t *acc, const uint8_t *p, size_t sw, uint32_t w) {
    size_t x = 0;
#if defined(__ARM_NEON)
    if (w <= UINT16_MAX) {
        const uint16x4_t wv = vdup_n_u16((uint16_t)w);
        for (; x + 16 <= sw; x += 16) {
            const uint8x16_t b = vld1q_u8(p + x);
            const uint16x8_t lo = vmovl_u8(vget_low_u8(b)), hi = vmovl_u8(vget_high_u8(b));
            vst1q_u32(acc + x, vmlal_u16(vld1q_u32(acc + x), vget_low_u16(lo), wv));
            vst1q_u32(acc + x + 4, vmlal_u16(vld1q_u32(acc + x + 4), vget_high_u16(lo), wv));
            vst1q_u32(acc + x + 8, vmlal_u16(vld1q_u32(acc + x + 8), vget_low_u16(hi), wv));
            vst1q_u32(acc + x + 12, vmlal_u16(vld1q_u32(acc + x + 12), vget_high_u16(hi), wv));
        }
    }
#elif defined(__SSE2__) || defined(_M_X64)
    /* _mm_madd_epi16 multiplies signed 16-bit pairs: each 32-bit lane holds (pixel, 0)
     * against (w, 0), so the lane is pixel * w, exact while w fits an int16. */
    if (w <= INT16_MAX) {
        const __m128i wv = _mm_set1_epi32((int)w), zero = _mm_setzero_si128();
        for (; x + 16 <= sw; x += 16) {
            const void *row = p + x;
            const __m128i b = _mm_loadu_si128(row);
            const __m128i lo = _mm_unpacklo_epi8(b, zero), hi = _mm_unpackhi_epi8(b, zero);
            const __m128i prod[4] = {_mm_madd_epi16(_mm_unpacklo_epi16(lo, zero), wv),
                                     _mm_madd_epi16(_mm_unpackhi_epi16(lo, zero), wv),
                                     _mm_madd_epi16(_mm_unpacklo_epi16(hi, zero), wv),
                                     _mm_madd_epi16(_mm_unpackhi_epi16(hi, zero), wv)};
            for (size_t k = 0; k < 4; k++) {
                void *a = acc + x + 4 * k;
                _mm_storeu_si128(a, _mm_add_epi32(_mm_loadu_si128(a), prod[k]));
            }
        }
    }
#endif
    for (; x < sw; x++) {
        acc[x] += w * p[x];
    }
}

/* Column sums are kept for one tile of source columns at a time, so the accumulator is
 * 64 KiB whatever the width; an image narrower than a tile takes one tile per band. */
#define PH_AREA_TILE 16384u

/* Adds the column sums in acc, which hold source columns [x0, x0 + n), to the output row o
 * by every output column's span over them, and clears acc. A span crossing a tile boundary
 * is split between the tiles; the weights of each source column are the same. */
static void ph_area_flush(uint32_t *acc, size_t x0, size_t n, const ph_area_span_t *cols, size_t sw,
                          size_t dw, uint64_t *o) {
    const size_t x1 = x0 + n;
    /* Scale in 64 bits before rounding down to the first cell in this tile. */
    for (size_t c = (size_t)((uint64_t)x0 * dw / sw); c < dw && cols[c].first < x1; c++) {
        const ph_area_span_t sp = cols[c];
        if (sp.first == sp.last) {
            o[c] += sp.w_first * acc[sp.first - x0];
            continue;
        }
        /* The span's part in this tile: [lo, hi], its end pixels weighted, the rest dw. */
        size_t lo = sp.first > x0 ? sp.first : x0;
        size_t hi = sp.last < x1 - 1 ? sp.last : x1 - 1;
        uint64_t sum = 0, run = 0;
        if (lo == sp.first) {
            sum += sp.w_first * acc[lo++ - x0];
        }
        if (hi == sp.last) {
            sum += sp.w_last * acc[hi - x0];
        } else {
            hi++;
        }
        for (size_t x = lo; x < hi; x++) {
            run += acc[x - x0];
        }
        o[c] += sum + (uint64_t)dw * run;
    }
    memset(acc, 0, n * sizeof(*acc));
}

int ph_area_sums(const uint8_t *src, size_t sw, size_t sh, size_t dw, size_t dh, uint64_t *out) {
    const size_t tile = sw < PH_AREA_TILE ? sw : PH_AREA_TILE;
    ph_area_span_t *cols = malloc(dw * sizeof(*cols));
    uint32_t *acc = calloc(tile, sizeof(*acc));
    if (!cols || !acc) {
        free(cols);
        free(acc);
        return 0;
    }
    for (size_t c = 0; c < dw; c++) {
        cols[c] = ph_area_span(c, sw, dw);
    }
    memset(out, 0, dw * dh * sizeof(*out));

    /* Columns first: output row r covers [r * sh, (r + 1) * sh) of the rows' axis and
     * source row y covers [y * dh, (y + 1) * dh). Every source row overlapping the band is
     * added into the column sums by its overlap, and the column spans are applied once per
     * band and tile -- the same integer sums as applying them to every row, by linearity. */
    for (size_t r = 0; r < dh; r++) {
        const uint64_t cell_lo = (uint64_t)r * sh, cell_hi = cell_lo + sh;
        uint64_t *o = out + r * dw;
        for (size_t x0 = 0; x0 < sw; x0 += tile) {
            const size_t n = sw - x0 < tile ? sw - x0 : tile;
            uint32_t band_weight = 0;
            for (size_t y = (size_t)(cell_lo / dh); y <= (cell_hi - 1) / dh; y++) {
                const uint64_t lo = (uint64_t)y * dh, hi = lo + dh;
                /* At most dh, a hash's working size, far below the bound. */
                const uint32_t w =
                    (uint32_t)((hi < cell_hi ? hi : cell_hi) - (lo > cell_lo ? lo : cell_lo));
                assert(w <= PH_AREA_ACC_MAX_WEIGHT);
                if (w > PH_AREA_ACC_MAX_WEIGHT - band_weight) {
                    ph_area_flush(acc, x0, n, cols, sw, dw, o);
                    band_weight = 0;
                }
                ph_area_accumulate(acc, src + y * sw + x0, n, w);
                band_weight += w;
            }
            ph_area_flush(acc, x0, n, cols, sw, dw, o);
        }
    }
    free(cols);
    free(acc);
    return 1;
}

/* sum / den rounded half up: exact, the same on every platform. */
static uint8_t ph_area_round(uint64_t sum, uint64_t den) {
    return (uint8_t)((2 * sum + den) / (2 * den));
}

int ph_area_downscale(ph_context_t *ctx, int dw, int dh, uint8_t *dst) {
    if (dw <= 0 || dh <= 0) {
        return 0;
    }
    uint8_t *gray = ph_get_gray(ctx);
    if (!gray) {
        return 0;
    }
    const size_t sw = ph_size(ctx->image.width), sh = ph_size(ctx->image.height);
    const size_t w = ph_size(dw), h = ph_size(dh);
    const uint64_t den = (uint64_t)sw * sh; /* in 64 bits: it can overflow a 32-bit size_t */

    if (sw >= PH_AREA_GRID && sh >= PH_AREA_GRID && PH_AREA_GRID % dw == 0 &&
        PH_AREA_GRID % dh == 0) {
        if (!ctx->image.area_grid_valid) {
            if (!ph_area_sums(gray, sw, sh, PH_AREA_GRID, PH_AREA_GRID, ctx->image.area_grid)) {
                return 0;
            }
            ctx->image.area_grid_valid = 1;
        }
        const size_t kx = PH_AREA_GRID / w, ky = PH_AREA_GRID / h;
        for (size_t r = 0; r < h; r++) {
            for (size_t c = 0; c < w; c++) {
                uint64_t sum = 0;
                for (size_t y = r * ky; y < (r + 1) * ky; y++) {
                    for (size_t x = c * kx; x < (c + 1) * kx; x++) {
                        sum += ctx->image.area_grid[y * PH_AREA_GRID + x];
                    }
                }
                dst[r * w + c] = ph_area_round(sum, den * kx * ky);
            }
        }
        return 1;
    }

    if (w > SIZE_MAX / sizeof(uint64_t) / h) {
        return 0;
    }
    uint64_t *sums = malloc(w * h * sizeof(*sums));
    if (!sums || !ph_area_sums(gray, sw, sh, w, h, sums)) {
        free(sums);
        return 0;
    }
    for (size_t i = 0; i < w * h; i++) {
        dst[i] = ph_area_round(sums[i], den);
    }
    free(sums);
    return 1;
}

/* Four input cells per output cell. Sample sinc(x) sinc(x/3) at distances
 * x = (2i+1)/8 in output units, scaled by 2^24 and rounded to nearest.
 * Truncate at the image bounds and normalize both axes together so that
 * constants survive and only the final grid rounds (half up). */
static int32_t lanczos_weight(int source, int target) {
    static const int32_t weights[] = {16302669, 12821354, 7342498, 2022235, -1424595, -2470699,
                                      -1768962, -512854,  342870,  508483,  261660,   30818};
    const int d = 2 * source + 1 - (8 * target + 4);
    return weights[abs(d) / 2];
}

int ph_dhash_grid(ph_context_t *ctx, uint8_t *dst) {
    uint8_t area[32 * 36];
    if (!ph_area_downscale(ctx, 36, 32, area)) {
        return 0;
    }
    /* The absolute weight sum is below 2^27 on either axis, so even
     * 255 times its square fits int64_t. */
    for (int x = 0; x < 9; x++) {
        int64_t col[32] = {0};
        int64_t norm = 0;
        for (int i = 4 * x - 10; i < 4 * x + 14; i++) {
            if (i < 0 || i >= 36) {
                continue;
            }
            int32_t w = lanczos_weight(i, x);
            norm += w;
            for (int j = 0; j < 32; j++) {
                col[j] += (int64_t)area[j * 36 + i] * w;
            }
        }
        for (int y = 0; y < 8; y++) {
            int64_t sum = 0, den = 0;
            for (int j = 4 * y - 10; j < 4 * y + 14; j++) {
                if (j < 0 || j >= 32) {
                    continue;
                }
                int32_t w = lanczos_weight(j, y);
                sum += col[j] * w;
                den += norm * w;
            }
            int64_t v = (sum + den / 2) / den;
            dst[y * 9 + x] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
        }
    }
    return 1;
}
