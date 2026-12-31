#include "context.h"
#include "image/image.h"
#include "loaders/backends.h"
#include "structs.h"

#include "../vendor/stb_image.h"

PH_API ph_format_t ph_detect_format(const uint8_t *p, size_t n) {
    if (!p || n < 2) {
        return PH_FORMAT_UNKNOWN;
    }
    if (p[0] == 0xFF && p[1] == 0xD8) {
        return PH_FORMAT_JPEG;
    }
    if (ph_magic_is_png(p, n)) {
        return PH_FORMAT_PNG;
    }
    if (ph_magic_is_webp(p, n)) {
        return PH_FORMAT_WEBP;
    }
    if (!memcmp(p, "BM", 2)) {
        return PH_FORMAT_BMP;
    }
    if (n >= 6 && (!memcmp(p, "GIF87a", 6) || !memcmp(p, "GIF89a", 6))) {
        return PH_FORMAT_GIF;
    }
    if (n >= 4 && !memcmp(p, "8BPS", 4)) {
        return PH_FORMAT_PSD;
    }
    if ((n >= 10 && !memcmp(p, "#?RADIANCE", 10)) || (n >= 6 && !memcmp(p, "#?RGBE", 6))) {
        return PH_FORMAT_HDR;
    }
    if (p[0] == 'P' && (p[1] == '5' || p[1] == '6')) {
        return PH_FORMAT_PNM;
    }
    /* TGA has no mandatory magic. Require a plausible type, depth and dimensions. */
    if (n >= 18 && ph_load_le16(p + 12) && ph_load_le16(p + 14) &&
        ((p[1] == 1 && (p[2] == 1 || p[2] == 9)) ||
         (p[1] == 0 && (p[2] == 2 || p[2] == 3 || p[2] == 10 || p[2] == 11))) &&
        (p[16] == 8 || p[16] == 15 || p[16] == 16 || p[16] == 24 || p[16] == 32)) {
        return PH_FORMAT_TGA;
    }
    return PH_FORMAT_UNKNOWN;
}

PH_API ph_error_t ph_image_info_init(ph_image_info_t *out, size_t size) {
    const ph_image_info_t defaults = {.orientation = 1, .applied_orientation = 1};
    return ph_struct_write(out, size, &defaults, sizeof(defaults));
}

/* Read the canvas even on builds without a WebP decoder. The first chunk is measured against
 * the RIFF size and only its header bytes against n, so a prefix of the file is enough. */
static int webp_header(const uint8_t *p, size_t n, ph_image_info_t *info) {
    if (n < 25) {
        return 0;
    }
    uint32_t riff = ph_load_le32(p + 4), chunk = ph_load_le32(p + 16);
    if (riff < 12 || chunk > riff - 12) {
        return 0;
    }
    const uint8_t *d = p + 20;
    if (!memcmp(p + 12, "VP8X", 4) && chunk >= 10 && n >= 30) {
        info->width = 1 + ph_load_le16(d + 4) + (d[6] << 16);
        info->height = 1 + ph_load_le16(d + 7) + (d[9] << 16);
        info->has_alpha = (d[0] & 16) != 0;
    } else if (!memcmp(p + 12, "VP8L", 4) && chunk >= 5 && d[0] == 0x2F) {
        uint32_t bits = ph_load_le32(d + 1);
        info->width = 1 + (int)(bits & 16383u);
        info->height = 1 + (int)((bits >> 14) & 16383u);
        info->has_alpha = (int)((bits >> 28) & 1u);
    } else if (!memcmp(p + 12, "VP8 ", 4) && chunk >= 10 && n >= 30 &&
               !memcmp(d + 3, "\x9d\x01\x2a", 3)) {
        info->width = ph_load_le16(d + 6) & 16383;
        info->height = ph_load_le16(d + 8) & 16383;
    } else {
        return 0;
    }
    info->channels = 3 + info->has_alpha;
    return 1;
}

static int png_header(const uint8_t *p, size_t n, ph_image_info_t *info) {
    if (n < 33 || ph_load_be32(p + 8) != 13 || memcmp(p + 12, "IHDR", 4)) {
        return 0;
    }
    info->width = (int)ph_load_be32(p + 16);
    info->height = (int)ph_load_be32(p + 20);
    int type = p[25];
    if (type != 0 && type != 2 && type != 3 && type != 4 && type != 6) {
        return 0;
    }
    info->has_alpha = (type == 4 || type == 6);
    for (size_t i = 33; n - i >= 12;) {
        size_t len = ph_load_be32(p + i);
        if (!memcmp(p + i + 4, "IDAT", 4)) {
            break;
        }
        if (len > n - i - 12) {
            return 0;
        }
        if (!memcmp(p + i + 4, "tRNS", 4)) {
            info->has_alpha = 1;
        }
        i += 12 + len;
    }
    info->channels = (type == 0 || type == 4 ? 1 : 3) + info->has_alpha;
    return 1;
}

/* stb_image always expands GIF to RGBA. Inspect the first frame's control
 * extension to distinguish actual transparency from that output layout. */
static int gif_header(const uint8_t *p, size_t n, ph_image_info_t *info) {
    if (n < 13) {
        return 0;
    }
    info->width = ph_load_le16(p + 6);
    info->height = ph_load_le16(p + 8);
    size_t i = 13;
    if (p[10] & 128) {
        i += (size_t)6 << (p[10] & 7);
    }
    while (i < n) {
        if (p[i] == 0x2C) {
            info->channels = 3 + info->has_alpha;
            return n - i >= 10;
        }
        if (p[i] != 0x21 || n - i < 3) {
            return 0;
        }
        if (p[i + 1] == 0xF9 && p[i + 2] == 4 && n - i >= 8) {
            info->has_alpha = p[i + 3] & 1;
        }
        i += 2;
        while (i < n && p[i]) {
            i += 1u + p[i];
        }
        ++i;
    }
    return 0;
}

static int source_orientation(ph_format_t format, const uint8_t *data, size_t length) {
    if (format == PH_FORMAT_JPEG) {
        return ph_exif_orientation_from_jpeg(data, length);
    }
    if (format == PH_FORMAT_PNG) {
        return ph_exif_orientation_from_png(data, length);
    }
    if (format == PH_FORMAT_WEBP) {
        return ph_exif_orientation_from_webp(data, length);
    }
    return 1;
}

void ph_describe_decoded_image(const uint8_t *data, size_t length, int width, int height,
                               int channels, ph_image_info_t *source) {
    ph_image_info_init(source, sizeof(*source));
    if (ph_probe_memory(data, length, source) != PH_SUCCESS) {
        /* A decoder may accept a nonstandard header. Keep its successful load. */
        source->format = ph_detect_format(data, length);
        source->width = width;
        source->height = height;
        source->channels = channels;
        source->has_alpha = channels == 2 || channels == 4;
        source->orientation = source_orientation(source->format, data, length);
    }
}

PH_API ph_error_t ph_probe_memory(const uint8_t *data, size_t length, ph_image_info_t *out) {
    if (!data || !length || !out || out->struct_size < sizeof(*out)) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    if (length > PH_MAX_ENCODED_SIZE) {
        return PH_ERR_IMAGE_TOO_LARGE;
    }
    ph_image_info_t info;
    ph_image_info_init(&info, sizeof(info));
    info.format = ph_detect_format(data, length);
    switch (info.format) {
        case PH_FORMAT_FORCE_INT32_:
        case PH_FORMAT_UNKNOWN:
            return PH_ERR_UNSUPPORTED_FORMAT;
        case PH_FORMAT_WEBP:
            if (!webp_header(data, length, &info)) {
                return PH_ERR_CORRUPT_DATA;
            }
            break;
        case PH_FORMAT_PNG:
            if (!ph_png_dimensions_within_limit(data, length)) {
                return PH_ERR_IMAGE_TOO_LARGE;
            }
            if (!png_header(data, length, &info)) {
                return PH_ERR_CORRUPT_DATA;
            }
            break;
        case PH_FORMAT_JPEG:
            if (!ph_jpeg_header(data, length, &info)) {
                return PH_ERR_CORRUPT_DATA;
            }
            break;
        case PH_FORMAT_GIF:
            if (!gif_header(data, length, &info)) {
                return PH_ERR_CORRUPT_DATA;
            }
            break;
        case PH_FORMAT_PSD:
            if (length < 26 || ph_load_be16(data + 4) != 1) {
                return PH_ERR_CORRUPT_DATA;
            }
            info.channels = ph_load_be16(data + 12);
            if (info.channels < 1 || info.channels > 56) {
                return PH_ERR_CORRUPT_DATA;
            }
            info.height = (int)ph_load_be32(data + 14);
            info.width = (int)ph_load_be32(data + 18);
            info.has_alpha = info.channels >= 4;
            break;
        case PH_FORMAT_BMP:
        case PH_FORMAT_TGA:
        case PH_FORMAT_HDR:
        case PH_FORMAT_PNM:
            if (!stbi_info_from_memory(data, (int)length, &info.width, &info.height,
                                       &info.channels)) {
                return PH_ERR_CORRUPT_DATA;
            }
            if (info.format == PH_FORMAT_BMP && info.height < 0) {
                if (info.height == INT_MIN) {
                    return PH_ERR_IMAGE_TOO_LARGE;
                }
                info.height = -info.height;
            }
            info.has_alpha = info.channels == 2 || info.channels == 4;
            break;
    }
    if (info.width <= 0 || info.height <= 0) {
        return PH_ERR_CORRUPT_DATA;
    }
    if (ph_exceeds_dimension_limit(ph_size(info.width), ph_size(info.height)) ||
        ph_exceeds_pixel_limit(ph_size(info.width), ph_size(info.height), 0)) {
        return PH_ERR_IMAGE_TOO_LARGE;
    }
    info.orientation = source_orientation(info.format, data, length);
    return ph_struct_write(out, out->struct_size, &info, sizeof(info));
}

PH_API ph_error_t ph_context_get_image_info(const ph_context_t *ctx, ph_image_info_t *out) {
    ph_clear_last_error(ctx);
    if (!ctx || !out || out->struct_size < sizeof(*out)) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__,
                       "expected initialized output with sufficient struct_size");
    }
    if (!ph_is_loaded(ctx)) {
        return ph_fail(ctx, PH_ERR_EMPTY_IMAGE, __func__, "load an image first");
    }
    return ph_struct_write(out, out->struct_size, &ctx->image.source, sizeof(*out));
}
