/* site_stages: wHash. */
#include "stages.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* n samples to n/2 sums of pairs, then n/2 differences, both divided by sqrt(2). */
static void haar_1d(float *v, int n) {
    float out[4096];
    const float scale = 0.70710678f;
    for (int i = 0; i < n / 2; i++) {
        out[i] = (v[2 * i] + v[2 * i + 1]) * scale;
        out[n / 2 + i] = (v[2 * i] - v[2 * i + 1]) * scale;
    }
    memcpy(v, out, (size_t)n * sizeof(float));
}

/* One Haar level on the top-left n x n corner of d, rows then columns, in place. */
static void haar_level(float *d, int n, int stride) {
    float column[4096];
    for (int y = 0; y < n; y++) {
        haar_1d(d + (size_t)y * (size_t)stride, n);
    }
    for (int x = 0; x < n; x++) {
        for (int y = 0; y < n; y++) {
            column[y] = d[(size_t)y * (size_t)stride + (size_t)x];
        }
        haar_1d(column, n);
        for (int y = 0; y < n; y++) {
            d[(size_t)y * (size_t)stride + (size_t)x] = column[y];
        }
    }
}

/* Keep the entire median group on the side that gives the more balanced hash. */
static uint64_t whash_bits(const double v[64], double *median) {
    double sorted[64];
    memcpy(sorted, v, sizeof(sorted));
    for (int i = 1; i < 64; i++) {
        for (int j = i; j > 0 && sorted[j - 1] > sorted[j]; j--) {
            const double t = sorted[j];
            sorted[j] = sorted[j - 1];
            sorted[j - 1] = t;
        }
    }
    *median = (sorted[31] + sorted[32]) * 0.5;
    int above = 0, below = 0;
    for (int i = 0; i < 64; i++) {
        above += v[i] > *median;
        below += v[i] < *median;
    }
    uint64_t bits = 0;
    for (int i = 0; i < 64; i++) {
        if (v[i] > *median || (below > above && v[i] == *median)) {
            bits |= 1ULL << i;
        }
    }
    return bits;
}

/* One wHash computation, recomputed from its stages and checked against
 * ph_compute_whash() in the same mode: `size` is the side of the grayscale reduction (16
 * in PH_WHASH_FAST), `grid` that reduction, `coef` its decomposition in Mallat's layout (each
 * level's LL band in the top-left quarter of the previous one, its three detail bands around it),
 * down to 8x8. `ll` is the LL band as the library has it, exactly: each block's integer sum over
 * 2^levels, the division being by a power of two. `coef` is computed in float, for the pictures,
 * and its corner is checked against `ll`. */
typedef struct {
    int size, levels;
    uint8_t *grid;
    float *coef;
    double ll[64], median;
    uint64_t bits;
} whash_stages_t;

static void whash_free(whash_stages_t *s) {
    free(s->grid);
    free(s->coef);
}

static int whash_run(ph_context_t *ctx, ph_whash_mode_t mode, whash_stages_t *s) {
    int w = ctx->image.width, h = ctx->image.height, min_dim = w < h ? w : h;
    if (mode == PH_WHASH_FAST) {
        s->size = 2 * PH_CORE_HASH_SIZE;
    } else {
        s->size = 1;
        while (s->size * 2 <= min_dim) {
            s->size *= 2;
        }
        if (s->size < PH_CORE_HASH_SIZE) {
            s->size = PH_CORE_HASH_SIZE;
        }
    }
    if (s->size > 4096) {
        return fail("image too large for the wHash stages", NULL);
    }
    const size_t n = (size_t)s->size * (size_t)s->size;
    s->grid = malloc(n);
    s->coef = malloc(n * sizeof(float));
    if (!s->grid || !s->coef) {
        return fail("out of memory", NULL);
    }
    const uint8_t *gray = ph_get_gray(ctx);
    int ok = mode == PH_WHASH_FAST ? ph_area_downscale(ctx, s->size, s->size, s->grid)
                                   : gray && ph_resize_box(gray, w, h, s->grid, s->size, s->size);
    if (!ok) {
        return fail("cannot reduce the image for wHash", NULL);
    }
    for (size_t i = 0; i < n; i++) {
        s->coef[i] = s->grid[i];
    }
    s->levels = 0;
    for (int size = s->size; size > PH_CORE_HASH_SIZE; size /= 2) {
        haar_level(s->coef, size, s->size);
        s->levels++;
    }
    const int block = s->size / PH_CORE_HASH_SIZE;
    for (int i = 0; i < 64; i++) {
        uint32_t sum = 0;
        for (int k = 0; k < block * block; k++) {
            sum += s->grid[(i / 8 * block + k / block) * s->size + i % 8 * block + k % block];
        }
        s->ll[i] = (double)sum / block;
        if (fabs(s->ll[i] - (double)s->coef[(i / 8) * s->size + i % 8]) > 1e-4 * s->ll[i] + 1e-4) {
            return fail("wHash: the Haar LL band is not the block sums", NULL);
        }
    }
    s->bits = whash_bits(s->ll, &s->median);

    uint64_t lib = 0;
    if (ph_context_set_whash_mode(ctx, mode) != PH_SUCCESS ||
        ph_compute_whash(ctx, &lib) != PH_SUCCESS) {
        return fail("ph_compute_whash failed", NULL);
    }
    return check_hash64(mode == PH_WHASH_FAST ? "wHash (fast)" : "wHash (full)", s->bits, lib);
}

static void whash_json(json_t *j, const char *key, const whash_stages_t *s) {
    json_t o = json_object(j, key);
    json_int(&o, "size", s->size);
    json_int(&o, "levels", s->levels);
    json_u8s(&o, "grid", s->grid, s->size * s->size);
    json_floats(&o, "coef", s->coef, s->size * s->size);
    json_doubles(&o, "ll", s->ll, 64);
    json_double(&o, "median", s->median);
    json_bits_lsb(&o, "bits", s->bits, 64);
    json_hex64(&o, "hash", s->bits);
    json_close_object(&o);
}

/* wHash's two modes. */
static const struct {
    ph_whash_mode_t mode;
    const char *key;
} kinds[] = {{PH_WHASH_FAST, "fast"}, {PH_WHASH_FULL, "full"}};

/* site_stages whash <image> <outdir>
 *     original.ppm, gray.pgm, and whash.json: for each of the two kinds[], the side of
 *     the grayscale reduction, the reduction and its whole decomposition, the 8x8 LL
 *     band, its median, the bits in coefficient order and the hash, checked against
 *     ph_compute_whash() in that mode; and the hash of the image loaded with
 *     ph_context_set_load_grayscale(), in the default mode, checked the same way. */
int mode_whash(int argc, char **argv) {
    (void)argc;
    const char *outdir = argv[1];
    ph_context_t *ctx = NULL;
    if (load_image(&ctx, argv[0])) {
        return 1;
    }
    int w = ctx->image.width, h = ctx->image.height;
    int status = 0;
    whash_stages_t runs[COUNT(kinds)] = {{0}}, dec = {0};
    int bad = !write_gray_stages(ctx, outdir, &status);
    for (size_t k = 0; k < COUNT(kinds) && !bad; k++) {
        bad = whash_run(ctx, kinds[k].mode, &runs[k]);
    }
    ph_free(ctx);
    if (!bad) {
        bad = load_decoder_gray(&ctx, argv[0]) || whash_run(ctx, PH_WHASH_FAST, &dec);
        ph_free(ctx);
    }

    FILE *f = bad ? NULL : open_out(outdir, "whash.json");
    if (f) {
        json_t j = json_begin(f);
        json_int(&j, "width", w);
        json_int(&j, "height", h);
        for (size_t k = 0; k < COUNT(kinds); k++) {
            whash_json(&j, kinds[k].key, &runs[k]);
        }
        json_hex64(&j, "hash_load_grayscale", dec.bits);
        json_end(&j);
        status |= fclose(f) != 0;
    }
    for (size_t k = 0; k < COUNT(kinds); k++) {
        whash_free(&runs[k]);
    }
    whash_free(&dec);
    return f ? status : 1;
}

/* One image of `site_stages whash-modes`. */
static int whash_modes_row(ph_context_t *ctx, json_t *row, const char *path) {
    for (size_t k = 0; k < COUNT(kinds); k++) {
        uint64_t hash = 0;
        if (ph_context_set_whash_mode(ctx, kinds[k].mode) != PH_SUCCESS ||
            ph_compute_whash(ctx, &hash) != PH_SUCCESS) {
            return fail("ph_compute_whash failed", path);
        }
        json_hex64(row, kinds[k].key, hash);
    }
    /* aHash's 8x8 area grid thresholded at its median instead of its mean, packed as
     * wHash packs its LL band: what the LL band amounts to. */
    uint8_t grid[64];
    double values[64], median;
    if (!ph_area_downscale(ctx, 8, 8, grid)) {
        return fail("ph_area_downscale failed", path);
    }
    for (int k = 0; k < 64; k++) {
        values[k] = grid[k];
    }
    json_hex64(row, "grid_median", whash_bits(values, &median));
    uint64_t ahash = 0;
    if (ph_compute_ahash(ctx, &ahash) != PH_SUCCESS) {
        return fail("ph_compute_ahash failed", path);
    }
    json_hex64(row, "ahash", ahash);
    return 0;
}

/* site_stages whash-modes <image>...
 *     One JSON line per image: its wHash as ph_compute_whash() computes it, in each of
 *     the two modes; aHash's 8x8 area grid thresholded at its median and packed the same
 *     way, which the LL band amounts to; and its aHash, for the count of bits each sets. */
int mode_whash_modes(int argc, char **argv) { return for_each_image(argc, argv, whash_modes_row); }
