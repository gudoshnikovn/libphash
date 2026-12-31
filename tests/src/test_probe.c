#include "libphash.h"
#include "test_macros.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void test_formats_and_info(ph_context_t *ctx) {
    ph_image_info_t info;
    const uint8_t jpeg[] = {0xFF, 0xD8};
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_image_info_init(NULL, sizeof(info)));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_image_info_init(&info, sizeof(info) - 1));
    info.struct_size = sizeof(info) - 1;
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_image_info(ctx, &info));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_probe_memory(jpeg, sizeof(jpeg), &info));
    ASSERT_OK(ph_image_info_init(&info, sizeof(info)));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_probe_memory(jpeg, sizeof(jpeg), NULL));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_probe_memory(jpeg, 0, &info));
    ASSERT_INT_EQ(PH_ERR_IMAGE_TOO_LARGE, ph_probe_memory(jpeg, SIZE_MAX, &info));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_image_info(NULL, &info));
    ASSERT_INT_EQ(PH_ERR_EMPTY_IMAGE, ph_context_get_image_info(ctx, &info));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_image_info(ctx, NULL));

    /* A caller with a newer header: the fields the library does not know read as zero. */
    struct {
        ph_image_info_t info;
        int extra;
    } future = {.extra = 42};

    ASSERT_OK(ph_image_info_init(&future.info, sizeof(future)));
    ASSERT_INT_EQ(0, future.extra);
    ASSERT_UINT64_EQ(sizeof(future), future.info.struct_size);
    const uint8_t pixel[3] = {1, 2, 3};
    future.extra = 42;
    ASSERT_OK(ph_load_from_pixels(ctx, pixel, 1, 1, 3, 0));
    ASSERT_OK(ph_context_get_image_info(ctx, &future.info));
    ASSERT_INT_EQ(1, future.info.width);
    ASSERT_INT_EQ(0, future.info.reserved);
    ASSERT_INT_EQ(0, future.extra);
    ASSERT_UINT64_EQ(sizeof(future), future.info.struct_size);
    ASSERT_INT_EQ(PH_FORMAT_UNKNOWN, ph_detect_format(NULL, 12));
    ASSERT_STR_EQ("unknown", ph_format_name((ph_format_t)-1));
    ASSERT_PTR_NULL(ph_format_decoder(PH_FORMAT_FORCE_INT32_));
    ASSERT_INT_EQ(0, ph_format_supported(PH_FORMAT_UNKNOWN));
    ASSERT_INT_EQ(1, ph_format_supported(PH_FORMAT_JPEG));
    ASSERT_INT_EQ(ph_get_build_features()->native_webp, ph_format_supported(PH_FORMAT_WEBP));
    ASSERT_INT_EQ(PH_ERR_CORRUPT_DATA, ph_probe_memory(jpeg, sizeof(jpeg), &info));
    ASSERT_INT_EQ(PH_ERR_UNSUPPORTED_FORMAT, ph_probe_memory(jpeg, 1, &info));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_probe_memory(NULL, 1, &info));
    const char *files[] = {TEST_DATA_DIR "/photo.jpeg", TEST_DATA_DIR "/photo.png",
                           TEST_DATA_DIR "/photo.webp"};
    const ph_format_t types[] = {PH_FORMAT_JPEG, PH_FORMAT_PNG, PH_FORMAT_WEBP};
    for (size_t i = 0; i < 3; i++) {
        size_t n;
        uint8_t *data = ph_test_read_file(files[i], &n);
        ASSERT_INT_EQ(types[i], ph_detect_format(data, n));
        ASSERT_OK(ph_probe_memory(data, n, &info));
        ASSERT_INT_EQ(types[i], info.format);
        ASSERT_MSG(info.width > 0 && info.height > 0 && info.channels >= 3,
                   "invalid source dimensions");
        if (ph_format_supported(types[i])) {
            ph_image_info_t loaded;
            ASSERT_OK(ph_image_info_init(&loaded, sizeof(loaded)));
            ASSERT_OK(ph_context_set_decode_scale(ctx, PH_DECODE_SCALE_HALF));
            ASSERT_OK(ph_context_set_load_grayscale(ctx, 1));
            ASSERT_OK(ph_load_from_memory(ctx, data, n));
            ASSERT_OK(ph_context_get_image_info(ctx, &loaded));
            ASSERT_INT_EQ(info.width, loaded.width);
            ASSERT_INT_EQ(info.height, loaded.height);
            ASSERT_INT_EQ(info.channels, loaded.channels);
            ASSERT_INT_EQ(info.format, loaded.format);
        }
        free(data);
    }
    ASSERT_OK(ph_context_set_load_grayscale(ctx, 0));
    ASSERT_OK(ph_context_set_decode_scale(ctx, PH_DECODE_SCALE_FULL));
}

/* Probes the first n bytes from an allocation of exactly n, so that a sanitizer build sees any
 * read past them. */
static ph_error_t probe_prefix(const uint8_t *data, size_t n, ph_image_info_t *info) {
    uint8_t *copy = malloc(n);
    ASSERT_PTR_NOT_NULL(copy);
    memcpy(copy, data, n);
    ASSERT_OK(ph_image_info_init(info, sizeof(*info)));
    ph_error_t err = ph_probe_memory(copy, n, info);
    free(copy);
    return err;
}

/* A WebP reads the same from any prefix that holds its header bytes, and fails below that. */
static void test_webp_prefixes(ph_context_t *ctx) {
    /* 550x368. The RIFF size is 2000: every header states far more data than follows. */
    static const uint8_t lossy[] = "RIFF\xd0\x07\0\0WEBPVP8 \x64\0\0\0\xd0\x01\0\x9d\x01\x2a"
                                   "\x26\x02\x70\x01";
    static const uint8_t lossless[] = "RIFF\xd0\x07\0\0WEBPVP8L\x64\0\0\0\x2f\x25\xc2\x5b\x10";
    /* An alpha flag, an EXIF flag, and an EXIF chunk with orientation 6. */
    static const uint8_t extended[] =
        "RIFF\x38\0\0\0WEBPVP8X\x0a\0\0\0\x18\0\0\0\x25\x02\0\x6f\x01\0"
        "EXIF\x1a\0\0\0II*\0\x08\0\0\0\x01\0\x12\x01\x03\0\x01\0\0\0\x06\0\0\0\0\0\0\0";

    /* The same without the alpha flag. */
    static const uint8_t opaque[] =
        "RIFF\x38\0\0\0WEBPVP8X\x0a\0\0\0\x08\0\0\0\x25\x02\0\x6f\x01\0"
        "EXIF\x1a\0\0\0II*\0\x08\0\0\0\x01\0\x12\x01\x03\0\x01\0\0\0\x06\0\0\0\0\0\0\0";

    static const struct {
        const uint8_t *data;
        size_t size, header;
        int alpha, orientation;
    } cases[] = {
        {lossy, sizeof(lossy) - 1, 30, 0, 1},
        {lossless, sizeof(lossless) - 1, 25, 1, 1},
        {extended, sizeof(extended) - 1, 30, 1, 6},
        {opaque, sizeof(opaque) - 1, 30, 0, 6},
    };

    ph_image_info_t info;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        for (size_t n = 1; n <= cases[i].size; n++) {
            ph_error_t err = probe_prefix(cases[i].data, n, &info);
            if (n < cases[i].header) {
                ASSERT_INT_EQ(n < 12 ? PH_ERR_UNSUPPORTED_FORMAT : PH_ERR_CORRUPT_DATA, err);
                continue;
            }
            ASSERT_OK(err);
            ASSERT_INT_EQ(PH_FORMAT_WEBP, info.format);
            ASSERT_INT_EQ(550, info.width);
            ASSERT_INT_EQ(368, info.height);
            ASSERT_INT_EQ(cases[i].alpha, info.has_alpha);
            ASSERT_INT_EQ(3 + cases[i].alpha, info.channels);
            /* The EXIF chunk counts only when it is whole. */
            ASSERT_INT_EQ(n == cases[i].size ? cases[i].orientation : 1, info.orientation);
        }
        /* A first chunk that does not fit the RIFF size, a RIFF too small for any chunk, a
         * chunk too small for its header and an unknown chunk. */
        uint8_t bad[64];

        static const struct {
            size_t at;
            uint8_t value;
        } damage[] = {{18, 1}, {4, 11}, {16, 4}, {15, 'Z'}};

        for (size_t k = 0; k < sizeof(damage) / sizeof(damage[0]); k++) {
            memcpy(bad, cases[i].data, cases[i].size);
            bad[damage[k].at] = damage[k].value;
            if (damage[k].at == 4) {
                bad[5] = 0;
            }
            ASSERT_INT_EQ(PH_ERR_CORRUPT_DATA, probe_prefix(bad, cases[i].size, &info));
        }
    }

    /* A real file: 4 KiB are enough to probe it and not to load it. */
    const size_t head = 4096;
    size_t size;
    uint8_t *photo = ph_test_read_file(TEST_DATA_DIR "/photo.webp", &size);
    ASSERT(size > head);
    ASSERT_OK(probe_prefix(photo, head, &info));
    ASSERT_INT_EQ(550, info.width);
    ASSERT_INT_EQ(368, info.height);
    ASSERT_INT_EQ(ph_format_supported(PH_FORMAT_WEBP) ? PH_ERR_CORRUPT_DATA
                                                      : PH_ERR_DECODER_UNAVAILABLE,
                  ph_load_from_memory(ctx, photo, head));
    free(photo);
}

/* The headers of the other formats: what each one reports, and every way it is refused. */
static void test_headers(void) {
#define PNG_HEAD(size, wh, type) "\x89PNG\r\n\x1a\n\0\0\0" size "IHDR" wh "\x08" type "\0\0\0crc4"
#define PNG_3X2                  "\0\0\0\x03\0\0\0\x02"
#define PSD(v, ch)               "8BPS\0" v "\0\0\0\0\0\0\0" ch "\0\0\0\x02\0\0\0\x03\0\x08\0\x03"
#define GIF_3X2                  "GIF87a\x03\0\x02\0"
#define FRAME                    "\x2c\0\0\0\0\x03\0\x02\0\0"
#define BMP(h)                   "BM\0\0\0\0\0\0\0\0\x36\0\0\0\x28\0\0\0\x03\0\0\0" h "\x01\0\x18\0"
#define TGA(map, type, bpp)      "\0" map type "\0\0\0\0\0\0\0\0\0\x03\0\x02\0" bpp "\0"
#define CASE(text, format, err, channels)             \
    {                                                 \
        text, sizeof(text) - 1, format, err, channels \
    }

    /* An accepted header states 3x2. */
    static const struct {
        const char *data;
        size_t size;
        ph_format_t format;
        ph_error_t err;
        int channels;
    } cases[] = {
        CASE(PNG_HEAD("\x0d", PNG_3X2, "\0"), PH_FORMAT_PNG, PH_SUCCESS, 1),
        CASE(PNG_HEAD("\x0d", PNG_3X2, "\x04"), PH_FORMAT_PNG, PH_SUCCESS, 2),
        CASE(PNG_HEAD("\x0d", PNG_3X2, "\x06"), PH_FORMAT_PNG, PH_SUCCESS, 4),
        CASE(PNG_HEAD("\x0d", PNG_3X2, "\x03") "\0\0\0\x01tRNS\0crc4", PH_FORMAT_PNG, PH_SUCCESS,
             4),
        /* Transparency after the start of the image data does not count. */
        CASE(PNG_HEAD("\x0d", PNG_3X2, "\x02") "\0\0\0\0IDATcrc4\0\0\0\x01tRNS\0crc4",
             PH_FORMAT_PNG, PH_SUCCESS, 3),
        CASE(PNG_HEAD("\x0d", PNG_3X2, "\x03") "\0\0\0\x02tRNS\0crc4", PH_FORMAT_PNG,
             PH_ERR_CORRUPT_DATA, 0),
        CASE(PNG_HEAD("\x0c", PNG_3X2, "\x02"), PH_FORMAT_PNG, PH_ERR_CORRUPT_DATA, 0),
        CASE(PNG_HEAD("\x0d", PNG_3X2, "\x05"), PH_FORMAT_PNG, PH_ERR_CORRUPT_DATA, 0),
        CASE(PNG_HEAD("\x0d", "\0\0\0\0\0\0\0\x02", "\x02"), PH_FORMAT_PNG, PH_ERR_CORRUPT_DATA, 0),
        CASE(PNG_HEAD("\x0d", "\x7f\0\0\0\0\0\0\x02", "\x02"), PH_FORMAT_PNG,
             PH_ERR_IMAGE_TOO_LARGE, 0),
        CASE("\x89PNG\r\n\x1a\n", PH_FORMAT_PNG, PH_ERR_CORRUPT_DATA, 0),
        /* GIF: bare, with a two-color palette, with a comment before the control block. */
        CASE(GIF_3X2 "\0\0\0" FRAME, PH_FORMAT_GIF, PH_SUCCESS, 3),
        CASE(GIF_3X2 "\x80\0\0"
                     "abcdef" FRAME,
             PH_FORMAT_GIF, PH_SUCCESS, 3),
        CASE(GIF_3X2 "\0\0\0"
                     "!\xfe\x01x\0"
                     "!\xf9\x04\x01\0\0\0\0" FRAME,
             PH_FORMAT_GIF, PH_SUCCESS, 4),
        CASE(GIF_3X2, PH_FORMAT_GIF, PH_ERR_CORRUPT_DATA, 0),
        CASE(GIF_3X2 "\0\0\0", PH_FORMAT_GIF, PH_ERR_CORRUPT_DATA, 0),
        CASE(GIF_3X2 "\0\0\0"
                     "\x2c",
             PH_FORMAT_GIF, PH_ERR_CORRUPT_DATA, 0),
        CASE(GIF_3X2 "\0\0\0"
                     ";",
             PH_FORMAT_GIF, PH_ERR_CORRUPT_DATA, 0),
        CASE(GIF_3X2 "\0\0\0"
                     "!\xfe",
             PH_FORMAT_GIF, PH_ERR_CORRUPT_DATA, 0),
        CASE(GIF_3X2 "\0\0\0"
                     "!\xfe\x09x",
             PH_FORMAT_GIF, PH_ERR_CORRUPT_DATA, 0),
        CASE(PSD("\x01", "\x03"), PH_FORMAT_PSD, PH_SUCCESS, 3),
        CASE(PSD("\x01", "\x04"), PH_FORMAT_PSD, PH_SUCCESS, 4),
        CASE(PSD("\x02", "\x03"), PH_FORMAT_PSD, PH_ERR_CORRUPT_DATA, 0),
        CASE(PSD("\x01", "\0"), PH_FORMAT_PSD, PH_ERR_CORRUPT_DATA, 0),
        CASE(PSD("\x01", "\x39"), PH_FORMAT_PSD, PH_ERR_CORRUPT_DATA, 0),
        CASE("8BPS", PH_FORMAT_PSD, PH_ERR_CORRUPT_DATA, 0),
        CASE(BMP("\0\0\0\x80"), PH_FORMAT_BMP, PH_ERR_IMAGE_TOO_LARGE, 0),
        CASE("BM", PH_FORMAT_BMP, PH_ERR_CORRUPT_DATA, 0),
        CASE("P6\n3 2\n255\n", PH_FORMAT_PNM, PH_SUCCESS, 3),
        CASE("P6\n60000 60000\n255\n", PH_FORMAT_PNM, PH_ERR_IMAGE_TOO_LARGE, 0),
        /* One side over the limit, the pixel count far below its own. */
        CASE("P6\n1000001 2\n255\n", PH_FORMAT_PNM, PH_ERR_IMAGE_TOO_LARGE, 0),
        CASE("#?RGBE\nFORMAT=32-bit_rle_rgbe\n\n-Y 2 +X 3\n", PH_FORMAT_HDR, PH_SUCCESS, 3),
        CASE(TGA("\0", "\x02", "\x20"), PH_FORMAT_TGA, PH_SUCCESS, 4),
        CASE(TGA("\0", "\x0b", "\x08"), PH_FORMAT_TGA, PH_SUCCESS, 1),
        /* A palette of two 24-bit colours, plain and run-length encoded. */
        CASE("\0\x01\x01\0\0\x02\0\x18\0\0\0\0\x03\0\x02\0\x08\0", PH_FORMAT_TGA, PH_SUCCESS, 3),
        CASE("\0\x01\x09\0\0\x02\0\x18\0\0\0\0\x03\0\x02\0\x08\0", PH_FORMAT_TGA, PH_SUCCESS, 3),
        /* A palette type without a palette, an unknown type, an unknown depth. */
        CASE(TGA("\0", "\x01", "\x18"), PH_FORMAT_UNKNOWN, PH_ERR_UNSUPPORTED_FORMAT, 0),
        CASE(TGA("\x01", "\x02", "\x18"), PH_FORMAT_UNKNOWN, PH_ERR_UNSUPPORTED_FORMAT, 0),
        CASE(TGA("\0", "\x02", "\x0c"), PH_FORMAT_UNKNOWN, PH_ERR_UNSUPPORTED_FORMAT, 0),
        CASE("P7\n", PH_FORMAT_UNKNOWN, PH_ERR_UNSUPPORTED_FORMAT, 0),
        CASE("GIF88a", PH_FORMAT_UNKNOWN, PH_ERR_UNSUPPORTED_FORMAT, 0),
    };

#undef PNG_HEAD
#undef PNG_3X2
#undef PSD
#undef GIF_3X2
#undef FRAME
#undef BMP
#undef TGA
#undef CASE
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        const uint8_t *data = (const uint8_t *)cases[i].data;
        ph_image_info_t info;
        ph_error_t err = probe_prefix(data, cases[i].size, &info);
        ASSERT_MSG(err == cases[i].err, "header %zu: expected %d, got %d", i, (int)cases[i].err,
                   (int)err);
        ASSERT_INT_EQ(cases[i].format, ph_detect_format(data, cases[i].size));
        if (err == PH_SUCCESS) {
            ASSERT_MSG(info.width == 3 && info.height == 2 && info.channels == cases[i].channels,
                       "header %zu: %dx%d, %d channels", i, info.width, info.height, info.channels);
            ASSERT_INT_EQ(info.channels == 2 || info.channels == 4, info.has_alpha);
        }
    }
}

int main(void) {
    ph_context_t *ctx;
    ASSERT_OK(ph_create(&ctx));
    test_formats_and_info(ctx);
    test_webp_prefixes(ctx);
    test_headers();
    ph_free(ctx);
    return 0;
}
