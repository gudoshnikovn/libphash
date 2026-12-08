// Golden-hash regression test. Computes every algorithm's hash for every valid fixture in
// tests/data/, and for the synthetic corpus of tests/src/synthetic_corpus.h under its
// edits, and compares each, exactly, with a committed golden file. Any change to hash
// output -- an optimisation that moves a rounding, a refactor that changes an order of
// operations, a platform that computes differently -- shows up here as a failing test
// instead of shipping.
//
// The fixtures have one file per JPEG decoder: tests/data/golden_hashes.<jpeg>.txt, <jpeg>
// being "libjpegturbo" or "stbjpeg". The two round their IDCT differently, so the same
// JPEG reaches the hash functions as different pixels; nothing else in the build changes a
// value. Measured across macOS and Linux on arm64 and x86-64, clang and gcc, libpng
// and stb_image for PNG: the files of one JPEG decoder are byte for byte identical. That
// holds because the library computes the same way everywhere -- -ffp-contract=off, one
// plain loop for pHash's DCT, integer area averaging and gray conversion, exact histogram
// intersection, its own cos, sin, exp, log and cbrt (src/detmath.c) rather than the
// platform's libm -- so there is no tolerance either: a difference of one bit or one level
// is a regression, or a platform that has stopped computing the same, and either is worth
// a failing test.
//
// The synthetic corpus is the cross-platform check proper: 24 generated images, each as
// generated and under seven edits, 192 inputs that reach the hashes as pixels
// (ph_load_from_pixels()), so their file, tests/data/golden_hashes.synthetic.txt, is the
// same for every build whatever its decoders. Each input's "pixels" line holds a checksum
// of its pixels, compared first: the generator calls libm itself, and an input that comes
// out different on a platform is reported as that, not as a hash that changed. The same
// file pins pHash on flat images at DCT sizes whose basis holds entries that are exactly
// zero, where its threshold is decided by rounding.
//
// The fixture files carry the WebP fixtures too. A build without a WebP decoder skips them
// and does not count their entries; its --update keeps their lines from the existing file.
//
// Each line stores the algorithm's revision (ph_algorithm_revision()) beside the value. A
// value that changes while its algorithm keeps its revision fails, in --update too: a
// change to what an algorithm computes raises its revision in src/hashes/algorithm.c and
// is listed in CHANGELOG.md under "Hash changes".
//
// Run with --update to regenerate the current build's fixture file and the synthetic file
// after a verified, intentional change to an algorithm's output, and regenerate the other
// JPEG decoder's fixture file too.
#include "libphash.h"
#include "test_macros.h"

#include "synthetic_corpus.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(PH_USE_LIBJPEG_TURBO)
#    define PH_GOLDEN_JPEG_TAG "libjpegturbo"
#else
#    define PH_GOLDEN_JPEG_TAG "stbjpeg"
#endif

/* photo.png (a uniform colour) and photo_complex.png (55 of its 63 AC coefficients within
 * 0.1% of the AC range of their median) pin pHash where its median threshold is decided by
 * rounding, not where a typical photograph is; docs/algorithm-provenance.md section 3 has
 * the corpus numbers. The JPEG fixtures are the typical case. */
static const char *FIXTURES[] = {
    "photo.jpeg",
    "photo_copy.jpeg",
    "photo_color_changed.jpeg",
    "photo_rotated_90.jpeg",
    "photo.png",
    "photo_complex.png",
    "photo.webp",
    "photo_complex.webp",
};
#define NUM_FIXTURES (sizeof(FIXTURES) / sizeof(FIXTURES[0]))

static const char *UINT64_ALGO_NAMES[PH_HASH_FLAGS_COUNT] = {"aHash", "dHash", "pHash", "wHash"};

typedef ph_error_t (*digest_fn_t)(ph_context_t *, ph_digest_t *);
static const char *DIGEST_ALGO_NAMES[] = {"BMH", "ColorMoments", "Radial", "mHash", "ColorHash"};
static const digest_fn_t DIGEST_FNS[] = {ph_compute_bmh, ph_compute_color_moments_hash,
                                         ph_compute_radial_hash, ph_compute_mhash,
                                         ph_compute_color_hash};
#define NUM_DIGEST_ALGOS (sizeof(DIGEST_ALGO_NAMES) / sizeof(DIGEST_ALGO_NAMES[0]))
#define NUM_ALGOS        (PH_HASH_FLAGS_COUNT + NUM_DIGEST_ALGOS)

/* The synthetic inputs: every base image of synthetic_corpus.h under each edit. */
typedef image_t (*synthetic_edit_t)(const image_t *);
static const char *SYNTHETIC_EDIT_NAMES[] = {"identity", "scale_down", "scale_up", "crop",
                                             "brighter", "gamma",      "blur",     "noise"};
static const synthetic_edit_t SYNTHETIC_EDITS[] = {
    xf_identity, xf_scale_down, xf_scale_up, xf_crop, xf_brighter, xf_gamma, xf_blur, xf_noise};
#define NUM_SYNTHETIC_EDITS (sizeof(SYNTHETIC_EDITS) / sizeof(SYNTHETIC_EDITS[0]))

/* pHash on flat images at DCT sizes where a basis row it uses holds an entry that is
 * exactly zero -- i (2j + 1) an odd multiple of the size for a row i < 8 -- so the basis
 * gives 0 there rather than a rounding residue: 12, 20 and 28. */
static const uint8_t FLAT_COLOURS[][3] = {{128, 128, 128}, {200, 30, 90}};
static const int FLAT_DCT_SIZES[] = {12, 20, 28};
#define NUM_FLAT_COLOURS   (sizeof(FLAT_COLOURS) / sizeof(FLAT_COLOURS[0]))
#define NUM_FLAT_DCT_SIZES (sizeof(FLAT_DCT_SIZES) / sizeof(FLAT_DCT_SIZES[0]))

/* The two golden files: the fixtures', one per JPEG decoder, and the synthetic inputs'. */
enum {
    GOLDEN_DECODED,
    GOLDEN_SYNTHETIC,
    GOLDEN_FILES,
};

typedef struct {
    char filename[64];
    char algo[32];
    int revision;
    char hex[PH_DIGEST_MAX_BYTES * 2 + 1];
    int file;
} golden_entry_t;

static golden_entry_t g_golden[NUM_FIXTURES * NUM_ALGOS +
                               NUM_BASE * NUM_SYNTHETIC_EDITS * (NUM_ALGOS + 1) +
                               NUM_FLAT_COLOURS * NUM_FLAT_DCT_SIZES];
static int g_golden_count = 0;
static int g_mismatches = 0;
static int g_checked = 0;

static const char *golden_path(int file) {
    return file == GOLDEN_SYNTHETIC ? TEST_DATA_DIR "/golden_hashes.synthetic.txt"
                                    : TEST_DATA_DIR "/golden_hashes." PH_GOLDEN_JPEG_TAG ".txt";
}

/* Fixtures this build cannot decode (WebP without a WebP decoder): their entries are not
 * expected to be checked, and --update carries them over unchanged. */
static int fixture_skipped[NUM_FIXTURES];

/* The hex field width has to track PH_DIGEST_MAX_BYTES: a shorter literal would
 * truncate long digests (mHash, ColorHash) mid-line and desynchronise every fscanf()
 * after it in the file -- not a crash, just wrong data read into unrelated fields. */
/* A literal, not `PH_DIGEST_MAX_BYTES * 2`: the preprocessor stringifies tokens, not
 * evaluated arithmetic, so `#(PH_DIGEST_MAX_BYTES * 2)` would paste the expression
 * itself into the format string, not a number. The _Static_assert below keeps this
 * literal in sync with PH_DIGEST_MAX_BYTES (2 hex chars per byte). */
#define PH_GOLDEN_HEX_DIGITS 256
_Static_assert(PH_GOLDEN_HEX_DIGITS == PH_DIGEST_MAX_BYTES * 2,
               "PH_GOLDEN_HEX_DIGITS must track PH_DIGEST_MAX_BYTES");
#define PH_GOLDEN_STR2(x) #x
#define PH_GOLDEN_STR(x)  PH_GOLDEN_STR2(x)

/* A missing file is only an error when comparing: --update creates it. */
static void load_golden(int file, int required) {
    FILE *f = fopen(golden_path(file), "r");
    if (!f) {
        if (!required) {
            return;
        }
        ASSERT_MSG(f != NULL, "could not open %s", golden_path(file));
    }
    while (g_golden_count < (int)(sizeof(g_golden) / sizeof(g_golden[0])) &&
           fscanf(f, "%63s %31s %d %" PH_GOLDEN_STR(PH_GOLDEN_HEX_DIGITS) "s",
                  g_golden[g_golden_count].filename, g_golden[g_golden_count].algo,
                  &g_golden[g_golden_count].revision, g_golden[g_golden_count].hex) == 4) {
        g_golden[g_golden_count].file = file;
        g_golden_count++;
    }
    fclose(f);
}

static const golden_entry_t *find_golden(int file, const char *filename, const char *algo) {
    for (int i = 0; i < g_golden_count; i++) {
        if (g_golden[i].file == file && strcmp(g_golden[i].filename, filename) == 0 &&
            strcmp(g_golden[i].algo, algo) == 0) {
            return &g_golden[i];
        }
    }
    return NULL;
}

/* One entry, compared exactly; in --update mode, written out instead, unless its value
 * changed under the same revision. */
static void check_entry(int file, const char *filename, const char *algo, int revision,
                        const char *hex, FILE *const *update_out) {
    const golden_entry_t *expected = find_golden(file, filename, algo);
    if (expected && expected->revision == revision && strcmp(expected->hex, hex) != 0) {
        fprintf(stderr,
                "[FAIL] test_golden_hashes - %s/%s changed without a revision bump (revision "
                "%d): golden=%s actual=%s\n",
                filename, algo, revision, expected->hex, hex);
        g_mismatches++;
        return;
    }
    if (update_out) {
        fprintf(update_out[file], "%s %s %d %s\n", filename, algo, revision, hex);
        return;
    }
    if (!expected) {
        fprintf(stderr,
                "[FAIL] test_golden_hashes - no golden entry for %s/%s (run with --update "
                "after verifying this is intentional)\n",
                filename, algo);
        g_mismatches++;
        return;
    }
    g_checked++;
    if (expected->revision != revision) {
        fprintf(stderr,
                "[FAIL] test_golden_hashes - %s/%s is revision %d, the golden file has %d "
                "(run with --update)\n",
                filename, algo, revision, expected->revision);
        g_mismatches++;
    }
}

/* Every algorithm's hash of the image `ctx` holds, as `filename` of golden file `file`. */
static void check_all_algorithms(int file, const char *filename, ph_context_t *ctx,
                                 FILE *const *update_out) {
    uint64_t hashes[PH_HASH_FLAGS_COUNT];
    uint32_t flags = PH_HASH_AHASH | PH_HASH_DHASH | PH_HASH_PHASH | PH_HASH_WHASH;
    ASSERT_OK(ph_compute_multi(ctx, flags, hashes));
    for (int i = 0; i < PH_HASH_FLAGS_COUNT; i++) {
        char hex[17];
        ASSERT_OK(ph_hash_to_hex(hashes[i], hex, sizeof(hex)));
        /* hashes[i] is algorithm i: the flag bits are 1 << the algorithm's value. */
        check_entry(file, filename, UINT64_ALGO_NAMES[i], ph_algorithm_revision((ph_algorithm_t)i),
                    hex, update_out);
    }

    /* Every algorithm succeeds on every input. A failure is a regression like a changed
     * value -- and in --update it must not leave a hole in the regenerated file. The files
     * store a digest's bytes without the "<algorithm>.<revision>:<kind>:" prefix of the
     * public text form: the kind comes from the algorithm, and test_digest_helpers checks
     * it; the revision is the line's own field, taken from the digest. */
    for (size_t i = 0; i < NUM_DIGEST_ALGOS; i++) {
        ph_digest_t digest;
        ph_error_t derr = DIGEST_FNS[i](ctx, &digest);
        if (derr != PH_SUCCESS) {
            fprintf(stderr, "[FAIL] test_golden_hashes - %s/%s failed: %s\n", filename,
                    DIGEST_ALGO_NAMES[i], ph_get_error_string(derr));
            g_mismatches++;
            continue;
        }
        char text[PH_DIGEST_HEX_BUFFER_SIZE];
        ASSERT_OK(ph_digest_to_hex(&digest, text, sizeof(text)));
        check_entry(file, filename, DIGEST_ALGO_NAMES[i], digest.revision, strrchr(text, ':') + 1,
                    update_out);
    }
}

static void process_fixture(size_t index, FILE *const *update_out) {
    const char *filename = FIXTURES[index];
    char path[256];
    snprintf(path, sizeof(path), "%s/%s", TEST_DATA_DIR, filename);

    ph_context_t *ctx;
    ASSERT_OK(ph_create(&ctx));
    ph_error_t err = ph_load_from_file(ctx, path);
    if (err == PH_ERR_DECODER_UNAVAILABLE) {
        printf("  %s: SKIPPED (%s)\n", filename, ph_get_error_string(err));
        fixture_skipped[index] = 1;
        ph_free(ctx);
        return;
    }
    ASSERT_MSG(err == PH_SUCCESS, "could not load %s: %s", filename, ph_get_error_string(err));

    check_all_algorithms(GOLDEN_DECODED, filename, ctx, update_out);
    ph_free(ctx);
    printf("  %s: checked\n", filename);
}

/* FNV-1a over an image's size and pixels. */
static uint64_t pixel_checksum(const image_t *im) {
    uint64_t h = 14695981039346656037ULL;
    const uint64_t dims[2] = {(uint64_t)im->w, (uint64_t)im->h};
    for (size_t i = 0; i < 2; i++) {
        for (int shift = 0; shift < 64; shift += 8) {
            h = (h ^ ((dims[i] >> shift) & 0xFF)) * 1099511628211ULL;
        }
    }
    for (size_t i = 0; i < (size_t)im->w * (size_t)im->h * 3; i++) {
        h = (h ^ im->px[i]) * 1099511628211ULL;
    }
    return h;
}

/* One synthetic input: its pixels against the golden checksum first, then every
 * algorithm. Pixels that differ mean the generator did not reproduce on this platform,
 * and then its hashes say nothing about the library: the input fails once, as that. */
static void process_synthetic(const char *name, const image_t *im, FILE *const *update_out) {
    char hex[17];
    snprintf(hex, sizeof(hex), "%016llx", (unsigned long long)pixel_checksum(im));
    if (update_out) {
        fprintf(update_out[GOLDEN_SYNTHETIC], "%s pixels 0 %s\n", name, hex);
    } else {
        const golden_entry_t *expected = find_golden(GOLDEN_SYNTHETIC, name, "pixels");
        if (!expected) {
            fprintf(stderr, "[FAIL] test_golden_hashes - no golden entry for %s/pixels\n", name);
            g_mismatches++;
            return;
        }
        if (strcmp(expected->hex, hex) != 0) {
            fprintf(stderr,
                    "[FAIL] test_golden_hashes - %s: the generated pixels differ from the golden "
                    "file (synthetic_corpus.h does not reproduce on this platform); its hashes "
                    "are not compared\n",
                    name);
            g_mismatches++;
            for (int i = 0; i < g_golden_count; i++) {
                g_checked +=
                    g_golden[i].file == GOLDEN_SYNTHETIC && strcmp(g_golden[i].filename, name) == 0;
            }
            return;
        }
        g_checked++;
    }

    ph_context_t *ctx;
    ASSERT_OK(ph_create(&ctx));
    ASSERT_OK(ph_load_from_pixels(ctx, im->px, im->w, im->h, 3, 0));
    check_all_algorithms(GOLDEN_SYNTHETIC, name, ctx, update_out);
    ph_free(ctx);
}

static void process_synthetic_corpus(FILE *const *update_out) {
    for (int b = 0; b < NUM_BASE; b++) {
        image_t base = make_base(b);
        for (size_t e = 0; e < NUM_SYNTHETIC_EDITS; e++) {
            image_t im = SYNTHETIC_EDITS[e](&base);
            char name[64];
            snprintf(name, sizeof(name), "s%02d-%s", b, SYNTHETIC_EDIT_NAMES[e]);
            process_synthetic(name, &im, update_out);
            image_free(&im);
        }
        image_free(&base);
    }
    printf("  synthetic corpus, %d images x %d edits: checked\n", NUM_BASE,
           (int)NUM_SYNTHETIC_EDITS);

    for (size_t c = 0; c < NUM_FLAT_COLOURS; c++) {
        image_t flat = image_new(IMG_W, IMG_H);
        for (int y = 0; y < IMG_H; y++) {
            for (int x = 0; x < IMG_W; x++) {
                put(&flat, x, y, FLAT_COLOURS[c][0], FLAT_COLOURS[c][1], FLAT_COLOURS[c][2]);
            }
        }
        char name[64];
        snprintf(name, sizeof(name), "flat-%02x%02x%02x", FLAT_COLOURS[c][0], FLAT_COLOURS[c][1],
                 FLAT_COLOURS[c][2]);
        ph_context_t *ctx;
        ASSERT_OK(ph_create(&ctx));
        ASSERT_OK(ph_load_from_pixels(ctx, flat.px, flat.w, flat.h, 3, 0));
        for (size_t s = 0; s < NUM_FLAT_DCT_SIZES; s++) {
            uint64_t hash;
            char algo[32], hex[17];
            ASSERT_OK(ph_context_set_phash_params(ctx, FLAT_DCT_SIZES[s], 8));
            ASSERT_OK(ph_compute_phash(ctx, &hash));
            ASSERT_OK(ph_hash_to_hex(hash, hex, sizeof(hex)));
            snprintf(algo, sizeof(algo), "pHash-dct%d", FLAT_DCT_SIZES[s]);
            check_entry(GOLDEN_SYNTHETIC, name, algo, ph_algorithm_revision(PH_ALGO_PHASH), hex,
                        update_out);
        }
        ph_free(ctx);
        image_free(&flat);
        printf("  %s, pHash at DCT sizes 12, 20, 28: checked\n", name);
    }
}

static int is_skipped(const golden_entry_t *entry) {
    if (entry->file != GOLDEN_DECODED) {
        return 0;
    }
    for (size_t i = 0; i < NUM_FIXTURES; i++) {
        if (fixture_skipped[i] && strcmp(FIXTURES[i], entry->filename) == 0) {
            return 1;
        }
    }
    return 0;
}

int main(int argc, char **argv) {
    int update = (argc > 1 && strcmp(argv[1], "--update") == 0);
    load_golden(GOLDEN_DECODED, !update);
    load_golden(GOLDEN_SYNTHETIC, !update);
    printf("test_golden_hashes (%s, %s):\n", golden_path(GOLDEN_DECODED),
           golden_path(GOLDEN_SYNTHETIC));

    if (update) {
        /* Written next to the golden files and renamed over them only when every input and
         * every algorithm succeeded: a failed regeneration leaves the old files intact. */
        char tmp_path[GOLDEN_FILES][512];
        FILE *out[GOLDEN_FILES];
        for (int f = 0; f < GOLDEN_FILES; f++) {
            snprintf(tmp_path[f], sizeof(tmp_path[f]), "%s.tmp", golden_path(f));
            out[f] = fopen(tmp_path[f], "w");
            if (!out[f]) {
                fprintf(stderr, "[FAIL] test_golden_hashes - could not open %s for writing\n",
                        tmp_path[f]);
                return 1;
            }
        }
        for (size_t i = 0; i < NUM_FIXTURES; i++) {
            process_fixture(i, out);
        }
        process_synthetic_corpus(out);
        /* Fixtures this build cannot decode keep their existing lines. */
        for (int i = 0; i < g_golden_count; i++) {
            if (is_skipped(&g_golden[i])) {
                fprintf(out[GOLDEN_DECODED], "%s %s %d %s\n", g_golden[i].filename,
                        g_golden[i].algo, g_golden[i].revision, g_golden[i].hex);
            }
        }
        int failed = g_mismatches > 0;
        for (int f = 0; f < GOLDEN_FILES; f++) {
            fclose(out[f]);
        }
        for (int f = 0; f < GOLDEN_FILES; f++) {
            if (failed || rename(tmp_path[f], golden_path(f)) != 0) {
                remove(tmp_path[f]);
                failed = 1;
            }
        }
        if (failed) {
            fprintf(stderr, "test_golden_hashes: golden files NOT updated\n");
            return 1;
        }
        printf("test_golden_hashes: golden files updated\n");
        return 0;
    }

    for (size_t i = 0; i < NUM_FIXTURES; i++) {
        process_fixture(i, NULL);
    }
    process_synthetic_corpus(NULL);

    /* Every entry of the golden files for an input this build decodes must have been
     * checked: an input or an algorithm that silently stopped being compared would
     * otherwise pass. */
    int expected = 0;
    for (int i = 0; i < g_golden_count; i++) {
        expected += !is_skipped(&g_golden[i]);
    }
    if (g_checked != expected) {
        fprintf(stderr, "[FAIL] test_golden_hashes - %d of %d golden entries checked\n", g_checked,
                expected);
        g_mismatches++;
    }
    if (g_mismatches > 0) {
        fprintf(stderr, "test_golden_hashes: FAILED (%d mismatch(es) out of %d checked)\n",
                g_mismatches, g_checked);
        return 1;
    }
    printf("test_golden_hashes: PASSED (%d entries checked)\n", g_checked);
    return 0;
}
