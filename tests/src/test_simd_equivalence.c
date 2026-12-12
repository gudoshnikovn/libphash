/*
 * test_simd_equivalence.c
 *
 * Checks color.c's SIMD grayscale paths -- the context's conversion and the decoders'
 * fold -- against their scalar fallbacks, and compare.c's word-at-a-time Hamming distance
 * against its byte-at-a-time twin. A mismatch here means two different hashes (or
 * distances) for the same input depending on which architecture ran it -- exactly the
 * class of bug that would otherwise surface as an unexplained golden-hash mismatch.
 *
 * Every function below exists in two forms: the production one and a `_scalar` twin that
 * always takes the plain C path, declared in the src/ header next to it for this purpose
 * only. This test calls both on the same inputs and compares the outputs exactly: both
 * are integer arithmetic.
 *
 * RGB uses NEON or SSSE3 where available. The decoder fold uses NEON.
 * Both also run on targets where the scalar implementation is the only one.
 * The Hamming pair differs on every target. The DCT is a
 * single plain loop on every architecture.
 */

#include "digest.h"
#include "hashes/hashes.h"
#include "image/image.h"
#include "libphash.h"
#include "test_macros.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* The generator is shared from test_macros.h, so the corpus is identical across runs and
 * platforms. fill_random() has the same signature as the other fillers, hence the
 * file-scope state. */
static ph_test_rng_t g_rng;

static void fill_random(uint8_t *buf, size_t n) {
    for (size_t i = 0; i < n; i++) {
        buf[i] = ph_test_rng_byte(&g_rng);
    }
}

static void fill_gradient(uint8_t *buf, size_t n) {
    for (size_t i = 0; i < n; i++) {
        buf[i] = (uint8_t)(i % 256);
    }
}

/* =========================================================
 * ph_to_grayscale vs ph_to_grayscale_scalar
 * ========================================================= */

static void run_grayscale_case(const char *label, int w, int h, int channels,
                               void (*fill)(uint8_t *, size_t)) {
    size_t num_pixels = (size_t)w * (size_t)h;
    size_t src_size = num_pixels * (size_t)channels;

    uint8_t *src = malloc(src_size);
    uint8_t *dst_simd = malloc(num_pixels);
    uint8_t *dst_scalar = malloc(num_pixels);
    ASSERT_PTR_NOT_NULL(src);
    ASSERT_PTR_NOT_NULL(dst_simd);
    ASSERT_PTR_NOT_NULL(dst_scalar);

    fill(src, src_size);
    /* poison both outputs differently so an unwritten byte shows up as a mismatch */
    memset(dst_simd, 0xAA, num_pixels);
    memset(dst_scalar, 0x55, num_pixels);

    ph_to_grayscale(NULL, src, w, h, channels, dst_simd);
    ph_to_grayscale_scalar(NULL, src, w, h, channels, dst_scalar);

    if (memcmp(dst_simd, dst_scalar, num_pixels) != 0) {
        for (size_t i = 0; i < num_pixels; i++) {
            ASSERT_MSG(dst_simd[i] == dst_scalar[i],
                       "ph_to_grayscale/%s (%dx%d, %d ch): byte %zu: simd=%u scalar=%u", label, w,
                       h, channels, i, dst_simd[i], dst_scalar[i]);
        }
    }

    free(src);
    free(dst_simd);
    free(dst_scalar);
}

/* The SSSE3 byte multiply takes signed weights. Exercise the boundary
 * at 127/128, including a scalar tail after two full vector blocks. */
static void test_grayscale_weight_limits(void) {
    static const int weights[][3] = {{127, 1, 0}, {0, 127, 1}, {1, 0, 127}, {128, 0, 0},
                                     {0, 128, 0}, {0, 0, 128}, {1, 1, 1}};
    uint8_t src[33 * 3], got[33], want[33];
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    g_rng = ph_test_rng(0xABBAu);
    fill_random(src, sizeof(src));
    memset(src, 255, 3);
    for (size_t i = 0; i < sizeof(weights) / sizeof(weights[0]); i++) {
        ASSERT_OK(ph_context_set_gray_weights(ctx, weights[i][0], weights[i][1], weights[i][2]));
        ph_to_grayscale(ctx, src, 33, 1, 3, got);
        ph_to_grayscale_scalar(ctx, src, 33, 1, 3, want);
        ASSERT(memcmp(got, want, sizeof(got)) == 0);
    }
    ph_free(ctx);
    PASS("test_grayscale_weight_limits");
}

static void test_grayscale_equivalence(void) {
    static const struct {
        int w, h;
    } shapes[] = {
        {1, 1},   {1, 7},  {7, 1},  {1, 8},   {8, 1},   {1, 9},   {9, 1},
        {7, 7},   {8, 8},  {9, 9},  {15, 15}, {16, 16}, {17, 17}, {32, 32},
        {33, 31}, {64, 1}, {1, 64}, {100, 3}, {3, 100},
    };

    size_t n_shapes = sizeof(shapes) / sizeof(shapes[0]);

    for (int channels = 3; channels <= 4; channels++) {
        for (size_t s = 0; s < n_shapes; s++) {
            g_rng = ph_test_rng(0x1234u + (uint32_t)s * 7u + (uint32_t)channels * 101u);
            run_grayscale_case("random", shapes[s].w, shapes[s].h, channels, fill_random);
            run_grayscale_case("gradient", shapes[s].w, shapes[s].h, channels, fill_gradient);
        }

        /* Monochrome buffers: every channel pinned to the same constant. */
        for (size_t s = 0; s < n_shapes; s++) {
            size_t num_pixels = (size_t)shapes[s].w * (size_t)shapes[s].h;
            size_t src_size = num_pixels * (size_t)channels;
            uint8_t *src = malloc(src_size);
            ASSERT_PTR_NOT_NULL(src);
            memset(src, 128, src_size);

            uint8_t *dst_simd = malloc(num_pixels);
            uint8_t *dst_scalar = malloc(num_pixels);
            ph_to_grayscale(NULL, src, shapes[s].w, shapes[s].h, channels, dst_simd);
            ph_to_grayscale_scalar(NULL, src, shapes[s].w, shapes[s].h, channels, dst_scalar);
            ASSERT(memcmp(dst_simd, dst_scalar, num_pixels) == 0);

            free(src);
            free(dst_simd);
            free(dst_scalar);
        }
    }

    PASS("test_grayscale_equivalence");
}

/* =========================================================
 * ph_fold_to_gray vs ph_fold_to_gray_scalar, and both against the formula
 * ========================================================= */

static void run_fold_case(size_t num_pixels, int channels) {
    const size_t out_px = channels == 3 ? 1 : 2;
    uint8_t *src = malloc(num_pixels * (size_t)channels + 1);
    uint8_t *dst_simd = malloc(num_pixels * out_px + 1);
    uint8_t *dst_scalar = malloc(num_pixels * out_px + 1);
    ASSERT_PTR_NOT_NULL(src);
    ASSERT_PTR_NOT_NULL(dst_simd);
    ASSERT_PTR_NOT_NULL(dst_scalar);
    fill_random(src, num_pixels * (size_t)channels);
    memset(dst_simd, 0xAA, num_pixels * out_px + 1);
    memset(dst_scalar, 0x55, num_pixels * out_px + 1);

    ph_fold_to_gray(src, dst_simd, num_pixels, channels);
    ph_fold_to_gray_scalar(src, dst_scalar, num_pixels, channels);

    for (size_t i = 0; i < num_pixels; i++) {
        const uint8_t *p = src + i * (size_t)channels;
        uint8_t gray = (uint8_t)((PH_GRAY_R * p[0] + PH_GRAY_G * p[1] + PH_GRAY_B * p[2]) >> 7);
        for (size_t k = 0; k < out_px; k++) {
            uint8_t want = k == 0 ? gray : p[3];
            ASSERT_MSG(dst_simd[i * out_px + k] == want && dst_scalar[i * out_px + k] == want,
                       "ph_fold_to_gray (%zu px, %d ch): pixel %zu byte %zu: simd=%u scalar=%u "
                       "expected=%u",
                       num_pixels, channels, i, k, dst_simd[i * out_px + k],
                       dst_scalar[i * out_px + k], want);
        }
    }
    /* Nothing past the last pixel is written. */
    ASSERT(dst_simd[num_pixels * out_px] == 0xAA);
    ASSERT(dst_scalar[num_pixels * out_px] == 0x55);

    free(src);
    free(dst_simd);
    free(dst_scalar);
}

static void test_fold_equivalence(void) {
    static const size_t counts[] = {0, 1, 7, 8, 9, 15, 16, 17, 31, 32, 33, 64, 65, 100, 1001};
    for (int channels = 3; channels <= 4; channels++) {
        for (size_t i = 0; i < sizeof(counts) / sizeof(counts[0]); i++) {
            g_rng = ph_test_rng(0x4242u + (uint32_t)i * 13u + (uint32_t)channels);
            run_fold_case(counts[i], channels);
        }
    }
    PASS("test_fold_equivalence");
}

/* =========================================================
 * ph_hamming_distance_digest vs ph_hamming_distance_digest_scalar
 * ========================================================= */

static ph_digest_t make_bits_digest(uint8_t size, void (*fill)(uint8_t *, size_t)) {
    ph_digest_t d;
    memset(&d, 0, sizeof(d));
    fill(d.data, size);
    d.size = size;
    d.kind = PH_DIGEST_KIND_BITS;
    return d;
}

static void run_hamming_case(uint8_t size) {
    g_rng = ph_test_rng(0x1111u + size);
    ph_digest_t a = make_bits_digest(size, fill_random);
    g_rng = ph_test_rng(0x2222u + size);
    ph_digest_t b = make_bits_digest(size, fill_random);

    int simd = ph_hamming_distance_digest(&a, &b);
    int scalar = ph_hamming_distance_digest_scalar(&a, &b);
    ASSERT_MSG(simd == scalar, "ph_hamming_distance_digest (size=%u): simd=%d scalar=%d",
               (unsigned)size, simd, scalar);

    /* Self-distance is 0 on both paths -- except size 0, which both entry points reject
     * as incomparable (ph_digest_is_comparable() requires size > 0) rather than reporting
     * a distance of 0. */
    int expected_self = (size > 0) ? 0 : -1;
    ASSERT_INT_EQ(expected_self, ph_hamming_distance_digest(&a, &a));
    ASSERT_INT_EQ(expected_self, ph_hamming_distance_digest_scalar(&a, &a));
}

static void test_hamming_distance_equivalence(void) {
    static const int sizes[] = {0, 1, 2, 7, 8, 9, 15, 16, 17, 31, 32, 33, 63, 64, 65, 127, 128};
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        run_hamming_case((uint8_t)sizes[i]);
    }

    /* Identical digests, and fully-flipped digests, at a representative size. */
    ph_digest_t a = make_bits_digest(64, fill_gradient);
    ph_digest_t b = a;
    for (int i = 0; i < 64; i++) {
        b.data[i] = (uint8_t)~b.data[i];
    }
    ASSERT_INT_EQ(ph_hamming_distance_digest(&a, &b), ph_hamming_distance_digest_scalar(&a, &b));
    ASSERT_INT_EQ(512, ph_hamming_distance_digest(&a, &b)); /* 64 bytes fully flipped */

    PASS("test_hamming_distance_equivalence");
}

int main(void) {
    test_grayscale_equivalence();
    test_grayscale_weight_limits();
    test_fold_equivalence();
    test_hamming_distance_equivalence();

    printf("\nAll SIMD/scalar equivalence tests passed!\n");
    return 0;
}
