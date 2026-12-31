#include "context.h"
#include "hashes/hashes.h"
#include "image/image.h"
#include "libphash.h"
#include "test_macros.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void test_core_lifecycle_and_errors(void) {
    // 1. ph_version
    const char *ver = ph_version();
    ASSERT_PTR_NOT_NULL(ver);

    // 2. ph_get_error_string
    ASSERT_STR_EQ("Success", ph_get_error_string(PH_SUCCESS));
    ASSERT_STR_EQ("Memory allocation failed", ph_get_error_string(PH_ERR_ALLOCATION_FAILED));
    /* -2 (1.x's PH_ERR_DECODE_FAILED) is reserved and never reused. If a change
     * hands -2 to a new code, this assertion fails and the ABI
     * rule in libphash.h gets enforced instead of just documented. */
    ASSERT_STR_EQ("Unknown error", ph_get_error_string((ph_error_t)-2));
    ASSERT_STR_EQ("Invalid argument", ph_get_error_string(PH_ERR_INVALID_ARGUMENT));
    /* -4 (1.x's PH_ERR_NOT_IMPLEMENTED) is reserved the same way. */
    ASSERT_STR_EQ("Unknown error", ph_get_error_string((ph_error_t)-4));
    ASSERT_STR_EQ("Empty image (no image loaded)", ph_get_error_string(PH_ERR_EMPTY_IMAGE));
    ASSERT_STR_EQ("Unknown error", ph_get_error_string((ph_error_t)999));
    /* The specific decode-failure codes must all have real strings. */
    ASSERT_STR_EQ("Image exceeds the configured maximum pixel count",
                  ph_get_error_string(PH_ERR_IMAGE_TOO_LARGE));
    ASSERT_PTR_NOT_NULL((void *)ph_get_error_string(PH_ERR_UNSUPPORTED_FORMAT));
    ASSERT_PTR_NOT_NULL((void *)ph_get_error_string(PH_ERR_CORRUPT_DATA));
    ASSERT_PTR_NOT_NULL((void *)ph_get_error_string(PH_ERR_DECODER_UNAVAILABLE));
    ASSERT_PTR_NOT_NULL((void *)ph_get_error_string(PH_ERR_IO));

    // 3. ph_create NULLj
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_create(NULL));

    // 4. ph_is_loaded edge cases
    ASSERT_INT_EQ(0, ph_is_loaded(NULL));
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    ASSERT_INT_EQ(0, ph_is_loaded(ctx));

    // 5. ph_context_get_dimensions NULL
    ph_context_get_dimensions(NULL, NULL, NULL, NULL);

    ph_free(ctx);
    PASS("test_core_lifecycle_and_errors");
}

void test_core_setters_happy_and_edge(void) {
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));

    /* Happy paths. Every setter returns ph_error_t, so each expected outcome is
     * asserted, not discarded. */
    ASSERT_OK(ph_context_set_gamma(ctx, 1.0f));              // The identity fast path
    ASSERT_OK(ph_context_set_gamma(ctx, 2.2f));              // An active transform
    ASSERT_OK(ph_context_set_gray_weights(ctx, 30, 60, 10)); // Hits normalization
    ASSERT_OK(ph_context_set_phash_params(ctx, 32, 8));
    ASSERT_OK(ph_context_set_radial_params(ctx, 60, 256, PH_RADIAL_DEFAULT_SIGMA));
    ASSERT_OK(ph_context_set_block_params(ctx, 8));
    ASSERT_OK(ph_context_set_load_grayscale(ctx, 1));
    ASSERT_OK(ph_context_set_whash_mode(ctx, PH_WHASH_FULL));

    // Edge Cases (NULL or invalid) -- all reported, none applied
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_set_gamma(NULL, 2.2f));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_set_gamma(ctx, 0.0f));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_set_gray_weights(NULL, 1, 1, 1));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_set_gray_weights(ctx, 0, 0, 0));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_set_phash_params(NULL, 32, 8));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_set_phash_params(ctx, 0, 8));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_set_phash_params(ctx, 64, 16));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT,
                  ph_context_set_radial_params(NULL, 40, 128, PH_RADIAL_DEFAULT_SIGMA));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT,
                  ph_context_set_radial_params(ctx, 0, 128, PH_RADIAL_DEFAULT_SIGMA));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_set_block_params(NULL, 16));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_set_block_params(ctx, 0));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_set_load_grayscale(NULL, 1));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_set_whash_mode(NULL, PH_WHASH_FULL));

    int w, h, c;
    ph_context_get_dimensions(ctx, &w, &h, &c);
    ASSERT_INT_EQ(0, w);

    ph_free(ctx);
    PASS("test_core_setters_happy_and_edge");
}

void test_core_loading_mock_success(void) {
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));

    /* DE AD is the magic of the test-only mock backend. In a build without it --
     * which is every shipped build, since the mock backend is opt-in and never part
     * of a release build -- nothing claims this buffer and the
     * loader must report it as an unknown format. Asserting both directions keeps
     * the mock from silently leaking into a release artifact. */
    uint8_t mock_data[4] = {0xDE, 0xAD, 0xBE, 0xEF};
#ifdef PH_ENABLE_MOCK_BACKEND
    ASSERT_OK(ph_load_from_memory(ctx, mock_data, 4));
    ASSERT_INT_EQ(1, ph_is_loaded(ctx));
    ASSERT_INT_EQ(1, ctx->image.width);
#else
    ASSERT_INT_EQ(PH_ERR_UNSUPPORTED_FORMAT, ph_load_from_memory(ctx, mock_data, 4));
    ASSERT_INT_EQ(0, ph_is_loaded(ctx));
#endif

    // Memory loading FAILures
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_load_from_memory(ctx, NULL, 3));
    uint8_t junk[4] = {0, 0, 0, 0};
    // Not any magic libphash recognizes, and stb_image doesn't know it either.
    ASSERT_INT_EQ(PH_ERR_UNSUPPORTED_FORMAT, ph_load_from_memory(ctx, junk, 4));

    // File loading edge cases
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_load_from_file(ctx, NULL));
    // The path itself can't be opened, distinct from a recognized-but-bad decode.
    ASSERT_INT_EQ(PH_ERR_IO, ph_load_from_file(ctx, "non_existent_file.png"));

    ph_free(ctx);
    PASS("test_core_loading_mock_success");
}

void test_scratchpad_stress(void) {
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));

    // 1. Growth through repeated calls
    uint8_t *p1 = ph_get_scratchpad(ctx, 512);
    ASSERT_PTR_NOT_NULL(p1);
    ASSERT_INT_EQ(512, (int)ph_arena_mark(ctx));

    uint8_t *p2 = ph_get_scratchpad(ctx, 2048); // Triggers realloc/growth
    ASSERT_PTR_NOT_NULL(p2);

    // 2. Auto-trim logic
    ph_arena_release(ctx, 0); // Simulate end of complex operation
    // capacity is > 2560 here. Requesting 100 bytes should trigger trim
    ph_get_scratchpad(ctx, 100);

    // 3. NULL/Zero paths
    ASSERT_PTR_NULL(ph_get_scratchpad(NULL, 100));
    ASSERT_PTR_NULL(ph_get_scratchpad(ctx, 0));

    ph_free(ctx);
    PASS("test_scratchpad_stress");
}

void test_hashes_extra_coverage(void) {
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    uint64_t hash;
    ph_digest_t digest;

    // --- pHash Extra ---
    // Hits non-32 dct_size (use_cache = false)
    ph_context_set_phash_params(ctx, 16, 8);
    // Mock image
    ctx->image.width = 32;
    ctx->image.height = 32;
    ctx->image.channels = 1;
    ctx->image.raw_rgb = malloc(32 * 32);
    memset(ctx->image.raw_rgb, 0x80, 32 * 32);
    ctx->image.is_loaded = 1;
    ASSERT_OK(ph_compute_phash(ctx, &hash));

    // Out-of-range sizes / NULL args are reported, not silently ignored
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_dct2_partial(NULL, NULL, 33, 8, NULL));
    // ph_median_bitpack guards: no values, more than a hash holds
    ASSERT_UINT64_EQ(0, ph_median_bitpack(NULL, 0));
    ASSERT_UINT64_EQ(0, ph_median_bitpack(NULL, 65));
    // The insertion sort of ph_median_bitpack_margin moves an element
    float vals[2] = {1.0f, 0.5f};
    ASSERT_UINT64_EQ(1, ph_median_bitpack_margin(vals, 2, 0, 0.0f));

    // Out-of-range reduction_size is rejected by the setter, config unchanged
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_set_phash_params(ctx, 32, 16));
    ASSERT_INT_EQ(PH_DCT_REDUCTION_SIZE, ctx->config.phash_reduction_size);
    ASSERT_OK(ph_compute_phash(ctx, &hash));

    // --- Radial Extra ---
    // Flat image: no angular structure, all-zero digest
    ASSERT_OK(ph_compute_radial_hash(ctx, &digest));
    // Hits ph_get_pixel_bilinear OOB
    ASSERT_FLOAT_EQ(-1.0f, ph_get_pixel_bilinear(ctx->image.raw_rgb, 32, 32, -1.0f, 0), 0.001);
    // Hits ph_projection_variance count = 0 (far outside OOB)
    double var = ph_projection_variance(ctx->image.raw_rgb, 32, 32, 1000, 1000, 10, 1, 0, 10);
    ASSERT_FLOAT_EQ(0.0, (float)var, 0.001);

    // --- Resize Extra ---
    uint8_t src8x8[64] = {0};
    uint8_t out[16] = {0};
    // Boundary checks
    ph_resize_box(src8x8, 8, 8, out, 0, 4);
    ph_resize_box(src8x8, 8, 8, out, 4, 0);

    ph_free(ctx);
    PASS("test_hashes_extra_coverage");
}

int main(void) {
    test_core_lifecycle_and_errors();
    test_core_setters_happy_and_edge();
    test_core_loading_mock_success();
    test_scratchpad_stress();
    test_hashes_extra_coverage();

    // Stub checks
    ASSERT_PTR_NOT_NULL(ph_get_build_features());

    printf("\nAll final push tests passed.\n");
    return 0;
}
