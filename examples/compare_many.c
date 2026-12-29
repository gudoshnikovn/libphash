/* A search in a collection: every file hashed once by a batch, then the first file compared
 * with all of them, by a 64-bit hash and by a digest. Build/run:
 *   cc compare_many.c -o compare_many $(pkg-config --cflags --libs libphash)
 *   ./compare_many photo.jpg collection/a.jpg collection/b.jpg
 */
#include "libphash.h"

#include <stdio.h>
#include <stdlib.h>

/* --8<-- [start:search] */
/* The files whose pHash is within max_bits of the first file's. */
static ph_error_t search(const ph_batch_t *batch, char **paths, size_t count, int max_bits) {
    uint64_t *hashes = malloc(count * sizeof(*hashes));
    ph_error_t *statuses = malloc(count * sizeof(*statuses));
    size_t *indices = malloc(count * sizeof(*indices));
    uint8_t *distances = malloc(count * sizeof(*distances));
    size_t found = 0;
    ph_error_t err = PH_ERR_ALLOCATION_FAILED;
    if (hashes && statuses && indices && distances) {
        err = ph_batch_get_hashes(batch, PH_ALGO_PHASH, hashes, statuses, count);
    }
    if (err == PH_SUCCESS) {
        err = statuses[0]; /* The query is an image like any other. */
    }
    if (err == PH_SUCCESS) {
        /* With room for every hash no match is left out. */
        err = ph_hamming_distance_within(hashes[0], hashes, count, max_bits, indices, distances,
                                         count, &found);
    }
    for (size_t k = 0; k < found; k++) {
        /* A file that failed has hash 0, which can be near the query. */
        if (statuses[indices[k]] == PH_SUCCESS) {
            printf("%s: %d different bits\n", paths[indices[k]], distances[k]);
        }
    }
    free(hashes);
    free(statuses);
    free(indices);
    free(distances);
    return err;
}

/* --8<-- [end:search] */

/* --8<-- [start:column] */
/* The BMH distance of every file to the first one. */
static ph_error_t compare(const ph_batch_t *batch, char **paths, size_t count) {
    ph_digest_t query;
    ph_digest_column_t column; /* Borrowed: valid while the batch is unchanged. */
    ph_error_t err = ph_batch_get_digest(batch, 0, PH_ALGO_BMH, &query);
    if (err == PH_SUCCESS) {
        err = ph_batch_get_column(batch, PH_ALGO_BMH, &column, sizeof(column));
    }
    if (err != PH_SUCCESS) {
        return err;
    }
    double *scores = malloc(count * sizeof(*scores));
    ph_error_t *statuses = malloc(count * sizeof(*statuses));
    err = PH_ERR_ALLOCATION_FAILED;
    if (scores && statuses) {
        err = ph_digest_column_compare_many(&query, &column, scores, statuses, count);
    }
    for (size_t i = 0; err == PH_SUCCESS && i < count; i++) {
        if (statuses[i] == PH_SUCCESS) {
            printf("%s: BMH distance %.0f\n", paths[i], scores[i]);
        } else {
            fprintf(stderr, "%s: %s\n", paths[i], ph_get_error_string(statuses[i]));
        }
    }
    free(scores);
    free(statuses);
    return err;
}

/* --8<-- [end:column] */

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s <image> [image]...\n", argv[0]);
        return EXIT_FAILURE;
    }
    /* --8<-- [start:batch] */
    char **paths = argv + 1;
    const size_t count = (size_t)(argc - 1);
    const ph_algorithm_t algorithms[] = {PH_ALGO_PHASH, PH_ALGO_BMH};
    ph_batch_t *batch = NULL;
    ph_error_t err = ph_batch_create(&batch, algorithms, 2);
    if (err == PH_SUCCESS) {
        err = ph_batch_hash_files(batch, (const char *const *)paths, count);
    }
    if (err == PH_SUCCESS) {
        err = search(batch, paths, count, 10);
    }
    if (err == PH_SUCCESS) {
        err = compare(batch, paths, count);
    }
    ph_batch_free(batch);
    /* --8<-- [end:batch] */
    if (err != PH_SUCCESS) {
        fprintf(stderr, "%s: %s\n", argv[1], ph_get_error_string(err));
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
