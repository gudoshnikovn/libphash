#include "libphash.h"
#include "test_macros.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const ph_algorithm_t algorithms[PH_ALGORITHM_COUNT] = {
    PH_ALGO_COLOR_MOMENTS, PH_ALGO_BMH,   PH_ALGO_PHASH,      PH_ALGO_AHASH, PH_ALGO_DHASH,
    PH_ALGO_WHASH,         PH_ALGO_MHASH, PH_ALGO_COLOR_HASH, PH_ALGO_RADIAL};
static const char photo[] = TEST_DATA_DIR "/photo_complex.png";
static const ph_digest_t zero;

/* The native values are those the function of the algorithm returns for one image. */
static void native(const ph_batch_t *batch, ph_context_t *ctx) {
    ph_error_t (*const compute[])(ph_context_t *, uint64_t *) = {
        [PH_ALGO_AHASH] = ph_compute_ahash,
        [PH_ALGO_DHASH] = ph_compute_dhash,
        [PH_ALGO_PHASH] = ph_compute_phash,
        [PH_ALGO_WHASH] = ph_compute_whash,
    };
    for (size_t j = 0; j < PH_ALGORITHM_COUNT; j++) {
        ph_algorithm_t a = algorithms[j];
        uint64_t hashes[3] = {5, 5, 5}, expected;
        ph_error_t statuses[3] = {PH_ERR_IO, PH_ERR_IO, PH_ERR_IO};
        if (a > PH_ALGO_WHASH) {
            /* Whatever the digest size: BMH's is 8 bytes at some block sizes. */
            ASSERT(ph_batch_get_hashes(batch, a, hashes, statuses, 3) == PH_ERR_INVALID_ARGUMENT);
            ASSERT(hashes[0] == 5 && statuses[0] == PH_ERR_IO);
            continue;
        }
        ASSERT_OK(compute[a](ctx, &expected));
        ASSERT_OK(ph_batch_get_hashes(batch, a, hashes, statuses, 3));
        for (size_t i = 0; i < 2; i++) {
            ASSERT_OK(statuses[i]);
            ASSERT(hashes[i] == expected);
        }
        ASSERT(hashes[2] == 5 && statuses[2] == PH_ERR_IO);
    }
}

static void compare(ph_batch_t *batch, ph_context_t *ctx) {
    native(batch, ctx);
    ph_digest_t many[PH_ALGORITHM_COUNT];
    ph_error_t status[PH_ALGORITHM_COUNT];
    ASSERT_OK(ph_compute_digests(ctx, algorithms, PH_ALGORITHM_COUNT, many, status));
    for (size_t j = 0; j < PH_ALGORITHM_COUNT; j++) {
        ph_algorithm_t a = algorithms[j];
        ph_digest_t expected, all[2];
        ASSERT_OK(ph_compute_digest(ctx, a, &expected));
        ASSERT_OK(status[j]);
        ASSERT(!memcmp(&many[j], &expected, sizeof(expected)));
        ph_digest_column_t view;
        ASSERT_OK(ph_batch_get_column(batch, a, &view, sizeof(view)));
        ASSERT(view.count == 2 && view.digest_size == expected.size && view.algorithm == a &&
               view.kind == expected.kind && view.revision == expected.revision);
        for (size_t i = 0; i < 2; i++) {
            ASSERT_OK(ph_batch_get_digest(batch, i, a, &all[i]));
        }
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
        ph_digest_column_t second = view;
        second.data = packed + 1;
        ASSERT_OK(ph_digest_column_compare_many(&expected, &second, scores, results, 2));
        for (int k = 0; k < 2; k++) {
            ph_error_t err = ph_digest_compare(&expected, &other[k], &ref);
            ASSERT(results[k] == err);
            ASSERT(err == PH_SUCCESS ? scores[k] == ref : isnan(scores[k]));
        }
        /* The column as the batch gives it, against each of the others. */
        for (int k = 0; k < 2; k++) {
            ASSERT_OK(ph_digest_column_compare_many(&other[k], &view, scores, results, 2));
            ph_error_t err = ph_digest_compare(&other[k], &expected, &ref);
            for (int i = 0; i < 2; i++) {
                ASSERT(results[i] == err);
                ASSERT(err == PH_SUCCESS ? scores[i] == ref : isnan(scores[i]));
            }
        }
        for (size_t i = 0; i < 2; i++) {
            ASSERT_OK(view.statuses[i]);
            ASSERT_OK(ph_batch_load_status(batch, i, NULL));
            ASSERT(!memcmp(&all[i], &expected, sizeof(expected)));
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
    ASSERT(ph_compute_digests(ctx, algorithms, 1, &d, &status) == PH_ERR_EMPTY_IMAGE);
    ASSERT(ph_compute_digests(ctx, NULL, 1, &d, &status) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_compute_digests(NULL, algorithms, 1, &d, &status) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_compute_digests(ctx, algorithms, 0, &d, &status) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_compute_digests(ctx, algorithms, 1, NULL, &status) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_compute_digests(ctx, algorithms, 1, &d, NULL) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_compute_digests(ctx, algorithms, SIZE_MAX, &d, &status) == PH_ERR_INVALID_ARGUMENT);
    const char *paths[] = {photo, photo};
    size_t len;
    uint8_t *encoded = ph_test_read_file(photo, &len);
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
    /* BMH digests of 1, 37, 128 and 8 bytes. */
    static const int block_sizes[] = {2, 17, 32, 8};
    for (int threads = 0; threads <= 3; threads++) {
        o.threads = threads;
        ASSERT_OK(ph_batch_set_options(b, &o));
        config.block_size = block_sizes[threads];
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
    /* A row stride one byte short of a row fails like a single load does. */
    ph_pixel_layout_t tight = layout;
    tight.row_stride = 48 * 3 - 1;
    ph_batch_pixels_t overlap[] = {pixels[0], {rgb, 48, 48, &tight}};
    ASSERT_OK(ph_batch_hash_pixels(b, overlap, 2));
    ASSERT_OK(ph_batch_load_status(b, 0, NULL));
    ASSERT(ph_batch_load_status(b, 1, NULL) == PH_ERR_INVALID_ARGUMENT);
    /* Distinct inputs on either side of a bad view keep their original indices. */
    ph_batch_pixels_t mixed[] = {pixels[0], {0}, {rgb + 3, 47, 48, &layout}};
    ph_digest_t copies[3], neighbors[2];
    ASSERT_OK(ph_compute_digest(ctx, PH_ALGO_PHASH, &neighbors[0]));
    ASSERT_OK(ph_load_from_pixels_ex(ctx, rgb + 3, 47, 48, &layout));
    ASSERT_OK(ph_compute_digest(ctx, PH_ALGO_PHASH, &neighbors[1]));
    /* One thread takes all three through one context. */
    for (o.threads = 1; o.threads <= 3; o.threads += 2) {
        ASSERT_OK(ph_batch_set_options(b, &o));
        ASSERT_OK(ph_batch_hash_pixels(b, mixed, 3));
        ASSERT_OK(ph_batch_get_digest(b, 0, PH_ALGO_PHASH, &copies[0]));
        ASSERT(ph_batch_get_digest(b, 1, PH_ALGO_PHASH, &copies[1]) == PH_ERR_INVALID_ARGUMENT);
        ASSERT_OK(ph_batch_get_digest(b, 2, PH_ALGO_PHASH, &copies[2]));
        ASSERT(!memcmp(&copies[0], &neighbors[0], sizeof(d)));
        ASSERT(!memcmp(&copies[1], &zero, sizeof(zero)));
        ASSERT(!memcmp(&copies[2], &neighbors[1], sizeof(d)));
    }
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
    ASSERT_OK(ph_compute_digests(ctx, algorithms, 3, results, errors));
    ASSERT(errors[0] == PH_ERR_REQUIRES_COLOR && !memcmp(&results[0], &zero, sizeof(zero)));
    ASSERT_OK(errors[2]);
    ASSERT_OK(ph_batch_hash_files(b, paths, 2));
    ASSERT(ph_batch_get_digest(b, 0, algorithms[0], &d) == PH_ERR_REQUIRES_COLOR);
    ASSERT(!memcmp(&d, &zero, sizeof(d)));
    ASSERT_OK(ph_batch_get_digest(b, 0, PH_ALGO_PHASH, &d));
    ASSERT(!memcmp(&d, &results[2], sizeof(d)));
    free(encoded);
    ph_free(ctx);
    ph_batch_free(b);
}

enum {
    MANY = 300,
};

/* Every item of a long batch is its own image: its digests are those of a fresh context, and
 * a failed item has the status and the OS error of a single load. */
static void many_items(void) {
    static uint8_t rgb[MANY + 40 * 40 * 3];
    static ph_batch_pixels_t pixels[MANY];
    static ph_digest_t expected[MANY][PH_ALGORITHM_COUNT];
    static ph_error_t status[MANY];
    ph_test_rng_t rng = ph_test_rng(1);
    for (size_t i = 0; i < sizeof(rgb); i++) {
        rgb[i] = ph_test_rng_byte(&rng);
    }
    ph_pixel_layout_t layout;
    ASSERT_OK(ph_pixel_layout_init(&layout, sizeof(layout)));
    ph_config_t config;
    ASSERT_OK(ph_config_init(&config, sizeof(config)));
    config.mhash_size = 64; /* the default costs milliseconds an image */
    for (size_t i = 0; i < MANY; i++) {
        pixels[i] = (ph_batch_pixels_t){i % 7 == 6 ? NULL : rgb + i, 1 + (int)(i % 40),
                                        40 - (int)(i % 37), &layout};
        for (size_t j = 0; j < PH_ALGORITHM_COUNT; j++) {
            ph_context_t *ctx = NULL;
            ASSERT_OK(ph_create(&ctx));
            ASSERT_OK(ph_context_set_config(ctx, &config));
            status[i] = ph_load_from_pixels_ex(ctx, pixels[i].data, pixels[i].width,
                                               pixels[i].height, &layout);
            if (status[i] == PH_SUCCESS) {
                ASSERT_OK(ph_compute_digest(ctx, algorithms[j], &expected[i][j]));
            }
            ph_free(ctx);
        }
    }
    static const char *const kinds[] = {TEST_DATA_DIR "/png/rgb8.png",
                                        TEST_DATA_DIR "/does-not-exist.png", TEST_DATA_DIR};
    const char *paths[MANY];
    ph_error_t file_status[3];
    int file_error[3];
    for (size_t k = 0; k < 3; k++) {
        ph_context_t *ctx = NULL;
        ASSERT_OK(ph_create(&ctx));
        file_status[k] = ph_load_from_file(ctx, kinds[k]);
        file_error[k] = ph_get_last_os_error(ctx);
        ph_free(ctx);
    }
    ASSERT(file_status[0] == PH_SUCCESS && file_error[0] == 0);
    ASSERT(file_status[1] == PH_ERR_IO && file_error[1] != 0);
    ASSERT(file_status[2] == PH_ERR_IO);
    for (size_t i = 0; i < MANY; i++) {
        paths[i] = kinds[(i * i + i / 5) % 3];
    }

    ph_batch_t *b = NULL;
    ASSERT_OK(ph_batch_create(&b, algorithms, PH_ALGORITHM_COUNT));
    ASSERT_OK(ph_batch_set_config(b, &config));
    ph_batch_run_options_t o;
    ASSERT_OK(ph_batch_run_options_init(&o, sizeof(o)));
    for (o.threads = 1; o.threads <= 4; o.threads += 3) {
        ASSERT_OK(ph_batch_set_options(b, &o));
        ASSERT_OK(ph_batch_hash_pixels(b, pixels, MANY));
        for (size_t i = 0; i < MANY; i++) {
            ASSERT(ph_batch_load_status(b, i, NULL) == status[i]);
            for (size_t j = 0; j < PH_ALGORITHM_COUNT; j++) {
                ph_digest_t d;
                ASSERT(ph_batch_get_digest(b, i, algorithms[j], &d) == status[i]);
                ASSERT_MSG(!memcmp(&d, &expected[i][j], sizeof(d)), "%d threads, item %zu, %s",
                           o.threads, i, ph_algorithm_name(algorithms[j]));
            }
        }
        ASSERT_OK(ph_batch_hash_files(b, paths, MANY));
        for (size_t i = 0; i < MANY; i++) {
            size_t k = (i * i + i / 5) % 3;
            int os = -1;
            ASSERT_MSG(ph_batch_load_status(b, i, &os) == file_status[k] && os == file_error[k],
                       "%d threads, item %zu: OS error %d", o.threads, i, os);
        }
    }
    ph_batch_free(b);
}

static int refuse(void *state) {
    (void)state;
    return 0;
}

/* A refused setting keeps the one before it, and NULL brings the defaults back. */
static void settings(void) {
    const ph_algorithm_t bmh = PH_ALGO_BMH;
    const uint8_t rgb[2 * 2 * 3] = {0};
    ph_pixel_layout_t layout;
    ASSERT_OK(ph_pixel_layout_init(&layout, sizeof(layout)));
    const ph_batch_pixels_t item = {rgb, 2, 2, &layout};
    ph_batch_t *b = NULL;
    ASSERT_OK(ph_batch_create(&b, &bmh, 1));
    ph_digest_t d;

    ph_batch_run_options_t o;
    ASSERT_OK(ph_batch_run_options_init(&o, sizeof(o)));
    o.should_continue = refuse;
    ASSERT_OK(ph_batch_set_options(b, &o));
    ASSERT(ph_batch_hash_pixels(b, &item, 1) == PH_ERR_CANCELLED);
    o.should_continue = NULL;
    o.threads = -1;
    ASSERT(ph_batch_set_options(b, &o) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_hash_pixels(b, &item, 1) == PH_ERR_CANCELLED);
    ASSERT_OK(ph_batch_set_options(b, NULL));
    ASSERT_OK(ph_batch_hash_pixels(b, &item, 1));

    ph_config_t config;
    ASSERT_OK(ph_config_init(&config, sizeof(config)));
    config.block_size = 8;
    ASSERT_OK(ph_batch_set_config(b, &config));
    config.block_size = 33;
    ASSERT(ph_batch_set_config(b, &config) == PH_ERR_INVALID_ARGUMENT);
    ASSERT_OK(ph_batch_hash_pixels(b, &item, 1));
    ASSERT_OK(ph_batch_get_digest(b, 0, bmh, &d));
    ASSERT_INT_EQ(8, d.size);
    ASSERT_OK(ph_batch_set_config(b, NULL));
    ASSERT_OK(ph_batch_hash_pixels(b, &item, 1));
    ASSERT_OK(ph_batch_get_digest(b, 0, bmh, &d));
    ASSERT_INT_EQ(32, d.size);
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
    ph_digest_column_t view;
    ASSERT(ph_batch_get_column(b, PH_ALGO_AHASH, &view, sizeof(view)) == PH_ERR_INVALID_ARGUMENT);
    uint64_t hashes[16] = {3};
    ph_error_t hash_status[16] = {PH_ERR_IO};
    ASSERT(ph_batch_get_hashes(b, PH_ALGO_AHASH, hashes, hash_status, 16) ==
           PH_ERR_INVALID_ARGUMENT);
    ph_config_t config = {0};
    ASSERT(ph_batch_set_config(b, &config) == PH_ERR_INVALID_ARGUMENT);
    ASSERT_OK(ph_batch_set_config(b, NULL));
    ph_batch_run_options_t o;
    ASSERT(ph_batch_run_options_init(&o, sizeof(o) - 1) == PH_ERR_INVALID_ARGUMENT);
    ASSERT_OK(ph_batch_run_options_init(&o, sizeof(o)));

    /* A caller with a newer header. */
    struct {
        ph_batch_run_options_t options;
        size_t extra;
    } future = {.extra = 42};

    ASSERT_OK(ph_batch_run_options_init(&future.options, sizeof(future)));
    ASSERT(future.options.struct_size == sizeof(future) && future.extra == 0);
    ASSERT_OK(ph_batch_set_options(b, &future.options));
    future.extra = 1;
    ASSERT(ph_batch_set_options(b, &future.options) == PH_ERR_INVALID_ARGUMENT);

    struct {
        ph_digest_column_t column;
        size_t extra;
    } wide = {.extra = 42};

    ASSERT_OK(ph_batch_hash_files(b, NULL, 0));
    ASSERT_OK(ph_batch_get_column(b, PH_ALGO_AHASH, &wide.column, sizeof(wide)));
    ASSERT(wide.column.struct_size == sizeof(wide) && wide.extra == 0);
    ASSERT_OK(ph_digest_column_compare_many(NULL, &wide.column, NULL, NULL, 0));
    ASSERT_OK(ph_batch_set_config(b, NULL));
    o.threads = -1;
    ASSERT(ph_batch_set_options(b, &o) == PH_ERR_INVALID_ARGUMENT);
    ASSERT_OK(ph_batch_set_options(b, NULL));
    ASSERT(ph_batch_hash_files(b, NULL, 1) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_hash_buffers(NULL, NULL, 0) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_run_options_init(NULL, sizeof(o)) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_set_options(NULL, NULL) == PH_ERR_INVALID_ARGUMENT);
    o.struct_size = sizeof(o) - 1;
    ASSERT(ph_batch_set_options(b, &o) == PH_ERR_INVALID_ARGUMENT);
    ASSERT_OK(ph_batch_run_options_init(&o, sizeof(o)));
    ASSERT(ph_batch_set_config(NULL, NULL) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_load_status(NULL, 0, NULL) == PH_ERR_INVALID_ARGUMENT);
    ASSERT_OK(ph_batch_hash_files(b, NULL, 0));
    ASSERT(ph_batch_get_column(NULL, PH_ALGO_AHASH, &view, sizeof(view)) ==
           PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_get_column(b, PH_ALGO_AHASH, NULL, sizeof(view)) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_get_column(b, PH_ALGO_AHASH, &view, sizeof(view) - 1) ==
           PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_load_status(b, 0, NULL) == PH_ERR_INVALID_ARGUMENT);
    ASSERT_OK(ph_batch_get_column(b, PH_ALGO_AHASH, &view, sizeof(view)));
    ASSERT(!view.count && !view.data && !view.statuses);
    ASSERT_OK(ph_batch_get_hashes(b, PH_ALGO_AHASH, NULL, NULL, 0));
    ASSERT(ph_batch_get_hashes(b, PH_ALGO_DHASH, NULL, NULL, 0) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_get_hashes(NULL, PH_ALGO_AHASH, NULL, NULL, 0) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(hashes[0] == 3 && hash_status[0] == PH_ERR_IO);
    const char *paths[16] = {TEST_DATA_DIR "/does-not-exist.png", photo};
    ASSERT(ph_batch_hash_files(b, paths, SIZE_MAX) == PH_ERR_INVALID_ARGUMENT);
    /* The path array fits the address space here, the results do not. */
    ASSERT(ph_batch_hash_files(b, paths, SIZE_MAX / sizeof(*paths)) == PH_ERR_INVALID_ARGUMENT);
    o.on_item_done = finished;
    o.on_progress = advanced;
    o.should_continue = keep_running;
    o.user_data = b;
    for (int threads = 1; threads <= 4; threads *= 4) {
        atomic_store(&progress, 0);
        o.threads = threads;
        ASSERT_OK(ph_batch_set_options(b, &o));
        ASSERT(ph_batch_hash_files(b, paths, 16) == PH_ERR_CANCELLED);
        ASSERT_OK(ph_batch_get_column(b, PH_ALGO_AHASH, &view, sizeof(view)));
        int os = 0;
        ASSERT(ph_batch_load_status(b, 0, &os) == PH_ERR_IO && os != 0);
        ASSERT_OK(ph_batch_load_status(b, 1, &os));
        ASSERT(os == 0);
        ph_digest_t copies[16];
        ph_error_t statuses[16];
        for (size_t i = 0; i < 16; i++) {
            statuses[i] = ph_batch_get_digest(b, i, PH_ALGO_AHASH, &copies[i]);
        }
        double scores[16];
        ph_error_t results[16];
        ASSERT_OK(ph_digest_column_compare_many(&copies[1], &view, scores, results, 16));
        for (int k = 0; k < 16; k++) {
            ASSERT(results[k] == statuses[k]);
            ASSERT(k == 1 ? scores[k] == 0 : isnan(scores[k]));
        }
        ASSERT_OK(ph_batch_get_hashes(b, PH_ALGO_AHASH, hashes, hash_status, 16));
        for (int k = 0; k < 16; k++) {
            uint64_t value = 0;
            for (int byte = 0; byte < 8; byte++) {
                value = value << 8 | copies[k].data[byte];
            }
            ASSERT(hash_status[k] == statuses[k] && hashes[k] == value);
            ASSERT(k == 1 || hashes[k] == 0);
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
    /* A digest the batch does not have reads as zero. */
    ph_digest_t d;
    for (int bad = 0; bad < 3; bad++) {
        memset(&d, 0xFF, sizeof(d));
        ASSERT(ph_batch_get_digest(bad == 0 ? NULL : b, bad == 1 ? 16 : 0,
                                   bad == 2 ? PH_ALGO_BMH : PH_ALGO_AHASH,
                                   &d) == PH_ERR_INVALID_ARGUMENT);
        ASSERT(!memcmp(&d, &zero, sizeof(d)));
    }
    ASSERT(ph_batch_get_digest(b, 0, PH_ALGO_AHASH, NULL) == PH_ERR_INVALID_ARGUMENT);
    hashes[0] = 3;
    hash_status[0] = PH_ERR_REQUIRES_COLOR;
    ASSERT(ph_batch_get_hashes(b, PH_ALGO_AHASH, hashes, hash_status, 15) ==
           PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_get_hashes(b, PH_ALGO_AHASH, NULL, hash_status, 16) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_get_hashes(b, PH_ALGO_AHASH, hashes, NULL, 16) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_get_hashes(b, PH_ALGO_DHASH, hashes, hash_status, 16) ==
           PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_get_hashes(b, PH_ALGO_FORCE_INT32_, hashes, hash_status, 16) ==
           PH_ERR_INVALID_ARGUMENT);
    ASSERT(hashes[0] == 3 && hash_status[0] == PH_ERR_REQUIRES_COLOR);
    o.should_continue = NULL;
    o.on_progress = NULL;
    o.on_item_done = NULL;
    ASSERT_OK(ph_batch_set_options(b, &o));
    /* A refused run discards the previous results. */
    ASSERT_OK(ph_batch_get_digest(b, 1, PH_ALGO_AHASH, &d));
    ASSERT(ph_batch_hash_files(b, NULL, 1) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_get_digest(b, 1, PH_ALGO_AHASH, &d) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_get_hashes(b, PH_ALGO_AHASH, hashes, hash_status, 16) ==
           PH_ERR_INVALID_ARGUMENT);
    ASSERT_OK(ph_batch_hash_files(b, NULL, 0));
    ASSERT_OK(ph_batch_hash_files(b, paths, 1));
    ph_batch_free(b);
    ph_batch_free(NULL);
}

int main(void) {
    sources();
    many_items();
    settings();
    failures();
    return 0;
}
