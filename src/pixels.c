#include "context.h"
#include "image/image.h"
#include "safety.h"
#include "structs.h"

#include <stdlib.h>
#include <string.h>

PH_API ph_error_t ph_pixel_layout_init(ph_pixel_layout_t *out, size_t size) {
    const ph_pixel_layout_t defaults = {
        .format = PH_PIXEL_RGB, .bits_per_channel = 8, .orientation = 1};
    return ph_struct_write(out, size, &defaults, sizeof(defaults));
}

typedef struct {
    int channels;
    uint8_t order[4];
} pixel_order_t;

static const pixel_order_t orders[] = {
    [PH_PIXEL_GRAY] = {1, {0}},          [PH_PIXEL_GRAY_ALPHA] = {2, {0, 1}},
    [PH_PIXEL_RGB] = {3, {0, 1, 2}},     [PH_PIXEL_BGR] = {3, {2, 1, 0}},
    [PH_PIXEL_RGBA] = {4, {0, 1, 2, 3}}, [PH_PIXEL_BGRA] = {4, {2, 1, 0, 3}},
    [PH_PIXEL_ARGB] = {4, {1, 2, 3, 0}}, [PH_PIXEL_ABGR] = {4, {3, 2, 1, 0}},
};

/* Reconstruct straight samples at source precision. Unaligned 16-bit views are legal. */
static void convert_pixel(const uint8_t *src, uint8_t *out, const pixel_order_t *order, int wide,
                          int premultiplied) {
    uint32_t sample[4];
    int n = order->channels;
    for (int c = 0; c < n; c++) {
        if (wide) {
            uint16_t v;
            memcpy(&v, src + 2 * order->order[c], sizeof(v));
            sample[c] = v;
        } else {
            sample[c] = src[order->order[c]];
        }
    }
    if (premultiplied) {
        uint32_t alpha = sample[n - 1], maximum = wide ? 65535u : 255u;
        for (int c = 0; c < n - 1; c++) {
            uint32_t v = alpha ? (sample[c] * maximum + alpha / 2) / alpha : 0;
            sample[c] = v > maximum ? maximum : v;
        }
    }
    for (int c = 0; c < n; c++) {
        out[c] = (uint8_t)(wide ? (sample[c] + 128u) / 257u : sample[c]);
    }
}

PH_API ph_error_t ph_load_from_pixels_ex(ph_context_t *ctx, const void *pixels, int width,
                                         int height, const ph_pixel_layout_t *layout) {
    if (!ctx) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    ph_clear_last_error(ctx);
    if (!pixels || !ph_struct_is_readable(layout, sizeof(*layout)) || layout->reserved != 0 ||
        width <= 0 || height <= 0 ||
        (unsigned)layout->format >= sizeof(orders) / sizeof(orders[0]) ||
        (layout->bits_per_channel != 8 && layout->bits_per_channel != 16) ||
        layout->orientation < 1 || layout->orientation > 8) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__,
                       "invalid pixels, dimensions or layout");
    }
    const pixel_order_t *order = &orders[layout->format];
    int channels = order->channels;
    if (layout->premultiplied && channels % 2) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__,
                       "premultiplied pixels require alpha");
    }
    if (ph_exceeds_pixel_limit(ph_size(width), ph_size(height), ctx->config.max_pixels)) {
        return ph_fail(ctx, PH_ERR_IMAGE_TOO_LARGE, __func__, "image exceeds pixel limit");
    }
    int wide = layout->bits_per_channel == 16;
    ptrdiff_t bytes = channels * (1 + wide);
    /* The stride of an axis with a single position takes no step. Array libraries leave any
     * value in it, so it is not read. */
    ptrdiff_t step = width > 1 && layout->pixel_stride ? layout->pixel_stride : bytes;
    ptrdiff_t row = height > 1 ? layout->row_stride : 0;
    if (step == PTRDIFF_MIN || row == PTRDIFF_MIN) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "stride magnitude overflow");
    }
    ptrdiff_t dx = step < 0 ? -step : step;
    if (dx < bytes || dx > PTRDIFF_MAX / width) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "invalid pixel stride");
    }
    if (!row) {
        row = width * dx;
    }
    ptrdiff_t dy = row < 0 ? -row : row;
    /* Bound the magnitude of every address calculation before touching the view. */
    if (dy < bytes ||
        (height > 1 && dy > (PTRDIFF_MAX - (width - 1) * dx - bytes) / (height - 1))) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__,
                       "invalid row stride or address overflow");
    }
    /* Rows must not overlap, unless the view is transposed: then its columns must not. The
     * bound above keeps both spans within ptrdiff_t. */
    if (dy < (width - 1) * dx + bytes && dx < (height - 1) * dy + bytes) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "row stride shorter than a row");
    }
    size_t total;
    if (!ph_safe_image_alloc_size(ph_size(width), ph_size(height), ph_size(channels), &total)) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "image size overflow");
    }
    uint8_t *dst = malloc(total);
    if (!dst) {
        return ph_fail(ctx, PH_ERR_ALLOCATION_FAILED, __func__, "cannot allocate pixel buffer");
    }
    uint8_t *next = dst;
    for (int y = 0; y < height; y++) {
        const uint8_t *line = (const uint8_t *)pixels + y * row;
        if (!wide && !layout->premultiplied && step == bytes && order->order[0] == 0) {
            size_t count = ph_size(width) * ph_size(channels);
            memcpy(next, line, count);
            next += count;
        } else if (!wide && layout->format == PH_PIXEL_BGR) {
            /* Common camera layout. Avoid the generic sample loop for byte swaps. */
            for (int x = 0; x < width; ++x) {
                const uint8_t *src = line + x * step;
                *next++ = src[2];
                *next++ = src[1];
                *next++ = src[0];
            }
        } else {
            for (int x = 0; x < width; x++) {
                convert_pixel(line + x * step, next, order, wide, layout->premultiplied);
                next += channels;
            }
        }
    }
    int orientation = ctx->config.auto_orient ? layout->orientation : 1;
    ph_image_info_t source = {.struct_size = sizeof(source),
                              .width = width,
                              .height = height,
                              .channels = channels,
                              .orientation = layout->orientation,
                              .applied_orientation = orientation,
                              .has_alpha = channels % 2 == 0};
    ph_resolve_alpha(&dst, ph_size(width) * ph_size(height), &channels, ctx->config.alpha_mode);
    ph_error_t err = ph_apply_exif_orientation(&dst, &width, &height, channels, orientation);
    if (err != PH_SUCCESS) {
        free(dst);
        return ph_fail(ctx, err, __func__, "cannot apply pixel orientation");
    }
    ph_drop_gray_cache(ctx);
    free(ctx->image.raw_rgb);
    ctx->image.raw_rgb = dst;
    ctx->image.width = width;
    ctx->image.height = height;
    ctx->image.channels = channels;
    ctx->image.is_loaded = 1;
    ctx->image.source = source;
    return PH_SUCCESS;
}
