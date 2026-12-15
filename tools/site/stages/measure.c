/* site_stages: comparing images, the measurement behind every robustness and
 * separability chart, and the synthetic corpus they are measured over. */
#include "stages.h"
#include "synthetic_corpus.h"

#include <stdlib.h>
#include <string.h>

/* --8<-- [start:compare] */
/* One algorithm's comparison of two digests by its own metric; 0 when it does not apply. */
static int compare(const ph_digest_t *a, const ph_digest_t *b, double *out) {
    switch (a->kind) {
        case PH_DIGEST_KIND_BITS:
            *out = ph_similarity_digest(a, b);
            return *out >= 0.0;
        case PH_DIGEST_KIND_COEFFICIENTS:
            return ph_radial_similarity(a, b, out) == PH_SUCCESS;
        case PH_DIGEST_KIND_HISTOGRAM:
            return ph_histogram_intersection(a, b, out) == PH_SUCCESS;
        case PH_DIGEST_KIND_VECTOR16:
            *out = ph_l2_distance(a, b);
            return *out >= 0.0;
        default:
            return 0;
    }
}

/* --8<-- [end:compare] */

/* Every algorithm's comparison of two images' digests, under its name, null where an
 * image has no digest of that kind or the comparison does not apply. */
static void compare_all(json_t *j, const ph_digest_t *a, const int *have_a, const ph_digest_t *b,
                        const int *have_b) {
    for (int k = 0; k < PH_ALGORITHM_COUNT; k++) {
        const char *name = ph_algorithm_name((ph_algorithm_t)k);
        double value = 0.0;
        if (have_a[k] && have_b[k] && compare(&a[k], &b[k], &value)) {
            json_score(j, name, value);
        } else {
            json_null(j, name);
        }
    }
}

/* Every algorithm's digest of a loaded image; have[k] says whether algorithm k gave one. */
static void digest_all(ph_context_t *ctx, ph_digest_t d[PH_ALGORITHM_COUNT],
                       int have[PH_ALGORITHM_COUNT]) {
    for (int k = 0; k < PH_ALGORITHM_COUNT; k++) {
        have[k] = ph_compute_digest(ctx, (ph_algorithm_t)k, &d[k]) == PH_SUCCESS;
    }
}

/* --8<-- [start:measure] */
/* site_stages measure <reference> <variant>...: every algorithm's digest of the reference,
 * then one JSON line per variant with its comparison to the reference, per algorithm (the
 * similarity in [0, 1] for a bit hash, the peak correlation for Radial, the histogram
 * intersection for ColorHash, the L2 distance for ColorMoments). A `--load=<settings>`
 * between the images loads the ones after it so (take_load_settings()). */
int mode_measure(int argc, char **argv) {
    ph_digest_t ref[PH_ALGORITHM_COUNT], d[PH_ALGORITHM_COUNT];
    int have_ref[PH_ALGORITHM_COUNT], have[PH_ALGORITHM_COUNT];
    int status = 0, images = 0;
    for (int v = 0; v < argc && !status; v++) {
        if (take_load_settings(argv[v], &status)) {
            continue;
        }
        ph_context_t *ctx = NULL;
        if (load_image(&ctx, argv[v])) {
            return 1;
        }
        digest_all(ctx, images ? d : ref, images ? have : have_ref);
        ph_free(ctx);
        if (images++ == 0) {
            continue;
        }
        json_t j = json_begin(stdout);
        json_string(&j, "file", argv[v]);
        compare_all(&j, ref, have_ref, d, have);
        json_end(&j);
    }
    return status;
}

/* --8<-- [end:measure] */

/* --8<-- [start:pairs] */
/* site_stages pairs <image>...: every image's digests, then one JSON line per pair of
 * distinct images (i < j, in the order given, as "a" and "b") with their comparison,
 * per algorithm. A `--load=<settings>` before the images loads them so. */
int mode_pairs(int argc, char **argv) {
    ph_digest_t(*dig)[PH_ALGORITHM_COUNT] = calloc((size_t)argc, sizeof(*dig));
    int (*have)[PH_ALGORITHM_COUNT] = calloc((size_t)argc, sizeof(*have));
    int bad = (!dig || !have) && fail("out of memory", NULL);
    int n = 0;
    for (int i = 0; i < argc && !bad; i++) {
        if (take_load_settings(argv[i], &bad)) {
            continue;
        }
        ph_context_t *ctx = NULL;
        bad = load_image(&ctx, argv[i]);
        if (!bad) {
            digest_all(ctx, dig[n], have[n]);
            n++;
            ph_free(ctx);
        }
    }
    for (int i = 0; i < n && !bad; i++) {
        for (int k = i + 1; k < n; k++) {
            json_t j = json_begin(stdout);
            json_int(&j, "a", i);
            json_int(&j, "b", k);
            compare_all(&j, dig[i], have[i], dig[k], have[k]);
            json_end(&j);
        }
    }
    free(dig);
    free(have);
    return bad;
}

/* --8<-- [end:pairs] */

/* One row per image. A missing digest is distinct from an all-zero payload. */
int mode_empty_digests(int argc, char **argv) {
    const uint8_t zeros[PH_DIGEST_MAX_BYTES] = {0};
    for (int i = 0; i < argc; i++) {
        ph_context_t *ctx = NULL;
        if (load_image(&ctx, argv[i])) {
            return 1;
        }
        ph_digest_t d[PH_ALGORITHM_COUNT];
        int have[PH_ALGORITHM_COUNT];
        digest_all(ctx, d, have);
        ph_free(ctx);
        json_t j = json_begin(stdout);
        for (int k = 0; k < PH_ALGORITHM_COUNT; k++) {
            const char *name = ph_algorithm_name((ph_algorithm_t)k);
            if (have[k]) {
                json_int(&j, name, memcmp(d[k].data, zeros, d[k].size) == 0);
            } else {
                json_null(&j, name);
            }
        }
        json_end(&j);
    }
    return 0;
}

int mode_build_info(int argc, char **argv) {
    (void)argc;
    (void)argv;
    json_t j = json_begin(stdout);
    json_string(&j, "build_info", ph_get_build_features()->description);
#ifdef __VERSION__
    json_string(&j, "compiler", __VERSION__);
#endif
    json_t revisions = json_object(&j, "revisions");
    for (int k = 0; k < PH_ALGORITHM_COUNT; k++) {
        ph_algorithm_t algo = (ph_algorithm_t)k;
        json_int(&revisions, ph_algorithm_name(algo), ph_algorithm_revision(algo));
    }
    json_close_object(&revisions);
    json_end(&j);
    return 0;
}

/* --8<-- [start:sizes] */
/* site_stages sizes <image>: one JSON line per algorithm, its digest's size in bytes, its
 * kind as the text form names it, and the length of that text, from that algorithm's
 * digest of the image. */
int mode_sizes(int argc, char **argv) {
    (void)argc;
    ph_context_t *ctx = NULL;
    if (load_image(&ctx, argv[0])) {
        return 1;
    }
    ph_digest_t d[PH_ALGORITHM_COUNT];
    int have[PH_ALGORITHM_COUNT];
    digest_all(ctx, d, have);
    ph_free(ctx);
    int status = 0;
    for (int k = 0; k < PH_ALGORITHM_COUNT; k++) {
        char hex[PH_DIGEST_HEX_BUFFER_SIZE];
        if (!have[k] || ph_digest_to_hex(&d[k], hex, sizeof(hex)) != PH_SUCCESS) {
            status = fail("no digest of", ph_algorithm_name((ph_algorithm_t)k));
            continue;
        }
        size_t text = strlen(hex);
        /* "<algorithm>.<revision>:<kind>:<hex>": the kind is between the two colons. */
        *strrchr(hex, ':') = '\0';
        json_t j = json_begin(stdout);
        json_string(&j, "algorithm", ph_algorithm_name((ph_algorithm_t)k));
        json_int(&j, "size", d[k].size);
        json_string(&j, "kind", strchr(hex, ':') + 1);
        json_int(&j, "text", (long long)text);
        json_end(&j);
    }
    return status;
}

/* --8<-- [end:sizes] */

/* site_stages corpus <outdir>
 *     Writes the synthetic corpus of the tests (tests/src/synthetic_corpus.h) as
 *     00.ppm ... 23.ppm, so the site measures the very images the tests do. */
int mode_corpus(int argc, char **argv) {
    (void)argc;
    int status = 0;
    for (int i = 0; i < NUM_BASE; i++) {
        char name[16];
        snprintf(name, sizeof(name), "%02d.ppm", i);
        image_t im = make_base(i);
        status |= write_pnm(argv[0], name, im.px, im.w, im.h, 3);
        image_free(&im);
    }
    return status;
}
