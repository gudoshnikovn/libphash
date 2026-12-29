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

static void measure(const char *name, size_t n, void (*run)(int), int mode) {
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
    printf("%s,%zu,%.4f,%.3f\n", name, n, us, n / us);
}

static uint64_t seed = 42;

static uint64_t random_word(void) {
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return seed;
}

static size_t n;
static uint64_t query;
static uint64_t *b;
static uint8_t *out;
static uint16_t *medium;
static uint32_t *wide;

static void words(int mode) {
    if (mode == 4) {
        assert(ph_hamming_distance_many(query, b, n, out, n) == PH_SUCCESS);
        return;
    }
    if (mode == 1) {
        for (size_t k = 0; k < n; k++) {
            out[k] = (uint8_t)__builtin_popcountll(query ^ b[k]);
        }
        return;
    }
    if (mode == 2) {
        for (size_t k = 0; k < n; k++) {
            medium[k] = (uint16_t)__builtin_popcountll(query ^ b[k]);
        }
        return;
    }
    if (mode == 3) {
        for (size_t k = 0; k < n; k++) {
            wide[k] = (uint32_t)__builtin_popcountll(query ^ b[k]);
        }
        return;
    }
    size_t i = 0;
    if (mode == 5) {
#ifdef __ARM_NEON
        uint64x2_t x = vdupq_n_u64(query);
        for (; i + 2 <= n; i += 2) {
            uint8x16_t bits = vcntq_u8(vreinterpretq_u8_u64(veorq_u64(x, vld1q_u64(b + i))));
            uint64x2_t sums = vpaddlq_u32(vpaddlq_u16(vpaddlq_u8(bits)));
            out[i] = (uint8_t)vgetq_lane_u64(sums, 0);
            out[i + 1] = (uint8_t)vgetq_lane_u64(sums, 1);
        }
#elif defined(__AVX2__)
        __m128i lut = _mm_setr_epi8(0, 1, 1, 2, 1, 2, 2, 3, 1, 2, 2, 3, 2, 3, 3, 4);
        __m256i table = _mm256_broadcastsi128_si256(lut), mask = _mm256_set1_epi8(15);
        for (; i + 4 <= n; i += 4) {
            __m256i x = _mm256_xor_si256(_mm256_set1_epi64x(query),
                                         _mm256_loadu_si256((const __m256i *)(b + i)));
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
        out[i] = (uint8_t)(mode == 0 ? ph_hamming_distance(query, b[i])
                                     : __builtin_popcountll(query ^ b[i]));
    }
}

/* The search for hashes within a distance, against the distances of all plus a scan. */
static size_t *indices;
static uint8_t *near_by;
static size_t matches;
static int limit;

static void search(int within) {
    if (within) {
        assert(ph_hamming_distance_within(query, b, n, limit, indices, near_by, n, &matches) ==
               PH_SUCCESS);
        return;
    }
    assert(ph_hamming_distance_many(query, b, n, out, n) == PH_SUCCESS);
    size_t k = 0;
    for (size_t i = 0; i < n; i++) {
        if (out[i] <= limit) {
            indices[k] = i;
            near_by[k++] = out[i];
        }
    }
    matches = k;
}

static void bench_words(void) {
    b = malloc(n * 8);
    out = malloc(n);
    medium = malloc(n * 2);
    wide = malloc(n * 4);
    indices = calloc(n, sizeof(*indices));
    near_by = calloc(n, 1);
    assert(b && out && medium && wide && indices && near_by);
    query = random_word();
    for (size_t i = 0; i < n; i++) {
        b[i] = random_word();
    }
    const char *names[] = {"scalar", "pop8", "pop16", "pop32", "api",
#ifdef __ARM_NEON
                           "neon"
#elif defined(__AVX2__)
                           "avx2"
#endif
    };
    for (size_t m = 0; m < sizeof(names) / sizeof(*names); m++) {
        memset(out, 255, n);
        measure(names[m], n, words, (int)m);
        for (size_t i = 0; i < n; i++) {
            unsigned value = m == 2 ? medium[i] : m == 3 ? wide[i] : out[i];
            assert(value == (unsigned)ph_hamming_distance(query, b[i]));
        }
    }
    /* On random words: none, about 1 in 1000, 1 in 100, 1 in 10, half, and all. */
    const int limits[] = {8, 19, 22, 26, 31, 64};
    for (size_t k = 0; k < sizeof(limits) / sizeof(*limits); k++) {
        limit = limits[k];
        for (int within = 0; within <= 1; within++) {
            search(within);
            char label[100];
            snprintf(label, sizeof(label), "%s-%d-%.2f%%", within ? "within" : "distances-scan",
                     limit, 100. * matches / n);
            measure(label, n, search, within);
            size_t found = 0;
            for (size_t i = 0; i < n; i++) {
                int distance = ph_hamming_distance(query, b[i]);
                if (distance <= limit) {
                    assert(indices[found] == i && near_by[found] == distance);
                    found++;
                }
            }
            assert(found == matches);
        }
    }
    free(b);
    free(out);
    free(medium);
    free(wide);
    free(indices);
    free(near_by);
}

static ph_digest_t *d;
static double *scores;
static ph_error_t *errors;
static ph_digest_column_t c;
static ph_digest_t query_digest;

static void digests(int mode) {
    if (mode == 0) {
        for (size_t i = 0; i < n; i++) {
            errors[i] = ph_digest_compare(&query_digest, &d[i], &scores[i]);
        }
    } else {
        assert(ph_digest_column_compare_many(&query_digest, &c, scores, errors, n) == PH_SUCCESS);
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
    d = calloc(n, sizeof(*d));
    uint8_t *bytes = malloc(n * size);
    ph_error_t *statuses = calloc(n, sizeof(*statuses));
    scores = malloc(n * sizeof(*scores));
    errors = malloc(n * sizeof(*errors));
    assert(d && bytes && statuses && scores && errors);
    c.data = bytes;
    c.statuses = statuses;
    for (size_t i = 0; i < n; i++) {
        d[i].algorithm = algorithm;
        d[i].revision = c.revision;
        d[i].size = size;
        d[i].kind = c.kind;
        for (size_t j = 0; j < size; j++) {
            d[i].data[j] = (uint8_t)random_word();
        }
        memcpy(bytes + i * size, d[i].data, size);
    }
    query_digest = d[0];
    query_digest.data[0] ^= 0x55;
    for (int column = 0; column <= 1; column++) {
        char label[100];
        snprintf(label, sizeof(label), "%s-%zu-%s", ph_algorithm_name(algorithm), size,
                 column ? "column" : "scalar");
        measure(label, n, digests, column);
        for (size_t i = 0; i < n; i++) {
            double ref;
            assert(ph_digest_compare(&query_digest, &d[i], &ref) == PH_SUCCESS);
            assert(errors[i] == PH_SUCCESS && scores[i] == ref);
        }
    }
    if (algorithm == PH_ALGO_PHASH) {
        int rates[] = {1, 10, 100, 500, 1000};
        for (size_t k = 0; k < 5; k++) {
            for (int clustered = 0; clustered < 2; clustered++) {
                for (size_t i = 0; i < n; i++) {
                    statuses[i] =
                        (clustered ? i * 1000 / n : random_word() % 1000) < (unsigned)rates[k]
                            ? PH_ERR_IO
                            : PH_SUCCESS;
                }
                char label[100];
                snprintf(label, sizeof(label), "errors-%d-per-mille-%s", rates[k],
                         clustered ? "block" : "random");
                measure(label, n, digests, 1);
                for (size_t i = 0; i < n; i++) {
                    assert(errors[i] == statuses[i] &&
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

static void access_batch(int mode) {
    if (mode == 2) {
        assert(ph_batch_get_hashes(batch, PH_ALGO_PHASH, b, errors, n) == PH_SUCCESS);
        assert(ph_hamming_distance_many(query, b, n, out, n) == PH_SUCCESS);
    } else if (mode == 1) {
        for (size_t i = 0; i < n; i++) {
            source[i] = ph_batch_get_digest(batch, i, PH_ALGO_PHASH, &d[i]);
            errors[i] = ph_digest_compare(&query_digest, &d[i], &scores[i]);
        }
    } else {
        ph_digest_column_t view;
        assert(ph_batch_get_column(batch, PH_ALGO_PHASH, &view, sizeof(view)) == PH_SUCCESS);
        assert(ph_digest_column_compare_many(&query_digest, &view, scores, errors, n) == PH_SUCCESS);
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
    measure("expand-compare", n, access_batch, 1);
    for (size_t i = 0; i < n; i++) {
        assert(source[i] == PH_SUCCESS && errors[i] == PH_SUCCESS);
    }
    measure("borrow-compare", n, access_batch, 0);
    for (size_t i = 0; i < n; i++) {
        double ref;
        assert(ph_digest_compare(&query_digest, &d[i], &ref) == PH_SUCCESS);
        assert(errors[i] == PH_SUCCESS && scores[i] == ref);
    }
    b = malloc(n * sizeof(*b));
    out = malloc(n);
    assert(b && out);
    assert(ph_batch_get_hashes(batch, algorithm, b, errors, n) == PH_SUCCESS);
    query = b[0];
    measure("hashes-compare", n, access_batch, 2);
    for (size_t i = 0; i < n; i++) {
        assert(errors[i] == PH_SUCCESS && out[i] == scores[i]);
    }
    free(b);
    free(out);
    ph_batch_free(batch);
    free(inputs);
    free(d);
    free(source);
    free(scores);
    free(errors);
}

int main(void) {
    puts("method,n,median_us,million_per_s");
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
