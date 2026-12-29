#include "libphash.h"
#include "test_macros.h"

#include <stdio.h>
#include <string.h>

static void config_errors(ph_context_t *ctx) {
    ph_config_t cfg;
    ASSERT_OK(ph_config_init(&cfg, sizeof(cfg)));
    cfg.phash_reduction_size = 9;
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_set_config(ctx, &cfg));
    ASSERT_PTR_NOT_NULL(strstr(ph_get_last_error_message(ctx), "phash_reduction_size=9"));
    ASSERT_PTR_NOT_NULL(strstr(ph_get_last_error_message(ctx), "4..8"));
    ASSERT_OK(ph_context_get_config(ctx, &cfg));
    ASSERT_INT_EQ(8, cfg.phash_reduction_size);
    ASSERT_OK(ph_context_set_config(ctx, &cfg));
    ASSERT_STR_EQ("", ph_get_last_error_message(ctx));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_set_radial_params(ctx, 180, 1, 1));
    ASSERT_PTR_NOT_NULL(strstr(ph_get_last_error_message(ctx), "radial_samples=1"));
    ASSERT_OK(ph_context_set_auto_orient(ctx, 1));
    ASSERT_STR_EQ("", ph_get_last_error_message(ctx));
}

static void formats(ph_context_t *ctx) {
    ph_image_info_t info;
    const uint8_t jpeg[] = {0xFF, 0xD8};
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_image_info_init(NULL, sizeof(info)));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_image_info_init(&info, 1));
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
        FILE *f = fopen(files[i], "rb");
        ASSERT_PTR_NOT_NULL(f);
        ASSERT_INT_EQ(0, fseek(f, 0, SEEK_END));
        long length = ftell(f);
        ASSERT_MSG(length > 0, "empty fixture");
        rewind(f);
        size_t n = (size_t)length;
        uint8_t *data = malloc(n);
        ASSERT_PTR_NOT_NULL(data);
        ASSERT_UINT64_EQ(n, fread(data, 1, n, f));
        fclose(f);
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

typedef struct {
    const uint8_t *data;
    size_t left;
    int fail;
} reader_t;

static ptrdiff_t read_chunk(void *user, uint8_t *dst, size_t capacity) {
    reader_t *r = user;
    if (!r->left) {
        return r->fail ? -1 : 0;
    }
    size_t n = r->left < capacity ? r->left : capacity;
    if (n > 2) {
        n = 2;
    }
    memcpy(dst, r->data, n);
    r->data += n;
    r->left -= n;
    return (ptrdiff_t)n;
}

static ptrdiff_t overreport(void *user, uint8_t *dst, size_t capacity) {
    (void)user;
    (void)dst;
    return (ptrdiff_t)capacity + 1;
}

static void stream(ph_context_t *ctx) {
    static const uint8_t data[] = "P6\n2 1\n255\nabcdef";
    size_t n = sizeof(data) - 1;
    reader_t r = {0};
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_load_from_callback(NULL, read_chunk, &r, n));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_load_from_callback(ctx, read_chunk, &r, 0));
    ASSERT_INT_EQ(PH_ERR_IO, ph_load_from_callback(ctx, read_chunk, &r, SIZE_MAX));
    ASSERT_STR_EQ("empty image stream", ph_get_last_error_message(ctx));
    ASSERT_INT_EQ(PH_ERR_IO, ph_load_from_callback(ctx, overreport, NULL, n));
    /* Cross the initial 16 KiB allocation and reach EOF below the limit. */
    static const uint8_t large[17000] = "P6\n100 56\n255\n";
    r = (reader_t){large, sizeof(large), 0};
    ASSERT_OK(ph_load_from_callback(ctx, read_chunk, &r, sizeof(large) + 1));
    r = (reader_t){data, n, 0};
    ASSERT_OK(ph_load_from_callback(ctx, read_chunk, &r, n));
    ASSERT_INT_EQ(1, ph_is_loaded(ctx));
    r = (reader_t){data, n, 0};
    ASSERT_INT_EQ(PH_ERR_IMAGE_TOO_LARGE, ph_load_from_callback(ctx, read_chunk, &r, n - 1));
    ASSERT_INT_EQ(0, ph_is_loaded(ctx));
    r = (reader_t){data, n, 1};
    ASSERT_INT_EQ(PH_ERR_IO, ph_load_from_callback(ctx, read_chunk, &r, n));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_load_from_callback(ctx, NULL, NULL, n));
}

static void compare(void) {
    ph_digest_t a = {.size = 2, .kind = PH_DIGEST_KIND_VECTOR16, .data = {0xFF, 0x80}};
    ph_digest_t b = {.size = 2, .kind = PH_DIGEST_KIND_VECTOR16};
    double value = 0;
    ASSERT_OK(ph_digest_vector16_value(&a, 0, &value));
    ASSERT_FLOAT_EQ(-1.0, value, 1e-8);
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_digest_vector16_value(&a, SIZE_MAX, &value));
    ASSERT_OK(ph_digest_compare(&a, &b, &value));
    ASSERT_FLOAT_EQ(1.0, value, 1e-8);
    a.kind = b.kind = PH_DIGEST_KIND_BITS;
    ASSERT_OK(ph_digest_compare(&a, &b, &value));
    ASSERT_FLOAT_EQ(9.0, value, 1e-8);
    a.kind = b.kind = PH_DIGEST_KIND_HISTOGRAM;
    ASSERT_OK(ph_digest_compare(&a, &a, &value));
    ASSERT_FLOAT_EQ(1.0, value, 1e-8);
    a.kind = b.kind = PH_DIGEST_KIND_COEFFICIENTS;
    ASSERT_INT_EQ(PH_ERR_NO_STRUCTURE, ph_digest_compare(&b, &b, &value));
    ASSERT_FLOAT_EQ(1.0, value, 1e-8);
    a.kind = b.kind = PH_DIGEST_KIND_UNSPECIFIED;
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_digest_compare(&a, &b, &value));
    a.revision = 1;
    b.revision = 2;
    ASSERT_INT_EQ(PH_ERR_REVISION_MISMATCH, ph_digest_compare(&a, &b, &value));
}

int main(void) {
    ph_context_t *ctx;
    ASSERT_OK(ph_create(&ctx));
    config_errors(ctx);
    formats(ctx);
    stream(ctx);
    compare();
    ASSERT_OK(ph_load_from_file(ctx, TEST_DATA_DIR "/photo.jpeg"));
    uint64_t before, after;
    ASSERT_OK(ph_compute_phash(ctx, &before));
    uint64_t used = ph_context_memory_usage(ctx);
    ASSERT_OK(ph_context_trim(ctx));
    ASSERT_MSG(ph_context_memory_usage(ctx) < used, "trim failed");
    ASSERT_OK(ph_compute_phash(ctx, &after));
    ASSERT_UINT64_EQ(before, after);
    ASSERT_UINT64_EQ(0, ph_context_memory_usage(NULL));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_trim(NULL));
    ph_free(ctx);
    ph_free(NULL);
    return 0;
}
