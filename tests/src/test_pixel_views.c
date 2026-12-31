#include "context.h"
#include "test_macros.h"

#include <string.h>

static void invalid_views(ph_context_t *ctx) {
    uint8_t pixels[12] = {0};
    ph_pixel_layout_t v;
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_pixel_layout_init(NULL, sizeof(v)));
    ASSERT_OK(ph_pixel_layout_init(&v, sizeof(v)));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_load_from_pixels_ex(NULL, pixels, 2, 2, &v));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_load_from_pixels_ex(ctx, NULL, 2, 2, &v));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_load_from_pixels_ex(ctx, pixels, 2, 2, NULL));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_load_from_pixels_ex(ctx, pixels, 0, 2, &v));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_load_from_pixels_ex(ctx, pixels, 2, 0, &v));
    ASSERT_OK(ph_context_set_max_pixels(ctx, 3));
    ASSERT_INT_EQ(PH_ERR_IMAGE_TOO_LARGE, ph_load_from_pixels_ex(ctx, pixels, 2, 2, &v));
    ASSERT_OK(ph_context_set_max_pixels(ctx, 0));
    ph_pixel_layout_t bad[12];
    for (size_t i = 0; i < 12; ++i) {
        bad[i] = v;
    }
    bad[0].struct_size = 0;
    bad[1].format = (ph_pixel_format_t)-1;
    bad[2].bits_per_channel = 12;
    bad[3].orientation = 0;
    bad[4].orientation = 9;
    bad[5].premultiplied = 1;
    bad[6].pixel_stride = PTRDIFF_MIN;
    bad[7].pixel_stride = 2;
    bad[8].pixel_stride = PTRDIFF_MAX;
    bad[9].row_stride = 2;
    bad[10].row_stride = PTRDIFF_MAX;
    bad[11].reserved = 1;
    for (size_t i = 0; i < 12; ++i) {
        ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_load_from_pixels_ex(ctx, pixels, 2, 2, &bad[i]));
        ASSERT(!ph_is_loaded(ctx));
    }
}

/* A caller with a newer header. */
static void unknown_fields(ph_context_t *ctx) {
    const uint8_t pixels[12] = {0};

    struct {
        ph_pixel_layout_t layout;
        size_t extra;
    } future = {.extra = 42};

    ASSERT_OK(ph_pixel_layout_init(&future.layout, sizeof(future)));
    ASSERT(future.extra == 0 && future.layout.struct_size == sizeof(future));
    ASSERT_OK(ph_load_from_pixels_ex(ctx, pixels, 2, 2, &future.layout));
    future.extra = 1;
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT,
                  ph_load_from_pixels_ex(ctx, pixels, 2, 2, &future.layout));
}

static void expect_pixels(ph_context_t *ctx, const void *pixels, int w, int h,
                          const ph_pixel_layout_t *v, const uint8_t *expected, size_t n) {
    ASSERT_OK(ph_load_from_pixels_ex(ctx, pixels, w, h, v));
    for (size_t i = 0; i < n; i++) {
        ASSERT_MSG(ctx->image.raw_rgb[i] == expected[i], "sample %zu: %d, expected %d", i,
                   ctx->image.raw_rgb[i], expected[i]);
    }
}

static void conversions(ph_context_t *ctx) {
    ph_pixel_layout_t v;
    ASSERT_OK(ph_pixel_layout_init(&v, sizeof(v)));
    ASSERT_OK(ph_context_set_alpha_mode(ctx, PH_ALPHA_IGNORE));

    /* A row stride of 0 follows the pixel stride, not the pixel size. */
    const uint8_t gaps[] = {1, 2, 3, 99, 4, 5, 6, 99, 7, 8, 9, 99, 10, 11, 12, 99};
    const uint8_t tight[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    v.pixel_stride = 4;
    expect_pixels(ctx, gaps, 2, 2, &v, tight, sizeof(tight));
    v.pixel_stride = 0;

    /* 16 bits scale to 8 by 1/257, rounded to nearest. */
    const uint16_t wide[] = {128, 129, 255, 385, 386, 65406, 65407, 65535, 0};
    const uint8_t narrow[] = {0, 1, 1, 1, 2, 254, 255, 255, 0};
    v.bits_per_channel = 16;
    expect_pixels(ctx, wide, 3, 1, &v, narrow, sizeof(narrow));
    const uint16_t bgr[] = {3 * 257, 2 * 257, 257};
    v.format = PH_PIXEL_BGR;
    expect_pixels(ctx, bgr, 1, 1, &v, tight, 3);

    /* Premultiplied: divided by alpha, and a colour above its alpha is full, not wrapped. */
    v.premultiplied = 1;
    v.format = PH_PIXEL_RGBA;
    const uint16_t wide_rgba[] = {60000, 15000, 0, 30000};
    expect_pixels(ctx, wide_rgba, 1, 1, &v, (const uint8_t[]){255, 128, 0}, 3);
    v.bits_per_channel = 8;
    const uint8_t rgba[] = {64, 32, 0, 128, 200, 50, 100, 100};
    expect_pixels(ctx, rgba, 2, 1, &v, (const uint8_t[]){128, 64, 0, 255, 128, 255}, 6);
    ASSERT_OK(ph_context_set_alpha_mode(ctx, PH_ALPHA_BLEND_GREY));
}

/* Loads a w x h RGB view whose samples all differ, and checks every pixel against the
 * address the strides give it. `origin` is the offset of pixel (0,0) in the buffer. */
static void check_view(ph_context_t *ctx, int bits, int w, int h, ptrdiff_t origin, ptrdiff_t row,
                       ptrdiff_t pixel) {
    uint8_t bytes[256];
    for (int i = 0; i < 256; i++) {
        bytes[i] = (uint8_t)(i * 167); /* odd, so a permutation */
    }
    ph_pixel_layout_t v;
    ASSERT_OK(ph_pixel_layout_init(&v, sizeof(v)));
    v.bits_per_channel = bits;
    v.row_stride = row;
    v.pixel_stride = pixel;
    ASSERT_OK(ph_load_from_pixels_ex(ctx, bytes + origin, w, h, &v));
    ASSERT_INT_EQ(w, ctx->image.width);
    ASSERT_INT_EQ(h, ctx->image.height);
    const uint8_t *out = ctx->image.raw_rgb;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            for (int c = 0; c < 3; c++) {
                const uint8_t *src =
                    bytes + origin + (h > 1 ? y * row : 0) + (w > 1 ? x * pixel : 0) + c * bits / 8;
                uint16_t wide;
                memcpy(&wide, src, sizeof(wide));
                ASSERT_INT_EQ(bits == 8 ? *src : (wide + 128) / 257, *out++);
            }
        }
    }
}

static void refuse_view(ph_context_t *ctx, int bits, int w, int h, ptrdiff_t row, ptrdiff_t pixel) {
    const uint8_t bytes[1] = {0}; /* never read */
    ph_pixel_layout_t v;
    ASSERT_OK(ph_pixel_layout_init(&v, sizeof(v)));
    v.bits_per_channel = bits;
    v.row_stride = row;
    v.pixel_stride = pixel;
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_load_from_pixels_ex(ctx, bytes, w, h, &v));
}

/* The strides of a 4x3 view: rows apart, or columns apart in a transposed one. */
static void stride_bounds(ph_context_t *ctx) {
    for (int bits = 8; bits <= 16; bits += 8) {
        const ptrdiff_t px = 3 * bits / 8;
        for (int sign = -1; sign <= 1; sign += 2) {
            /* From the first byte of a row to its last, with a gap of one byte between pixels:
             * the last pixel of a row needs no gap after it. */
            const ptrdiff_t gap = px + 1, exact = 3 * gap + px;
            check_view(ctx, bits, 4, 3, sign < 0 ? 2 * exact : 0, sign * exact, gap);
            check_view(ctx, bits, 4, 3, sign < 0 ? 2 * exact + 3 * gap : 3 * gap, sign * exact,
                       -gap);
            refuse_view(ctx, bits, 4, 3, sign * (exact - 1), gap);
            refuse_view(ctx, bits, 4, 3, sign * (exact - 1), -gap);
            refuse_view(ctx, bits, 4, 3, sign * px, px);
            /* Transposed: the rows are one gap apart and the columns are the long step. */
            const ptrdiff_t column = 2 * gap + px;
            check_view(ctx, bits, 4, 3, sign < 0 ? 3 * column : 0, gap, sign * column);
            refuse_view(ctx, bits, 4, 3, gap, sign * (column - 1));
            /* Rows closer than one pixel overlap whatever the columns do. */
            refuse_view(ctx, bits, 4, 3, sign * (px - 1), 100);
        }
        /* The stride of an axis one pixel long is not read. */
        const ptrdiff_t unused[] = {0, 1, -1, px, PTRDIFF_MAX, PTRDIFF_MIN};
        for (size_t i = 0; i < sizeof(unused) / sizeof(unused[0]); i++) {
            check_view(ctx, bits, 4, 1, 0, unused[i], px);
            check_view(ctx, bits, 1, 3, 0, px, unused[i]);
            check_view(ctx, bits, 1, 1, 0, unused[i], unused[i]);
        }
        refuse_view(ctx, bits, 1, 3, px - 1, 0);
        refuse_view(ctx, bits, 4, 1, 0, px - 1);

        /* No address computation overflows: the extremes are refused, not wrapped. */
        const ptrdiff_t extreme[] = {PTRDIFF_MIN, PTRDIFF_MIN + 1, PTRDIFF_MAX, PTRDIFF_MAX / 2 + 1,
                                     PTRDIFF_MIN / 2 - 1};
        for (size_t i = 0; i < sizeof(extreme) / sizeof(extreme[0]); i++) {
            refuse_view(ctx, bits, 4, 3, extreme[i], px);
            refuse_view(ctx, bits, 4, 3, px, extreme[i]);
            refuse_view(ctx, bits, 4, 3, extreme[i], extreme[i]);
        }
    }
}

int main(void) {
    ph_context_t *ctx;
    ASSERT_OK(ph_create(&ctx));
    invalid_views(ctx);
    unknown_fields(ctx);
    stride_bounds(ctx);
    conversions(ctx);
    ph_pixel_layout_t view;
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_pixel_layout_init(&view, sizeof(view) - 1));
    ASSERT_OK(ph_pixel_layout_init(&view, sizeof(view)));
    const uint8_t pixels[][4] = {{1},
                                 {1, 255},
                                 {1, 2, 3},
                                 {3, 2, 1},
                                 {1, 2, 3, 255},
                                 {3, 2, 1, 255},
                                 {255, 1, 2, 3},
                                 {255, 3, 2, 1}};
    for (int i = 0; i <= PH_PIXEL_ABGR; i++) {
        view.format = (ph_pixel_format_t)i;
        ASSERT_OK(ph_load_from_pixels_ex(ctx, pixels[i], 1, 1, &view));
        int n = i < 2 ? 1 : 3;
        ASSERT_INT_EQ(n, ctx->image.channels);
        ASSERT_INT_EQ(0, memcmp(ctx->image.raw_rgb, pixels[2], (size_t)n));
    }
    const uint8_t bgr[] = {12, 11, 10, 0, 9, 8, 7, 0, 6, 5, 4, 0, 3, 2, 1};
    const uint8_t rgb[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    view.format = PH_PIXEL_BGR;
    view.row_stride = -8;
    view.pixel_stride = -4;
    ASSERT_OK(ph_load_from_pixels_ex(ctx, bgr + 12, 2, 2, &view));
    ASSERT_INT_EQ(0, memcmp(ctx->image.raw_rgb, rgb, sizeof(rgb)));
    view.row_stride = PTRDIFF_MIN;
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_load_from_pixels_ex(ctx, bgr, 2, 2, &view));
    ASSERT_INT_EQ(0, memcmp(ctx->image.raw_rgb, rgb, sizeof(rgb)));
    ASSERT_OK(ph_pixel_layout_init(&view, sizeof(view)));
    uint16_t samples[] = {32768, 16384, 0, 32768, 0, 0, 0, 0};
    view.bits_per_channel = 16;
    view.premultiplied = 1;
    view.format = PH_PIXEL_RGBA;
    view.orientation = 6;
    ASSERT_OK(ph_context_set_alpha_mode(ctx, PH_ALPHA_IGNORE));
    ASSERT_OK(ph_load_from_pixels_ex(ctx, samples, 2, 1, &view));
    const uint8_t expected[] = {255, 128, 0, 0, 0, 0};
    ASSERT_INT_EQ(0, memcmp(ctx->image.raw_rgb, expected, sizeof(expected)));
    ASSERT_INT_EQ(1, ctx->image.width);
    ASSERT_INT_EQ(2, ctx->image.height);
    ph_image_info_t info;
    ASSERT_OK(ph_image_info_init(&info, sizeof(info)));
    ASSERT_OK(ph_context_get_image_info(ctx, &info));
    ASSERT_INT_EQ(2, info.width);
    ASSERT_INT_EQ(6, info.applied_orientation);
    ASSERT_INT_EQ(1, info.has_alpha);
    ASSERT_OK(ph_context_set_auto_orient(ctx, 0));
    ASSERT_OK(ph_load_from_pixels_ex(ctx, samples, 2, 1, &view));
    ASSERT_OK(ph_context_get_image_info(ctx, &info));
    ASSERT_INT_EQ(1, info.applied_orientation);
    ASSERT_INT_EQ(2, ctx->image.width);
    ph_free(ctx);
    return 0;
}
