#include "libphash.h"
#include "test_macros.h"

static void hamming(void) {
    enum {
        N = 1000003,
    };

    static uint64_t a[N], b[N];
    static uint8_t out[N + 1];
    uint64_t seed = 17;
    b[1] = UINT64_MAX;
    b[2] = 1;
    for (size_t i = 3; i < N; i++) {
        seed = seed * UINT64_C(6364136223846793005) + 1;
        a[i] = seed;
        b[i] = seed ^ (seed >> 17);
    }
    for (size_t n = 0; n <= N; n = n < 129 ? n + 1 : n == 129 ? N : N + 1) {
        out[n] = 255;
        ASSERT_OK(ph_hamming_distance_many(0, b, n, out, n));
        for (size_t i = 0; i < n; i++) {
            ASSERT(out[i] == ph_hamming_distance(0, b[i]));
        }
        ASSERT(out[n] == 255);
        ASSERT_OK(ph_hamming_distance_pairs(a, n, b, n, out, n));
        for (size_t i = 0; i < n; i++) {
            ASSERT(out[i] == ph_hamming_distance(a[i], b[i]));
        }
        ASSERT(out[n] == 255);
    }
    ASSERT_OK(ph_hamming_distance_many(0, NULL, 0, NULL, 0));
    ASSERT_OK(ph_hamming_distance_pairs(NULL, 0, NULL, 0, NULL, 0));
    out[0] = 123;
    ASSERT(ph_hamming_distance_many(0, NULL, 1, out, 1) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_hamming_distance_many(0, b, 1, NULL, 1) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_hamming_distance_many(0, b, 1, out, 0) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_hamming_distance_many(0, b, SIZE_MAX, out, SIZE_MAX) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_hamming_distance_pairs(a, 0, b, 1, out, 1) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_hamming_distance_pairs(a, 1, b, 1, out, 0) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_hamming_distance_pairs(NULL, 1, b, 1, out, 1) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_hamming_distance_pairs(a, 1, NULL, 1, out, 1) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_hamming_distance_pairs(a, 1, b, 1, NULL, 1) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_hamming_distance_pairs(a, SIZE_MAX, b, SIZE_MAX, out, SIZE_MAX) ==
           PH_ERR_INVALID_ARGUMENT);
    ASSERT(out[0] == 123);
}

static void check_arrays(void) {
    ph_digest_t a[10], b[10];
    for (int i = 0; i < 10; i++) {
        a[i] = (ph_digest_t){.size = 8, .kind = PH_DIGEST_KIND_BITS, .revision = 1};
        b[i] = a[i];
        b[i].data[0] = (uint8_t)i;
    }
    b[1].revision = 2;
    b[2].algorithm = PH_ALGO_DHASH;
    b[3].size = 200;
    b[4].revision = 0;
    b[4].algorithm = PH_ALGO_DHASH;
    a[5].kind = b[5].kind = PH_DIGEST_KIND_VECTOR;
    a[6].kind = b[6].kind = PH_DIGEST_KIND_COEFFICIENTS;
    a[7].kind = b[7].kind = PH_DIGEST_KIND_VECTOR16;
    a[7].size = b[7].size = 7;
    a[8].kind = b[8].kind = 255;
    double scores[11] = {[10] = 23};
    ph_error_t statuses[11] = {[10] = PH_ERR_IO};
    ASSERT_OK(ph_digest_compare_pairs(a, 10, b, 10, scores, statuses, 10));
    for (size_t i = 0; i < 10; i++) {
        double expected = 0;
        ph_error_t err = ph_digest_compare(&a[i], &b[i], &expected);
        ASSERT(statuses[i] == err);
        ASSERT(err == PH_SUCCESS ? scores[i] == expected : isnan(scores[i]));
    }
    ASSERT(scores[10] == 23 && statuses[10] == PH_ERR_IO);
    ASSERT(statuses[1] == PH_ERR_REVISION_MISMATCH && statuses[4] == PH_SUCCESS);
    ASSERT(statuses[6] == PH_ERR_NO_STRUCTURE);
    ASSERT_OK(ph_digest_compare_pairs(NULL, 0, NULL, 0, NULL, NULL, 0));
    ASSERT(ph_digest_compare_pairs(a, 1, b, 2, scores, statuses, 2) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_digest_compare_pairs(a, 1, b, 1, NULL, statuses, 1) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_digest_compare_pairs(a, 1, b, 1, scores, NULL, 1) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_digest_compare_pairs(NULL, 1, b, 1, scores, statuses, 1) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_digest_compare_pairs(a, 1, NULL, 1, scores, statuses, 1) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_digest_compare_pairs(a, 2, b, 2, scores, statuses, 1) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_digest_compare_pairs(a, SIZE_MAX / sizeof(*a) + 1, b, SIZE_MAX / sizeof(*a) + 1,
                                   scores, statuses, SIZE_MAX) == PH_ERR_INVALID_ARGUMENT);
}

static void columns(void) {
    uint8_t bytes[33] = {0};
    const ph_error_t l[] = {PH_SUCCESS, PH_ERR_IO, PH_SUCCESS, PH_SUCCESS};
    const ph_error_t r[] = {PH_SUCCESS, PH_ERR_CANCELLED, PH_ERR_REQUIRES_COLOR, PH_SUCCESS};
    ph_digest_column_t a = {sizeof(a),   bytes + 1,           l, 4,  8,
                            PH_ALGO_BMH, PH_DIGEST_KIND_BITS, 1, {0}};
    ph_digest_column_t b = a;
    b.statuses = r;
    bytes[25] = 7;
    ph_digest_t query = {.kind = PH_DIGEST_KIND_BITS, .size = 8};
    double s[5] = {[4] = 3};
    ph_error_t e[5] = {[4] = PH_ERR_IO};
    ASSERT_OK(ph_batch_column_compare_many(&query, &b, s, e, 4));
    ASSERT(s[0] == 0 && s[3] == 3 && isnan(s[1]) && isnan(s[2]));
    ASSERT(e[1] == PH_ERR_CANCELLED && e[2] == PH_ERR_REQUIRES_COLOR);
    ASSERT_OK(ph_batch_column_compare_pairs(&a, &b, s, e, 4));
    ASSERT(s[3] == 0 && e[1] == PH_ERR_IO && e[2] == PH_ERR_REQUIRES_COLOR);
    b.revision++;
    ASSERT_OK(ph_batch_column_compare_pairs(&a, &b, s, e, 4));
    ASSERT(e[0] == PH_ERR_REVISION_MISMATCH && isnan(s[0]) && e[1] == PH_ERR_IO);
    b.revision--;
    b.digest_size = 2;
    ASSERT_OK(ph_batch_column_compare_pairs(&a, &b, s, e, 4));
    ASSERT(e[3] == PH_ERR_INVALID_ARGUMENT && isnan(s[3]));
    b = a;
    b.algorithm = PH_ALGO_AHASH;
    ASSERT_OK(ph_batch_column_compare_pairs(&a, &b, s, e, 4));
    ASSERT(e[0] == PH_ERR_INVALID_ARGUMENT);
    ASSERT(s[4] == 3 && e[4] == PH_ERR_IO);
    b.count = 0;
    b.data = NULL;
    b.statuses = NULL;
    ASSERT_OK(ph_batch_column_compare_many(NULL, &b, NULL, NULL, 0));
    ASSERT_OK(ph_batch_column_compare_pairs(&b, &b, NULL, NULL, 0));
    s[0] = 19;
    e[0] = PH_ERR_IO;
    ASSERT(ph_batch_column_compare_pairs(&a, &b, s, e, 4) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_column_compare_pairs(NULL, &a, s, e, 4) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_column_compare_many(&query, NULL, s, e, 4) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_column_compare_many(NULL, &a, s, e, 4) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_column_compare_many(&query, &a, s, e, 3) == PH_ERR_INVALID_ARGUMENT);
    b.count = 4;
    ASSERT(ph_batch_column_compare_pairs(&b, &a, s, e, 4) == PH_ERR_INVALID_ARGUMENT);
    b.data = a.data;
    ASSERT(ph_batch_column_compare_pairs(&b, &a, s, e, 4) == PH_ERR_INVALID_ARGUMENT);
    b = a;
    b.count = SIZE_MAX;
    ASSERT(ph_batch_column_compare_many(&query, &b, s, e, SIZE_MAX) == PH_ERR_INVALID_ARGUMENT);
    b.digest_size = 1;
    ASSERT(ph_batch_column_compare_many(&query, &b, s, e, SIZE_MAX) == PH_ERR_INVALID_ARGUMENT);
    b = a;
    b.digest_size = 129;
    ASSERT(ph_batch_column_compare_many(&query, &b, s, e, 4) == PH_ERR_INVALID_ARGUMENT);
    b.digest_size = 0;
    ASSERT(ph_batch_column_compare_many(&query, &b, s, e, 4) == PH_ERR_INVALID_ARGUMENT);
    b = a;
    b.struct_size = 0;
    ASSERT(ph_batch_column_compare_many(&query, &b, s, e, 4) == PH_ERR_INVALID_ARGUMENT);
    b = a;
    b.reserved[6] = 1;
    ASSERT(ph_batch_column_compare_many(&query, &b, s, e, 4) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_column_compare_pairs(&b, &a, s, e, 4) == PH_ERR_INVALID_ARGUMENT);

    struct {
        ph_digest_column_t column;
        size_t extra;
    } future = {a, 1};

    future.column.struct_size = sizeof(future);
    ASSERT(ph_batch_column_compare_many(&query, &future.column, s, e, 4) ==
           PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_batch_column_compare_pairs(&future.column, &a, s, e, 4) == PH_ERR_INVALID_ARGUMENT);
    double known[4];
    ph_error_t known_e[4];
    future.extra = 0;
    ASSERT_OK(ph_batch_column_compare_many(&query, &future.column, known, known_e, 4));
    b = a;
    b.algorithm = PH_ALGO_FORCE_INT32_;
    ASSERT(ph_batch_column_compare_many(&query, &b, s, e, 4) == PH_ERR_INVALID_ARGUMENT);
    b = a;
    b.kind = PH_DIGEST_KIND_FORCE_INT32_;
    ASSERT(ph_batch_column_compare_many(&query, &b, s, e, 4) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(s[0] == 19 && e[0] == PH_ERR_IO);
}

int main(void) {
    hamming();
    check_arrays();
    columns();
    return 0;
}
