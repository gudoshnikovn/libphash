/* Build separately from the library without LTO. See docs/development.md. */
#define _POSIX_C_SOURCE 200809L
#include "libphash.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef __ARM_NEON
#    include <arm_neon.h>
#endif
#ifdef __AVX2__
#    include <immintrin.h>
#endif
#ifdef NDEBUG
#    error Keep result verification enabled
#endif

enum {
    repeats = 31,
};

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e6 + t.tv_nsec / 1000.;
}

static int order(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static void measure(const char *name, size_t n, int pairs, void (*run)(int), int mode) {
    double samples[repeats];
    size_t loops = 1 + 16384 / n;
    for (int r = -3; r < repeats; r++) {
        double start = now();
        for (size_t k = 0; k < loops; k++) {
            run(mode);
        }
        if (r >= 0) {
            samples[r] = (now() - start) / loops;
        }
    }
    qsort(samples, repeats, sizeof(double), order);
    double us = samples[repeats / 2];
    printf("%s,%s,%zu,%.4f,%.3f\n", name, pairs ? "pairs" : "many", n, us, n / us);
}

static uint64_t seed = 42;

static uint64_t random_word(void) {
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return seed;
}

static size_t n;
static int pairs;
static uint64_t *a, *b;
static uint8_t *out;
static uint16_t *medium;
static uint32_t *wide;

static void words(int mode) {
    if (mode == 4) {
        ph_error_t e = pairs ? ph_hamming_distance_pairs(a, n, b, n, out, n)
                             : ph_hamming_distance_many(a[0], b, n, out, n);
        assert(e == PH_SUCCESS);
        return;
    }
    if (mode == 1) {
        if (pairs) {
            for (size_t k = 0; k < n; k++) {
                out[k] = (uint8_t)__builtin_popcountll(a[k] ^ b[k]);
            }
        } else {
            uint64_t query = a[0];
            for (size_t k = 0; k < n; k++) {
                out[k] = (uint8_t)__builtin_popcountll(query ^ b[k]);
            }
        }
        return;
    }
    if (mode == 2) {
        if (pairs) {
            for (size_t k = 0; k < n; k++) {
                medium[k] = (uint16_t)__builtin_popcountll(a[k] ^ b[k]);
            }
        } else {
            uint64_t query = a[0];
            for (size_t k = 0; k < n; k++) {
                medium[k] = (uint16_t)__builtin_popcountll(query ^ b[k]);
            }
        }
        return;
    }
    if (mode == 3) {
        if (pairs) {
            for (size_t k = 0; k < n; k++) {
                wide[k] = (uint32_t)__builtin_popcountll(a[k] ^ b[k]);
            }
        } else {
            uint64_t query = a[0];
            for (size_t k = 0; k < n; k++) {
                wide[k] = (uint32_t)__builtin_popcountll(query ^ b[k]);
            }
        }
        return;
    }
    size_t i = 0;
    if (mode == 5) {
#ifdef __ARM_NEON
        for (; i + 2 <= n; i += 2) {
            uint64x2_t x = pairs ? vld1q_u64(a + i) : vdupq_n_u64(a[0]);
            uint8x16_t bits = vcntq_u8(vreinterpretq_u8_u64(veorq_u64(x, vld1q_u64(b + i))));
            uint64x2_t sums = vpaddlq_u32(vpaddlq_u16(vpaddlq_u8(bits)));
            out[i] = (uint8_t)vgetq_lane_u64(sums, 0);
            out[i + 1] = (uint8_t)vgetq_lane_u64(sums, 1);
        }
#elif defined(__AVX2__)
        __m128i lut = _mm_setr_epi8(0, 1, 1, 2, 1, 2, 2, 3, 1, 2, 2, 3, 2, 3, 3, 4);
        __m256i table = _mm256_broadcastsi128_si256(lut), mask = _mm256_set1_epi8(15);
        for (; i + 4 <= n; i += 4) {
            __m256i x =
                pairs ? _mm256_loadu_si256((const __m256i *)(a + i)) : _mm256_set1_epi64x(a[0]);
            x = _mm256_xor_si256(x, _mm256_loadu_si256((const __m256i *)(b + i)));
            __m256i lo = _mm256_shuffle_epi8(table, _mm256_and_si256(mask, x));
            __m256i hi =
                _mm256_shuffle_epi8(table, _mm256_and_si256(mask, _mm256_srli_epi16(x, 4)));
            __m256i sums = _mm256_sad_epu8(_mm256_add_epi8(lo, hi), _mm256_setzero_si256());
            uint64_t lanes[4];
            memcpy(lanes, &sums, sizeof(lanes));
            for (int j = 0; j < 4; j++) {
                out[i + j] = (uint8_t)lanes[j];
            }
        }
#endif
    }
    for (; i < n; i++) {
        uint64_t x = a[pairs ? i : 0];
        if (mode == 0) {
            out[i] = (uint8_t)ph_hamming_distance(x, b[i]);
        } else {
            out[i] = (uint8_t)__builtin_popcountll(x ^ b[i]);
        }
    }
}

static void bench_words(void) {
    a = malloc(n * 8);
    b = malloc(n * 8);
    out = malloc(n);
    medium = malloc(n * 2);
    wide = malloc(n * 4);
    assert(a && b && out && medium && wide);
    for (size_t i = 0; i < n; i++) {
        a[i] = random_word();
        b[i] = random_word();
    }
    const char *names[] = {"scalar", "pop8", "pop16", "pop32", "api",
#ifdef __ARM_NEON
                           "neon"
#elif defined(__AVX2__)
                           "avx2"
#endif
    };
    for (pairs = 0; pairs <= 1; pairs++) {
        for (size_t m = 0; m < sizeof(names) / sizeof(*names); m++) {
            memset(out, 255, n);
            measure(names[m], n, pairs, words, (int)m);
            for (size_t i = 0; i < n; i++) {
                unsigned value = m == 2 ? medium[i] : m == 3 ? wide[i] : out[i];
                assert(value == (unsigned)ph_hamming_distance(a[pairs ? i : 0], b[i]));
            }
        }
    }
    free(a);
    free(b);
    free(out);
    free(medium);
    free(wide);
}

static ph_digest_t *d;
static double *scores;
static ph_error_t *errors;
static ph_digest_column_t c;

static void digests(int mode) {
    if (mode == 0) {
        for (size_t i = 0; i < n; i++) {
            errors[i] = ph_digest_compare(&d[pairs ? i : 0], &d[n + i], &scores[i]);
        }
    } else if (mode == 1) {
        assert(ph_digest_compare_pairs(d, n, d + n, n, scores, errors, n) == PH_SUCCESS);
    } else {
        ph_digest_column_t right = c;
        right.data += n * c.digest_size;
        right.statuses += n;
        assert((pairs ? ph_batch_column_compare_pairs(&c, &right, scores, errors, n)
                      : ph_batch_column_compare_many(d, &right, scores, errors, n)) == PH_SUCCESS);
    }
}

static void bench_digest(ph_algorithm_t algorithm, int block) {
    ph_context_t *ctx = NULL;
    ph_config_t config;
    assert(ph_create(&ctx) == PH_SUCCESS);
    assert(ph_config_init(&config, sizeof(config)) == PH_SUCCESS);
    config.block_size = block;
    assert(ph_context_set_config(ctx, &config) == PH_SUCCESS);
    c = (ph_digest_column_t){.struct_size = sizeof(c),
                            .algorithm = algorithm,
                            .revision = ph_algorithm_revision(algorithm),
                            .count = n};
    assert(ph_digest_info(ctx, algorithm, &c.digest_size, &c.kind) == PH_SUCCESS);
    ph_free(ctx);
    size_t size = c.digest_size;
    d = calloc(2 * n, sizeof(*d));
    uint8_t *bytes = malloc(2 * n * size);
    ph_error_t *statuses = calloc(2 * n, sizeof(*statuses));
    scores = malloc(n * sizeof(*scores));
    errors = malloc(n * sizeof(*errors));
    assert(d && bytes && statuses && scores && errors);
    c.data = bytes;
    c.statuses = statuses;
    for (size_t i = 0; i < 2 * n; i++) {
        d[i].algorithm = algorithm;
        d[i].revision = c.revision;
        d[i].size = size;
        d[i].kind = c.kind;
        for (size_t j = 0; j < size; j++) {
            d[i].data[j] = (uint8_t)random_word();
        }
        memcpy(bytes + i * size, d[i].data, size);
    }
    const char *methods[] = {"scalar", "array", "column"};
    for (pairs = 0; pairs <= 1; pairs++) {
        for (int mode = 0; mode < 3; mode++) {
            if (mode == 1 && !pairs) {
                continue; /* The array call takes pairs only. */
            }
            char label[100];
            snprintf(label, sizeof(label), "%s-%zu-%s", ph_algorithm_name(algorithm), size,
                     methods[mode]);
            measure(label, n, pairs, digests, mode);
            for (size_t i = 0; i < n; i++) {
                double ref;
                assert(ph_digest_compare(&d[pairs ? i : 0], &d[n + i], &ref) == PH_SUCCESS);
                assert(errors[i] == PH_SUCCESS && scores[i] == ref);
            }
        }
    }
    if (algorithm == PH_ALGO_PHASH) {
        int rates[] = {1, 10, 100, 500, 1000};
        for (size_t k = 0; k < 5; k++) {
            for (int clustered = 0; clustered < 2; clustered++) {
                for (size_t i = 0; i < n; i++) {
                    statuses[n + i] =
                        (clustered ? i * 1000 / n : random_word() % 1000) < (unsigned)rates[k]
                            ? PH_ERR_IO
                            : PH_SUCCESS;
                }
                char label[100];
                snprintf(label, sizeof(label), "errors-%d-per-mille-%s", rates[k],
                         clustered ? "block" : "random");
                pairs = 0;
                measure(label, n, pairs, digests, 2);
                for (size_t i = 0; i < n; i++) {
                    assert(errors[i] == statuses[n + i] &&
                           !!isnan(scores[i]) == (errors[i] != PH_SUCCESS));
                }
            }
        }
    }
    free(d);
    free(bytes);
    free(statuses);
    free(scores);
    free(errors);
}

/* Include access to a finished batch, with output buffers reused in both paths. */
static ph_batch_t *batch;
static ph_error_t *source;
static ph_digest_t query_digest;

static void access_batch(int expand) {
    if (expand) {
        for (size_t i = 0; i < n; i++) {
            source[i] = ph_batch_get_digest(batch, i, PH_ALGO_PHASH, &d[i]);
            errors[i] = ph_digest_compare(&query_digest, &d[i], &scores[i]);
        }
    } else {
        ph_digest_column_t view;
        assert(ph_batch_get_column(batch, PH_ALGO_PHASH, &view, sizeof(view)) == PH_SUCCESS);
        assert(ph_batch_column_compare_many(&query_digest, &view, scores, errors, n) == PH_SUCCESS);
    }
}

static void bench_batch(void) {
    n = 4096;
    uint8_t pixels[2][32 * 32 * 3];
    for (size_t i = 0; i < sizeof(pixels[0]); i++) {
        pixels[0][i] = (uint8_t)random_word();
        pixels[1][i] = (uint8_t)random_word();
    }
    ph_pixel_layout_t layout;
    assert(ph_pixel_layout_init(&layout, sizeof(layout)) == PH_SUCCESS);
    layout.format = PH_PIXEL_RGB;
    ph_batch_pixels_t *inputs = calloc(n, sizeof(*inputs));
    d = calloc(n, sizeof(*d));
    source = malloc(n * sizeof(*source));
    scores = malloc(n * sizeof(*scores));
    errors = malloc(n * sizeof(*errors));
    assert(inputs && d && source && scores && errors);
    for (size_t i = 0; i < n; i++) {
        inputs[i] = (ph_batch_pixels_t){pixels[i % 2], 32, 32, &layout};
    }
    ph_algorithm_t algorithm = PH_ALGO_PHASH;
    assert(ph_batch_create(&batch, &algorithm, 1) == PH_SUCCESS);
    assert(ph_batch_hash_pixels(batch, inputs, n) == PH_SUCCESS);
    assert(ph_batch_get_digest(batch, 0, algorithm, &query_digest) == PH_SUCCESS);
    measure("expand-compare", n, 0, access_batch, 1);
    for (size_t i = 0; i < n; i++) {
        assert(source[i] == PH_SUCCESS && errors[i] == PH_SUCCESS);
    }
    measure("borrow-compare", n, 0, access_batch, 0);
    for (size_t i = 0; i < n; i++) {
        double ref;
        assert(ph_digest_compare(&query_digest, &d[i], &ref) == PH_SUCCESS);
        assert(errors[i] == PH_SUCCESS && scores[i] == ref);
    }
    ph_batch_free(batch);
    free(inputs);
    free(d);
    free(source);
    free(scores);
    free(errors);
}

int main(void) {
    puts("method,operation,n,median_us,million_per_s");
    const size_t sizes[] = {7, 64, 1024, 16384, 100000, 500000, 1000000, 16000003};
    for (size_t k = 0; k < sizeof(sizes) / sizeof(*sizes); k++) {
        n = sizes[k];
        bench_words();
    }
    n = 1000000;
    bench_digest(PH_ALGO_PHASH, 8);
    n = 32768;
    bench_digest(PH_ALGO_BMH, 8);
    bench_digest(PH_ALGO_BMH, 17);
    bench_digest(PH_ALGO_BMH, 32);
    bench_digest(PH_ALGO_RADIAL, 8);
    bench_digest(PH_ALGO_COLOR_HASH, 8);
    bench_digest(PH_ALGO_COLOR_MOMENTS, 8);
    bench_batch();
    return 0;
}
