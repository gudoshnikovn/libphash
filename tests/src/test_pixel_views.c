#include "context.h"
#include "test_macros.h"

#include <string.h>

int main(void) {
    ph_context_t *ctx;
    ASSERT_OK(ph_create(&ctx));
    ph_pixel_layout_t view;
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_pixel_layout_init(&view, 0));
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
