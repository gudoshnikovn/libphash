/* wHash -- Haar wavelet hash.
 *
 * NO PRIMARY SOURCE. This algorithm has no paper. It is Johannes Buchner's `whash` from
 * the ImageHash library (https://github.com/JohannesBuchner/imagehash), whose only
 * reference is a blog post by Alexander Petrov. That implementation is the closest
 * thing to a specification there is, and it is a third-party implementation, not one.
 *
 * It is NOT the algorithm of Venkatesan, Koon, Jakubowski and Moulin, "Robust Image
 * Hashing", ICIP 2000 (doi:10.1109/ICIP.2000.899541), which is often named as the
 * origin of wavelet hashing: that one builds a hash from statistics of randomly tiled
 * subbands under a secret key, followed by error-correction decoding. Related work,
 * not an attribution.
 *
 * Consequently wHash is judged by measurable properties -- robustness, discrimination,
 * separability -- rather than by conformance, and under this library's threat model that
 * is the right instrument rather than a fallback: no paper describes an unkeyed
 * deterministic wavelet hash because the security literature has nothing to prove about
 * one. Measured separability on the synthetic corpus is 4.01 (OBSERVED
 * in tests/src/test_hash_properties.c). Kept deliberately for that reason; see the
 * premise section of docs/algorithm-provenance.md.
 *
 * Only the final LL band of the orthonormal Haar transform reaches the hash. After k levels
 * an LL value is the sum of its 2^k x 2^k block divided by 2^k, and a threshold at the
 * band's own median does not see a constant factor. So the code sums the blocks as integers
 * and runs no transform: the bits are those of the band in exact arithmetic, where a float
 * transform would round two equal blocks to different values and could put them on
 * different sides of the median.
 *
 * The band is the image averaged over an 8x8 grid, and both modes come close to aHash's
 * grid thresholded at its median; docs/theory/whash.md has the measurement.
 *
 * ImageHash zeroes the coarsest LL value by default (remove_max_haar_ll=True) so the hash
 * describes local structure rather than overall brightness. Zeroing it and reconstructing
 * subtracts the image mean from every sample, which lowers all 64 values and their median
 * alike, so the median threshold gives the same bits either way.
 * ph_context_set_whash_remove_max_haar_ll() is therefore a setting this file does not read.
 *
 * Both modes set bits for the entire median group only if doing so brings the count closer
 * to 32. A constant band hashes to zero. ph_median_bitpack() packs LSB first --
 * `1ULL << i` for block i in row-major order. Not verified against ImageHash's own layout,
 * and not specifiable against a primary source that does not exist; a choice, not a
 * conformance claim.
 */
#include "context.h"
#include "hashes/hashes.h"
#include "image/image.h"
#include "safety.h"

/* The hash of a scale x scale reduction, scale a multiple of 8: the 64 block sums cut at
 * their median. */
static uint64_t whash_from_grid(const uint8_t *grid, int scale) {
    const int block = scale / PH_CORE_HASH_SIZE;
    uint64_t sums[PH_CORE_HASH_SIZE * PH_CORE_HASH_SIZE] = {0};
    for (int y = 0; y < scale; y++) {
        uint64_t *row = &sums[y / block * PH_CORE_HASH_SIZE];
        for (int j = 0; j < PH_CORE_HASH_SIZE; j++) {
            uint32_t sum = 0; /* one row of a block: at most block * 255 */
            for (int x = 0; x < block; x++) {
                sum += grid[x];
            }
            row[j] += sum;
            grid += block;
        }
    }
    return ph_median_bitpack(sums, PH_CORE_HASH_SIZE * PH_CORE_HASH_SIZE);
}

static ph_error_t ph_compute_whash_fast(ph_context_t *ctx, uint64_t *out_hash) {
    enum {
        SCALE = 2 * PH_CORE_HASH_SIZE,
    };

    uint8_t grid[SCALE * SCALE];

    if (!ph_area_downscale(ctx, SCALE, SCALE, grid)) {
        return ph_fail(ctx, PH_ERR_ALLOCATION_FAILED, "ph_compute_whash",
                       "cannot allocate hash workspace");
    }
    *out_hash = whash_from_grid(grid, SCALE);
    return PH_SUCCESS;
}

static ph_error_t ph_compute_whash_full(ph_context_t *ctx, uint64_t *out_hash) {
    int min_dim = ctx->image.width < ctx->image.height ? ctx->image.width : ctx->image.height;
    int scale = PH_CORE_HASH_SIZE;
    while (scale <= min_dim / 2) {
        scale *= 2;
    }

    uint8_t *full_gray = ph_get_gray(ctx);
    size_t grid_size = 0;
    if (!full_gray || !ph_safe_image_alloc_size(ph_size(scale), ph_size(scale), 1, &grid_size)) {
        return ph_fail(ctx, PH_ERR_ALLOCATION_FAILED, "ph_compute_whash",
                       "cannot allocate hash workspace");
    }

    ph_arena_mark_t arena_mark = ph_arena_mark(ctx);
    uint8_t *grid = ph_get_scratchpad(ctx, grid_size);
    if (!grid ||
        !ph_resize_box(full_gray, ctx->image.width, ctx->image.height, grid, scale, scale)) {
        ph_arena_release(ctx, arena_mark);
        return ph_fail(ctx, PH_ERR_ALLOCATION_FAILED, "ph_compute_whash",
                       "cannot allocate hash workspace");
    }
    *out_hash = whash_from_grid(grid, scale);
    ph_arena_release(ctx, arena_mark);
    return PH_SUCCESS;
}

PH_API ph_error_t ph_compute_whash(ph_context_t *ctx, uint64_t *out_hash) {
    ph_clear_last_error(ctx);
    if (!ctx || !out_hash) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "output must not be NULL");
    }
    if (!ctx->image.is_loaded) {
        return ph_fail(ctx, PH_ERR_EMPTY_IMAGE, __func__, "load an image first");
    }

    if (ctx->config.whash_mode == PH_WHASH_FULL) {
        return ph_compute_whash_full(ctx, out_hash);
    } else {
        return ph_compute_whash_fast(ctx, out_hash);
    }
}
