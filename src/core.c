#include "arena.h"
#include "context.h"
#include "fileio.h"
#include "image/image.h"
#include "loader.h"
#include "safety.h"

#include <stdlib.h>
#include <string.h>

PH_API const char *ph_error_name(ph_error_t err) {
    switch (err) {
        case PH_SUCCESS:
            return "PH_SUCCESS";
        case PH_ERR_ALLOCATION_FAILED:
            return "PH_ERR_ALLOCATION_FAILED";
        case PH_ERR_INVALID_ARGUMENT:
            return "PH_ERR_INVALID_ARGUMENT";
        case PH_ERR_EMPTY_IMAGE:
            return "PH_ERR_EMPTY_IMAGE";
        case PH_ERR_IMAGE_TOO_LARGE:
            return "PH_ERR_IMAGE_TOO_LARGE";
        case PH_ERR_UNSUPPORTED_FORMAT:
            return "PH_ERR_UNSUPPORTED_FORMAT";
        case PH_ERR_CORRUPT_DATA:
            return "PH_ERR_CORRUPT_DATA";
        case PH_ERR_DECODER_UNAVAILABLE:
            return "PH_ERR_DECODER_UNAVAILABLE";
        case PH_ERR_IO:
            return "PH_ERR_IO";
        case PH_ERR_REQUIRES_COLOR:
            return "PH_ERR_REQUIRES_COLOR";
        case PH_ERR_CANCELLED:
            return "PH_ERR_CANCELLED";
        case PH_ERR_NO_STRUCTURE:
            return "PH_ERR_NO_STRUCTURE";
        case PH_ERR_REVISION_MISMATCH:
            return "PH_ERR_REVISION_MISMATCH";
        case PH_ERR_FORCE_INT32_:
        default:
            return "unknown";
    }
}

PH_API const char *ph_get_error_string(ph_error_t err) {
    switch (err) {
        case PH_SUCCESS:
            return "Success";
        case PH_ERR_ALLOCATION_FAILED:
            return "Memory allocation failed";
        case PH_ERR_INVALID_ARGUMENT:
            return "Invalid argument";
        case PH_ERR_EMPTY_IMAGE:
            return "Empty image (no image loaded)";
        case PH_ERR_IMAGE_TOO_LARGE:
            return "Image exceeds the configured maximum pixel count";
        case PH_ERR_UNSUPPORTED_FORMAT:
            return "Data is not a recognized image format";
        case PH_ERR_CORRUPT_DATA:
            return "Recognized image format, but the data is corrupt or truncated";
        case PH_ERR_DECODER_UNAVAILABLE:
            return "Recognized image format, but no decoder for it was compiled into this build";
        case PH_ERR_IO:
            return "File could not be opened or read";
        case PH_ERR_REQUIRES_COLOR:
            return "Algorithm requires a color image, but the loaded image is grayscale";
        case PH_ERR_CANCELLED:
            return "Batch cancelled before this item was started";
        case PH_ERR_NO_STRUCTURE:
            return "Radial digest carries no structure to compare";
        case PH_ERR_REVISION_MISMATCH:
            return "Digests computed by different revisions of their algorithm";
        case PH_ERR_FORCE_INT32_: /* width spacer, not an error code */
        default:
            return "Unknown error";
    }
}

PH_API const char *ph_get_last_error_message(const ph_context_t *ctx) {
    if (!ctx) {
        return "";
    }
    return ctx->diagnostics->message;
}

PH_API ph_error_t ph_create(ph_context_t **out_ctx) {
    if (!out_ctx) {
        return PH_ERR_INVALID_ARGUMENT;
    }

    /* calloc: no image, an empty arena and an empty diagnostic message are all zero. */
    ph_context_t *ctx = calloc(1, sizeof(ph_context_t));
    if (!ctx) {
        return PH_ERR_ALLOCATION_FAILED;
    }

    ctx->diagnostics = &ctx->diagnostic_storage;
    ph_config_init_defaults(&ctx->config);

    /* PH_DEFAULT_GAMMA is in range by construction, so this cannot fail; checked anyway
     * so a future change to either constant that breaks that invariant fails loudly
     * here instead of shipping a context with an unset gamma. */
    if (ph_context_set_gamma(ctx, PH_DEFAULT_GAMMA) != PH_SUCCESS) {
        free(ctx);
        return PH_ERR_INVALID_ARGUMENT;
    }

    *out_ctx = ctx;
    return PH_SUCCESS;
}

/* Picks the right EXIF-orientation scanner for the encoded (still-compressed)
 * bytes based on magic, or reports "no transform needed" (1) for anything else. */
static int ph_scan_orientation(const uint8_t *data, size_t len) {
    static const uint8_t png_sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    if (len >= 2 && data[0] == 0xFF && data[1] == 0xD8) {
        return ph_exif_orientation_from_jpeg(data, len);
    }
    if (ph_magic_is_webp(data, len)) {
        return ph_exif_orientation_from_webp(data, len);
    }
    if (len >= 8 && memcmp(data, png_sig, 8) == 0) {
        return ph_exif_orientation_from_png(data, len);
    }
    return 1;
}

PH_API int ph_get_last_os_error(const ph_context_t *ctx) {
    return ctx ? ctx->diagnostics->os_error : 0;
}

ph_error_t ph_fail(const ph_context_t *ctx, ph_error_t code, const char *function,
                   const char *reason) {
    if (ctx) {
        ctx->diagnostics->os_error = 0;
        snprintf(ctx->diagnostics->message, sizeof(ctx->diagnostics->message), "%s: %s", function,
                 reason);
    }
    return code;
}

/* Drops whatever image the context is holding. Both load entry points call this
 * first, so a failed load never leaves the previously loaded image visible. */
static void ph_reset_loaded_image(ph_context_t *ctx) {
    ph_clear_last_error(ctx);
    if (ctx->image.raw_rgb) {
        ph_free_image(ctx->image.raw_rgb);
    }
    ctx->image.raw_rgb = NULL;
    ctx->image.is_loaded = 0;
    /* The dimensions go with the pixels: ph_context_get_dimensions() on an empty
     * context reports 0/0/0, not the size of an image that is no longer there. */
    ctx->image.width = 0;
    ctx->image.height = 0;
    ctx->image.channels = 0;
    ph_drop_gray_cache(ctx);
}

PH_API void ph_free(ph_context_t *ctx) {
    if (!ctx) {
        return;
    }
    ph_reset_loaded_image(ctx);
    ph_arena_free(&ctx->arena);
    free(ctx);
}

/* The one decode path. Both ph_load_from_file() and ph_load_from_memory() reach
 * the decoders through this, which is what makes backend dispatch, the
 * pixel-count limit, error classification and EXIF auto-orientation identical for
 * a file and for a buffer. */
static ph_error_t ph_load_encoded_bytes(ph_context_t *ctx, const uint8_t *data, size_t length) {
    int req_comp = ctx->config.load_grayscale ? 1 : 0;
    int w = 0, h = 0, ch = 0;
    ph_error_t decode_err = PH_SUCCESS;

    uint8_t *decoded = ph_decode_buffer(
        data, length, &w, &h, &ch, req_comp, ctx->config.max_pixels, ctx->config.decode_scale,
        &decode_err, ctx->diagnostics->message, sizeof(ctx->diagnostics->message));
    if (!decoded) {
        /* ph_decode_buffer() resolves a non-empty buffer to either decoded data
         * or a specific error (its last-resort stb_image backend claims anything
         * not already claimed, except WebP without PH_USE_WEBP, which it reports
         * itself), so the fallback below is belt-and-braces: never report success
         * without an image. */
        if (decode_err == PH_SUCCESS) {
            decode_err = PH_ERR_CORRUPT_DATA;
        }
        if (!ctx->diagnostics->message[0]) {
            ph_set_err_msg(ctx->diagnostics->message, sizeof(ctx->diagnostics->message),
                           ph_get_error_string(decode_err));
        }
        return decode_err;
    }

    ph_image_info_t *source = &ctx->image.source;
    ph_image_info_init(source, sizeof(*source));
    if (ph_probe_memory(data, length, source) != PH_SUCCESS) {
        /* A decoder may accept a nonstandard header. Keep its successful load. */
        source->format = ph_detect_format(data, length);
        source->width = w;
        source->height = h;
        source->channels = ch;
        source->has_alpha = ch == 2 || ch == 4;
        source->orientation = ph_scan_orientation(data, length);
    }
    /* A decoder hands alpha back as a fourth (or, gray, second) channel; nothing past this
     * point sees it. */
    ph_resolve_alpha(&decoded, ph_size(w) * ph_size(h), &ch, ctx->config.alpha_mode);

    ctx->image.raw_rgb = decoded;
    ctx->image.width = w;
    ctx->image.height = h;
    ctx->image.channels = ch;
    ctx->image.is_loaded = 1;

    if (ctx->config.auto_orient) {
        int orientation = source->orientation;
        source->applied_orientation = orientation;
        ph_error_t orient_err =
            ph_apply_exif_orientation(&ctx->image.raw_rgb, &ctx->image.width, &ctx->image.height,
                                      ctx->image.channels, orientation);
        if (orient_err != PH_SUCCESS) {
            /* The image is decoded but still in its stored orientation. Keeping it would
             * hash what the caller asked not to hash, so the load fails as a whole. */
            ph_reset_loaded_image(ctx);
            ph_set_err_msg(ctx->diagnostics->message, sizeof(ctx->diagnostics->message),
                           "could not apply the EXIF orientation to the decoded image");
            return orient_err;
        }
    }
    return PH_SUCCESS;
}

PH_API ph_error_t ph_load_from_file(ph_context_t *ctx, const char *filepath) {
    if (!ctx) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    ph_reset_loaded_image(ctx);
    if (!filepath) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "filepath must not be NULL");
    }

    ph_file_bytes_t bytes;
    ph_error_t err =
        ph_open_file_bytes(filepath, &bytes, &ctx->diagnostics->os_error, ctx->diagnostics->message,
                           sizeof(ctx->diagnostics->message));
    if (err != PH_SUCCESS) {
        return err;
    }

    err = ph_load_encoded_bytes(ctx, bytes.data, bytes.length);
    ph_release_file_bytes(&bytes);
    return err;
}

PH_API ph_error_t ph_load_from_memory(ph_context_t *ctx, const uint8_t *buffer, size_t length) {
    if (!ctx) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    ph_reset_loaded_image(ctx);
    if (!buffer || length == 0) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "expected a nonempty buffer");
    }
    return ph_load_encoded_bytes(ctx, buffer, length);
}

PH_API ph_error_t ph_load_from_pixels(ph_context_t *ctx, const uint8_t *pixels, int width,
                                      int height, int channels, int stride) {
    if (!ctx) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    /* Only the message: unlike the file and buffer paths, this one keeps the previously
     * loaded image when it fails, and the image is not discarded until the new buffer has
     * actually been allocated and filled below. */
    ph_clear_last_error(ctx);
    if (!pixels) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "pixels must not be NULL");
    }
    if (width <= 0 || height <= 0) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "width and height must be positive");
    }
    if (channels != 1 && channels != 3 && channels != 4) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "expected 1, 3 or 4 channels");
    }

    /* Decompression-bomb protection applies here too, with the same check and the same
     * error code as the file and buffer paths; max_pixels == 0 means "no caller limit". */
    if (ph_exceeds_pixel_limit(ph_size(width), ph_size(height), ctx->config.max_pixels)) {
        return ph_fail(ctx, PH_ERR_IMAGE_TOO_LARGE, __func__, "image exceeds pixel limit");
    }

    /* width, height and channels are positive from here on. A product that does not fit
     * size_t (a 32-bit build) is refused rather than wrapped. */
    size_t row_bytes, total_bytes;
    if (!ph_safe_image_alloc_size(ph_size(width), 1, ph_size(channels), &row_bytes) ||
        !ph_safe_image_alloc_size(ph_size(width), ph_size(height), ph_size(channels),
                                  &total_bytes)) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "image size overflow");
    }
    if (stride < 0 || (stride != 0 && ph_size(stride) < row_bytes)) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__,
                       "stride must be zero or at least one row");
    }
    size_t src_stride = (stride == 0) ? row_bytes : ph_size(stride);

    uint8_t *dst = malloc(total_bytes);
    if (!dst) {
        return ph_fail(ctx, PH_ERR_ALLOCATION_FAILED, __func__, "cannot allocate pixel buffer");
    }

    for (size_t y = 0, rows = ph_size(height); y < rows; y++) {
        memcpy(dst + y * row_bytes, pixels + y * src_stride, row_bytes);
    }
    ctx->image.source = (ph_image_info_t){.struct_size = sizeof(ph_image_info_t),
                                          .width = width,
                                          .height = height,
                                          .channels = channels,
                                          .has_alpha = channels == 4,
                                          .orientation = 1,
                                          .applied_orientation = 1};
    ph_resolve_alpha(&dst, ph_size(width) * ph_size(height), &channels, ctx->config.alpha_mode);

    if (ctx->image.raw_rgb) {
        ph_free_image(ctx->image.raw_rgb);
    }
    ctx->image.raw_rgb = NULL;
    ctx->image.is_loaded = 0;
    ph_drop_gray_cache(ctx);

    ctx->image.raw_rgb = dst;
    ctx->image.width = width;
    ctx->image.height = height;
    ctx->image.channels = channels;
    ctx->image.is_loaded = 1;
    return PH_SUCCESS;
}

PH_API uint64_t ph_context_memory_usage(const ph_context_t *ctx) {
    if (!ctx) {
        return 0;
    }
    uint64_t pixels = (uint64_t)ph_size(ctx->image.width) * ph_size(ctx->image.height);
    return sizeof(*ctx) + (uint64_t)ph_arena_capacity(ctx) +
           pixels * (ph_size(ctx->image.channels) + (ctx->image.gray_cache != NULL));
}

PH_API ph_error_t ph_context_trim(ph_context_t *ctx) {
    if (!ctx) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    ph_clear_last_error(ctx);
    ph_drop_gray_cache(ctx);
    ph_arena_free(&ctx->arena);
    return PH_SUCCESS;
}

PH_API ph_error_t ph_load_from_callback(ph_context_t *ctx, ph_read_callback_t read_fn,
                                        void *user_data, size_t max_bytes) {
    if (!ctx) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    ph_reset_loaded_image(ctx);
    if (!read_fn || !max_bytes) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__,
                       "expected read_fn and positive max_bytes");
    }
    size_t limit = max_bytes < PH_MAX_ENCODED_SIZE ? max_bytes : PH_MAX_ENCODED_SIZE;
    size_t used = 0, capacity = 0;
    uint8_t *buffer = NULL;
    ph_error_t status;
    for (;;) {
        if (used == capacity && used < limit) {
            size_t next = capacity ? capacity * 2 : 16384;
            if (next > limit) {
                next = limit;
            }
            uint8_t *grown = realloc(buffer, next);
            if (!grown) {
                status =
                    ph_fail(ctx, PH_ERR_ALLOCATION_FAILED, __func__, "cannot grow stream buffer");
                break;
            }
            buffer = grown;
            capacity = next;
        }
        uint8_t extra;
        size_t available = used == limit ? 1 : capacity - used;
        ptrdiff_t count = read_fn(user_data, used == limit ? &extra : buffer + used, available);
        if (count < 0 || (size_t)count > available || (!count && !used)) {
            ph_set_err_msg(ctx->diagnostics->message, sizeof(ctx->diagnostics->message),
                           !count ? "empty image stream" : "image read callback failed");
            status = PH_ERR_IO;
            break;
        }
        if (!count) {
            status = ph_load_encoded_bytes(ctx, buffer, used);
            break;
        }
        if (used == limit) {
            ph_set_err_msg(ctx->diagnostics->message, sizeof(ctx->diagnostics->message),
                           "encoded stream exceeds the byte limit");
            status = PH_ERR_IMAGE_TOO_LARGE;
            break;
        }
        used += (size_t)count;
    }
    free(buffer);
    return status;
}
