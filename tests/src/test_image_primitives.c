/*
 * test_image_primitives.c
 *
 * Unit tests for low-level image processing primitives:
 *   - ph_to_grayscale
 *   - ph_apply_gamma (per-image normalisation, see src/image/color.c)
 *   - ph_resize_box
 *
 * All tests use hand-crafted pixel arrays — no image files needed.
 */

#include "context.h"
#include "image/image.h"
#include "libphash.h"
#include "test_macros.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Helpers */

/* =========================================================
 * ph_to_grayscale tests
 * ========================================================= */

static void test_gray_pure_red(void) {
    /* Expected: (255*38 + 0*75 + 0*15) >> 7 = 9690 >> 7 = 75 */
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    uint8_t rgb[] = {255, 0, 0};
    uint8_t out[1];
    ph_to_grayscale(ctx, rgb, 1, 1, 3, out);
    ASSERT_UINT8_EQ(75, out[0]);
    ph_free(ctx);
    PASS("test_gray_pure_red");
}

static void test_gray_pure_green(void) {
    /* Expected: (0*38 + 255*75 + 0*15) >> 7 = 19125 >> 7 = 149 */
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    uint8_t rgb[] = {0, 255, 0};
    uint8_t out[1];
    ph_to_grayscale(ctx, rgb, 1, 1, 3, out);
    ASSERT_UINT8_EQ(149, out[0]);
    ph_free(ctx);
    PASS("test_gray_pure_green");
}

static void test_gray_pure_blue(void) {
    /* Expected: (0*38 + 0*75 + 255*15) >> 7 = 3825 >> 7 = 29 */
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    uint8_t rgb[] = {0, 0, 255};
    uint8_t out[1];
    ph_to_grayscale(ctx, rgb, 1, 1, 3, out);
    ASSERT_UINT8_EQ(29, out[0]);
    ph_free(ctx);
    PASS("test_gray_pure_blue");
}

static void test_gray_white(void) {
    /* Expected: (255*(38+75+15)) >> 7 = (255*128) >> 7 = 255 */
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    uint8_t rgb[] = {255, 255, 255};
    uint8_t out[1];
    ph_to_grayscale(ctx, rgb, 1, 1, 3, out);
    ASSERT_UINT8_EQ(255, out[0]);
    ph_free(ctx);
    PASS("test_gray_white");
}

static void test_gray_black(void) {
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    uint8_t rgb[] = {0, 0, 0};
    uint8_t out[1];
    ph_to_grayscale(ctx, rgb, 1, 1, 3, out);
    ASSERT_UINT8_EQ(0, out[0]);
    ph_free(ctx);
    PASS("test_gray_black");
}

static void test_gray_passthrough_1ch(void) {
    /* Single-channel input must be copied verbatim */
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    uint8_t src[] = {42, 100, 200, 7};
    uint8_t out[4];
    ph_to_grayscale(ctx, src, 4, 1, 1, out);
    for (int i = 0; i < 4; i++) {
        ASSERT_UINT8_EQ(src[i], out[i]);
    }
    ph_free(ctx);
    PASS("test_gray_passthrough_1ch");
}

static void test_gray_rgba_ignores_alpha(void) {
    /* RGBA: formula uses only R,G,B channels (indices 0,1,2). Alpha is stride-skipped. */
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    uint8_t rgba[] = {255, 0, 0, 128}; /* pure red with alpha=128 */
    uint8_t out[1];
    ph_to_grayscale(ctx, rgba, 1, 1, 4, out);
    ASSERT_UINT8_EQ(75, out[0]); /* same as pure red in RGB */
    ph_free(ctx);
    PASS("test_gray_rgba_ignores_alpha");
}

static void test_gray_multi_pixel(void) {
    /* Two pixels: red and green, verify both correct simultaneously */
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    uint8_t rgb[] = {255, 0,   0,  /* red   → 75  */
                     0,   255, 0}; /* green → 149 */
    uint8_t out[2];
    ph_to_grayscale(ctx, rgb, 2, 1, 3, out);
    ASSERT_UINT8_EQ(75, out[0]);
    ASSERT_UINT8_EQ(149, out[1]);
    ph_free(ctx);
    PASS("test_gray_multi_pixel");
}

static void test_gray_null_ctx_uses_defaults(void) {
    /* ph_to_grayscale(NULL, ...) must fall back to PH_GRAY_R/G/B defaults */
    uint8_t rgb[] = {255, 0, 0};
    uint8_t out[1];
    ph_to_grayscale(NULL, rgb, 1, 1, 3, out);
    ASSERT_UINT8_EQ(75, out[0]);
    PASS("test_gray_null_ctx_uses_defaults");
}

/* =========================================================
 * ph_apply_gamma tests
 * ========================================================= */

static void test_gamma_identity_lut(void) {
    /* gamma=1.0 -> pow(v/max, 1.0)*max = v for any max > 0: an exact identity, and the
     * default, so this holds even without an explicit set_gamma() call. */
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    uint8_t data[] = {0, 64, 128, 192, 255};
    uint8_t copy[5];
    memcpy(copy, data, 5);
    ph_apply_gamma(ctx, data, 5, 1);
    for (int i = 0; i < 5; i++) {
        ASSERT_UINT8_EQ(copy[i], data[i]);
    }
    ph_free(ctx);
    PASS("test_gamma_identity_lut");
}

static void test_gamma_2_2_midpoint(void) {
    /* gamma raises pixels to `gamma` directly (not `1.0/gamma`) and normalises
     * by the buffer's own maximum rather than assuming a fixed 0..255 span. With 255
     * present in the buffer, max=255 and the formula reduces to
     * expected = round(pow(128/255, 2.2) * 255) */
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    ASSERT_OK(ph_context_set_gamma(ctx, 2.2f));
    uint8_t data[] = {128, 255}; /* 255 present so max=255, matching the formula below */
    ph_apply_gamma(ctx, data, 2, 1);
    double computed = pow(128.0 / 255.0, 2.2) * 255.0;
    ASSERT_FLOAT_EQ(computed, (double)data[0], 0.5);
    ASSERT_UINT8_EQ(255, data[1]); /* the max itself is always fixed under the formula */
    ph_free(ctx);
    PASS("test_gamma_2_2_midpoint");
}

static void test_gamma_rounds_to_nearest(void) {
    /* Values whose exact answer is a whole level give that level, whatever the last bit of
     * the logarithm and the exponential: v^2 / 100 for multiples of ten, 10 sqrt(v) for
     * squares. The others go to the nearest level. */
    static const struct {
        float gamma;
        uint8_t in[8], out[8]; /* in[0] is the maximum */
    } cases[] = {
        {2.0f, {100, 10, 20, 30, 40, 50, 70, 90}, {100, 1, 4, 9, 16, 25, 49, 81}},
        {0.5f, {100, 1, 4, 9, 16, 25, 49, 81}, {100, 10, 20, 30, 40, 50, 70, 90}},
        {2.0f, {255, 51, 85, 128, 200, 11, 12, 0}, {255, 10, 28, 64, 157, 0, 1, 0}},
    };

    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        ph_context_t *ctx = NULL;
        uint8_t data[8];
        ASSERT_OK(ph_create(&ctx));
        ASSERT_OK(ph_context_set_gamma(ctx, cases[c].gamma));
        memcpy(data, cases[c].in, sizeof(data));
        ph_apply_gamma(ctx, data, 8, 1);
        for (int i = 0; i < 8; i++) {
            ASSERT_MSG(data[i] == cases[c].out[i], "gamma %g, max %d: %d gave %d, expected %d",
                       (double)cases[c].gamma, cases[c].in[0], cases[c].in[i], data[i],
                       cases[c].out[i]);
        }
        ph_free(ctx);
    }
    PASS("test_gamma_rounds_to_nearest");
}

static void test_gamma_uniform_image(void) {
    /* A flat buffer's only value is its own maximum, so normalised == 1 and
     * pow(1, gamma) == 1 for any gamma: a uniform image is invariant to gamma entirely,
     * not merely mapped through some non-trivial fixed point. This is the direct
     * consequence of normalising by the buffer's own maximum rather than by a
     * fixed 0..255 span, where a non-255 uniform value would have moved. */
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    ASSERT_OK(ph_context_set_gamma(ctx, 2.2f));
    uint8_t data[16];
    memset(data, 100, 16);
    ph_apply_gamma(ctx, data, 4, 4);
    for (int i = 0; i < 16; i++) {
        ASSERT_UINT8_EQ(100, data[i]);
    }
    ph_free(ctx);
    PASS("test_gamma_uniform_image");
}

static void test_gamma_zero_stays_zero(void) {
    /* A single black pixel has max=0: ph_apply_gamma() treats this as nothing to
     * normalise by and leaves the buffer untouched, rather than dividing by zero. */
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    ASSERT_OK(ph_context_set_gamma(ctx, 2.2f));
    uint8_t data[] = {0};
    ph_apply_gamma(ctx, data, 1, 1);
    ASSERT_UINT8_EQ(0, data[0]);
    ph_free(ctx);
    PASS("test_gamma_zero_stays_zero");
}

static void test_gamma_255_stays_255(void) {
    /* A single pixel at 255 is its own maximum: normalised == 1, pow(1, gamma) == 1,
     * rescaled by 255 again -- fixed under any gamma, not merely under the identity. */
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    ASSERT_OK(ph_context_set_gamma(ctx, 2.2f));
    uint8_t data[] = {255};
    ph_apply_gamma(ctx, data, 1, 1);
    ASSERT_UINT8_EQ(255, data[0]);
    ph_free(ctx);
    PASS("test_gamma_255_stays_255");
}

/* =========================================================
 * ph_resize_box tests
 * ========================================================= */

static void test_box_uniform(void) {
    /* 4×4 uniform image → any output size stays uniform */
    uint8_t src[16];
    memset(src, 200, 16);
    uint8_t dst[4];
    ph_resize_box(src, 4, 4, dst, 2, 2);
    for (int i = 0; i < 4; i++) {
        ASSERT_UINT8_EQ(200, dst[i]);
    }
    PASS("test_box_uniform");
}

static void test_box_2x2_to_1x1_average(void) {
    /* 2×2 = [10, 30, 50, 70] → 1×1 = avg = 40 */
    uint8_t src[] = {10, 30, 50, 70};
    uint8_t dst[1];
    ph_resize_box(src, 2, 2, dst, 1, 1);
    ASSERT_UINT8_EQ(40, dst[0]);
    PASS("test_box_2x2_to_1x1_average");
}

static void test_box_4x1_to_2x1(void) {
    /* Row: [10, 30, 50, 70] → 2 outputs: avg(10,30)=20, avg(50,70)=60 */
    uint8_t src[] = {10, 30, 50, 70};
    uint8_t dst[2];
    ph_resize_box(src, 4, 1, dst, 2, 1);
    ASSERT_UINT8_EQ(20, dst[0]);
    ASSERT_UINT8_EQ(60, dst[1]);
    PASS("test_box_4x1_to_2x1");
}

static void test_box_identity(void) {
    /* Same size in = same size out → pixel-exact copy */
    uint8_t src[] = {10, 20, 30, 40};
    uint8_t dst[4];
    ph_resize_box(src, 2, 2, dst, 2, 2);
    for (int i = 0; i < 4; i++) {
        ASSERT_UINT8_EQ(src[i], dst[i]);
    }
    PASS("test_box_identity");
}

static void test_box_black_white_halves(void) {
    /* 4×1 = [0, 0, 255, 255] → 2×1 = [0, 255] */
    uint8_t src[] = {0, 0, 255, 255};
    uint8_t dst[2];
    ph_resize_box(src, 4, 1, dst, 2, 1);
    ASSERT_UINT8_EQ(0, dst[0]);
    ASSERT_UINT8_EQ(255, dst[1]);
    PASS("test_box_black_white_halves");
}

void test_resize_zero_negative_dims(void) {
    uint8_t src[4] = {1, 2, 3, 4};
    uint8_t dst[4] = {0};

    // Box
    ph_resize_box(src, 2, 2, dst, 0, 2);
    ph_resize_box(src, 2, 2, dst, 2, 0);
    ph_resize_box(src, 0, 2, dst, 2, 2);
    ph_resize_box(src, 2, 0, dst, 2, 2);

    PASS("test_resize_zero_negative_dims");
}

void test_box_resize_count_zero(void) {
    // 1x1 upsampled to 10x10 must not crash or leave the output unwritten.
    uint8_t src[1] = {255};
    uint8_t dst[100]; // Correct size for 10x10
    ph_resize_box(src, 1, 1, dst, 10, 10);
    PASS("test_box_resize_count_zero");
}

/* ph_area_downscale() against a brute-force area average: every source pixel times the
 * exact area it shares with each output cell, in integer units, divided by the cell area
 * and rounded half up once. Sizes that divide PH_AREA_GRID come from the shared grid,
 * the others from a direct pass, and an image smaller than the grid always takes the
 * direct pass; all of them must agree with the brute force bit for bit. */
static void area_reference_sums(const uint8_t *src, int sw, int sh, int dw, int dh,
                                uint64_t *sums) {
    for (int r = 0; r < dh; r++) {
        for (int c = 0; c < dw; c++) {
            uint64_t sum = 0;
            for (int y = 0; y < sh; y++) {
                int64_t oy = (int64_t)((y + 1) * dh < (r + 1) * sh ? (y + 1) * dh : (r + 1) * sh) -
                             (int64_t)(y * dh > r * sh ? y * dh : r * sh);
                if (oy <= 0) {
                    continue;
                }
                for (int x = 0; x < sw; x++) {
                    int64_t ox =
                        (int64_t)((x + 1) * dw < (c + 1) * sw ? (x + 1) * dw : (c + 1) * sw) -
                        (int64_t)(x * dw > c * sw ? x * dw : c * sw);
                    if (ox > 0) {
                        sum += (uint64_t)(ox * oy) * src[y * sw + x];
                    }
                }
            }
            sums[r * dw + c] = sum;
        }
    }
}

static void area_reference(const uint8_t *src, int sw, int sh, int dw, int dh, uint8_t *dst) {
    uint64_t sums[32 * 32];
    area_reference_sums(src, sw, sh, dw, dh, sums);
    const uint64_t den = (uint64_t)sw * (uint64_t)sh;
    for (int i = 0; i < dw * dh; i++) {
        dst[i] = (uint8_t)((2 * sums[i] + den) / (2 * den));
    }
}

static void check_area_downscale(int sw, int sh) {
    uint8_t *img = malloc((size_t)sw * (size_t)sh);
    ASSERT_PTR_NOT_NULL(img);
    uint32_t state = 12345u + (uint32_t)(sw * 31 + sh);
    for (int i = 0; i < sw * sh; i++) {
        state = state * 1664525u + 1013904223u;
        img[i] = (uint8_t)(state >> 24);
    }
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    ASSERT_OK(ph_load_from_pixels(ctx, img, sw, sh, 1, 0));

    static const int sizes[][2] = {{8, 8}, {16, 16}, {32, 32}, {8, 16}, {32, 4}, {9, 8}, {5, 7}};
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        const int dw = sizes[i][0], dh = sizes[i][1];
        uint8_t got[32 * 32], want[32 * 32];
        ASSERT(ph_area_downscale(ctx, dw, dh, got));
        area_reference(img, sw, sh, dw, dh, want);
        if (memcmp(got, want, (size_t)(dw * dh)) != 0) {
            fprintf(stderr, "[FAIL] area downscale %dx%d -> %dx%d differs from brute force\n", sw,
                    sh, dw, dh);
            exit(1);
        }
    }
    ph_free(ctx);
    free(img);
}

void test_area_downscale_matches_brute_force(void) {
    check_area_downscale(97, 61);  /* grid path for sizes dividing 32 */
    check_area_downscale(64, 64);  /* cells aligned with pixels */
    check_area_downscale(333, 40); /* wide, grid path */
    check_area_downscale(20, 45);  /* narrower than the grid: direct pass only */
    check_area_downscale(8, 8);    /* identity at 8x8 */
    PASS("test_area_downscale_matches_brute_force");
}

/* ph_area_sums() against the brute-force sums, before any rounding, on random gray images
 * of awkward sizes: a single pixel, smaller than the grid, primes, wide and tall strips, and
 * widths on both sides of the 16-pixel vector step and of the 16384-column tile, whose
 * boundaries fall inside an output column. The 32 x 32 grid and the direct sizes
 * the hashes use must agree with it bit for bit. */
void test_area_sums_match_brute_force(void) {
    static const int src_sizes[][2] = {{1, 1},     {3, 2},     {31, 31},  {16, 33}, {17, 47},
                                       {97, 61},   {127, 1},   {1, 131},  {512, 3}, {5, 509},
                                       {400, 300}, {16385, 2}, {40000, 3}};
    static const int grids[][2] = {{32, 32}, {9, 8}, {8, 8}, {12, 12}, {5, 7}};
    for (size_t i = 0; i < sizeof(src_sizes) / sizeof(src_sizes[0]); i++) {
        const int sw = src_sizes[i][0], sh = src_sizes[i][1];
        uint8_t *img = malloc((size_t)sw * (size_t)sh);
        ASSERT_PTR_NOT_NULL(img);
        uint32_t state = 777u + (uint32_t)(sw * 131 + sh);
        for (int k = 0; k < sw * sh; k++) {
            state = state * 1664525u + 1013904223u;
            img[k] = (uint8_t)(state >> 24);
        }
        if (i == 0) {
            img[0] = 255; /* the largest sum per pixel */
        }
        for (size_t g = 0; g < sizeof(grids) / sizeof(grids[0]); g++) {
            const int dw = grids[g][0], dh = grids[g][1];
            uint64_t got[32 * 32], want[32 * 32];
            ASSERT(ph_area_sums(img, (size_t)sw, (size_t)sh, (size_t)dw, (size_t)dh, got));
            area_reference_sums(img, sw, sh, dw, dh, want);
            if (memcmp(got, want, (size_t)(dw * dh) * sizeof(got[0])) != 0) {
                fprintf(stderr, "[FAIL] area sums %dx%d -> %dx%d differ from brute force\n", sw, sh,
                        dw, dh);
                exit(1);
            }
        }
        free(img);
    }

    /* A panorama's scaled axis can exceed 32 bits even for a one-row image.
     * Every constant cell must retain the entire weight in both orientations. */
    enum {
        LONG_SIDE = 70001,
        TARGET = 66001,
    };

    uint8_t *line = malloc(LONG_SIDE);
    uint64_t *cells = malloc(TARGET * sizeof(*cells));
    ASSERT_PTR_NOT_NULL(line);
    ASSERT_PTR_NOT_NULL(cells);
    memset(line, 73, LONG_SIDE);
    for (int vertical = 0; vertical < 2; vertical++) {
        ASSERT(ph_area_sums(line, vertical ? 1 : LONG_SIDE, vertical ? LONG_SIDE : 1,
                            vertical ? 1 : TARGET, vertical ? TARGET : 1, cells));
        for (int i = 0; i < TARGET; i++) {
            ASSERT(cells[i] == 73 * LONG_SIDE);
        }
    }
    free(cells);
    free(line);

    /* A strip taller than a u32 column sum holds at 255 per pixel: the sums flush inside
     * a band and stay exact. */
    const int sw = 3, sh = 17000000, dw = 2, dh = 3;
    uint8_t *strip = malloc((size_t)sw * (size_t)sh);
    ASSERT_PTR_NOT_NULL(strip);
    memset(strip, 255, (size_t)sw * (size_t)sh);
    uint64_t got[2 * 3], want[2 * 3];
    ASSERT(ph_area_sums(strip, (size_t)sw, (size_t)sh, (size_t)dw, (size_t)dh, got));
    area_reference_sums(strip, sw, sh, dw, dh, want);
    ASSERT(memcmp(got, want, sizeof(got)) == 0);
    free(strip);
    PASS("test_area_sums_match_brute_force");
}

/* The dHash reduction rings beside a hard edge: above white just before it and below black just
 * after it. Both ends clamp, and the row is its own negative read backwards. */
static void test_dhash_grid_clamps_ringing(void) {
    static const uint8_t row[9] = {255, 255, 251, 255, 128, 0, 4, 0, 0};
    uint8_t px[36 * 32], grid[9 * 8];
    for (int i = 0; i < 36 * 32; i++) {
        px[i] = i % 36 < 18 ? 255 : 0;
    }
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    ASSERT_OK(ph_load_from_pixels(ctx, px, 36, 32, 1, 0));
    ASSERT(ph_dhash_grid(ctx, grid));
    for (int y = 0; y < 8; y++) {
        ASSERT_INT_EQ(0, memcmp(grid + 9 * y, row, sizeof(row)));
    }
    ph_free(ctx);
    PASS("test_dhash_grid_clamps_ringing");
}

int main(void) {
    /* Grayscale */
    test_gray_pure_red();
    test_gray_pure_green();
    test_gray_pure_blue();
    test_gray_white();
    test_gray_black();
    test_gray_passthrough_1ch();
    test_gray_rgba_ignores_alpha();
    test_gray_multi_pixel();
    test_gray_null_ctx_uses_defaults();

    /* Gamma */
    test_gamma_identity_lut();
    test_gamma_2_2_midpoint();
    test_gamma_rounds_to_nearest();
    test_gamma_uniform_image();
    test_gamma_zero_stays_zero();
    test_gamma_255_stays_255();

    /* Box resize */
    test_area_downscale_matches_brute_force();
    test_area_sums_match_brute_force();
    test_box_uniform();
    test_box_2x2_to_1x1_average();
    test_box_4x1_to_2x1();
    test_box_identity();
    test_box_black_white_halves();
    test_box_resize_count_zero();

    /* General Resize Edges */
    test_resize_zero_negative_dims();
    test_dhash_grid_clamps_ringing();

    printf("\nAll image primitive tests passed.\n");
    return 0;
}
