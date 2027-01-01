/* BMH -- Block Mean Value based image perceptual hash.
 *
 * Bian Yang, Fan Gu, Xiamu Niu, "Block Mean Value Based Image Perceptual Hashing",
 * IIH-MSP 2006, pp. 167-172, doi:10.1109/IIH-MSP.2006.265125. The paper is paywalled;
 * revision 2 uses overlapping blocks (method 2) with the median rule described
 * in Zauner's thesis (FH Hagenberg 2010, section 3.1.4) for method 1.
 *
 * Average to N+1 cells per axis, then take N blocks two cells wide at stride
 * one. Threshold the resulting sums against their median
 * (equation 3.9: h(i) = 1 for M_i >= M_d, 0 otherwise). Step (c) of the paper, which
 * permutes the block order under a secret key, is omitted here as it is in pHash: it is
 * a security property, not a perceptual one, and the paper names no cipher.
 *
 * The threshold is the median, which is what makes the bit distribution balanced by
 * construction -- half ones, whatever the image -- and that balance is the property the
 * paper relies on. Thresholding at the arithmetic mean instead would give a lopsided hash
 * for a dark image with a few bright blocks.
 *
 * Note that this puts the library at odds with OpenCV's BlockMeanHash, the other
 * implementation of this paper in wide use. It resizes to 256x256 and then thresholds
 * against the arithmetic mean of the image -- which it stores in a variable it names
 * `median`. The name says the intent and the value says the slip; the paper is followed
 * here, not OpenCV. Zauner's own implementation of methods 1 and 2,
 * ph_bmb_imagehash(), was part of pHash from 2011 to 2019 and thresholds at the median.
 * There is none by the authors of the paper to check against.
 *
 * Bit order: `data[i/8] |= 1 << (i%8)`, LSB first within each byte, blocks in raster
 * order. The paper defines a bit sequence (equation 3.9), not a byte layout, so there
 * is nothing to conform to here either -- a choice, recorded rather than left silent.
 */
#include "context.h"
#include "hashes/hashes.h"
#include "image/image.h"
#include "safety.h"

#include <stdlib.h>
#include <string.h>

/* Four times the block mean, so quarter-level differences survive. */
static int block_sum(const uint8_t *cells, size_t stride, size_t i) {
    const size_t at = i + i / (stride - 1);
    return cells[at] + cells[at + 1] + cells[at + stride] + cells[at + stride + 1];
}

PH_API ph_error_t ph_compute_bmh(ph_context_t *ctx, ph_digest_t *out_digest) {
    ph_clear_last_error(ctx);
    if (!ctx || !out_digest) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "output must not be NULL");
    }
    if (!ctx->image.is_loaded) {
        return ph_fail(ctx, PH_ERR_EMPTY_IMAGE, __func__, "load an image first");
    }

    int block_size = ctx->config.block_size;
    if (block_size <= 0) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "invalid hash configuration");
    }
    /* Also guard configurations written without the public setter. Bound the
     * cell count before adding one in int or counting into uint32_t buckets. */
    const size_t side = ph_size(block_size) + 1;
    if (side > INT_MAX || side > INT_MAX / side) {
        return ph_fail(ctx, PH_ERR_ALLOCATION_FAILED, __func__, "cannot allocate hash workspace");
    }
    const size_t total_pixels = ph_size(block_size) * ph_size(block_size);
    ph_arena_mark_t arena_mark = ph_arena_mark(ctx);
    uint8_t *block_data = ph_get_scratchpad(ctx, side * side);
    if (!block_data) {
        return ph_fail(ctx, PH_ERR_ALLOCATION_FAILED, __func__, "cannot allocate hash workspace");
    }

    if (!ph_area_downscale(ctx, (int)side, (int)side, block_data)) {
        ph_arena_release(ctx, arena_mark);
        return ph_fail(ctx, PH_ERR_ALLOCATION_FAILED, __func__, "cannot allocate hash workspace");
    }

    /* Upper median by counting sort. All ties are set, including on flat images. */
    uint32_t histogram[4 * 255 + 1] = {0};
    for (size_t i = 0; i < total_pixels; i++) {
        histogram[block_sum(block_data, side, i)]++;
    }

    size_t median_rank = total_pixels / 2;
    size_t seen = 0;
    int median = 4 * 255;
    for (int v = 0; v < 4 * 255; v++) {
        seen += histogram[v];
        if (seen > median_rank) {
            median = v;
            break;
        }
    }

    /* One bit per block. The size is capped at PH_DIGEST_MAX_BYTES inside
     * ph_digest_shape(): unreachable through the public API, because
     * ph_context_set_block_params() rejects block_size > PH_BLOCK_MAX_SIZE (32, whose
     * 32*32 bits = 128 bytes exactly fill a digest). Kept as defence in depth for a
     * config field written by some other route (tests do exactly that). Note what the cap
     * does and why the setter bound matters: the reported size is truncated while all
     * `total_pixels` blocks are still hashed, so the caller would get PH_SUCCESS with a
     * silently partial hash -- the anti-pattern the setter's rejection prevents. Nothing past
     * this point can fail, so the caller's digest is written only on success. */
    ph_digest_begin(out_digest, ctx, PH_ALGO_BMH);
    size_t max_bits = out_digest->size * 8u;
    for (size_t i = 0; i < total_pixels && i < max_bits; i++) {
        if (block_sum(block_data, side, i) >= median) {
            out_digest->data[i / 8] |= (1 << (i % 8));
        }
    }

    ph_arena_release(ctx, arena_mark);
    return PH_SUCCESS;
}
