#include "libphash.h"
#include "test_macros.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

static const ph_algorithm_t algorithms[PH_ALGORITHM_COUNT] = {
    PH_ALGO_COLOR_MOMENTS, PH_ALGO_BMH,   PH_ALGO_PHASH,      PH_ALGO_AHASH, PH_ALGO_DHASH,
    PH_ALGO_WHASH,         PH_ALGO_MHASH, PH_ALGO_COLOR_HASH, PH_ALGO_RADIAL};
static const char photo[] = TEST_DATA_DIR "/photo_complex.png";
static const ph_digest_t zero;

static void compare(ph_batch_t *batch, ph_context_t *ctx) {
    ph_digest_t many[PH_ALGORITHM_COUNT];
    ph_error_t status[PH_ALGORITHM_COUNT];
    ASSERT_OK(ph_compute_many(ctx, algorithms, PH_ALGORITHM_COUNT, many, status));
    for (size_t j = 0; j < PH_ALGORITHM_COUNT; j++) {
        ph_algorithm_t a = algorithms[j];
        ph_digest_t expected, copy, all[2];
        ph_error_t errors[2];
        ASSERT_OK(ph_compute_digest(ctx, a, &expected));
        ASSERT_OK(status[j]);
        ASSERT(!memcmp(&many[j], &expected, sizeof(expected)));
        ph_batch_column_t view;
        ASSERT_OK(ph_batch_get_column(batch, a, &view, sizeof(view)));
        ASSERT(view.count == 2 && view.digest_size == expected.size && view.algorithm == a &&
               view.kind == expected.kind && view.revision == expected.revision);
        ASSERT_OK(ph_batch_get_digests(batch, a, all, errors, 2));
        double scores[2], ref = 0;
        ph_error_t results[2];
        /* Different bytes on each side catch a swapped offset or a self-comparison.
         * Offset the packed copy by one byte even for multi-byte features. */
        ph_digest_t other[2] = {expected, expected};
        uint8_t packed[2 * PH_DIGEST_MAX_BYTES + 1];
        for (size_t k = 0; k < 2; k++) {
            other[k].data[k % expected.size] ^= 0x55;
            memcpy(packed + 1 + k * expected.size, other[k].data, expected.size);
        }
        ph_batch_column_t second = view;
        second.data = packed + 1;
        for (int mode = 0; mode < 4; mode++) {
            switch (mode) {
                case 0:
                    ASSERT_OK(ph_digest_compare_many(&expected, other, 2, scores, results, 2));
                    break;
                case 1:
                    ASSERT_OK(ph_digest_compare_pairs(all, 2, other, 2, scores, results, 2));
                    break;
                case 2:
                    ASSERT_OK(ph_batch_column_compare_many(&expected, &second, scores, results, 2));
                    break;
                default:
                    ASSERT_OK(ph_batch_column_compare_pairs(&view, &second, scores, results, 2));
                    break;
            }
            for (int k = 0; k < 2; k++) {
                ph_error_t err = ph_digest_compare(&expected, &other[k], &ref);
                ASSERT(results[k] == err);
                ASSERT(err == PH_SUCCESS ? scores[k] == ref : isnan(scores[k]));
            }
        }
        for (size_t i = 0; i < 2; i++) {
            ASSERT_OK(errors[i]);
            ASSERT_OK(view.statuses[i]);
            ASSERT_OK(ph_batch_load_status(batch, i, NULL));
            ASSERT_OK(ph_batch_get_digest(batch, i, a, &copy));
            ASSERT(!memcmp(&copy, &expected, sizeof(copy)));
            ASSERT(!memcmp(&all[i], &expected, sizeof(copy)));
            ASSERT(!memcmp(view.data + i * view.digest_size, expected.data, expected.size));
        }
    }
}

static void sources(void) {
    ph_context_t *ctx = NULL;
    ph_batch_t *b = NULL;
    ASSERT_OK(ph_create(&ctx));
    ASSERT_OK(ph_batch_create(&b, algorithms, PH_ALGORITHM_COUNT));
    ph_digest_t d;
    ph_error_t status;
    ASSERT(ph_compute_many(ctx, algorithms, 1, &d, &status) == PH_ERR_EMPTY_IMAGE);
    ASSERT(ph_compute_many(ctx, NULL, 1, &d, &status) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_compute_many(NULL, algorithms, 1, &d, &status) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_compute_many(ctx, algorithms, 0, &d, &status) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_compute_many(ctx, algorithms, 1, NULL, &status) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_compute_many(ctx, algorithms, 1, &d, NULL) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_compute_many(ctx, algorithms, SIZE_MAX, &d, &status) == PH_ERR_INVALID_ARGUMENT);
    const char *paths[] = {photo, photo};
    static uint8_t encoded[512 * 1024];
    FILE *f = fopen(photo, "rb");
    ASSERT(f);
    size_t len = fread(encoded, 1, sizeof(encoded), f);
    ASSERT(feof(f));
    fclose(f);
    ph_batch_buffer_t buffers[] = {{encoded, len}, {encoded, len}};
    uint8_t rgb[48 * 48 * 3];
    for (size_t i = 0; i < sizeof(rgb); i++) {
        rgb[i] = (uint8_t)(i % 251);
    }
    ph_pixel_layout_t layout;
    ASSERT_OK(ph_pixel_layout_init(&layout, sizeof(layout)));
    layout.format = PH_PIXEL_RGB;
    ph_batch_pixels_t pixels[] = {{rgb, 48, 48, &layout}, {rgb, 48, 48, &layout}};
    ph_batch_run_options_t o;
    ASSERT_OK(ph_batch_run_options_init(&o, sizeof(o)));
    ph_config_t config;
    ASSERT_OK(ph_config_init(&config, sizeof(config)));
    for (int threads = 0; threads <= 2; threads++) {
        o.threads = threads;
        ASSERT_OK(ph_batch_set_options(b, &o));
        config.block_size = threads == 0 ? 2 : threads == 1 ? 17 : 32;
        ASSERT_OK(ph_batch_set_config(b, &config));
        ASSERT_OK(ph_context_set_config(ctx, &config));
        ASSERT(ph_batch_load_status(b, 0, NULL) == PH_ERR_INVALID_ARGUMENT);
        ASSERT_OK(ph_load_from_file(ctx, photo));
        ASSERT_OK(ph_batch_hash_files(b, paths, 2));
        compare(b, ctx);
        ASSERT_OK(ph_load_from_memory(ctx, encoded, len));
        ASSERT_OK(ph_batch_hash_buffers(b, buffers, 2));
        compare(b, ctx);
        ASSERT_OK(ph_load_from_pixels_ex(ctx, rgb, 48, 48, &layout));
        ASSERT_OK(ph_batch_hash_pixels(b, pixels, 2));
        compare(b, ctx);
    }
    /* Distinct inputs on either side of a bad view keep their original indices. */
    ph_batch_pixels_t mixed[] = {pixels[0], {0}, {rgb + 3, 47, 48, &layout}};
    ASSERT_OK(ph_batch_hash_pixels(b, mixed, 3));
    ph_digest_t copies[3];
    ph_error_t statuses[3];
    ASSERT_OK(ph_batch_get_digests(b, PH_ALGO_PHASH, copies, statuses, 3));
    ASSERT_OK(statuses[0]);
    ASSERT(statuses[1] == PH_ERR_INVALID_ARGUMENT);
    ASSERT_OK(statuses[2]);
    ASSERT(!memcmp(&copies[1], &zero, sizeof(zero)));
    ASSERT_OK(ph_compute_digest(ctx, PH_ALGO_PHASH, &d));
    ASSERT(!memcmp(&copies[0], &d, sizeof(d)));
    ASSERT_OK(ph_load_from_pixels_ex(ctx, rgb + 3, 47, 48, &layout));
    ASSERT_OK(ph_compute_digest(ctx, PH_ALGO_PHASH, &d));
    ASSERT(!memcmp(&copies[2], &d, sizeof(d)));
    buffers[0].length = 0;
    ASSERT_OK(ph_batch_hash_buffers(b, buffers, 2));
    ASSERT(ph_batch_load_status(b, 0, NULL) == PH_ERR_INVALID_ARGUMENT);
    ASSERT_OK(ph_batch_load_status(b, 1, NULL));
    ASSERT(memcmp(&copies[0], &copies[2], sizeof(d)));
    config.load_grayscale = 1;
    ASSERT_OK(ph_batch_set_config(b, &config));
    ASSERT_OK(ph_context_set_config(ctx, &config));
    ASSERT_OK(ph_load_from_file(ctx, photo));
    ph_digest_t results[3];
    ph_error_t errors[3];
    ASSERT_OK(ph_compute_many(ctx, algorithms, 3, results, errors));
    ASSERT(errors[0] == PH_ERR_REQUIRES_COLOR && !memcmp(&results[0], &zero, sizeof(zero)));
    ASSERT_OK(errors[2]);
    ASSERT_OK(ph_batch_hash_files(b, paths, 2));
    ASSERT(ph_batch_get_digest(b, 0, algorithms[0], &d) == PH_ERR_REQUIRES_COLOR);
    ASSERT(!memcmp(&d, &zero, sizeof(d)));
    ASSERT_OK(ph_batch_get_digest(b, 0, PH_ALGO_PHASH, &d));
    ASSERT(!memcmp(&d, &results[2], sizeof(d)));
    ph_free(ctx);
    ph_batch_free(b);
}

static ph_batch_t *active;
static atomic_int seen[16], progress;

static int keep_running(void *state) {
    ASSERT(state == active);
    return atomic_load(&progress) < 2;
}

static void finished(size_t i, void *state) {
    ph_digest_t d;
    ASSERT(state == active);
    ASSERT(ph_batch_get_digest(active, i, PH_ALGO_AHASH, &d) ==
           ph_batch_load_status(active, i, NULL));
    ASSERT(atomic_fetch_add(&seen[i], 1) == 0);
}

static void advanced(size_t done, size_t total, void *state) {
    ASSERT(state == active && done > 0 && done <= total);
    atomic_fetch_add(&progress, 1);
}

static void failures(void) {
    ph_algorithm_t a[] = {PH_ALGO_AHASH, PH_ALGO_AHASH};
    ASSERT(ph_batch_create(NULL, a, 1) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_create(&active, NULL, 1) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_create(&active, a, SIZE_MAX) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_create(&active, a, 0) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_create(&active, a, 2) == PH_ERR_INVALID_ARGUMENT);
    a[1] = PH_ALGO_FORCE_INT32_;
    ASSERT(ph_batch_create(&active, a, 2) == PH_ERR_INVALID_ARGUMENT);
    ASSERT_OK(ph_batch_create(&active, a, 1));
    ph_batch_t *b = active;
    a[0] = PH_ALGO_BMH;
    ph_batch_column_t view;
    ASSERT(ph_batch_get_column(b, PH_ALGO_AHASH, &view, sizeof(view)) == PH_ERR_INVALID_ARGUMENT);
    ph_config_t config = {0};
    ASSERT(ph_batch_set_config(b, &config) == PH_ERR_INVALID_ARGUMENT);
    ASSERT_OK(ph_batch_set_config(b, NULL));
    ph_batch_run_options_t o;
    ASSERT(ph_batch_run_options_init(&o, 0) == PH_ERR_INVALID_ARGUMENT);
    ASSERT_OK(ph_batch_run_options_init(&o, sizeof(o)));
    o.threads = -1;
    ASSERT(ph_batch_set_options(b, &o) == PH_ERR_INVALID_ARGUMENT);
    ASSERT_OK(ph_batch_set_options(b, NULL));
    size_t bytes;
    ASSERT(ph_batch_required_bytes(b, SIZE_MAX, &bytes) == PH_ERR_INVALID_ARGUMENT);
    ASSERT_OK(ph_batch_required_bytes(b, 16, &bytes));
    ASSERT(bytes == 16 * (8 + sizeof(int) + 2 * sizeof(ph_error_t)));
    ASSERT(ph_batch_hash_files(b, NULL, 1) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_hash_buffers(NULL, NULL, 0) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_run_options_init(NULL, sizeof(o)) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_set_options(NULL, NULL) == PH_ERR_INVALID_ARGUMENT);
    o.struct_size = 0;
    ASSERT(ph_batch_set_options(b, &o) == PH_ERR_INVALID_ARGUMENT);
    ASSERT_OK(ph_batch_run_options_init(&o, sizeof(o)));
    ASSERT(ph_batch_set_config(NULL, NULL) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_required_bytes(NULL, 0, &bytes) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_required_bytes(b, 0, NULL) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_load_status(NULL, 0, NULL) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_get_digests(b, PH_ALGO_AHASH, NULL, NULL, 0) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_get_digests(NULL, PH_ALGO_AHASH, NULL, NULL, 0) == PH_ERR_INVALID_ARGUMENT);
    ASSERT_OK(ph_batch_hash_files(b, NULL, 0));
    ASSERT_OK(ph_batch_get_digests(b, PH_ALGO_AHASH, NULL, NULL, 0));
    ASSERT(ph_batch_get_column(NULL, PH_ALGO_AHASH, &view, sizeof(view)) ==
           PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_get_column(b, PH_ALGO_AHASH, NULL, sizeof(view)) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_get_column(b, PH_ALGO_AHASH, &view, 0) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_load_status(b, 0, NULL) == PH_ERR_INVALID_ARGUMENT);
    ASSERT_OK(ph_batch_get_column(b, PH_ALGO_AHASH, &view, sizeof(view)));
    ASSERT(!view.count && !view.data && !view.statuses);
    const char *paths[16] = {TEST_DATA_DIR "/does-not-exist.png", photo};
    ASSERT(ph_batch_hash_files(b, paths, SIZE_MAX) == PH_ERR_INVALID_ARGUMENT);
    o.on_item_done = finished;
    o.on_progress = advanced;
    o.should_continue = keep_running;
    o.user_data = b;
    for (int threads = 1; threads <= 4; threads *= 4) {
        atomic_store(&progress, 0);
        o.threads = threads;
        o.max_result_bytes = bytes;
        ASSERT_OK(ph_batch_set_options(b, &o));
        ASSERT(ph_batch_hash_files(b, paths, 16) == PH_ERR_CANCELLED);
        ASSERT_OK(ph_batch_get_column(b, PH_ALGO_AHASH, &view, sizeof(view)));
        int os = 0;
        ASSERT(ph_batch_load_status(b, 0, &os) == PH_ERR_IO && os != 0);
        ASSERT_OK(ph_batch_load_status(b, 1, &os));
        ASSERT(os == 0);
        ph_digest_t copies[16];
        ph_error_t statuses[16];
        ASSERT_OK(ph_batch_get_digests(b, PH_ALGO_AHASH, copies, statuses, 16));
        double scores[16];
        ph_error_t results[16];
        ASSERT_OK(ph_batch_column_compare_many(&copies[1], &view, scores, results, 16));
        for (int k = 0; k < 16; k++) {
            ASSERT(results[k] == statuses[k]);
            ASSERT(k == 1 ? scores[k] == 0 : isnan(scores[k]));
        }
        int completed = atomic_load(&progress);
        ASSERT(completed >= 2 && completed < 16);
        for (int i = 0; i < 16; i++) {
            ASSERT(atomic_exchange(&seen[i], 0) == (i < completed));
            ASSERT(statuses[i] == view.statuses[i]);
            if (i >= completed) {
                ASSERT(statuses[i] == PH_ERR_CANCELLED);
            }
            if (i != 1) {
                ASSERT(!memcmp(&copies[i], &zero, sizeof(zero)));
                ASSERT(!memcmp(view.data + 8 * i, zero.data, 8));
            }
        }
    }
    ph_digest_t d;
    ASSERT(ph_batch_get_digest(NULL, 0, PH_ALGO_AHASH, &d) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_get_digest(b, 16, PH_ALGO_AHASH, &d) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_get_digest(b, 0, PH_ALGO_AHASH, NULL) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_get_digests(b, PH_ALGO_AHASH, &d, NULL, 16) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_get_digests(b, PH_ALGO_AHASH, NULL, NULL, 16) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_get_digest(b, 0, PH_ALGO_BMH, &d) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_get_digests(b, PH_ALGO_AHASH, NULL, NULL, 1) == PH_ERR_INVALID_ARGUMENT);
    o.max_result_bytes = bytes - 1;
    o.should_continue = NULL;
    o.on_progress = NULL;
    o.on_item_done = NULL;
    ASSERT_OK(ph_batch_set_options(b, &o));
    ASSERT(ph_batch_hash_files(b, paths, 16) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_get_digest(b, 1, PH_ALGO_AHASH, &d) == PH_ERR_INVALID_ARGUMENT);
    ASSERT_OK(ph_batch_hash_files(b, NULL, 0));
    ASSERT_OK(ph_batch_hash_files(b, paths, 1));
    ph_batch_free(b);
    ph_batch_free(NULL);
}

int main(void) {
    sources();
    failures();
    return 0;
}
