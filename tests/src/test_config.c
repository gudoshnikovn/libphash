#include "libphash.h"
#include "test_macros.h"

#include <stdio.h>
#include <string.h>

void test_config_gray_weights() {
    ph_context_t *ctx;
    ASSERT_OK(ph_create(&ctx));
    ASSERT_OK(ph_load_from_file(ctx, TEST_DATA_DIR "/photo_color_changed.jpeg"));

    uint64_t hash_default, hash_custom;
    ASSERT_OK(ph_compute_ahash(ctx, &hash_default));

    // Change weights to be very red-sensitive
    ph_context_set_gray_weights(ctx, 128, 0, 0);
    ASSERT_OK(ph_compute_ahash(ctx, &hash_custom));

    if (hash_default == hash_custom) {
        fprintf(stderr, "Gray weights test failed: hashes are identical\n");
        exit(1);
    }

    ph_free(ctx);
    printf("  [PASS] Custom Gray Weights\n");
}

/* The setter normalizes its input to a sum of 128, so what is stored is not what was
 * passed; the getter reads the stored values. */
void test_config_gray_weights_read_back() {
    ph_context_t *ctx;
    ASSERT_OK(ph_create(&ctx));
    int r = -1, g = -1, b = -1;

    ASSERT_OK(ph_context_get_gray_weights(ctx, &r, &g, &b));
    ASSERT(r == 38 && g == 75 && b == 15); /* the documented defaults */

    ASSERT_OK(ph_context_set_gray_weights(ctx, 100, 10, 18));
    ASSERT_OK(ph_context_get_gray_weights(ctx, &r, &g, &b));
    ASSERT(r == 100 && g == 10 && b == 18);

    ASSERT_OK(ph_context_set_gray_weights(ctx, 1, 1, 1));
    ASSERT_OK(ph_context_get_gray_weights(ctx, &r, &g, &b));
    ASSERT(r == 42 && g == 42 && b == 44);
    ASSERT_INT_EQ(128, r + g + b);

    /* A rejected set leaves the stored weights alone, and the getter shows it. */
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_set_gray_weights(ctx, -1, 1, 1));
    ASSERT_OK(ph_context_get_gray_weights(ctx, &r, &g, &b));
    ASSERT(r == 42 && g == 42 && b == 44);

    r = g = b = 7;
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_gray_weights(NULL, &r, &g, &b));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_gray_weights(ctx, NULL, &g, &b));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_gray_weights(ctx, &r, NULL, &b));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_gray_weights(ctx, &r, &g, NULL));
    ASSERT(r == 7 && g == 7 && b == 7);

    ph_free(ctx);
    printf("  [PASS] Gray weights read back\n");
}

void test_config_phash_params() {
    ph_context_t *ctx;
    ASSERT_OK(ph_create(&ctx));
    ASSERT_OK(ph_load_from_file(ctx, TEST_DATA_DIR "/photo.jpeg"));

    uint64_t hash1, hash2;
    ASSERT_OK(ph_compute_phash(ctx, &hash1));

    // Change DCT size significantly to guarantee different hash
    ph_context_set_phash_params(ctx, 16, 4);
    ASSERT_OK(ph_compute_phash(ctx, &hash2));

    if (hash1 == hash2) {
        fprintf(stderr, "pHash params test failed: hashes are identical\n");
        exit(1);
    }

    ph_free(ctx);
    printf("  [PASS] pHash Parameters\n");
}

void test_config_radial_params() {
    ph_context_t *ctx;
    ASSERT_OK(ph_create(&ctx));
    ASSERT_OK(ph_load_from_file(ctx, TEST_DATA_DIR "/photo.jpeg"));

    ph_digest_t d1, d2;
    ASSERT_OK(ph_compute_radial_hash(ctx, &d1));

    // Fewer angles. The digest is always the 40 DCT coefficients, so the
    // width does not follow the projection count -- but the hash still has to react to
    // it, or the setting would be doing nothing.
    ASSERT_OK(ph_context_set_radial_params(ctx, 60, 128, 3.5f));
    ASSERT_OK(ph_compute_radial_hash(ctx, &d2));

    if (d1.size != 40 || d2.size != 40) {
        fprintf(stderr, "Radial size test failed: %d vs %d\n", d1.size, d2.size);
        exit(1);
    }
    if (memcmp(d1.data, d2.data, d1.size) == 0) {
        fprintf(stderr, "Radial hash ignored the projection count\n");
        exit(1);
    }

    // The settings a new context reports are accepted back and give its digest.
    int projections, samples;
    float sigma;
    ph_context_t *fresh;
    ASSERT_OK(ph_create(&fresh));
    ASSERT_OK(ph_context_get_radial_params(fresh, &projections, &samples, &sigma));
    ph_free(fresh);
    ASSERT_INT_EQ(0, samples);
    ASSERT_OK(ph_context_set_radial_params(ctx, projections, samples, sigma));
    ASSERT_OK(ph_compute_radial_hash(ctx, &d2));
    ASSERT_INT_EQ(0, memcmp(&d1, &d2, sizeof(d1)));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_set_radial_params(ctx, 180, 1, sigma));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_set_radial_params(ctx, 180, -1, sigma));

    // Below the coefficient count there is no hash to compute, and the setter says so.
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_set_radial_params(ctx, 39, 128, 3.5f));

    // sigma: a much narrower blur has to change the hash too, or the parameter
    // set_gamma()-style would be doing nothing once accepted.
    ph_digest_t d3;
    ASSERT_OK(ph_context_set_radial_params(ctx, 180, 128, 0.5f));
    ASSERT_OK(ph_compute_radial_hash(ctx, &d3));
    if (memcmp(d1.data, d3.data, d1.size) == 0) {
        fprintf(stderr, "Radial hash ignored the sigma change\n");
        exit(1);
    }

    // sigma out of range: non-positive, non-finite, and above the kernel-radius cap are
    // all refused; the configuration is left as sigma=0.5f set above.
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_set_radial_params(ctx, 180, 128, 0.0f));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_set_radial_params(ctx, 180, 128, -3.5f));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT,
                  ph_context_set_radial_params(ctx, 180, 128, 64.0f / 3.0f * 1.01f));

    ph_free(ctx);
    printf("  [PASS] Radial Parameters\n");
}

void test_config_block_size() {
    ph_context_t *ctx;
    ASSERT_OK(ph_create(&ctx));
    ASSERT_OK(ph_load_from_file(ctx, TEST_DATA_DIR "/photo.jpeg"));

    ph_digest_t d1, d2;
    ASSERT_OK(ph_compute_bmh(ctx, &d1)); // Default 16x16 -> 32 bytes

    ph_context_set_block_params(ctx, 8);
    ASSERT_OK(ph_compute_bmh(ctx, &d2)); // 8x8 -> 8 bytes

    if (d1.size != 32 || d2.size != 8) {
        fprintf(stderr, "Block size test failed: %d vs %d\n", d1.size, d2.size);
        exit(1);
    }

    ph_free(ctx);
    printf("  [PASS] Block Size (BMH)\n");
}

static void test_snapshot(void) {
    ph_context_t *ctx, *worker;
    ASSERT_OK(ph_create(&ctx));
    ASSERT_OK(ph_create(&worker));

    /* A caller whose header has one more field than the library. */
    struct {
        ph_config_t cfg;
        int option;
    } future = {.option = 42};

    ph_config_t *cfg = &future.cfg;
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_config_init(NULL, sizeof(*cfg)));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_config_init(cfg, sizeof(*cfg) - 1));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_config(ctx, cfg));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_set_config(ctx, cfg));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_config(ctx, NULL));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_set_config(ctx, NULL));
    ASSERT_OK(ph_config_init(cfg, sizeof(future)));
    ASSERT_INT_EQ(0, future.option);
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_config(NULL, cfg));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_set_config(NULL, cfg));
    ASSERT_INT_EQ(0, cfg->radial_samples);
    ASSERT_OK(ph_context_set_config(worker, cfg));
    ASSERT_OK(ph_load_from_file(ctx, TEST_DATA_DIR "/photo_color_changed.jpeg"));
    uint64_t original, after;
    ASSERT_OK(ph_compute_ahash(ctx, &original));
    cfg->gray_r = 1;
    cfg->gray_g = 0;
    cfg->gray_b = 0;
    cfg->auto_orient = 0;
    cfg->gamma = 2;
    cfg->alpha_mode = PH_ALPHA_FORCE_INT32_;
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_set_config(ctx, cfg));
    ASSERT_OK(ph_compute_ahash(ctx, &after));
    ASSERT_UINT64_EQ(original, after);
    float gamma;
    ASSERT_OK(ph_context_get_gamma(ctx, &gamma));
    ASSERT_FLOAT_EQ(1.0, gamma, 0.0001);
    cfg->alpha_mode = PH_ALPHA_IGNORE;
    cfg->load_grayscale = -1;
    ASSERT_OK(ph_context_set_config(ctx, cfg));
    ASSERT_OK(ph_compute_ahash(ctx, &after));
    ASSERT_MSG(original != after, "gray cache survived configuration change");
    ASSERT_OK(ph_context_get_config(ctx, cfg));
    ASSERT_INT_EQ(128, cfg->gray_r);
    ASSERT_INT_EQ(1, cfg->load_grayscale);
    ASSERT_UINT64_EQ(sizeof(future), cfg->struct_size);
    ASSERT_OK(ph_context_set_config(worker, cfg));

    /* An option the library does not know is refused, in any of its bytes, and nothing of the
     * configuration is applied; reading the settings back resets it to the default. */
    for (size_t i = 0; i < sizeof(future) - sizeof(future.cfg); i++) {
        uint8_t *tail = (uint8_t *)&future + sizeof(future.cfg);
        tail[i] = 1;
        cfg->block_size = 9;
        ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_set_config(worker, cfg));
        ASSERT(ph_get_last_error_message(worker)[0] != '\0');
        ASSERT_OK(ph_context_get_config(worker, cfg));
        ASSERT_INT_EQ(16, cfg->block_size);
        ASSERT_INT_EQ(0, tail[i]);
    }
    /* Past struct_size nothing is read. */
    cfg->struct_size = sizeof(*cfg);
    future.option = 42;
    ASSERT_OK(ph_context_set_config(worker, cfg));
    ASSERT_OK(ph_context_get_config(worker, cfg));
    ASSERT_INT_EQ(42, future.option);
    cfg->reserved = 1;
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_set_config(worker, cfg));
    cfg->reserved = 0;
    ph_free(ctx);
    ph_config_t readback = {0};
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_gamma(NULL, &readback.gamma));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT,
                  ph_context_get_phash_params(worker, &readback.phash_dct_size, NULL));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT,
                  ph_context_get_radial_params(worker, &readback.radial_projections, NULL,
                                               &readback.radial_sigma));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT,
                  ph_context_get_radial_params(worker, &readback.radial_projections,
                                               &readback.radial_samples, NULL));
    ASSERT_INT_EQ(
        PH_ERR_INVALID_ARGUMENT,
        ph_context_get_mhash_params(worker, &readback.mhash_alpha, NULL, &readback.mhash_size));
    ASSERT_INT_EQ(
        PH_ERR_INVALID_ARGUMENT,
        ph_context_get_mhash_params(worker, &readback.mhash_alpha, &readback.mhash_level, NULL));
    ASSERT_INT_EQ(0, readback.radial_projections);
    ASSERT_INT_EQ(0, readback.phash_dct_size);
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_gamma(worker, NULL));
    ASSERT_OK(ph_context_get_gamma(worker, &readback.gamma));
    ASSERT_MSG(readback.gamma == cfg->gamma, "gamma differs");
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_phash_params(worker, NULL, NULL));
    ASSERT_OK(ph_context_get_phash_params(worker, &readback.phash_dct_size,
                                          &readback.phash_reduction_size));
    ASSERT_MSG(readback.phash_dct_size == cfg->phash_dct_size, "phash_dct_size differs");
    ASSERT_MSG(readback.phash_reduction_size == cfg->phash_reduction_size,
               "phash_reduction_size differs");
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_radial_params(worker, NULL, NULL, NULL));
    ASSERT_OK(ph_context_get_radial_params(worker, &readback.radial_projections,
                                           &readback.radial_samples, &readback.radial_sigma));
    ASSERT_MSG(readback.radial_projections == cfg->radial_projections,
               "radial_projections differs");
    ASSERT_MSG(readback.radial_samples == cfg->radial_samples, "radial_samples differs");
    ASSERT_MSG(readback.radial_sigma == cfg->radial_sigma, "radial_sigma differs");
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_mhash_params(worker, NULL, NULL, NULL));
    ASSERT_OK(ph_context_get_mhash_params(worker, &readback.mhash_alpha, &readback.mhash_level,
                                          &readback.mhash_size));
    ASSERT_MSG(readback.mhash_alpha == cfg->mhash_alpha, "mhash_alpha differs");
    ASSERT_MSG(readback.mhash_level == cfg->mhash_level, "mhash_level differs");
    ASSERT_MSG(readback.mhash_size == cfg->mhash_size, "mhash_size differs");
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_block_params(worker, NULL));
    ASSERT_OK(ph_context_get_block_params(worker, &readback.block_size));
    ASSERT_MSG(readback.block_size == cfg->block_size, "block_size differs");
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_whash_mode(worker, NULL));
    ASSERT_OK(ph_context_get_whash_mode(worker, &readback.whash_mode));
    ASSERT_MSG(readback.whash_mode == cfg->whash_mode, "whash_mode differs");
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_max_pixels(worker, NULL));
    ASSERT_OK(ph_context_get_max_pixels(worker, &readback.max_pixels));
    ASSERT_MSG(readback.max_pixels == cfg->max_pixels, "max_pixels differs");
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_load_grayscale(worker, NULL));
    ASSERT_OK(ph_context_get_load_grayscale(worker, &readback.load_grayscale));
    ASSERT_MSG(readback.load_grayscale == cfg->load_grayscale, "load_grayscale differs");
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_alpha_mode(worker, NULL));
    ASSERT_OK(ph_context_get_alpha_mode(worker, &readback.alpha_mode));
    ASSERT_MSG(readback.alpha_mode == cfg->alpha_mode, "alpha_mode differs");
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_auto_orient(worker, NULL));
    ASSERT_OK(ph_context_get_auto_orient(worker, &readback.auto_orient));
    ASSERT_MSG(readback.auto_orient == cfg->auto_orient, "auto_orient differs");
    ph_free(worker);
}

static void test_names(void) {
    ASSERT_STR_EQ("PH_SUCCESS", ph_error_name(PH_SUCCESS));
    ASSERT_STR_EQ("PH_ERR_ALLOCATION_FAILED", ph_error_name(PH_ERR_ALLOCATION_FAILED));
    ASSERT_STR_EQ("PH_ERR_INVALID_ARGUMENT", ph_error_name(PH_ERR_INVALID_ARGUMENT));
    ASSERT_STR_EQ("PH_ERR_EMPTY_IMAGE", ph_error_name(PH_ERR_EMPTY_IMAGE));
    ASSERT_STR_EQ("PH_ERR_IMAGE_TOO_LARGE", ph_error_name(PH_ERR_IMAGE_TOO_LARGE));
    ASSERT_STR_EQ("PH_ERR_UNSUPPORTED_FORMAT", ph_error_name(PH_ERR_UNSUPPORTED_FORMAT));
    ASSERT_STR_EQ("PH_ERR_CORRUPT_DATA", ph_error_name(PH_ERR_CORRUPT_DATA));
    ASSERT_STR_EQ("PH_ERR_DECODER_UNAVAILABLE", ph_error_name(PH_ERR_DECODER_UNAVAILABLE));
    ASSERT_STR_EQ("PH_ERR_IO", ph_error_name(PH_ERR_IO));
    ASSERT_STR_EQ("PH_ERR_REQUIRES_COLOR", ph_error_name(PH_ERR_REQUIRES_COLOR));
    ASSERT_STR_EQ("PH_ERR_CANCELLED", ph_error_name(PH_ERR_CANCELLED));
    ASSERT_STR_EQ("PH_ERR_NO_STRUCTURE", ph_error_name(PH_ERR_NO_STRUCTURE));
    ASSERT_STR_EQ("PH_ERR_REVISION_MISMATCH", ph_error_name(PH_ERR_REVISION_MISMATCH));
    ASSERT_STR_EQ("unknown", ph_error_name(PH_ERR_FORCE_INT32_));
    ASSERT_STR_EQ("Unknown error", ph_get_error_string(PH_ERR_FORCE_INT32_));
    ASSERT_INT_EQ(0, strcmp("unknown", ph_error_name((ph_error_t)-2)));
    ASSERT_INT_EQ(0, strcmp("bits", ph_digest_kind_name(PH_DIGEST_KIND_BITS)));
    ASSERT_INT_EQ(0, strcmp("unknown", ph_digest_kind_name((ph_digest_kind_t)-1)));
    ASSERT_INT_EQ(PH_HASH_AHASH, PH_HASH_FLAG(PH_ALGO_AHASH));
    ASSERT_INT_EQ(PH_HASH_DHASH, PH_HASH_FLAG(PH_ALGO_DHASH));
    ASSERT_INT_EQ(PH_HASH_PHASH, PH_HASH_FLAG(PH_ALGO_PHASH));
    ASSERT_INT_EQ(PH_HASH_WHASH, PH_HASH_FLAG(PH_ALGO_WHASH));
}

int main() {
    printf("Running Configuration Tests...\n");
    test_snapshot();
    test_names();
    test_config_gray_weights();
    test_config_gray_weights_read_back();
    test_config_phash_params();
    test_config_radial_params();
    test_config_block_size();
    printf("All Configuration Tests Passed!\n");
    return 0;
}
