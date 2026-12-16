#include "libphash.h"

#include <stdio.h>
#include <stdlib.h>

// --8<-- [start:hashes]
static int print_digest(const ph_batch_t *batch, size_t index, ph_algorithm_t algorithm) {
    ph_digest_t digest;
    char text[PH_DIGEST_HEX_BUFFER_SIZE];
    ph_error_t err = ph_batch_get_digest(batch, index, algorithm, &digest);
    if (err == PH_SUCCESS) {
        err = ph_digest_to_hex(&digest, text, sizeof(text));
    }
    if (err != PH_SUCCESS) {
        fprintf(stderr, "%zu %s: %s\n", index, ph_algorithm_name(algorithm), ph_error_name(err));
        return 0;
    }
    printf("%zu %s %s\n", index, ph_algorithm_name(algorithm), text);
    return 1;
}

static int hash_files(const char *const *paths, size_t count) {
    const ph_algorithm_t algorithms[] = {PH_ALGO_PHASH, PH_ALGO_COLOR_MOMENTS};
    ph_batch_t *batch = NULL;
    ph_error_t err = ph_batch_create(&batch, algorithms, 2);
    if (err == PH_SUCCESS) {
        err = ph_batch_hash_files(batch, paths, count);
    }
    int success = 1;
    if (err == PH_SUCCESS) {
        for (size_t i = 0; i < count; ++i) {
            if (!print_digest(batch, i, PH_ALGO_PHASH)) {
                success = 0;
            }
            if (!print_digest(batch, i, PH_ALGO_COLOR_MOMENTS)) {
                success = 0;
            }
        }
    } else {
        fprintf(stderr, "Batch failed: %s\n", ph_error_name(err));
        success = 0;
    }
    ph_batch_free(batch);
    return success;
}

// --8<-- [end:hashes]

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Usage: batch_many FILE...\n");
        return EXIT_FAILURE;
    }
    size_t count = (size_t)(argc - 1);
    const char **paths = calloc(count, sizeof(*paths));
    if (!paths) {
        return EXIT_FAILURE;
    }
    for (size_t i = 0; i < count; ++i) {
        paths[i] = argv[i + 1];
    }
    int success = hash_files(paths, count);
    free(paths);
    return success ? EXIT_SUCCESS : EXIT_FAILURE;
}
