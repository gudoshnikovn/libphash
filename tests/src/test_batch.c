#include "libphash.h"
#include "test_macros.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Not an error code: set before a batch call so that a status the batch never wrote
 * stands out. */
#define STATUS_UNWRITTEN ((ph_error_t)0x5EED)

/* Every combination of the PH_HASH_FLAGS_COUNT ph_hash_flags_t bits, including the empty and
 * full sets. */
#define ALL_FLAGS_MASK (PH_HASH_AHASH | PH_HASH_DHASH | PH_HASH_PHASH | PH_HASH_WHASH)

static void reference_multi(const char *path, uint32_t flags, uint64_t out[PH_HASH_FLAGS_COUNT]) {
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    ASSERT_OK(ph_load_from_file(ctx, path));
    ASSERT_OK(ph_compute_multi(ctx, flags, out));
    ph_free(ctx);
}

/* ph_hash_files must match ph_compute_multi() bit-for-bit for every non-empty flag
 * combination, regardless of how many worker threads are requested. */
static void test_hash_files_matches_compute_multi() {
    const char *paths[] = {
        TEST_DATA_DIR "/photo.jpeg",
        TEST_DATA_DIR "/photo_complex.png",
        TEST_DATA_DIR "/photo_copy.jpeg",
        TEST_DATA_DIR "/photo_rotated_90.jpeg",
    };
    const size_t n = sizeof(paths) / sizeof(paths[0]);
    int thread_counts[] = {1, 0, 4};

    for (uint32_t flags = 1; flags <= ALL_FLAGS_MASK; flags++) {
        if (flags & ~(uint32_t)ALL_FLAGS_MASK) {
            continue;
        }
        int nset = PH_TEST_POPCOUNT(flags);

        for (size_t tc = 0; tc < sizeof(thread_counts) / sizeof(thread_counts[0]); tc++) {
            ph_batch_item_t items[4];
            for (size_t i = 0; i < n; i++) {
                items[i].path = paths[i];
                items[i].status = STATUS_UNWRITTEN;
                memset(items[i].hashes, 0xFF, sizeof(items[i].hashes));
            }

            ASSERT_OK(ph_hash_files(items, n, flags, thread_counts[tc]));

            for (size_t i = 0; i < n; i++) {
                ASSERT_INT_EQ(PH_SUCCESS, items[i].status);
                uint64_t expected[PH_HASH_FLAGS_COUNT] = {0};
                reference_multi(paths[i], flags, expected);
                for (int k = 0; k < nset; k++) {
                    if (items[i].hashes[k] != expected[k]) {
                        fprintf(stderr,
                                "[FAIL] test_hash_files_matches_compute_multi: flags=0x%x "
                                "threads=%d path=%s slot=%d expected=%llu got=%llu\n",
                                flags, thread_counts[tc], paths[i], k,
                                (unsigned long long)expected[k],
                                (unsigned long long)items[i].hashes[k]);
                        exit(1);
                    }
                }
                for (int k = nset; k < PH_BATCH_HASHES_CAPACITY; k++) {
                    ASSERT(items[i].hashes[k] == 0);
                }
            }
        }
    }

    PASS("test_hash_files_matches_compute_multi");
}

/* A bad item (missing file) records its own error in `status` and must not stop the
 * rest of the batch from being hashed successfully. */
static void test_hash_files_partial_failure() {
    ph_batch_item_t items[3] = {
        {.path = TEST_DATA_DIR "/photo.jpeg"},
        {.path = TEST_DATA_DIR "/does_not_exist.jpeg"},
        {.path = TEST_DATA_DIR "/photo_complex.png"},
    };

    ASSERT_OK(ph_hash_files(items, 3, PH_HASH_DHASH, 0));

    ASSERT_INT_EQ(PH_SUCCESS, items[0].status);
    ASSERT(items[1].status != PH_SUCCESS);
    ASSERT_INT_EQ(PH_SUCCESS, items[2].status);

    uint64_t expected0[PH_HASH_FLAGS_COUNT] = {0};
    uint64_t expected2[PH_HASH_FLAGS_COUNT] = {0};
    reference_multi(TEST_DATA_DIR "/photo.jpeg", PH_HASH_DHASH, expected0);
    reference_multi(TEST_DATA_DIR "/photo_complex.png", PH_HASH_DHASH, expected2);
    ASSERT_UINT64_EQ(expected0[0], items[0].hashes[0]);
    ASSERT_UINT64_EQ(expected2[0], items[2].hashes[0]);

    PASS("test_hash_files_partial_failure");
}

static void test_hash_buffers_matches_files() {
    const char *path = TEST_DATA_DIR "/photo.jpeg";
    FILE *f = fopen(path, "rb");
    ASSERT_PTR_NOT_NULL(f);
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    ASSERT(size > 0);

    uint8_t *buf = malloc((size_t)size);
    ASSERT_PTR_NOT_NULL(buf);
    ASSERT_INT_EQ((int)size, (int)fread(buf, 1, (size_t)size, f));
    fclose(f);

    uint32_t flags = PH_HASH_AHASH | PH_HASH_PHASH;
    ph_batch_buffer_item_t items[1] = {
        {.buffer = buf, .length = (size_t)size},
    };

    ASSERT_OK(ph_hash_buffers(items, 1, flags, 0));
    ASSERT_INT_EQ(PH_SUCCESS, items[0].status);

    uint64_t expected[PH_HASH_FLAGS_COUNT] = {0};
    reference_multi(path, flags, expected);
    ASSERT_UINT64_EQ(expected[0], items[0].hashes[0]);
    ASSERT_UINT64_EQ(expected[1], items[0].hashes[1]);

    free(buf);
    PASS("test_hash_buffers_matches_files");
}

static void test_batch_invalid_args() {
    ph_batch_item_t items[1] = {{.path = TEST_DATA_DIR "/photo.jpeg"}};

    /* n == 0 is a no-op success regardless of items. */
    ASSERT_OK(ph_hash_files(NULL, 0, PH_HASH_AHASH, 0));

    /* NULL items with n > 0. */
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_hash_files(NULL, 1, PH_HASH_AHASH, 0));

    /* Multiple flags are allowed; only an empty or unknown mask is rejected. */
    ASSERT_OK(ph_hash_files(items, 1, PH_HASH_AHASH | PH_HASH_DHASH, 0));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_hash_files(items, 1, 0, 0));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_hash_files(items, 1, 1u << 31, 0));

    /* Negative thread count. */
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_hash_files(items, 1, PH_HASH_AHASH, -1));

    /* Item with a NULL path is reported per-item, not as a hard failure. */
    ph_batch_item_t null_item[1] = {{.path = NULL}};
    ASSERT_OK(ph_hash_files(null_item, 1, PH_HASH_AHASH, 0));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, null_item[0].status);

    PASS("test_batch_invalid_args");
}

/* Argument validation must run *before* the `n == 0` shortcut: an empty batch is not a
 * licence to swallow a malformed call. `flags` and `threads` are validated unconditionally;
 * `items == NULL` is only an error when there is something to dereference (`n > 0`). */
static void test_batch_validation_precedes_empty_shortcut() {
    ph_batch_item_t items[1] = {{.path = TEST_DATA_DIR "/photo.jpeg"}};
    ph_batch_buffer_item_t bitems[1] = {{.buffer = (const uint8_t *)"x", .length = 1}};

    /* Every argument is junk and n == 0. */
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_hash_files(NULL, 0, 0, -5));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_hash_buffers(NULL, 0, 0, -5));

    /* Negative thread count is rejected for any n, including 0. */
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_hash_files(items, 0, PH_HASH_AHASH, -1));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_hash_files(NULL, 0, PH_HASH_AHASH, -1));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_hash_buffers(bitems, 0, PH_HASH_AHASH, -1));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_hash_buffers(NULL, 0, PH_HASH_AHASH, -1));

    /* Empty and unknown-bit flag masks are rejected for any n, including 0. */
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_hash_files(items, 0, 0, 0));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_hash_files(items, 0, 1u << 31, 0));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_hash_files(items, 0, PH_HASH_AHASH | (1u << 6), 0));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_hash_buffers(bitems, 0, 0, 0));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_hash_buffers(bitems, 0, 1u << 31, 0));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT,
                  ph_hash_buffers(bitems, 0, PH_HASH_AHASH | (1u << 6), 0));

    /* n == 0 with valid arguments stays a no-op success, with or without an array. */
    ASSERT_OK(ph_hash_files(items, 0, PH_HASH_AHASH, 0));
    ASSERT_OK(ph_hash_files(NULL, 0, PH_HASH_AHASH, 0));
    ASSERT_OK(ph_hash_files(NULL, 0, ALL_FLAGS_MASK, 4));
    ASSERT_OK(ph_hash_buffers(bitems, 0, PH_HASH_AHASH, 0));
    ASSERT_OK(ph_hash_buffers(NULL, 0, PH_HASH_AHASH, 0));
    ASSERT_OK(ph_hash_buffers(NULL, 0, ALL_FLAGS_MASK, 4));

    /* A rejected call must not have touched the array. */
    ASSERT_PTR_NOT_NULL((void *)items[0].path);

    PASS("test_batch_validation_precedes_empty_shortcut");
}

/* ph_hash_buffers() must reject the same malformed calls as ph_hash_files() with n > 0. */
static void test_hash_buffers_invalid_args() {
    ph_batch_buffer_item_t items[1] = {{.buffer = (const uint8_t *)"x", .length = 1}};

    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_hash_buffers(NULL, 1, PH_HASH_AHASH, 0));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_hash_buffers(items, 1, 0, 0));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_hash_buffers(items, 1, 1u << 31, 0));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_hash_buffers(items, 1, PH_HASH_AHASH, -1));

    /* An item with a NULL/empty buffer is a per-item failure, not a hard one. */
    ph_batch_buffer_item_t bad[2] = {
        {.buffer = NULL, .length = 4},
        {.buffer = (const uint8_t *)"garbage", .length = 0},
    };
    ASSERT_OK(ph_hash_buffers(bad, 2, PH_HASH_AHASH, 0));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, bad[0].status);
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, bad[1].status);

    PASS("test_hash_buffers_invalid_args");
}

static uint8_t *read_whole_file(const char *path, size_t *out_size) {
    FILE *f = fopen(path, "rb");
    ASSERT_PTR_NOT_NULL(f);
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    ASSERT(size > 0);
    uint8_t *buf = malloc((size_t)size);
    ASSERT_PTR_NOT_NULL(buf);
    ASSERT(fread(buf, 1, (size_t)size, f) == (size_t)size);
    fclose(f);
    *out_size = (size_t)size;
    return buf;
}

/* The buffer counterpart of test_hash_files_partial_failure(): the per-item failure path,
 * the one the batch is supposed to survive, taken with real broken input.
 *
 * The malformed entries are deliberately of different kinds, because the contract is that
 * every one of them lands in `status` and none of them reaches the return value: a NULL
 * pointer and a zero length (rejected before any decoder sees them), bytes of no
 * recognizable format, and a truncated PNG (recognized, then undecodable). The valid
 * items around them must still come out bit-identical to a single-image hash of the same
 * bytes -- a batch that gives up quietly on a neighbour's failure is the defect this
 * guards. */
static void test_hash_buffers_partial_failure() {
    size_t png_size = 0, jpeg_size = 0;
    uint8_t *png = read_whole_file(TEST_DATA_DIR "/photo_complex.png", &png_size);
    uint8_t *jpeg = read_whole_file(TEST_DATA_DIR "/photo.jpeg", &jpeg_size);
    ASSERT(png_size > 64);

    const uint8_t junk[] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
                            0x88, 0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF};
    const uint32_t flags = PH_HASH_AHASH | PH_HASH_DHASH;
    int thread_counts[] = {1, 0, 4};

    for (size_t tc = 0; tc < sizeof(thread_counts) / sizeof(thread_counts[0]); tc++) {
        ph_batch_buffer_item_t items[6] = {
            {.buffer = jpeg, .length = jpeg_size},
            {.buffer = NULL, .length = jpeg_size},
            {.buffer = junk, .length = sizeof(junk)},
            {.buffer = png, .length = 40}, /* valid PNG signature, truncated body */
            {.buffer = png, .length = 0},
            {.buffer = png, .length = png_size},
        };
        for (size_t i = 0; i < 6; i++) {
            items[i].status = STATUS_UNWRITTEN; /* must be overwritten by every item */
        }

        /* The batch itself was worked on, so the return value is success whatever
         * happened to the individual images. */
        ASSERT_OK(ph_hash_buffers(items, 6, flags, thread_counts[tc]));

        ASSERT_INT_EQ(PH_SUCCESS, items[0].status);
        ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, items[1].status);
        ASSERT_INT_EQ(PH_ERR_UNSUPPORTED_FORMAT, items[2].status);
        ASSERT_INT_EQ(PH_ERR_CORRUPT_DATA, items[3].status);
        ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, items[4].status);
        ASSERT_INT_EQ(PH_SUCCESS, items[5].status);

        /* Neighbouring failures must not have disturbed the good results. */
        uint64_t expect_jpeg[PH_HASH_FLAGS_COUNT] = {0};
        uint64_t expect_png[PH_HASH_FLAGS_COUNT] = {0};
        reference_multi(TEST_DATA_DIR "/photo.jpeg", flags, expect_jpeg);
        reference_multi(TEST_DATA_DIR "/photo_complex.png", flags, expect_png);
        ASSERT_UINT64_EQ(expect_jpeg[0], items[0].hashes[0]);
        ASSERT_UINT64_EQ(expect_jpeg[1], items[0].hashes[1]);
        ASSERT_UINT64_EQ(expect_png[0], items[5].hashes[0]);
        ASSERT_UINT64_EQ(expect_png[1], items[5].hashes[1]);
    }

    free(png);
    free(jpeg);
    PASS("test_hash_buffers_partial_failure");
}

/* A batch in which nothing is decodable is still a batch that ran: every item reports its
 * own failure and the call succeeds. Reporting a hard failure here would make "the batch
 * could not be started" indistinguishable from "none of your images were any good". */
static void test_batch_all_items_failing_is_not_a_hard_failure() {
    const uint8_t junk[] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77};

    ph_batch_buffer_item_t bufs[3] = {
        {.buffer = junk, .length = sizeof(junk)},
        {.buffer = NULL, .length = 4},
        {.buffer = junk, .length = 0},
    };
    ASSERT_OK(ph_hash_buffers(bufs, 3, PH_HASH_AHASH, 0));
    for (size_t i = 0; i < 3; i++) {
        ASSERT(bufs[i].status != PH_SUCCESS);
    }

    ph_batch_item_t files[2] = {
        {.path = TEST_DATA_DIR "/does_not_exist.jpeg"},
        {.path = NULL},
    };
    ASSERT_OK(ph_hash_files(files, 2, PH_HASH_AHASH, 0));
    ASSERT_INT_EQ(PH_ERR_IO, files[0].status);
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, files[1].status);

    PASS("test_batch_all_items_failing_is_not_a_hard_failure");
}

/* The per-item status codes are the same ones the single-image entry points return for
 * the same input: a batch is a convenience wrapper, not a second error vocabulary. */
static void test_batch_item_status_matches_single_call() {
    struct {
        const char *path;
        ph_error_t expected;
    } cases[] = {
        {TEST_DATA_DIR "/photo.jpeg", PH_SUCCESS},
        {TEST_DATA_DIR "/does_not_exist.jpeg", PH_ERR_IO},
        {TEST_DATA_DIR "/corrupted.jpg", PH_ERR_CORRUPT_DATA},
        {TEST_DATA_DIR, PH_ERR_IO}, /* a directory is not an image source */
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        ph_context_t *ctx = NULL;
        ASSERT_OK(ph_create(&ctx));
        ph_error_t single = ph_load_from_file(ctx, cases[i].path);
        ph_free(ctx);

        ph_batch_item_t item[1] = {{.path = cases[i].path}};
        ASSERT_OK(ph_hash_files(item, 1, PH_HASH_AHASH, 1));

        ASSERT_INT_EQ(cases[i].expected, single);
        ASSERT_INT_EQ(single, item[0].status);
    }

    PASS("test_batch_item_status_matches_single_call");
}

/* --- ph_hash_files_ex() / ph_hash_buffers_ex() --- */

/* The documented difference, pinned: a configured context and the plain batch give
 * different hashes for the same file, because the plain batch ignores the configuration.
 * With that context as the template, the _ex batch gives the configured context's hashes
 * exactly -- sequentially and across threads, for files and for buffers. */
static void test_batch_ex_applies_the_template_configuration() {
    const char *path = TEST_DATA_DIR "/photo_complex.png";
    const uint32_t flags = PH_HASH_AHASH | PH_HASH_PHASH;

    ph_context_t *config = NULL;
    ASSERT_OK(ph_create(&config));
    ASSERT_OK(ph_context_set_gray_weights(config, 100, 10, 18));
    ASSERT_OK(ph_context_set_phash_params(config, 16, 6));
    uint64_t configured[PH_HASH_FLAGS_COUNT] = {0};
    ASSERT_OK(ph_load_from_file(config, path));
    ASSERT_OK(ph_compute_multi(config, flags, configured));

    uint64_t defaults[PH_HASH_FLAGS_COUNT] = {0};
    reference_multi(path, flags, defaults);
    ASSERT(configured[0] != defaults[0]); /* otherwise the test proves nothing */

    ph_batch_item_t plain[1] = {{.path = path}};
    ASSERT_OK(ph_hash_files(plain, 1, flags, 1));
    ASSERT(plain[0].hashes[0] == defaults[0] && plain[0].hashes[1] == defaults[1]);

    size_t len = 0;
    uint8_t *bytes = read_whole_file(path, &len);
    const int thread_counts[] = {1, 3};
    for (size_t t = 0; t < 2; t++) {
        ph_batch_options_t options;
        ASSERT_OK(ph_batch_options_init(&options));
        options.config = config;
        options.threads = thread_counts[t];

        ph_batch_item_t items[3] = {{.path = path}, {.path = path}, {.path = path}};
        ASSERT_OK(ph_hash_files_ex(items, 3, flags, &options));
        ph_batch_buffer_item_t bitems[3] = {
            {.buffer = bytes, .length = len},
            {.buffer = bytes, .length = len},
            {.buffer = bytes, .length = len},
        };
        ASSERT_OK(ph_hash_buffers_ex(bitems, 3, flags, &options));
        for (int i = 0; i < 3; i++) {
            ASSERT_INT_EQ(PH_SUCCESS, items[i].status);
            ASSERT_INT_EQ(PH_SUCCESS, bitems[i].status);
            ASSERT(items[i].hashes[0] == configured[0] && items[i].hashes[1] == configured[1]);
            ASSERT(bitems[i].hashes[0] == configured[0] && bitems[i].hashes[1] == configured[1]);
        }
    }

    /* The template is only read: its own image and configuration are as they were. */
    uint64_t again[PH_HASH_FLAGS_COUNT] = {0};
    ASSERT_OK(ph_compute_multi(config, flags, again));
    ASSERT(again[0] == configured[0] && again[1] == configured[1]);

    free(bytes);
    ph_free(config);
    PASS("test_batch_ex_applies_the_template_configuration");
}

/* max_pixels is the setting whose silent loss matters most: it is the guard against
 * decompression bombs. From the template it must reach every worker. */
static void test_batch_ex_honours_the_template_max_pixels() {
    ph_context_t *config = NULL;
    ASSERT_OK(ph_create(&config));
    ASSERT_OK(ph_context_set_max_pixels(config, 64));

    ph_batch_options_t options;
    ASSERT_OK(ph_batch_options_init(&options));
    options.config = config;
    const int thread_counts[] = {1, 4};
    for (size_t t = 0; t < 2; t++) {
        options.threads = thread_counts[t];
        ph_batch_item_t items[4] = {
            {.path = TEST_DATA_DIR "/photo.jpeg"},
            {.path = TEST_DATA_DIR "/photo.png"},
            {.path = TEST_DATA_DIR "/photo_copy.jpeg"},
            {.path = TEST_DATA_DIR "/photo_complex.png"},
        };
        ASSERT_OK(ph_hash_files_ex(items, 4, PH_HASH_AHASH, &options));
        for (int i = 0; i < 4; i++) {
            ASSERT_INT_EQ(PH_ERR_IMAGE_TOO_LARGE, items[i].status);
        }
    }
    ph_free(config);
    PASS("test_batch_ex_honours_the_template_max_pixels");
}

static void test_batch_ex_options_validation() {
    ph_batch_item_t items[1] = {{.path = TEST_DATA_DIR "/photo.jpeg"}};
    ph_batch_options_t options;

    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_batch_options_init(NULL));
    memset(&options, 0x7F, sizeof(options));
    ASSERT_OK(ph_batch_options_init(&options));
    ASSERT_INT_EQ((int)sizeof(ph_batch_options_t), (int)options.struct_size);
    ASSERT(options.config == NULL && options.threads == 0 && options.should_continue == NULL &&
           options.on_progress == NULL && options.user_data == NULL);

    /* NULL options are the defaults. */
    ASSERT_OK(ph_hash_files_ex(items, 1, PH_HASH_AHASH, NULL));
    ASSERT_INT_EQ(PH_SUCCESS, items[0].status);

    /* A struct_size no version of the struct has, a negative thread count, and bad flags
     * are all refused before anything is written -- and before the n == 0 shortcut. */
    options.struct_size = sizeof(ph_batch_options_t) - 1;
    items[0].status = STATUS_UNWRITTEN;
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_hash_files_ex(items, 1, PH_HASH_AHASH, &options));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_hash_files_ex(NULL, 0, PH_HASH_AHASH, &options));
    ASSERT_INT_EQ(STATUS_UNWRITTEN, items[0].status);
    options.struct_size = 0;
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_hash_buffers_ex(NULL, 0, PH_HASH_AHASH, &options));

    ASSERT_OK(ph_batch_options_init(&options));
    options.threads = -1;
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_hash_files_ex(NULL, 0, PH_HASH_AHASH, &options));
    ASSERT_OK(ph_batch_options_init(&options));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_hash_files_ex(items, 1, 0, &options));
    ASSERT_OK(ph_hash_files_ex(NULL, 0, PH_HASH_AHASH, &options));
    PASS("test_batch_ex_options_validation");
}

/* Sequentially the callbacks are simple enough to pin exactly: should_continue before
 * each item, on_progress after each one, done counting 1..n in order, and a stop leaving
 * the rest of the items cancelled. The threaded version is in test_batch_stress.c. */
typedef struct {
    int continue_calls;
    int allow;
    size_t progress[8];
    int progress_calls;
} seq_state_t;

static int seq_continue(void *user_data) {
    seq_state_t *st = (seq_state_t *)user_data;
    return st->continue_calls++ < st->allow;
}

static void seq_progress(size_t done, size_t total, void *user_data) {
    seq_state_t *st = (seq_state_t *)user_data;
    ASSERT_INT_EQ(5, (int)total);
    st->progress[st->progress_calls++] = done;
}

static void test_batch_ex_sequential_callbacks() {
    for (int allow = 0; allow <= 6; allow++) {
        seq_state_t st = {.allow = allow};
        ph_batch_options_t options;
        ASSERT_OK(ph_batch_options_init(&options));
        options.threads = 1;
        options.should_continue = seq_continue;
        options.on_progress = seq_progress;
        options.user_data = &st;

        ph_batch_item_t items[5] = {
            {.path = TEST_DATA_DIR "/photo.jpeg"}, {.path = TEST_DATA_DIR "/corrupted.jpg"},
            {.path = TEST_DATA_DIR "/photo.png"},  {.path = NULL},
            {.path = TEST_DATA_DIR "/photo.jpeg"},
        };
        ph_error_t err = ph_hash_files_ex(items, 5, PH_HASH_AHASH, &options);

        const int started = allow < 5 ? allow : 5;
        ASSERT_INT_EQ(started < 5 ? PH_ERR_CANCELLED : PH_SUCCESS, err);
        ASSERT_INT_EQ(started, st.progress_calls);
        for (int i = 0; i < started; i++) {
            ASSERT_INT_EQ(i + 1, (int)st.progress[i]);
            ASSERT(items[i].status != PH_ERR_CANCELLED);
        }
        for (int i = started; i < 5; i++) {
            ASSERT_INT_EQ(PH_ERR_CANCELLED, items[i].status);
            ASSERT(items[i].hashes[0] == 0);
        }
        /* A failing item is still a finished item: it is reported, not cancelled. */
        if (started >= 2) {
            ASSERT(items[1].status != PH_SUCCESS);
        }
    }
    PASS("test_batch_ex_sequential_callbacks");
}

int main() {
    test_hash_files_matches_compute_multi();
    test_hash_files_partial_failure();
    test_hash_buffers_matches_files();
    test_batch_invalid_args();
    test_batch_validation_precedes_empty_shortcut();
    test_hash_buffers_invalid_args();
    test_hash_buffers_partial_failure();
    test_batch_all_items_failing_is_not_a_hard_failure();
    test_batch_item_status_matches_single_call();
    test_batch_ex_applies_the_template_configuration();
    test_batch_ex_honours_the_template_max_pixels();
    test_batch_ex_options_validation();
    test_batch_ex_sequential_callbacks();
    return 0;
}
