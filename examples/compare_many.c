#include "libphash.h"

#include <stdio.h>
#include <stdlib.h>

static ph_error_t compare_words(void) {
    const uint64_t left[] = {0, 1, 3};
    const uint64_t right[] = {0, 2, UINT64_MAX};
    uint8_t distances[3];
    ph_error_t err = ph_hamming_distance_many(0, right, 3, distances, 3);
    if (err != PH_SUCCESS) {
        return err;
    }
    printf("From zero: %u %u %u\n", (unsigned)distances[0], (unsigned)distances[1],
           (unsigned)distances[2]);
    err = ph_hamming_distance_pairs(left, 3, right, 3, distances, 3);
    if (err == PH_SUCCESS) {
        printf("Pairs: %u %u %u\n", (unsigned)distances[0], (unsigned)distances[1],
               (unsigned)distances[2]);
    }
    return err;
}

static void print_scores(const double *scores, const ph_error_t *statuses) {
    for (size_t i = 0; i < 2; i++) {
        if (statuses[i] == PH_SUCCESS) {
            printf("Image %zu: %.0f different bits\n", i, scores[i]);
        } else {
            fprintf(stderr, "Image %zu: %s\n", i, ph_error_name(statuses[i]));
        }
    }
}

static ph_error_t compare_files(ph_batch_t *batch, const char *const *paths) {
    ph_error_t err = ph_batch_hash_files(batch, paths, 2);
    if (err != PH_SUCCESS && err != PH_ERR_CANCELLED) {
        return err;
    }
    ph_digest_t query;
    err = ph_batch_get_digest(batch, 0, PH_ALGO_PHASH, &query);
    if (err != PH_SUCCESS) {
        return err;
    }

    /* Borrow the whole column while the batch is unchanged. */
    ph_batch_column_t column;
    err = ph_batch_get_column(batch, PH_ALGO_PHASH, &column, sizeof(column));
    if (err != PH_SUCCESS) {
        return err;
    }
    double scores[2];
    ph_error_t statuses[2];
    err = ph_batch_column_compare_many(&query, &column, scores, statuses, 2);
    if (err != PH_SUCCESS) {
        return err;
    }
    print_scores(scores, statuses);

    /* If the application already owns separate digests, compare those directly. */
    ph_digest_t digests[2] = {query};
    err = ph_batch_get_digest(batch, 1, PH_ALGO_PHASH, &digests[1]);
    if (err != PH_SUCCESS) {
        return err;
    }
    err = ph_digest_compare_many(&query, digests, 2, scores, statuses, 2);
    if (err == PH_SUCCESS) {
        print_scores(scores, statuses);
    }
    return err;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Usage: compare_many FILE [SECOND_FILE]\n");
        return EXIT_FAILURE;
    }
    const char *paths[] = {argv[1], argc > 2 ? argv[2] : argv[1]};
    const ph_algorithm_t algorithm = PH_ALGO_PHASH;
    ph_batch_t *batch = NULL;
    ph_error_t err = compare_words();
    if (err == PH_SUCCESS) {
        err = ph_batch_create(&batch, &algorithm, 1);
    }
    if (err == PH_SUCCESS) {
        err = compare_files(batch, paths);
    }
    ph_batch_free(batch);
    if (err != PH_SUCCESS) {
        fprintf(stderr, "%s\n", ph_error_name(err));
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
