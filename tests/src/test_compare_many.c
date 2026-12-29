#include "libphash.h"
#include "test_macros.h"

#include <string.h>

static uint64_t seed = 17;

static uint64_t next_word(void) {
    seed = seed * UINT64_C(6364136223846793005) + 1;
    return seed ^ (seed >> 17);
}

static void hamming(void) {
    enum {
        N = 1000003,
    };

    static uint64_t hashes[N];
    static uint8_t out[N + 1];
    const uint64_t query = next_word();
    hashes[0] = query;
    hashes[1] = ~query;
    hashes[2] = query ^ 1;
    for (size_t i = 3; i < N; i++) {
        hashes[i] = next_word();
    }
    for (size_t n = 0; n <= N; n = n < 129 ? n + 1 : n == 129 ? N : N + 1) {
        out[n] = 255;
        ASSERT_OK(ph_hamming_distance_many(query, hashes, n, out, n));
        for (size_t i = 0; i < n; i++) {
            ASSERT(out[i] == ph_hamming_distance(query, hashes[i]));
        }
        ASSERT(out[n] == 255);
    }
    ASSERT_OK(ph_hamming_distance_many(0, NULL, 0, NULL, 0));
    out[0] = 123;
    ASSERT(ph_hamming_distance_many(0, NULL, 1, out, 1) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_hamming_distance_many(0, hashes, 1, NULL, 1) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_hamming_distance_many(0, hashes, 1, out, 0) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_hamming_distance_many(0, hashes, SIZE_MAX, out, SIZE_MAX) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(out[0] == 123);
}

enum {
    WITHIN_MAX = 9001, /* more than two of the blocks the search works in */
};

/* One search against a loop over ph_hamming_distance(). Nothing may change past the
 * matches, or past the capacity when there are more. */
static size_t check_within(uint64_t query, const uint64_t *hashes, size_t n, int limit,
                           size_t capacity) {
    static size_t indices[WITHIN_MAX + 1];
    static uint8_t distances[WITHIN_MAX + 1];
    for (size_t i = 0; i <= n; i++) {
        indices[i] = SIZE_MAX;
        distances[i] = 255;
    }
    size_t found = SIZE_MAX, expected = 0;
    ASSERT_OK(
        ph_hamming_distance_within(query, hashes, n, limit, indices, distances, capacity, &found));
    for (size_t i = 0; i < n; i++) {
        const int distance = ph_hamming_distance(query, hashes[i]);
        if (distance <= limit) {
            if (expected < capacity) {
                ASSERT(indices[expected] == i && distances[expected] == distance);
            }
            expected++;
        }
    }
    ASSERT(found == expected);
    for (size_t i = found < capacity ? found : capacity; i <= n; i++) {
        ASSERT(indices[i] == SIZE_MAX && distances[i] == 255);
    }
    return found;
}

static void within(void) {
    static uint64_t hashes[WITHIN_MAX];
    const uint64_t query = next_word();
    /* Every distance from 0 to 64 occurs, with the matches of a low threshold sparse. */
    for (size_t i = 0; i < WITHIN_MAX; i++) {
        const uint64_t noise = next_word();
        hashes[i] = i % 7 ? noise : query ^ (i % 65 ? UINT64_MAX >> (64 - i % 65) : 0);
    }
    const size_t sizes[] = {0, 1, 15, 16, 17, 63, 64, 65, 4095, 4096, 4097, WITHIN_MAX};
    for (int limit = 0; limit <= 64; limit++) {
        for (size_t k = 0; k < sizeof(sizes) / sizeof(*sizes); k++) {
            const size_t n = sizes[k];
            const size_t found = check_within(query, hashes, n, limit, n);
            check_within(query, hashes, n, limit, found);
            check_within(query, hashes, n, limit, found / 2);
            check_within(query, hashes, n, limit, found ? found - 1 : 0);
            check_within(query, hashes, n, limit, 0);
            ASSERT(limit < 64 || found == n);
        }
    }
    size_t found = 7, index = 5;
    uint8_t distance = 9;
    ASSERT_OK(ph_hamming_distance_within(query, hashes, WITHIN_MAX, 64, NULL, NULL, 0, &found));
    ASSERT(found == WITHIN_MAX);
    ASSERT_OK(ph_hamming_distance_within(query, NULL, 0, 64, NULL, NULL, 0, &found));
    ASSERT(found == 0);
    ASSERT_OK(ph_hamming_distance_within(query, NULL, 0, 64, NULL, NULL, 3, &found));
    ASSERT(found == 0);

    found = 7;
    ASSERT(ph_hamming_distance_within(query, hashes, 1, 64, &index, &distance, 1, NULL) ==
           PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_hamming_distance_within(query, NULL, 1, 64, &index, &distance, 1, &found) ==
           PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_hamming_distance_within(query, hashes, 1, 64, NULL, &distance, 1, &found) ==
           PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_hamming_distance_within(query, hashes, 1, 64, &index, NULL, 1, &found) ==
           PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_hamming_distance_within(query, hashes, 1, -1, &index, &distance, 1, &found) ==
           PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_hamming_distance_within(query, hashes, 1, 65, &index, &distance, 1, &found) ==
           PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_hamming_distance_within(query, NULL, 0, 65, NULL, NULL, 0, &found) ==
           PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_hamming_distance_within(query, hashes, SIZE_MAX, 64, &index, &distance, 1, &found) ==
           PH_ERR_INVALID_ARGUMENT);
    ASSERT(found == 7 && index == 5 && distance == 9);
}

/* A column of one row gives what ph_digest_compare() gives for the same two digests. A row
 * no column can describe is refused by the call itself, with the same code. */
static void check_shapes(void) {
    ph_digest_t a[12], b[12];
    for (int i = 0; i < 12; i++) {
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
    a[9].kind = PH_DIGEST_KIND_UNSPECIFIED;
    a[10].size = 200;
    a[11].size = 4;
    ph_error_t seen[12];
    for (size_t i = 0; i < 12; i++) {
        const ph_digest_column_t column = {.struct_size = sizeof(column),
                                           .data = b[i].data,
                                           .count = 1,
                                           .digest_size = b[i].size,
                                           .algorithm = (ph_algorithm_t)b[i].algorithm,
                                           .kind = (ph_digest_kind_t)b[i].kind,
                                           .revision = b[i].revision};
        double expected = 0, score = 0;
        const ph_error_t err = ph_digest_compare(&a[i], &b[i], &expected);
        ph_error_t status = PH_ERR_IO;
        const ph_error_t call = ph_digest_column_compare_many(&a[i], &column, &score, &status, 1);
        if (b[i].size > PH_DIGEST_MAX_BYTES || b[i].kind == 255) {
            ASSERT(call == err);
        } else {
            ASSERT_OK(call);
            ASSERT(status == err);
            ASSERT(err == PH_SUCCESS ? score == expected : isnan(score));
        }
        seen[i] = err;
    }
    ASSERT(seen[1] == PH_ERR_REVISION_MISMATCH && seen[4] == PH_SUCCESS);
    ASSERT(seen[6] == PH_ERR_NO_STRUCTURE && seen[9] == PH_ERR_INVALID_ARGUMENT);
}

/* Columns of 8-byte bit digests against ph_digest_compare(), bit for bit: every length up
 * to a few vectors, every alignment, failed rows at random, and statuses left out. */
static void eight_bytes(void) {
    enum {
        ROWS = 70,
    };

    uint8_t bytes[ROWS * 8 + 8];
    ph_error_t source[ROWS];
    for (size_t i = 0; i < sizeof(bytes); i++) {
        bytes[i] = (uint8_t)(next_word() >> 32);
    }
    for (size_t i = 0; i < ROWS; i++) {
        source[i] = (next_word() >> 40) % 4 ? PH_SUCCESS : PH_ERR_IO;
    }
    ph_digest_t query = {
        .size = 8, .kind = PH_DIGEST_KIND_BITS, .algorithm = PH_ALGO_PHASH, .revision = 1};
    memcpy(query.data, bytes + 3, 8);
    ph_digest_t row = query;
    for (size_t n = 0; n <= ROWS; n++) {
        for (int variant = 0; variant < 6; variant++) {
            const size_t offset = n % 8;
            const ph_digest_column_t column = {.struct_size = sizeof(column),
                                               .data = bytes + offset,
                                               .statuses = variant % 2 ? source : NULL,
                                               .count = n,
                                               .digest_size = 8,
                                               .algorithm = PH_ALGO_PHASH,
                                               .kind = PH_DIGEST_KIND_BITS,
                                               .revision = 1};
            /* One revision, none stated, another one. */
            query.revision = (uint8_t)(variant / 2 == 0 ? 1 : variant / 2 == 1 ? 0 : 2);
            double scores[ROWS + 1];
            ph_error_t statuses[ROWS + 1];
            scores[n] = 23;
            statuses[n] = PH_ERR_CANCELLED;
            ASSERT_OK(ph_digest_column_compare_many(&query, &column, scores, statuses, n));
            for (size_t i = 0; i < n; i++) {
                double expected = nan("");
                memcpy(row.data, bytes + offset + 8 * i, 8);
                const ph_error_t err = column.statuses && source[i] != PH_SUCCESS
                                           ? source[i]
                                           : ph_digest_compare(&query, &row, &expected);
                ASSERT(statuses[i] == err);
                ASSERT(!memcmp(&scores[i], &expected, sizeof(expected)));
            }
            ASSERT(scores[n] == 23 && statuses[n] == PH_ERR_CANCELLED);
        }
    }
}

static void columns(void) {
    uint8_t bytes[33] = {0};
    const ph_error_t r[] = {PH_SUCCESS, PH_ERR_CANCELLED, PH_ERR_REQUIRES_COLOR, PH_SUCCESS};
    ph_digest_column_t a = {sizeof(a),   bytes + 1,           r, 4,  8,
                            PH_ALGO_BMH, PH_DIGEST_KIND_BITS, 1, {0}};
    ph_digest_column_t b = a;
    bytes[25] = 7;
    ph_digest_t query = {.kind = PH_DIGEST_KIND_BITS, .size = 8};
    double s[5] = {[4] = 3};
    ph_error_t e[5] = {[4] = PH_ERR_IO};
    ASSERT_OK(ph_digest_column_compare_many(&query, &b, s, e, 4));
    ASSERT(s[0] == 0 && s[3] == 3 && isnan(s[1]) && isnan(s[2]));
    ASSERT(e[1] == PH_ERR_CANCELLED && e[2] == PH_ERR_REQUIRES_COLOR);
    /* A row's own error comes before a mismatch with the query. */
    query.algorithm = PH_ALGO_BMH;
    query.revision = 2;
    ASSERT_OK(ph_digest_column_compare_many(&query, &b, s, e, 4));
    ASSERT(e[0] == PH_ERR_REVISION_MISMATCH && isnan(s[0]) && e[1] == PH_ERR_CANCELLED);
    query.revision = 1;
    b.digest_size = 2;
    ASSERT_OK(ph_digest_column_compare_many(&query, &b, s, e, 4));
    ASSERT(e[3] == PH_ERR_INVALID_ARGUMENT && isnan(s[3]) && e[2] == PH_ERR_REQUIRES_COLOR);
    /* Without statuses every row is valid, for every digest size. */
    query.size = 2;
    b.statuses = NULL;
    ASSERT_OK(ph_digest_column_compare_many(&query, &b, s, e, 4));
    for (int i = 0; i < 4; i++) {
        ASSERT(e[i] == PH_SUCCESS && s[i] == 0);
    }
    query.size = 8;
    b = a;
    b.algorithm = PH_ALGO_AHASH;
    ASSERT_OK(ph_digest_column_compare_many(&query, &b, s, e, 4));
    ASSERT(e[0] == PH_ERR_INVALID_ARGUMENT);
    ASSERT(s[4] == 3 && e[4] == PH_ERR_IO);
    b.count = 0;
    b.data = NULL;
    b.statuses = NULL;
    ASSERT_OK(ph_digest_column_compare_many(NULL, &b, NULL, NULL, 0));
    s[0] = 19;
    e[0] = PH_ERR_IO;
    ASSERT(ph_digest_column_compare_many(&query, NULL, s, e, 4) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_digest_column_compare_many(NULL, &a, s, e, 4) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_digest_column_compare_many(&query, &a, s, e, 3) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_digest_column_compare_many(&query, &a, NULL, e, 4) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(ph_digest_column_compare_many(&query, &a, s, NULL, 4) == PH_ERR_INVALID_ARGUMENT);
    b.count = 4;
    ASSERT(ph_digest_column_compare_many(&query, &b, s, e, 4) == PH_ERR_INVALID_ARGUMENT);
    b = a;
    b.count = SIZE_MAX;
    ASSERT(ph_digest_column_compare_many(&query, &b, s, e, SIZE_MAX) == PH_ERR_INVALID_ARGUMENT);
    b.digest_size = 1;
    ASSERT(ph_digest_column_compare_many(&query, &b, s, e, SIZE_MAX) == PH_ERR_INVALID_ARGUMENT);
    b = a;
    b.digest_size = 129;
    ASSERT(ph_digest_column_compare_many(&query, &b, s, e, 4) == PH_ERR_INVALID_ARGUMENT);
    b.digest_size = 0;
    ASSERT(ph_digest_column_compare_many(&query, &b, s, e, 4) == PH_ERR_INVALID_ARGUMENT);
    b = a;
    b.struct_size = 0;
    ASSERT(ph_digest_column_compare_many(&query, &b, s, e, 4) == PH_ERR_INVALID_ARGUMENT);
    b = a;
    b.reserved[6] = 1;
    ASSERT(ph_digest_column_compare_many(&query, &b, s, e, 4) == PH_ERR_INVALID_ARGUMENT);

    struct {
        ph_digest_column_t column;
        size_t extra;
    } future = {a, 1};

    future.column.struct_size = sizeof(future);
    ASSERT(ph_digest_column_compare_many(&query, &future.column, s, e, 4) ==
           PH_ERR_INVALID_ARGUMENT);
    double known[4];
    ph_error_t known_e[4];
    future.extra = 0;
    ASSERT_OK(ph_digest_column_compare_many(&query, &future.column, known, known_e, 4));
    b = a;
    b.algorithm = PH_ALGO_FORCE_INT32_;
    ASSERT(ph_digest_column_compare_many(&query, &b, s, e, 4) == PH_ERR_INVALID_ARGUMENT);
    b = a;
    b.kind = PH_DIGEST_KIND_FORCE_INT32_;
    ASSERT(ph_digest_column_compare_many(&query, &b, s, e, 4) == PH_ERR_INVALID_ARGUMENT);
    ASSERT(s[0] == 19 && e[0] == PH_ERR_IO);
}

int main(void) {
    hamming();
    within();
    check_shapes();
    eight_bytes();
    columns();
    return 0;
}
