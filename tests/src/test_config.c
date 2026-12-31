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
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_phash_params(worker, NULL, NULL));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_radial_params(worker, NULL, NULL, NULL));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_mhash_params(worker, NULL, NULL, NULL));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_block_params(worker, NULL));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_whash_mode(worker, NULL));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_max_pixels(worker, NULL));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_load_grayscale(worker, NULL));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_alpha_mode(worker, NULL));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_auto_orient(worker, NULL));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_decode_scale(worker, NULL));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_whash_remove_max_haar_ll(worker, NULL));
    ph_free(worker);
}

/* A rejected value is named in the message together with its range, changes nothing, and the
 * next accepted call clears the message. */
static void test_errors_name_the_field(void) {
    ph_context_t *ctx;
    ASSERT_OK(ph_create(&ctx));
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
    cfg.decode_scale = (ph_decode_scale_t)4;
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_set_config(ctx, &cfg));
    ASSERT_STR_EQ("decode_scale=4, expected 0..3", ph_get_last_error_message(ctx));
    ASSERT_OK(ph_context_set_block_params(ctx, 8));
    ASSERT_STR_EQ("", ph_get_last_error_message(ctx));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_set_radial_params(ctx, 180, 1, 1));
    ASSERT_PTR_NOT_NULL(strstr(ph_get_last_error_message(ctx), "radial_samples=1"));
    ASSERT_OK(ph_context_set_auto_orient(ctx, 1));
    ASSERT_STR_EQ("", ph_get_last_error_message(ctx));
    ph_free(ctx);
}

/* Every field, set to something other than its default, comes back from the snapshot and
 * from its own getter. */
static void test_every_field_round_trips(void) {
    ph_context_t *ctx;
    ASSERT_OK(ph_create(&ctx));
    ph_config_t set, defaults, got, read;
    ASSERT_OK(ph_config_init(&set, sizeof(set)));
    ASSERT_OK(ph_config_init(&defaults, sizeof(defaults)));
    ASSERT_OK(ph_config_init(&got, sizeof(got)));
    ASSERT_OK(ph_config_init(&read, sizeof(read)));
    set.gamma = 2.0f;
    set.gray_r = 100; /* a sum of 128 is stored as it is */
    set.gray_g = 10;
    set.gray_b = 18;
    set.load_grayscale = 1;
    set.alpha_mode = PH_ALPHA_IGNORE;
    set.auto_orient = 0;
    set.mhash_alpha = 1.5f;
    set.mhash_level = 0.5f;
    set.mhash_size = 256;
    set.phash_dct_size = 16;
    set.phash_reduction_size = 4;
    set.radial_projections = 60;
    set.radial_samples = 96;
    set.radial_sigma = 1.5f;
    set.block_size = 8;
    set.whash_mode = PH_WHASH_FULL;
    set.whash_remove_max_haar_ll = 1;
    set.max_pixels = UINT64_C(5000000001);
    set.decode_scale = PH_DECODE_SCALE_QUARTER;
    ASSERT_OK(ph_context_set_config(ctx, &set));
    ASSERT_OK(ph_context_get_config(ctx, &got));

    ASSERT_OK(ph_context_get_gamma(ctx, &read.gamma));
    ASSERT_OK(ph_context_get_gray_weights(ctx, &read.gray_r, &read.gray_g, &read.gray_b));
    ASSERT_OK(ph_context_get_load_grayscale(ctx, &read.load_grayscale));
    ASSERT_OK(ph_context_get_alpha_mode(ctx, &read.alpha_mode));
    ASSERT_OK(ph_context_get_auto_orient(ctx, &read.auto_orient));
    ASSERT_OK(
        ph_context_get_mhash_params(ctx, &read.mhash_alpha, &read.mhash_level, &read.mhash_size));
    ASSERT_OK(ph_context_get_phash_params(ctx, &read.phash_dct_size, &read.phash_reduction_size));
    ASSERT_OK(ph_context_get_radial_params(ctx, &read.radial_projections, &read.radial_samples,
                                           &read.radial_sigma));
    ASSERT_OK(ph_context_get_block_params(ctx, &read.block_size));
    ASSERT_OK(ph_context_get_whash_mode(ctx, &read.whash_mode));
    ASSERT_OK(ph_context_get_whash_remove_max_haar_ll(ctx, &read.whash_remove_max_haar_ll));
    ASSERT_OK(ph_context_get_max_pixels(ctx, &read.max_pixels));
    ASSERT_OK(ph_context_get_decode_scale(ctx, &read.decode_scale));

#define CHECK_FIELD(field)                                                           \
    do {                                                                             \
        ASSERT_MSG(set.field != defaults.field, #field " is tested at its default"); \
        ASSERT_MSG(got.field == set.field, #field " differs in the snapshot");       \
        ASSERT_MSG(read.field == set.field, #field " differs in its getter");        \
    } while (0)
    CHECK_FIELD(gamma);
    CHECK_FIELD(gray_r);
    CHECK_FIELD(gray_g);
    CHECK_FIELD(gray_b);
    CHECK_FIELD(load_grayscale);
    CHECK_FIELD(alpha_mode);
    CHECK_FIELD(auto_orient);
    CHECK_FIELD(mhash_alpha);
    CHECK_FIELD(mhash_level);
    CHECK_FIELD(mhash_size);
    CHECK_FIELD(phash_dct_size);
    CHECK_FIELD(phash_reduction_size);
    CHECK_FIELD(radial_projections);
    CHECK_FIELD(radial_samples);
    CHECK_FIELD(radial_sigma);
    CHECK_FIELD(block_size);
    CHECK_FIELD(whash_mode);
    CHECK_FIELD(whash_remove_max_haar_ll);
    CHECK_FIELD(max_pixels);
    CHECK_FIELD(decode_scale);
#undef CHECK_FIELD
    ph_free(ctx);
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
    test_errors_name_the_field();
    test_every_field_round_trips();
    test_names();
    test_config_gray_weights();
    test_config_gray_weights_read_back();
    test_config_phash_params();
    test_config_radial_params();
    test_config_block_size();
    printf("All Configuration Tests Passed!\n");
    return 0;
}
