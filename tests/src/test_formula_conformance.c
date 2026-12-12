/*
 * test_formula_conformance.c
 *
 * Checks the library's maths against the formulas its sources state, on synthetic input
 * whose correct answer is known independently -- not against hash bits of a photograph.
 *
 * The distinction is the whole point. A wrong bit in the hash of a photo could be the
 * resampler, the grayscale weights, rounding, or the algorithm; there is no way to tell.
 * A wrong DCT coefficient on a known matrix is unambiguous.
 *
 * Sources, cited in full in docs/references.md:
 *   [Z10] Zauner, "Implementation and Benchmarking of Perceptual Image Hash Functions",
 *         FH Hagenberg, 2010 -- definitions 3.1-3.3 (DCT), 3.9 (block mean threshold),
 *         3.10 (DCT hash threshold), section 3.1.4 (block mean method 1).
 *   [SO95] Stricker & Orengo, "Similarity of color images", SPIE 2420, 1995 -- the three
 *         colour moments, via the restatement named in docs/references.md.
 *
 * Where the code deliberately departs from a source, the test says so in a comment and
 * pins the implemented behaviour, so a change is a visible decision, not a silent drift.
 */

#include "digest.h"
#include "hashes/hashes.h"
#include "image/image.h"
#include "libphash.h"
#include "test_macros.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Coefficients are sums of up to 1024 products of a float matrix with byte data, so the
 * accumulated error is compared relative to the magnitude of the terms, not absolutely. */
static void assert_close(double got, double want, double tol, const char *what) {
    double diff = fabs(got - want);
    ASSERT_MSG(diff <= tol, "%s: got %.6f, want %.6f (|diff| %.6g > tol %.6g)", what, got, want,
               diff, tol);
}

/* ============================================================================
 * DCT -- [Z10] definitions 3.2 and 3.3
 * ========================================================================= */

/* [Z10] definition 3.3: c[n,m] = sqrt(2/N) * cos((2m+1) * n * pi / 2N), with row 0
 * scaled by 1/sqrt(2) so the matrix is orthonormal. Written out here from the thesis
 * rather than copied from phash.c: a transcription of the source is the reference, a
 * copy of the code would only prove the code equals itself. */
static double dct_matrix_entry(int n, int m, int N) {
    double scale = (n == 0) ? sqrt(1.0 / N) : sqrt(2.0 / N);
    return scale * cos((2.0 * m + 1.0) * n * M_PI / (2.0 * N));
}

static void test_dct_matrix_matches_definition(void) {
    const float *m = ph_get_dct_matrix_32();
    ASSERT_PTR_NOT_NULL((void *)m);

    for (int n = 0; n < 32; n++) {
        for (int col = 0; col < 32; col++) {
            assert_close(m[n * 32 + col], dct_matrix_entry(n, col, 32), 1e-6,
                         "DCT matrix entry vs definition 3.3");
        }
    }
    printf("test_dct_matrix_matches_definition: PASSED\n");
}

static void test_dct_matrix_is_orthonormal(void) {
    const float *m = ph_get_dct_matrix_32();

    /* The 2-D transform in [Z10] equation 3.4 is M * I * M', which only inverts and only
     * preserves energy if M is orthonormal. */
    for (int i = 0; i < 32; i++) {
        for (int j = i; j < 32; j++) {
            double dot = 0.0;
            for (int k = 0; k < 32; k++) {
                dot += (double)m[i * 32 + k] * (double)m[j * 32 + k];
            }
            assert_close(dot, (i == j) ? 1.0 : 0.0, 1e-5, "DCT row orthonormality");
        }
    }
    printf("test_dct_matrix_is_orthonormal: PASSED\n");
}

/* Direct O(N^4) evaluation of the separable 2-D transform, straight from the definition:
 *   X[u][v] = sum_k sum_l c[u,k] * c[v,l] * x[k][l]
 * Slow on purpose -- it shares no structure with the two-pass implementation, so an
 * error in the latter's index arithmetic cannot hide in it. */
static double dct2_direct(const uint8_t *input, int N, int u, int v) {
    double sum = 0.0;
    for (int k = 0; k < N; k++) {
        for (int l = 0; l < N; l++) {
            sum += dct_matrix_entry(u, k, N) * dct_matrix_entry(v, l, N) * (double)input[k * N + l];
        }
    }
    return sum;
}

static void check_dct2_against_definition(const char *label, const uint8_t *input) {
    const int N = 32, R = 8;
    float out[8 * 8], exact[8 * 8];
    ASSERT_OK(ph_dct2_partial(ph_get_dct_matrix_32(), input, N, R, out));

    for (int u = 0; u < R; u++) {
        for (int v = 0; v < R; v++) {
            double want = dct2_direct(input, N, u, v);
            /* Single-precision accumulation over 32 terms of magnitude ~255, twice. */
            assert_close(out[u * R + v], want, 0.05, "ph_dct2_partial vs the 2-D definition");
            exact[u * R + v] = (float)want;
        }
    }
    /* The tolerance is in coefficient units, and alone it says nothing about the hash: on
     * a block without structure, differences far inside it flip bits. For these inputs
     * the single-precision transform must give the hash of the exact one. */
    uint64_t got = ph_median_bitpack_margin(out, R * R, 1, PH_PHASH_MEDIAN_MARGIN);
    uint64_t want = ph_median_bitpack_margin(exact, R * R, 1, PH_PHASH_MEDIAN_MARGIN);
    ASSERT_MSG(got == want, "%s: hash %016llx, from the definition %016llx", label,
               (unsigned long long)got, (unsigned long long)want);
}

static void test_dct2_partial_matches_direct_definition(void) {
    const int N = 32;
    uint8_t input[32 * 32];

    ph_test_rng_t rng = ph_test_rng(0x9E3779B9u);
    for (int i = 0; i < N * N; i++) {
        input[i] = ph_test_rng_byte(&rng);
    }
    check_dct2_against_definition("random", input);

    for (int y = 0; y < N; y++) {
        for (int x = 0; x < N; x++) {
            input[y * N + x] = (uint8_t)(x * 5 + y * 3);
        }
    }
    check_dct2_against_definition("gradient", input);

    printf("test_dct2_partial_matches_direct_definition: PASSED\n");
}

static void test_dct2_of_constant_image(void) {
    const int N = 32, R = 8;
    const uint8_t value = 200;
    uint8_t input[32 * 32];
    memset(input, value, sizeof(input));

    float out[8 * 8];
    ASSERT_OK(ph_dct2_partial(ph_get_dct_matrix_32(), input, N, R, out));

    /* A constant image has all its energy in DC. With an orthonormal matrix,
     * X[0][0] = (1/sqrt(N))^2 * N^2 * v = N * v, and every other coefficient is zero
     * because every row but the first sums to zero. */
    assert_close(out[0], (double)N * value, 0.05, "DC coefficient of a constant image");
    for (int i = 1; i < R * R; i++) {
        assert_close(out[i], 0.0, 0.05, "AC coefficient of a constant image");
    }

    /* The degenerate case, at its most extreme: DC is 6400 and all 63 AC coefficients
     * are 0, so the median -- taken over the AC terms alone, as pHash does -- is 0, and
     * every AC bit is then decided by float rounding noise rather than by the image.
     * Leaving DC out of the median does not help here and is not meant to: a solid
     * colour has no structure to hash, which is Starkweather's "completely flat image
     * information" as quoted in docs/references.md. The DC bit is set, as always. */
    uint64_t hash = ph_median_bitpack_margin(out, R * R, 1, 0.0f);
    ASSERT(hash & 1u); /* bit 0 is DC, and it is set */

    printf("test_dct2_of_constant_image: PASSED\n");
}

static void test_dct_dc_coefficient_dominates_and_its_bit_is_constant(void) {
    /* DC is sqrt(N)*N times the mean brightness, so it is non-negative and, for any image
     * that is not pathological, larger in magnitude than every AC coefficient. It is
     * therefore above the median every time and its bit is 1 every time: one of the 64
     * bits carries no information, and the hash is effectively 63 bits wide.
     *
     * That is pHash's behaviour too -- it crops the block at (0,0) and thresholds all 64
     * values -- so it is a property of the algorithm rather than a divergence, and
     * removing the dead bit either way measurably hurts. See
     * test_dct_median_ignores_dc_without_changing_the_hash() below and docs/algorithm-provenance.md
     * section 3.
     *
     * Asserted over three unrelated synthetic images. */
    const int N = 32, R = 8;
    uint8_t input[32 * 32];

    for (int variant = 0; variant < 3; variant++) {
        for (int y = 0; y < N; y++) {
            for (int x = 0; x < N; x++) {
                int v;
                switch (variant) {
                    case 0:
                        v = (x * 255) / (N - 1);
                        break; /* gradient */
                    case 1:
                        v = ((x / 4) + (y / 4)) % 2 ? 230 : 25;
                        break; /* checkerboard */
                    default:
                        v = (x * y * 7 + 13) & 0xFF;
                        break; /* texture */
                }
                input[y * N + x] = (uint8_t)v;
            }
        }

        float out[8 * 8];
        ASSERT_OK(ph_dct2_partial(ph_get_dct_matrix_32(), input, N, R, out));

        ASSERT(out[0] > 0.0f);
        for (int i = 1; i < R * R; i++) {
            ASSERT_MSG(fabs(out[i]) < (double)out[0],
                       "variant %d: AC coefficient %d (%.3f) is not below DC (%.3f)", variant, i,
                       (double)out[i], (double)out[0]);
        }

        uint64_t hash = ph_median_bitpack_margin(out, R * R, 1, 0.0f);
        ASSERT(hash & 1u);
    }

    printf("test_dct_dc_coefficient_dominates_and_its_bit_is_constant: PASSED\n");
}

static void test_dct_median_ignores_dc_without_changing_the_hash(void) {
    /* pHash takes the median over the 63 AC coefficients, not over all 64, and so does
     * this code. This pins how little that changes, because the usual argument
     * for it -- that including DC "drags the median" -- is false. A median is not dragged
     * by an outlier.
     *
     * With the 64 values sorted ascending as v0..v63 and DC the largest, the median of
     * all 64 is (v31 + v32) / 2 and the median of the 63 without DC is v31. Nothing lies
     * strictly between them, so the same values clear the threshold and the hash is
     * identical -- unless v31 and v32 are so close that the float average of the two
     * rounds to v32 itself, at which point v32 clears the lower threshold and not the
     * higher one. That is the only way the two can disagree, and it costs one bit.
     *
     * Measured on the real fixtures in tests/data: identical on all of them. It shows up
     * here only on the symmetric checkerboard, where two coefficients tie to within a
     * float ulp. */
    const int N = 32, R = 8;
    uint8_t input[32 * 32];

    for (int variant = 0; variant < 4; variant++) {
        uint32_t state = 0x9E3779B9u + (uint32_t)variant * 2654435761u;
        for (int i = 0; i < N * N; i++) {
            state = state * 1664525u + 1013904223u;
            switch (variant) {
                case 0:
                    input[i] = (uint8_t)(state >> 24);
                    break; /* noise */
                case 1:
                    input[i] = (uint8_t)((i % N) * 255 / (N - 1));
                    break; /* gradient */
                case 2:
                    input[i] = (uint8_t)(((i / N) / 3 + (i % N) / 3) % 2 ? 240 : 12);
                    break; /* symmetric checkerboard -- ties */
                default:
                    input[i] = (uint8_t)(128 + (int)(60.0 * sin(i * 0.21)));
                    break;
            }
        }

        float out[8 * 8];
        ASSERT_OK(ph_dct2_partial(ph_get_dct_matrix_32(), input, N, R, out));

        uint64_t with_dc = ph_median_bitpack_margin(out, R * R, 0, 0.0f);
        uint64_t without_dc = ph_median_bitpack_margin(out, R * R, 1, 0.0f);

        uint64_t diff = with_dc ^ without_dc;
        int changed = 0;
        for (uint64_t d = diff; d; d &= d - 1) {
            changed++;
        }
        ASSERT_MSG(changed <= 1,
                   "variant %d: leaving DC out of the median moved %d bits (%016llx vs "
                   "%016llx). At most one bit can move, and only on a tie between the two "
                   "middle coefficients -- check whether DC is still the maximum",
                   variant, changed, (unsigned long long)with_dc, (unsigned long long)without_dc);
        /* Whatever moved, it was not the DC bit: DC is above either threshold. */
        ASSERT((diff & 1u) == 0);
    }

    printf("test_dct_median_ignores_dc_without_changing_the_hash: PASSED\n");
}

static void test_dct2_concentrates_a_single_cosine(void) {
    const int N = 32, R = 8;
    const int freq = 3;
    uint8_t input[32 * 32];

    /* A pure horizontal cosine at frequency `freq`: constant down each column, so all
     * the energy must land in row 0 of the output, at column `freq`. Quantising to bytes
     * makes the value inexact, so the assertion is on where the energy is, not on how
     * much -- which is what "the transform separates frequencies" actually means. */
    for (int y = 0; y < N; y++) {
        for (int x = 0; x < N; x++) {
            double v = 127.5 + 127.0 * cos((2.0 * x + 1.0) * freq * M_PI / (2.0 * N));
            input[y * N + x] = (uint8_t)(v + 0.5);
        }
    }

    float out[8 * 8];
    ASSERT_OK(ph_dct2_partial(ph_get_dct_matrix_32(), input, N, R, out));

    double target = fabs(out[0 * R + freq]);
    for (int u = 0; u < R; u++) {
        for (int v = 0; v < R; v++) {
            if (u == 0 && v == freq) {
                continue;
            }
            if (u == 0 && v == 0) {
                continue; /* DC carries the offset of the cosine */
            }
            ASSERT_MSG(fabs(out[u * R + v]) <= target * 0.01,
                       "energy leaked to coefficient (%d,%d): %.3f vs %.3f", u, v,
                       (double)out[u * R + v], target);
        }
    }
    printf("test_dct2_concentrates_a_single_cosine: PASSED\n");
}

/* ============================================================================
 * Haar -- no primary source, so this checks the transform's defining properties
 * ========================================================================= */

/* ---------------------------------------------------------------------------
 * The 1-D DCT the radial hash applies to its variance vector
 * ------------------------------------------------------------------------ */

static double dct1_direct(const double *x, int n, int k) {
    double sum = 0.0;
    for (int i = 0; i < n; i++) {
        sum += x[i] * cos(M_PI * (2.0 * i + 1.0) * k / (2.0 * n));
    }
    return sum * (k == 0 ? 1.0 / sqrt((double)n) : sqrt(2.0 / (double)n));
}

static void test_dct1_partial_matches_direct_definition(void) {
    /* The transform the source calls for -- "applying the DCT to the radial variance
     * vector", of which "the first 40 coefficients ... form the radial hash vector"
     * ([Z10] 3.1.3) -- against DCT-II written straight out, on a vector the size the
     * algorithm actually uses. */
    const int N = 180, K = 40;
    double in[180];

    uint32_t state = 0x9E3779B9u;
    for (int i = 0; i < N; i++) {
        state = state * 1664525u + 1013904223u;
        in[i] = (double)(state >> 8) / 4096.0; /* non-negative, like a variance */
    }

    double out[40];
    ASSERT_OK(ph_dct1d_partial(in, N, K, out));
    for (int k = 0; k < K; k++) {
        assert_close(out[k], dct1_direct(in, N, k), 1e-9, "ph_dct1d_partial vs the definition");
    }

    printf("test_dct1_partial_matches_direct_definition: PASSED\n");
}

static void test_dct1_of_a_constant_vector(void) {
    /* All the energy in coefficient 0, nothing anywhere else -- the property that makes
     * a flat image produce an all-zero radial digest rather than quantisation noise. */
    const int N = 180, K = 40;
    double in[180];
    for (int i = 0; i < N; i++) {
        in[i] = 7.5;
    }

    double out[40];
    ASSERT_OK(ph_dct1d_partial(in, N, K, out));
    assert_close(out[0], 7.5 * sqrt((double)N), 1e-9, "coefficient 0 of a constant vector");
    for (int k = 1; k < K; k++) {
        assert_close(out[k], 0.0, 1e-9, "AC coefficient of a constant vector");
    }

    printf("test_dct1_of_a_constant_vector: PASSED\n");
}

static void test_dct1_rejects_more_coefficients_than_it_has(void) {
    /* A DCT of an n-element vector has n coefficients; asking for more is refused rather
     * than answered with whatever is past the end of the input. */
    double in[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    double out[16] = {0};
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_dct1d_partial(in, 8, 9, out));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_dct1d_partial(in, 8, 0, out));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_dct1d_partial(NULL, 8, 4, out));
    ASSERT_FLOAT_EQ(0.0, out[0], 1e-12); /* nothing written on any of them */

    printf("test_dct1_rejects_more_coefficients_than_it_has: PASSED\n");
}

static void test_haar_is_orthonormal(void) {
    /* An orthonormal transform preserves energy. For the normalisation used here --
     * both the sum and the difference divided by sqrt(2) -- this holds exactly:
     * ((a+b)^2 + (a-b)^2) / 2 == a^2 + b^2. The check catches a wrong scale factor
     * (1/2 instead of 1/sqrt(2) is the usual one), which the step signal below would
     * not: a wrong scale still puts zeros in the high band. Every size the cascade
     * uses. */
    ph_test_rng_t rng = ph_test_rng(0x12345678u);
    for (int n = 2; n <= 64; n *= 2) {
        float data[64], temp[64];
        double before = 0.0, after = 0.0;
        for (int i = 0; i < n; i++) {
            data[i] = (float)(ph_test_rng_byte(&rng) / 255.0);
            before += (double)data[i] * data[i];
        }
        ph_haar_1d_float(data, n, temp);
        for (int i = 0; i < n; i++) {
            after += (double)data[i] * data[i];
        }
        assert_close(after, before, 1e-4, "Haar energy preservation");
    }
    printf("test_haar_is_orthonormal: PASSED\n");
}

static void test_haar_on_a_step_signal(void) {
    /* [0,0,0,0,1,1,1,1]: the low half must be the scaled averages and the high half the
     * differences, which are zero everywhere because each pair is constant. */
    float data[8] = {0, 0, 0, 0, 1, 1, 1, 1};
    float temp[8];
    const double s = 1.0 / sqrt(2.0);

    ph_haar_1d_float(data, 8, temp);

    assert_close(data[0], 0.0, 1e-6, "Haar step: average of (0,0)");
    assert_close(data[1], 0.0, 1e-6, "Haar step: average of (0,0)");
    assert_close(data[2], 2.0 * s, 1e-6, "Haar step: average of (1,1)");
    assert_close(data[3], 2.0 * s, 1e-6, "Haar step: average of (1,1)");
    for (int i = 4; i < 8; i++) {
        assert_close(data[i], 0.0, 1e-6, "Haar step: detail within a constant pair");
    }

    /* A pair that differs: the detail is the difference, first minus second, scaled. */
    float pair[2] = {100.0f, 50.0f};
    ph_haar_1d_float(pair, 2, temp);
    assert_close(pair[0], 150.0 * s, 1e-4, "Haar pair: sum");
    assert_close(pair[1], 50.0 * s, 1e-4, "Haar pair: difference, first minus second");

    printf("test_haar_on_a_step_signal: PASSED\n");
}

/* ============================================================================
 * Block means -- [Z10] section 3.1.4, method 1
 * ========================================================================= */

static void test_block_means_on_an_exact_multiple(void) {
    /* The easy case: the dimensions are an exact multiple of the grid, so "the mean of
     * each block" is unambiguous and the resampler has to reproduce it exactly.
     * test_block_means_on_a_non_multiple() below is the one that matters. */
    const int W = 64, H = 64, G = 8, B = W / G;
    uint8_t *src = (uint8_t *)malloc((size_t)W * H);
    ASSERT_PTR_NOT_NULL(src);

    uint32_t state = 0xDEADBEEFu;
    for (int i = 0; i < W * H; i++) {
        state = state * 1664525u + 1013904223u;
        src[i] = (uint8_t)(state >> 24);
    }

    uint8_t got[64];
    ph_resize_box(src, W, H, got, G, G);

    for (int by = 0; by < G; by++) {
        for (int bx = 0; bx < G; bx++) {
            unsigned sum = 0;
            for (int y = 0; y < B; y++) {
                for (int x = 0; x < B; x++) {
                    sum += src[(by * B + y) * W + (bx * B + x)];
                }
            }
            double want = (double)sum / (B * B);
            /* One level of slack for the resampler's rounding of the same mean. */
            assert_close(got[by * G + bx], want, 1.0, "box resample equals the block mean");
        }
    }

    free(src);
    printf("test_block_means_on_an_exact_multiple: PASSED\n");
}

/* The step the source has and this library does not, and why it is not needed.
 *
 * Yang, Gu and Niu's step (a) normalises the image to a preset size before blocking, and
 * both implementations of the paper do it at 256x256. This library resamples straight to
 * the block grid instead, which is only equivalent if the resampler computes a true area
 * average -- otherwise the block mean of a source whose dimensions are not a multiple of
 * the grid is not a block mean at all.
 *
 * It does. ph_resize_box() is stb_image_resize2 with STBIR_FILTER_BOX, whose support
 * scales with the ratio, so each output pixel is the coverage-weighted average of exactly
 * the source region behind it, fractional edges included. This test states that as an
 * invariant on deliberately awkward sizes, because it is what licenses skipping the
 * normalisation step -- and it is the better end of the trade: going through a 256x256
 * intermediate adds a resampling stage that rounds to integer pixels and gains nothing
 * measured on the corpus (separability 5.42 against 5.43). It also constrains the grid
 * to divisors of the preset. */
static double exact_fractional_block_mean(const uint8_t *img, int w, int h, int bx, int by,
                                          int grid) {
    double x0 = (double)bx * w / grid, x1 = (double)(bx + 1) * w / grid;
    double y0 = (double)by * h / grid, y1 = (double)(by + 1) * h / grid;
    double sum = 0.0, weight = 0.0;
    for (int y = (int)floor(y0); y < (int)ceil(y1); y++) {
        double wy = fmin(y + 1.0, y1) - fmax((double)y, y0);
        if (wy <= 0.0) {
            continue;
        }
        for (int x = (int)floor(x0); x < (int)ceil(x1); x++) {
            double wx = fmin(x + 1.0, x1) - fmax((double)x, x0);
            if (wx <= 0.0) {
                continue;
            }
            sum += wx * wy * img[(size_t)y * w + x];
            weight += wx * wy;
        }
    }
    return weight > 0.0 ? sum / weight : 0.0;
}

static void test_block_means_on_a_non_multiple(void) {
    static const int SIZES[][2] = {{100, 100}, {401, 239}, {37, 53}, {64, 64}};
    const int G = 8;

    for (size_t c = 0; c < sizeof(SIZES) / sizeof(SIZES[0]); c++) {
        int w = SIZES[c][0], h = SIZES[c][1];
        uint8_t *src = (uint8_t *)malloc((size_t)w * h);
        ASSERT_PTR_NOT_NULL(src);
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                src[(size_t)y * w + x] = (uint8_t)((x * 7 + y * 13 + ((x * y) % 29) * 3) & 0xFF);
            }
        }

        uint8_t got[64];
        ph_resize_box(src, w, h, got, G, G);

        for (int by = 0; by < G; by++) {
            for (int bx = 0; bx < G; bx++) {
                double want = exact_fractional_block_mean(src, w, h, bx, by, G);
                /* Half a level: the resampler rounds the same mean into a byte. Note this
                 * holds no less tightly for 401x239 than for 64x64. */
                ASSERT_MSG(fabs((double)got[by * G + bx] - want) <= 0.51,
                           "%dx%d block (%d,%d): box resample gave %d, the exact "
                           "area-weighted block mean is %.3f",
                           w, h, bx, by, got[by * G + bx], want);
            }
        }
        free(src);
    }

    printf("test_block_means_on_a_non_multiple: PASSED\n");
}

static int bmh_bits_set(const uint8_t *pixels, int w, int h, int block_size) {
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    ASSERT_OK(ph_context_set_block_params(ctx, block_size));
    ASSERT_OK(ph_load_from_pixels(ctx, pixels, w, h, 3, 0));
    ph_digest_t d;
    ASSERT_OK(ph_compute_bmh(ctx, &d));
    int bits = 0;
    for (int i = 0; i < d.size * 8; i++) {
        bits += (d.data[i / 8] >> (i % 8)) & 1;
    }
    ph_free(ctx);
    return bits;
}

static void test_bmh_thresholds_on_the_median(void) {
    /* [Z10] equation 3.9 thresholds each block against the MEDIAN of the block means,
     * which is what makes the bit distribution balanced by construction. OpenCV's
     * BlockMeanHash uses the arithmetic mean, in a variable it calls `median`. Two inputs, because
     * the balance holds exactly on one and not on the other, and the difference is worth pinning
     * rather than discovering later. */
    const int W = 64, H = 64;
    uint8_t *pixels = (uint8_t *)malloc((size_t)W * H * 3);
    ASSERT_PTR_NOT_NULL(pixels);

    /* 1. Distinct block values: a staircase, one step per block row and column, so the
     * 64 blocks of an 8x8 grid take 64 different values. Here the median splits the
     * blocks exactly in half -- 32 bits set, whatever the values are. */
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            int block = (y / 8) * 8 + (x / 8);
            uint8_t v = (uint8_t)(2 + block * 3); /* 2..191, all distinct */
            size_t o = ((size_t)y * W + x) * 3;
            pixels[o] = pixels[o + 1] = pixels[o + 2] = v;
        }
    }
    int bits = bmh_bits_set(pixels, W, H, 8);
    ASSERT_MSG(bits == 32, "BMH set %d of 64 bits on distinct block values, expected 32", bits);

    /* 2. An input where mean and median differ: the top 8 rows white, the rest near-black.
     * The mean is dragged to about 40 by the 8 bright blocks and only those 8 clear it.
     * The median is 10, and every block is >= 10, so all 64 bits are set. Both hashes are
     * degenerate on this image -- the point is which rule produced it, and that ties are
     * what stop the median from balancing. Fifty-six blocks share one value here; no
     * threshold can split them. */
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            uint8_t v = (y < 8) ? 255 : 10;
            size_t o = ((size_t)y * W + x) * 3;
            pixels[o] = pixels[o + 1] = pixels[o + 2] = v;
        }
    }
    bits = bmh_bits_set(pixels, W, H, 8);
    ASSERT_MSG(bits == 64,
               "BMH set %d of 64 bits on the tie-heavy image; the median rule sets all "
               "64, the arithmetic mean would set 8",
               bits);

    free(pixels);
    printf("test_bmh_thresholds_on_the_median: PASSED\n");
}

static void test_colour_moments_match_the_definitions(void) {
    /* Four values in one channel: {0, 0, 0, 100}. By hand:
     *   mean = 25
     *   variance = (3*(-25)^2 + 75^2) / 4 = (1875 + 5625) / 4 = 1875
     *   sd = sqrt(1875) = 43.301270...
     *   third central moment = (3*(-25)^3 + 75^3) / 4 = (-46875 + 421875) / 4 = 93750
     *   skew = cbrt(93750) = 45.428835...  (positive: the tail is to the right) */
    uint8_t rgb[4 * 3] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 100, 0, 0};

    ph_channel_moments_t all[PH_COLOR_CHANNELS];
    ph_compute_moments(rgb, 4, 3, all);
    ph_channel_moments_t m = all[0];
    assert_close(m.mean, 25.0 / sqrt(2.0), 1e-9, "colour moment 1 (mean)");
    assert_close(m.std_dev, sqrt(1875.0) / sqrt(2.0), 1e-9, "colour moment 2 (standard deviation)");
    assert_close(m.skew, cbrt(93750.0) / sqrt(2.0), 1e-9, "colour moment 3 (skewness)");

    /* The mirrored distribution {100, 100, 100, 0} must give the same magnitude of skew
     * with the opposite sign. cbrt(), not pow(x, 1/3), is what makes this work. */
    uint8_t mirrored[4 * 3] = {100, 0, 0, 100, 0, 0, 100, 0, 0, 0, 0, 0};
    ph_compute_moments(mirrored, 4, 3, all);
    ph_channel_moments_t n = all[0];
    assert_close(n.mean, 75.0 / sqrt(2.0), 1e-9, "mirrored mean");
    assert_close(n.std_dev, sqrt(1875.0) / sqrt(2.0), 1e-9, "mirrored standard deviation");
    assert_close(n.skew, -cbrt(93750.0) / sqrt(2.0), 1e-9, "mirrored skewness is negative");

    printf("test_colour_moments_match_the_definitions: PASSED\n");
}

/* Mirrored channel distributions have third moments of equal magnitude and opposite
 * sign; the digest keeps that sign (signed 16-bit big-endian fixed point), so the two
 * digests must differ. */
static void test_colour_moments_digest_keeps_the_skew_sign(void) {
    /* Two 2x2 images differing only in that mirroring: one is 3/4 black with a bright
     * pixel, the other 3/4 bright with a black one. Their third moments are equal in
     * magnitude and opposite in sign. */
    uint8_t a[4 * 3] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 100, 100, 100};
    uint8_t b[4 * 3] = {100, 100, 100, 100, 100, 100, 100, 100, 100, 0, 0, 0};

    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));

    ph_digest_t da, db;
    ASSERT_OK(ph_load_from_pixels(ctx, a, 2, 2, 3, 0));
    ASSERT_OK(ph_compute_color_moments_hash(ctx, &da));
    ASSERT_OK(ph_load_from_pixels(ctx, b, 2, 2, 3, 0));
    ASSERT_OK(ph_compute_color_moments_hash(ctx, &db));

    ASSERT_INT_EQ(PH_COLOR_MOMENTS_DIGEST_BYTES, da.size);
    ASSERT_INT_EQ(PH_DIGEST_KIND_VECTOR16, da.kind);

    for (int c = 0; c < PH_COLOR_CHANNELS; c++) {
        int at = (c * PH_COLOR_MOMENTS + 2) * PH_COLOR_MOMENT_BYTES;
        double sa = (double)ph_read_i16_be(&da.data[at]) / (double)PH_VECTOR16_SCALE;
        double sb = (double)ph_read_i16_be(&db.data[at]) / (double)PH_VECTOR16_SCALE;

        /* Opposite signs, equal magnitudes -- and the magnitude is the definition's. */
        if (c < 2) {
            ASSERT(sa == 0 && sb == 0);
            continue;
        }
        ASSERT(sa > 0.0);
        ASSERT(sb < 0.0);
        assert_close(sa, cbrt(93750.0) * sqrt(3.0) / 4, 0.01, "skewness of the darker image");
        assert_close(sb, -cbrt(93750.0) * sqrt(3.0) / 4, 0.01, "skewness of the mirrored image");
    }

    /* The whole point: mirrored distributions are different digests. */
    ASSERT(memcmp(da.data, db.data, da.size) != 0);

    ph_free(ctx);
    printf("test_colour_moments_digest_keeps_the_skew_sign: PASSED\n");
}

/* The encoding itself: big-endian signed fixed point, decodable back to the values that
 * ph_compute_moments() produced, to within the 1/128 resolution. */
static void test_colour_moments_digest_round_trips_the_values(void) {
    /* A deliberately lopsided image, so none of the nine moments is zero or degenerate. */
    enum {
        W = 8,
        H = 8,
    };

    uint8_t px[W * H * 3];
    for (int i = 0; i < W * H; i++) {
        px[i * 3 + 0] = (uint8_t)(i < 50 ? 10 : 240);
        px[i * 3 + 1] = (uint8_t)(i * 3 % 256);
        px[i * 3 + 2] = (uint8_t)(i < 8 ? 250 : 4);
    }

    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    ASSERT_OK(ph_load_from_pixels(ctx, px, W, H, 3, 0));

    ph_digest_t d;
    ASSERT_OK(ph_compute_color_moments_hash(ctx, &d));

    ph_channel_moments_t all[PH_COLOR_CHANNELS];
    ph_compute_moments(px, W * H, 3, all);
    for (int c = 0; c < PH_COLOR_CHANNELS; c++) {
        const ph_channel_moments_t m = all[c];
        const double expected[PH_COLOR_MOMENTS] = {m.mean, m.std_dev, m.skew};
        for (int k = 0; k < PH_COLOR_MOMENTS; k++) {
            int at = (c * PH_COLOR_MOMENTS + k) * PH_COLOR_MOMENT_BYTES;
            double got = (double)ph_read_i16_be(&d.data[at]) / (double)PH_VECTOR16_SCALE;
            /* Half a quantisation step is the most rounding can cost. */
            assert_close(got, expected[k], 0.5 / PH_VECTOR16_SCALE, "round-tripped moment");
        }
    }

    ph_free(ctx);
    printf("test_colour_moments_digest_round_trips_the_values: PASSED\n");
}

/* ph_l2_distance() must read the pairs, not the bytes. Comparing a 16-bit vector
 * byte-wise returns a plausible number that means nothing, which is the reason
 * PH_DIGEST_KIND_VECTOR16 exists as a separate tag. */
static void test_l2_distance_decodes_sixteen_bit_vectors(void) {
    ph_digest_t a, b;
    memset(&a, 0, sizeof(a));
    memset(&b, 0, sizeof(b));
    a.size = b.size = 4;
    a.kind = b.kind = (uint8_t)PH_DIGEST_KIND_VECTOR16;

    /* Two features each: a = (+1, -1), b = (0, 0), in units of 1/128. */
    a.data[0] = 0x00;
    a.data[1] = 0x80; /* +128 -> +1.0 */
    a.data[2] = 0xFF;
    a.data[3] = 0x80; /* -128 -> -1.0 */

    /* Distance is sqrt(1^2 + 1^2) in feature units, not in bytes. */
    assert_close(ph_l2_distance(&a, &b), sqrt(2.0), 1e-9, "16-bit L2 in feature units");

    /* A sign that a byte-wise reading would get wrong: -1.0 encodes as 0xFF80, whose
     * bytes read unsigned are 255 and 128 -- a byte-wise L2 against zero would report
     * sqrt(128^2 + 255^2 + 128^2) rather than sqrt(2). */
    ph_digest_t only_negative;
    memset(&only_negative, 0, sizeof(only_negative));
    only_negative.size = 2;
    only_negative.kind = (uint8_t)PH_DIGEST_KIND_VECTOR16;
    only_negative.data[0] = 0xFF;
    only_negative.data[1] = 0x80;

    ph_digest_t zero;
    memset(&zero, 0, sizeof(zero));
    zero.size = 2;
    zero.kind = (uint8_t)PH_DIGEST_KIND_VECTOR16;
    assert_close(ph_l2_distance(&only_negative, &zero), 1.0, 1e-9, "a negative feature");

    /* An odd length cannot be a whole number of features, and is refused. */
    ph_digest_t odd = zero;
    odd.size = 3;
    ph_digest_t odd2 = odd;
    ASSERT(ph_l2_distance(&odd, &odd2) < 0.0);

    /* Mixing the two encodings is refused rather than silently reinterpreted. */
    ph_digest_t bytes = zero;
    bytes.kind = (uint8_t)PH_DIGEST_KIND_VECTOR;
    ASSERT(ph_l2_distance(&zero, &bytes) < 0.0);

    /* A hand-filled FFI digest leaves kind at 0 and must keep working: byte-wise when
     * both sides are unspecified, decoded when the other side says VECTOR16. */
    ph_digest_t unspecified = zero;
    unspecified.kind = (uint8_t)PH_DIGEST_KIND_UNSPECIFIED;
    ASSERT(ph_l2_distance(&only_negative, &unspecified) >= 0.0);

    printf("test_l2_distance_decodes_sixteen_bit_vectors: PASSED\n");
}

int main(void) {
    test_dct_matrix_matches_definition();
    test_dct_matrix_is_orthonormal();
    test_dct2_partial_matches_direct_definition();
    test_dct2_of_constant_image();
    test_dct_dc_coefficient_dominates_and_its_bit_is_constant();
    test_dct_median_ignores_dc_without_changing_the_hash();
    test_dct2_concentrates_a_single_cosine();
    test_dct1_partial_matches_direct_definition();
    test_dct1_of_a_constant_vector();
    test_dct1_rejects_more_coefficients_than_it_has();
    test_haar_is_orthonormal();
    test_haar_on_a_step_signal();
    test_block_means_on_an_exact_multiple();
    test_block_means_on_a_non_multiple();
    test_bmh_thresholds_on_the_median();
    test_colour_moments_match_the_definitions();
    test_colour_moments_digest_keeps_the_skew_sign();
    test_colour_moments_digest_round_trips_the_values();
    test_l2_distance_decodes_sixteen_bit_vectors();
    printf("ALL FORMULA CONFORMANCE TESTS PASSED\n");
    return 0;
}
