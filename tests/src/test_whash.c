#include "hashes/hashes.h"
#include "image/image.h"
#include "libphash.h"
#include "test_macros.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void test_whash_e2e() {
    ph_context_t *ctx = NULL;
    uint64_t hash1, hash2;

    ASSERT_OK(ph_create(&ctx));
    ASSERT_OK(ph_load_from_file(ctx, TEST_DATA_DIR "/photo.jpeg"));

    // FAST mode (default or explicit)
    ph_context_set_whash_mode(ctx, PH_WHASH_FAST);
    ASSERT_OK(ph_compute_whash(ctx, &hash1));

    uint64_t hash_copy;
    ph_context_t *ctx_copy = NULL;
    ASSERT_OK(ph_create(&ctx_copy));
    ASSERT_OK(ph_load_from_file(ctx_copy, TEST_DATA_DIR "/photo_copy.jpeg"));
    ph_context_set_whash_mode(ctx_copy, PH_WHASH_FAST);
    ASSERT_OK(ph_compute_whash(ctx_copy, &hash_copy));
    ASSERT_UINT64_EQ(hash1, hash_copy);

    // FULL mode
    ph_context_set_whash_mode(ctx, PH_WHASH_FULL);
    ASSERT_OK(ph_compute_whash(ctx, &hash1));

    ph_context_set_whash_mode(ctx_copy, PH_WHASH_FULL);
    ASSERT_OK(ph_compute_whash(ctx_copy, &hash2));
    ASSERT_UINT64_EQ(hash1, hash2);

    ph_free(ctx);
    ph_free(ctx_copy);
    PASS("test_whash_e2e");
}

/* On a solid fill every block sum is the median, and the whole group stays clear. */
void test_whash_of_a_solid_fill() {
    enum {
        W = 64,
    };

    uint8_t pixels[W * W * 3];
    memset(pixels, 137, sizeof(pixels));

    for (int enable = 0; enable < 2; enable++) {
        uint64_t hash = 0xDEADBEEFDEADBEEFULL;
        ph_context_t *ctx = NULL;
        ASSERT_OK(ph_create(&ctx));
        ASSERT_OK(ph_context_set_whash_remove_max_haar_ll(ctx, enable));
        ASSERT_OK(ph_load_from_pixels(ctx, pixels, W, W, 3, 0));
        ASSERT_OK(ph_compute_whash(ctx, &hash));
        ASSERT_UINT64_EQ(0ULL, hash);
        ph_free(ctx);
    }

    PASS("test_whash_of_a_solid_fill");
}

static int compare_u64(const void *a, const void *b) {
    const uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

/* wHash by its definition, in integers: the LL band of a side x side grid is, up to a
 * constant factor, the sum of each block of an 8x8 division; a bit is set above the
 * median, and the values equal to it share the bit that leaves the count nearer to 32,
 * clear when both are as near. */
static uint64_t reference_whash(const uint8_t *grid, int side) {
    uint64_t sums[64] = {0}, sorted[64];
    for (int i = 0; i < side * side; i++) {
        sums[i / side * 8 / side * 8 + i % side * 8 / side] += grid[i];
    }
    memcpy(sorted, sums, sizeof(sorted));
    qsort(sorted, 64, sizeof(sorted[0]), compare_u64);

    uint64_t strict = 0, inclusive = 0;
    int above = 0, at_least = 0;
    for (int i = 0; i < 64; i++) {
        if (sums[i] > sorted[32]) {
            strict |= 1ULL << i;
            above++;
        }
        if (sums[i] >= sorted[32]) {
            inclusive |= 1ULL << i;
            at_least++;
        }
    }
    return abs(at_least - 32) < abs(above - 32) ? inclusive : strict;
}

/* Hashes the image in `mode` with remove_max_haar_ll off and on; both must be `want`. */
static void check_whash(const uint8_t *px, int w, int h, int channels, ph_whash_mode_t mode,
                        uint64_t want, const char *what) {
    for (int remove = 0; remove <= 1; remove++) {
        ph_context_t *ctx = NULL;
        uint64_t got = 0;
        ASSERT_OK(ph_create(&ctx));
        ASSERT_OK(ph_load_from_pixels(ctx, px, w, h, channels, 0));
        ASSERT_OK(ph_context_set_whash_mode(ctx, mode));
        ASSERT_OK(ph_context_set_whash_remove_max_haar_ll(ctx, remove));
        ASSERT_OK(ph_compute_whash(ctx, &got));
        ASSERT_MSG(got == want,
                   "%s, %dx%d c=%d mode %d remove_max_haar_ll %d: got %016llx, want %016llx", what,
                   w, h, channels, (int)mode, remove, (unsigned long long)got,
                   (unsigned long long)want);
        ph_free(ctx);
    }
}

/* Grayscale images whose sides make each mode's grid exact without a resampler: FAST takes
 * the rounded mean of whole cells of a multiple of 16, FULL the image itself when it is a
 * square with a power of two for its side. Low contrast makes equal sums common. */
static void test_whash_matches_the_integer_reference(void) {
    static const int dims[][2] = {{16, 16}, {32, 48}, {80, 64},  {8, 8},
                                  {32, 32}, {64, 64}, {256, 256}};
    static const int contrasts[] = {256, 16, 4, 2};
    static uint8_t px[256 * 256];
    ph_test_rng_t rng = ph_test_rng(0x5EED1u);
    for (unsigned d = 0; d < sizeof(dims) / sizeof(dims[0]); d++) {
        const int w = dims[d][0], h = dims[d][1];
        for (unsigned c = 0; c < sizeof(contrasts) / sizeof(contrasts[0]); c++) {
            for (int round = 0; round < 50; round++) {
                const int base = (int)(ph_test_rng_next(&rng) % (257u - (unsigned)contrasts[c]));
                for (int i = 0; i < w * h; i++) {
                    px[i] = (uint8_t)(base + ph_test_rng_byte(&rng) % contrasts[c]);
                }
                if (w % 16 == 0 && h % 16 == 0) {
                    uint8_t grid[256];
                    const int cw = w / 16, ch = h / 16;
                    for (int i = 0; i < 256; i++) {
                        int sum = 0;
                        for (int k = 0; k < cw * ch; k++) {
                            sum += px[(i / 16 * ch + k / cw) * w + i % 16 * cw + k % cw];
                        }
                        grid[i] = (uint8_t)((2 * sum + cw * ch) / (2 * cw * ch));
                    }
                    check_whash(px, w, h, 1, PH_WHASH_FAST, reference_whash(grid, 16), "random");
                }
                if (w == h) {
                    check_whash(px, w, h, 1, PH_WHASH_FULL, reference_whash(px, w), "random");
                }
            }
        }
    }
    PASS("test_whash_matches_the_integer_reference");
}

/* FULL on the sides that need a resampler: around every power of two the scale is chosen
 * from, non-square, 1, 3 and 4 channels. The grid comes from ph_resize_box(). */
static void test_whash_full_scale_choice(void) {
    static const int dims[][2] = {{1, 1},     {7, 5},     {8, 8},     {9, 13},
                                  {16, 17},   {33, 31},   {64, 100},  {127, 129},
                                  {200, 256}, {257, 300}, {511, 513}, {640, 480}};
    static const int channels[] = {1, 3, 4};
    ph_test_rng_t rng = ph_test_rng(0x5EED1u);
    for (unsigned di = 0; di < sizeof(dims) / sizeof(dims[0]); di++) {
        const int w = dims[di][0], h = dims[di][1];
        int side = 8;
        while (side * 2 <= w && side * 2 <= h) {
            side *= 2;
        }
        uint8_t *px = (uint8_t *)malloc((size_t)w * h * 4);
        uint8_t *grid = (uint8_t *)malloc((size_t)side * side);
        ASSERT(px && grid);
        for (unsigned ci = 0; ci < sizeof(channels) / sizeof(channels[0]); ci++) {
            const int ch = channels[ci];
            for (int pattern = 0; pattern < 3; pattern++) {
                for (int i = 0; i < w * h * ch; i++) {
                    const int x = i / ch % w, y = i / ch / w;
                    px[i] = pattern == 0   ? ph_test_rng_byte(&rng)
                            : pattern == 1 ? (uint8_t)(x * 37 + y * 91 + x * y)
                                           : (uint8_t)((x / 3 + y / 5) % 2 ? 255 : 0);
                }
                ph_context_t *ctx = NULL;
                ASSERT_OK(ph_create(&ctx));
                ASSERT_OK(ph_load_from_pixels(ctx, px, w, h, ch, 0));
                const uint8_t *gray = ph_get_gray(ctx);
                ASSERT(gray && ph_resize_box(gray, w, h, grid, side, side));
                ph_free(ctx);
                check_whash(px, w, h, ch, PH_WHASH_FULL, reference_whash(grid, side), "resized");
            }
        }
        free(px);
        free(grid);
    }
    PASS("test_whash_full_scale_choice");
}

/* Blocks of equal sum made of different pixels are equal, and share one bit: 20 black
 * blocks, and 44 whose four pixels sum to 170 in random parts. A Haar level in float rounds
 * some of the 44 apart. In a 16x16 image both modes read the pixels as they are. */
static void test_whash_equal_sums_share_a_bit(void) {
    enum {
        DARK = 20,
        SUM = 170,
    };

    ph_test_rng_t rng = ph_test_rng(0xC0FFEEu);
    for (int round = 0; round < 20; round++) {
        uint8_t px[256] = {0};
        for (int i = DARK; i < 64; i++) {
            uint8_t *block = &px[i / 8 * 32 + i % 8 * 2];
            const int a = ph_test_rng_byte(&rng) % 56;
            const int b = ph_test_rng_byte(&rng) % 56;
            const int c = ph_test_rng_byte(&rng) % 56;
            block[0] = (uint8_t)a;
            block[1] = (uint8_t)b;
            block[16] = (uint8_t)c;
            block[17] = (uint8_t)(SUM - a - b - c);
        }
        check_whash(px, 16, 16, 1, PH_WHASH_FAST, UINT64_MAX << DARK, "equal sums");
        check_whash(px, 16, 16, 1, PH_WHASH_FULL, UINT64_MAX << DARK, "equal sums");
    }
    PASS("test_whash_equal_sums_share_a_bit");
}

static void test_whash_median_ties(void) {
    uint64_t sums[64];
    for (int i = 0; i < 64; i++) {
        sums[i] = 1;
    }
    ASSERT_UINT64_EQ(0, ph_median_bitpack(sums, 64));
    sums[0] = 0;
    ASSERT_UINT64_EQ(UINT64_MAX - 1, ph_median_bitpack(sums, 64));
    sums[0] = 2;
    ASSERT_UINT64_EQ(1, ph_median_bitpack(sums, 64));
    sums[63] = 0;
    ASSERT_UINT64_EQ(1, ph_median_bitpack(sums, 64));
    /* Values past 32 bits, one apart. */
    sums[0] = (UINT64_C(1) << 38) + 1;
    sums[1] = UINT64_C(1) << 38;
    ASSERT_UINT64_EQ(3, ph_median_bitpack(sums, 64));
    ASSERT_UINT64_EQ(1, ph_median_bitpack(sums, 2));
    PASS("test_whash_median_ties");
}

int main() {
    test_whash_median_ties();
    test_whash_matches_the_integer_reference();
    test_whash_full_scale_choice();
    test_whash_equal_sums_share_a_bit();
    test_whash_e2e();
    test_whash_of_a_solid_fill();
    return 0;
}
