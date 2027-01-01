/* ColorHash -- colour histogram with histogram intersection.
 *
 * After M. Swain and D. Ballard, "Color Indexing", International Journal of Computer
 * Vision 7(1):11-32, 1991: quantise the colour space, count pixels per bin, and compare
 * two histograms by their intersection, sum(min(a_i, b_i)) over the normalised bins.
 *
 * IMPLEMENTED FROM SECONDARY DESCRIPTIONS. The paper is paywalled and could not be
 * obtained -- IJCV is closed, OpenAlex reports oa_status closed and no repository holds
 * the full text, and Swain's Rochester technical report (TR 360, 1990) is not freely
 * available either. The intersection formula is confirmed by several independent
 * restatements, but by this project's own rule that leaves the basis at rank 4, and no
 * claim of conformance is made. What can be said honestly: this is a colour histogram
 * with histogram intersection, after Swain & Ballard (1991).
 *
 * Since the paper cannot supply the quantisation, it was chosen by measurement and the
 * measurement is the justification -- the same footing wHash is on. The axes are the
 * opponent ones Swain and Ballard use, which secondary descriptions do agree on:
 *
 *     rg = R - G          red against green
 *     by = 2B - R - G     blue against yellow
 *     wb = R + G + B      light against dark
 *
 * at 6 x 6 x 3 = 108 bins. On the property corpus that separates at 4.01, and the number
 * holds on a second corpus at a different resolution (3.87). Fifteen other quantisations were
 * measured -- RGB cubes from 3x3x3 to 5x5x5, HSV at 8x4x4 and 12x3x3, and the opponent axes at nine
 * resolutions; docs/algorithm-provenance.md section 8 compares them.
 *
 * Two of those, one scoring higher and one about as high, were rejected on evidence the
 * corpus cannot show. Both 6x6x1 (4.28) and 9x9x1 (3.92) drop the intensity axis, which makes them
 * invariant to exposure -- and makes a black image and a white image produce the same hash, along
 * with every other pair of flat greys. A corpus of colourful pictures never notices. The
 * flat-colour check in tests/src/test_color_hash.c is there so that no future tuning
 * repeats that trade silently.
 *
 * What 6x6x3 still cannot separate, measured by the same check: flat colours whose chroma
 * matches and whose total intensity falls in the same third -- black against dark grey,
 * light grey against white. Three intensity bins is what fits beside 6x6 chroma inside
 * PH_DIGEST_MAX_BYTES, and chroma resolution is worth more here than intensity resolution
 * (5x5x5 has no such collisions and separates at 2.83).
 *
 * The converse limit: with an even number of bins on each chroma axis, neutral grey
 * (r - g = 0, 2b - r - g = 0) is the corner of four bins, not the middle of one -- r - g = 0
 * is the last value of bin 2 and r - g = 1 the first of bin 3. A tint of one level moves a
 * near-grey pixel to another bin, and an image with large neutral areas can lose much of
 * its histogram to it; docs/theory/color-hash.md measures how often.
 */
#include "context.h"
#include "digest.h"
#include "hashes/hashes.h"
#include "safety.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* One axis: its value shifted to start at 0, out of `values` distinct ones, onto `bins`. */
static int ph_color_axis_bin(int shifted, int bins, int values) {
    int k = shifted * bins / values;
    return k < bins ? k : bins - 1;
}

int ph_color_histogram_bin(int r, int g, int b) {
    /* Opponent axes, each mapped from its own full span (see PH_COLOR_RG_VALUES). */
    int a = ph_color_axis_bin(r - g + PH_COLOR_RG_OFFSET, PH_COLOR_BINS_RG, PH_COLOR_RG_VALUES);
    int c =
        ph_color_axis_bin(2 * b - r - g + PH_COLOR_BY_OFFSET, PH_COLOR_BINS_BY, PH_COLOR_BY_VALUES);
    int w = ph_color_axis_bin(r + g + b, PH_COLOR_BINS_WB, PH_COLOR_WB_VALUES);

    return (a * PH_COLOR_BINS_BY + c) * PH_COLOR_BINS_WB + w;
}

/* Every entry is a term of a bin index below PH_COLOR_BINS, which hashes/hashes.h asserts
 * is at most 256, so each fits the table's uint8_t. */
void ph_color_bin_table_init(ph_color_bin_table_t *t) {
    for (int v = 0; v < PH_COLOR_RG_VALUES; v++) {
        t->rg[v] = (uint8_t)(ph_color_axis_bin(v, PH_COLOR_BINS_RG, PH_COLOR_RG_VALUES) *
                             PH_COLOR_BINS_BY * PH_COLOR_BINS_WB);
    }
    for (int v = 0; v < PH_COLOR_BY_VALUES; v++) {
        t->by[v] = (uint8_t)(ph_color_axis_bin(v, PH_COLOR_BINS_BY, PH_COLOR_BY_VALUES) *
                             PH_COLOR_BINS_WB);
    }
    for (int v = 0; v < PH_COLOR_WB_VALUES; v++) {
        t->wb[v] = (uint8_t)ph_color_axis_bin(v, PH_COLOR_BINS_WB, PH_COLOR_WB_VALUES);
    }
}

PH_API ph_error_t ph_compute_color_hash(ph_context_t *ctx, ph_digest_t *out_digest) {
    ph_clear_last_error(ctx);
    if (!ctx || !out_digest) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "output must not be NULL");
    }
    if (!ctx->image.is_loaded) {
        return ph_fail(ctx, PH_ERR_EMPTY_IMAGE, __func__, "load an image first");
    }

    if (ctx->image.width <= 0 || ctx->image.height <= 0 || !ctx->image.raw_rgb) {
        return ph_fail(ctx, PH_ERR_EMPTY_IMAGE, __func__, "load an image first");
    }

    /* A grayscale image carries no colour to bin. Replicating the single channel
     * into r/g/b would put every pixel on the grey axis and still report PH_SUCCESS, so
     * refuse instead of returning a hash that means nothing. */
    if (ctx->image.channels < 3) {
        return ph_fail(ctx, PH_ERR_REQUIRES_COLOR, __func__,
                       "load RGB pixels with grayscale conversion disabled");
    }

    ph_digest_begin(out_digest, ctx, PH_ALGO_COLOR_HASH);

    /* size_t and uint64_t throughout: width * height overflows int above ~46340x46340,
     * and so does a per-bin counter on an image that large. */
    size_t total_pixels = ph_size(ctx->image.width) * ph_size(ctx->image.height);
    size_t channels = ph_size(ctx->image.channels);
    const uint8_t *src = ctx->image.raw_rgb;

    /* Three table lookups per pixel instead of three divisions: each axis depends on one
     * value. Built per call -- 2298 entries, nothing next to a single image's pixels -- so
     * there is no shared state to initialise across threads. */
    ph_color_bin_table_t table;
    ph_color_bin_table_init(&table);

    /* Four histograms, pixel i into lane i % 4, added up afterwards. Neighbouring pixels
     * mostly share a bin, and with one histogram every increment would wait for the
     * previous one's store to the same counter. */
    enum {
        LANES = 4,
    };

    uint64_t lanes[LANES][PH_COLOR_BINS];
    memset(lanes, 0, sizeof(lanes));
    size_t px = 0;
    for (; px + LANES <= total_pixels; px += LANES) {
        const uint8_t *p = src + px * channels;
        for (size_t k = 0; k < LANES; k++, p += channels) {
            lanes[k][ph_color_bin_lookup(&table, p[0], p[1], p[2])]++;
        }
    }
    for (; px < total_pixels; px++) {
        const uint8_t *p = src + px * channels;
        lanes[0][ph_color_bin_lookup(&table, p[0], p[1], p[2])]++;
    }

    uint64_t counts[PH_COLOR_BINS];
    for (int b = 0; b < PH_COLOR_BINS; b++) {
        counts[b] = lanes[0][b] + lanes[1][b] + lanes[2][b] + lanes[3][b];
    }

    /* Scaled by the largest bin rather than by the pixel count. With 108 bins the average
     * bin holds under 1% of the image, which as a fraction of the total would quantise to
     * two or three of the 255 levels and throw away most of the shape; against the
     * maximum the whole byte range is used. The comparison renormalises each digest by its
     * own sum, so nothing downstream depends on which scale was chosen here. */
    uint64_t max_count = 0;
    for (int i = 0; i < PH_COLOR_BINS; i++) {
        if (counts[i] > max_count) {
            max_count = counts[i];
        }
    }

    if (max_count == 0) {
        return PH_SUCCESS; /* no pixels; an all-zero histogram is the honest answer */
    }

    for (int i = 0; i < PH_COLOR_BINS; i++) {
        /* +max_count/2 rounds to nearest without leaving integer arithmetic. */
        out_digest->data[i] = (uint8_t)((counts[i] * 255 + max_count / 2) / max_count);
    }

    return PH_SUCCESS;
}

PH_API ph_error_t ph_histogram_intersection(const ph_digest_t *a, const ph_digest_t *b,
                                            double *out_similarity) {
    if (!out_similarity || !a || !b) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    if (ph_digest_revisions_differ(a, b)) {
        return PH_ERR_REVISION_MISMATCH;
    }
    if (!ph_digests_comparable_as(a, b, PH_DIGEST_KIND_HISTOGRAM)) {
        return PH_ERR_INVALID_ARGUMENT;
    }

    return ph_histogram_bytes(a->data, b->data, a->size, out_similarity);
}

ph_error_t ph_histogram_bytes(const uint8_t *a, const uint8_t *b, int size,
                              double *out_similarity) {
    /* Swain and Ballard normalise by the reference histogram, which makes the score
     * asymmetric -- H(t,r) and H(r,t) differ whenever the two hold different pixel counts.
     * Each side is normalised by its own sum here instead, which is the same quantity
     * whenever the two images have the same number of pixels and is symmetric when they
     * do not. A comparison that depends on the order of its arguments is a defect.
     *
     * Computed exactly, in integers: sum_i min(a_i / A, b_i / B) = sum_i min(a_i * B,
     * b_i * A) / (A * B). Summing a_i / A in floating point does not reach 1.0 in general
     * -- about a third of random histograms compared with themselves came out one ulp
     * short -- and the shortfall moved with the platform and the compiler's
     * floating-point flags. Here every term is exact (bins are bytes and there are at
     * most PH_DIGEST_MAX_BYTES of them, so A * B stays below 2^31 and converts to double
     * without loss), the only rounding is the final division, and identical shapes score
     * exactly 1.0. min(a_i * B, b_i * A) <= a_i * B, so the numerator never exceeds the
     * denominator and the score is in [0, 1] without clamping. */
    uint64_t sum_a = 0, sum_b = 0;
    for (int i = 0; i < size; i++) {
        sum_a += a[i];
        sum_b += b[i];
    }
    if (sum_a == 0 || sum_b == 0) {
        /* An empty histogram intersects nothing -- unless the other is empty too, in
         * which case the two images are equally devoid of pixels. */
        *out_similarity = (sum_a == 0 && sum_b == 0) ? 1.0 : 0.0;
        return PH_SUCCESS;
    }

    uint64_t overlap = 0;
    for (int i = 0; i < size; i++) {
        uint64_t wa = (uint64_t)a[i] * sum_b;
        uint64_t wb = (uint64_t)b[i] * sum_a;
        overlap += wa < wb ? wa : wb;
    }

    *out_similarity = (double)overlap / (double)(sum_a * sum_b);
    return PH_SUCCESS;
}
