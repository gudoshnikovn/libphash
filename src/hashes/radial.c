/* Radial -- radial variance hash.
 *
 * C. De Roover, C. De Vleeschouwer, F. Lefebvre, B. Macq, "Robust image hashing based
 * on radial variance of pixels", ICIP 2005, vol. 3, pp. 77-80,
 * doi:10.1109/ICIP.2005.1530332. This is the algorithm pHash implements. Its
 * predecessor, RASH (Lefebvre, Macq, Legat, EUSIPCO 2002), was reported by its own
 * authors as troubled and superseded by the above; cite it as background only.
 * The ICIP paper is paywalled; the description followed here is Zauner's (Diplomarbeit,
 * FH Hagenberg 2010, sections 3.1.3 and 3.2.3), and the same authors describe the hash in
 * "Key-frame radial projection for robust video hashing", WIAMIS 2005, section 2.
 *
 * The algorithm is two steps, and both are the source's:
 *
 *   1. The radial variance vector, definition 3.6 exactly, for a = 0..179 -- 180 angles,
 *      because the Radon transform is symmetric and 180 therefore covers the circle:
 *        R[a] = E[I^2] - (E[I])^2 over the pixels on the projection line at angle a.
 *   2. A 1D DCT of that vector, of which the first 40 coefficients are the hash. Zauner
 *      3.1.3: "the perceptual image hash function was further improved by applying the
 *      DCT to the radial variance vector. The first 40 coefficients of the transformed
 *      radial variance vector form the so-called radial hash vector in the end. This
 *      omits redundant components of the radial variance vector and efficiently
 *      decorrelates it."
 *
 * Skipping step 2 and taking 40 angles directly would be a different algorithm: 4.5x
 * coarser angularly, and correlated across neighbouring elements, which is the
 * redundancy the DCT exists to remove.
 *
 * Quantisation follows pHash's own ph_dct(): the 40 coefficients are mapped affinely
 * onto 0..255 by their own minimum and maximum. That is what keeps the sign -- the most
 * negative coefficient is 0, not a wrapped byte -- and it makes the digest invariant to
 * a positive rescaling of the whole variance vector, which is what a contrast change
 * mostly does to it. No square root or max-normalisation is applied before the DCT: it is
 * not in the source, and a square root before a transform is not a scaling but a
 * different signal.
 *
 * Between the two steps the variance vector is standardised to zero mean and unit
 * variance, which pHash's ph_feature_vector() does and which the reasoning at the code
 * below spells out: it drops the overall contrast level, and it makes DCT coefficient 0
 * zero instead of a constant 255 that would carry no information, waste the quantisation
 * range and correlate every pair of digests together. A vector with no spread -- a flat
 * image, or one radially symmetric enough that every angle sees the same variance -- has
 * nothing for this descriptor to say and yields an all-zero digest, which
 * ph_radial_similarity() refuses to score.
 *
 * Comparison is ph_radial_similarity(), the peak of the cross-correlation over cyclic
 * shifts, which is what the source uses. What that delivers is a few degrees of rotation
 * tolerance and an exact match on a half turn, not invariance to an arbitrary rotation:
 * the invariance lives in the variance vector, and the DCT does not survive a shift. The
 * measured profile is in docs/algorithm-provenance.md section 7.
 *
 * Revision 2 uses the whole chord through the frame. Blur and gamma operate
 * on the area-averaged working image, with sigma measured in grid pixels.
 */
#include "context.h"
#include "hashes/hashes.h"
#include "image/image.h"
#include "safety.h"

#include "detmath.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

float ph_get_pixel_bilinear(const uint8_t *img, int w, int h, float x, float y) {
    if (x < 0.0f || x > (float)(w - 1) || y < 0.0f || y > (float)(h - 1)) {
        return -1.0f;
    }

    int x1 = (int)x;
    int y1 = (int)y;
    int x2 = x1 + 1 < w ? x1 + 1 : x1;
    int y2 = y1 + 1 < h ? y1 + 1 : y1;

    float dx = x - (float)x1;
    float dy = y - (float)y1;

    float p1 = (float)img[y1 * w + x1];
    float p2 = (float)img[y1 * w + x2];
    float p3 = (float)img[y2 * w + x1];
    float p4 = (float)img[y2 * w + x2];

    return p1 * (1.0f - dx) * (1.0f - dy) + p2 * dx * (1.0f - dy) + p3 * (1.0f - dx) * dy +
           p4 * dx * dy;
}

double ph_projection_variance(const uint8_t *img, int w, int h, double cx, double cy,
                              double max_radius, float cos_t, float sin_t, int samples) {
    double sum = 0.0;
    double sum_sq = 0.0;
    int count = 0;

    float f_cx = (float)cx;
    float f_cy = (float)cy;
    /* Symmetric endpoints, including both outer pixel centres. Clamp the
     * half-chord against roundoff at the intersected edge. */
    float dx = fminf(f_cx, (float)max_radius * fabsf(cos_t));
    float dy = fminf(f_cy, (float)max_radius * fabsf(sin_t));
    if (cos_t < 0) {
        dx = -dx;
    }
    if (sin_t < 0) {
        dy = -dy;
    }
    for (int r = 0; r < samples; r++) {
        float t = (float)(2 * r - samples + 1) / (float)(samples - 1);
        float px = f_cx + t * dx;
        float py = f_cy + t * dy;
        float val = ph_get_pixel_bilinear(img, w, h, px, py);
        if (val >= 0.0f) {
            /* Squared in double: a float square of a value near 255 carries a rounding
             * error of about 4e-3 grey levels squared, which survives the subtraction
             * below as a variance where the line has none. */
            sum += (double)val;
            sum_sq += (double)val * (double)val;
            count++;
        }
    }

    if (count > 0) {
        double mean = sum / (double)count;
        double var = (sum_sq / (double)count) - (mean * mean);
        if (var < 0) {
            var = 0;
        }
        return var;
    }
    return 0.0;
}

/* DCT-II, orthonormally scaled, first `coeffs` coefficients only:
 *
 *   X[k] = c(k) * sum_{n=0}^{N-1} x[n] * cos(pi * (2n + 1) * k / (2N))
 *   c(0) = 1/sqrt(N), c(k>0) = sqrt(2/N)
 *
 * Computed straight from the definition rather than through a fast transform: the
 * partial output (40 of 180 coefficients) is what the algorithm wants, N is small, and
 * the projection sampling above it costs several times more. */
ph_error_t ph_dct1d_partial(const double *in, int n, int coeffs, double *out) {
    if (!in || !out || n < 1 || coeffs < 1 || coeffs > n) {
        return PH_ERR_INVALID_ARGUMENT;
    }

    const double c0 = 1.0 / sqrt((double)n);
    const double ck = sqrt(2.0 / (double)n);

    for (int k = 0; k < coeffs; k++) {
        double sum = 0.0;
        for (int i = 0; i < n; i++) {
            sum += in[i] * ph_cospi((int64_t)(2 * i + 1) * k, 2 * (int64_t)n);
        }
        out[k] = sum * (k == 0 ? c0 : ck);
    }
    return PH_SUCCESS;
}

/* Round the long side to the nearest pixel. The product fits in int
 * because PH_MAX_IMAGE_DIMENSION is one million. */
void ph_radial_size(int *w, int *h) {
    int *shorter = *w < *h ? w : h;
    int *longer = *w < *h ? h : w;
    if (*shorter > PH_RADIAL_SHORT_SIDE) {
        *longer = (*longer * PH_RADIAL_SHORT_SIDE + *shorter / 2) / *shorter;
        *shorter = PH_RADIAL_SHORT_SIDE;
    }
}

/* Match the longer side, subject to the same work bound as explicit grids. */
int ph_radial_samples(int w, int h) {
    int n = w > h ? w : h;
    if (n < PH_RADIAL_MIN_SAMPLES) {
        return PH_RADIAL_MIN_SAMPLES;
    }
    return n > PH_RADIAL_MAX_SAMPLES ? PH_RADIAL_MAX_SAMPLES : n;
}

/* Distance from the centre to the first edge hit by this ray. */
double ph_radial_radius(int w, int h, float c, float sn) {
    if (w < 2 || h < 2) {
        return 0;
    }
    double x = (w - 1) * 0.5, y = (h - 1) * 0.5;
    return x * fabs((double)sn) < y * fabs((double)c) ? x / fabs((double)c) : y / fabs((double)sn);
}

uint8_t *ph_radial_prepare(ph_context_t *ctx, int w, int h) {
    size_t n = ph_size(w) * ph_size(h);
    if (n > SIZE_MAX / sizeof(float)) {
        return NULL;
    }
    uint8_t *scaled = NULL;
    uint8_t *gray = ph_get_gray(ctx);
    if (!gray) {
        return NULL;
    }
    if (w != ctx->image.width || h != ctx->image.height) {
        scaled = malloc(n);
        if (!scaled || !ph_area_downscale(ctx, w, h, scaled)) {
            free(scaled);
            return NULL;
        }
        gray = scaled;
    }
    uint8_t *blurred = malloc(n);
    float *scratch = malloc(n * sizeof(float));
    if (blurred && scratch) {
        ph_gaussian_blur_sigma(gray, w, h, ctx->config.radial_sigma, scratch, blurred);
        ph_apply_gamma(ctx, blurred, w, h);
    } else {
        free(blurred);
        blurred = NULL;
    }
    free(scratch);
    free(scaled);
    return blurred;
}

static int standardize(double *projection_variances, int projections) {
    double sum_v = 0.0, sum_v_sq = 0.0;
    for (int i = 0; i < projections; i++) {
        sum_v += projection_variances[i];
        sum_v_sq += projection_variances[i] * projection_variances[i];
    }
    double mean_v = sum_v / (double)projections;
    double spread_sq = sum_v_sq / (double)projections - mean_v * mean_v;
    if (mean_v <= PH_RADIAL_MIN_MEAN_VARIANCE ||
        spread_sq <= PH_RADIAL_MIN_RELATIVE_SPREAD * mean_v * mean_v) {
        return 0;
    }
    double spread = sqrt(spread_sq);
    for (int i = 0; i < projections; i++) {
        projection_variances[i] = (projection_variances[i] - mean_v) / spread;
    }

    return 1;
}

static void quantize(const double *coefficients, int count, uint8_t *out) {
    double min_c = coefficients[0];
    double max_c = coefficients[0];
    for (int k = 1; k < count; k++) {
        if (coefficients[k] < min_c) {
            min_c = coefficients[k];
        }
        if (coefficients[k] > max_c) {
            max_c = coefficients[k];
        }
    }

    double span = max_c - min_c;
    if (span <= 0.0) {
        /* A constant vector has no range to map onto the byte scale. */
        memset(out, 0, ph_size(count));
        return;
    }
    for (int k = 0; k < count; k++) {
        double q = coefficients[k] >= max_c ? 255.0 : 255.0 * (coefficients[k] - min_c) / span;
        out[k] = (uint8_t)(q < 0.0 ? 0.0 : q > 255.0 ? 255.0 : q);
    }
}

PH_API ph_error_t ph_compute_radial_profile(ph_context_t *ctx, ph_radial_profile_t *out_profile) {
    ph_clear_last_error(ctx);
    if (!ctx || !out_profile) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "output must not be NULL");
    }
    if (!ctx->image.is_loaded) {
        return ph_fail(ctx, PH_ERR_EMPTY_IMAGE, __func__, "load an image first");
    }
    /* The working image is Radial's, and so is the revision. */
    ph_radial_profile_t profile = {.revision = ph_algorithm_revision(PH_ALGO_RADIAL)};
    int w = ctx->image.width, h = ctx->image.height;
    ph_radial_size(&w, &h);
    int diameter = w < h ? w : h;
    if (diameter < 2) {
        *out_profile = profile;
        return PH_SUCCESS;
    }
    uint8_t *blurred = ph_radial_prepare(ctx, w, h);
    if (!blurred) {
        return ph_fail(ctx, PH_ERR_ALLOCATION_FAILED, __func__, "cannot allocate hash workspace");
    }

    /* A fixed radius keeps each diameter inside the image at every rotation. */
    enum {
        angles = sizeof(profile.data),
    };

    double values[angles];
    for (int i = 0; i < angles; i++) {
        values[i] = ph_projection_variance(blurred, w, h, (w - 1) * 0.5, (h - 1) * 0.5,
                                           (diameter - 1) * 0.5, (float)ph_cospi(i, angles),
                                           (float)ph_sinpi(i, angles), diameter);
    }
    free(blurred);
    if (standardize(values, angles)) {
        quantize(values, angles, profile.data);
    }
    *out_profile = profile;
    return PH_SUCCESS;
}

PH_API ph_error_t ph_compute_radial_hash(ph_context_t *ctx, ph_digest_t *out_digest) {
    ph_clear_last_error(ctx);
    if (!ctx || !out_digest) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "output must not be NULL");
    }
    if (!ctx->image.is_loaded) {
        return ph_fail(ctx, PH_ERR_EMPTY_IMAGE, __func__, "load an image first");
    }

    int projections = ctx->config.radial_projections;
    int samples = ctx->config.radial_samples;
    /* Fewer angles than coefficients is not a coarser hash, it is no hash: a DCT of an
     * n-element vector has n coefficients. The setter rejects it; refuse here too rather
     * than hand back a digest quietly shorter than the caller configured. */
    if (projections < PH_RADIAL_COEFFS ||
        (samples != PH_RADIAL_AUTO_SAMPLES && samples < PH_RADIAL_MIN_SAMPLES)) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "invalid hash configuration");
    }
    const size_t n_projections = ph_size(projections);

    /* projections * sizeof(double) does not overflow size_t on a 64-bit target, but it
     * does on a 32-bit one. ph_context_set_radial_params() caps projections
     * at PH_RADIAL_MAX_PROJECTIONS, so this cannot trigger through the public API either;
     * kept as defence in depth. Refuse rather than wrap. */
    /* LCOV_EXCL_START -- excluded from coverage: unreachable through the public API (above). */
    if (n_projections > SIZE_MAX / sizeof(double)) {
        return ph_fail(ctx, PH_ERR_ALLOCATION_FAILED, __func__, "cannot allocate hash workspace");
    }
    /* LCOV_EXCL_STOP */

    int w = ctx->image.width, h = ctx->image.height;
    ph_radial_size(&w, &h);
    if (w < 2 || h < 2) {
        ph_digest_begin(out_digest, ctx, PH_ALGO_RADIAL);
        return PH_SUCCESS;
    }
    if (samples == PH_RADIAL_AUTO_SAMPLES) {
        samples = ph_radial_samples(w, h);
    }
    uint8_t *blurred = ph_radial_prepare(ctx, w, h);
    if (!blurred) {
        return ph_fail(ctx, PH_ERR_ALLOCATION_FAILED, __func__, "cannot allocate hash workspace");
    }

    ph_arena_mark_t arena_mark = ph_arena_mark(ctx);
    uint8_t *block = ph_get_scratchpad(ctx, n_projections * sizeof(double));
    if (!block) {
        free(blurred);
        return ph_fail(ctx, PH_ERR_ALLOCATION_FAILED, __func__, "cannot allocate hash workspace");
    }
    double *projection_variances = ph_arena_at(block, 0);

    for (int i = 0; i < projections; i++) {
        float cos_t = (float)ph_cospi(i, projections);
        float sin_t = (float)ph_sinpi(i, projections);

        projection_variances[i] =
            ph_projection_variance(blurred, w, h, (w - 1) * 0.5, (h - 1) * 0.5,
                                   ph_radial_radius(w, h, cos_t, sin_t), cos_t, sin_t, samples);
    }

    /* Standardise the vector to zero mean and unit variance before transforming it, as
     * pHash's ph_feature_vector() does. This is not cosmetic:
     *
     *   - it removes the overall level of the variances, which is a property of the
     *     image's contrast rather than of its radial structure, so the digest survives a
     *     contrast change;
     *   - it forces DCT coefficient 0 to zero. Without it that coefficient is the sum of
     *     the variances, always the largest of the 40 and therefore always quantised to
     *     255 -- a byte carrying no information, which also pins the top of the
     *     quantisation range and squeezes every other coefficient into what is left, and
     *     which correlates every pair of digests towards each other under the comparison
     *     the source uses.
     *
     * A vector with no spread worth the name -- a flat image, or one radially symmetric
     * enough that every angle sees nearly the same variance -- has nothing to standardise
     * and nothing for this descriptor to say. It yields an all-zero digest, as pHash does,
     * and ph_radial_similarity() refuses to score it. The two bounds are measured next to
     * PH_RADIAL_MIN_RELATIVE_SPREAD. */
    if (!standardize(projection_variances, projections)) {
        ph_arena_release(ctx, arena_mark);
        free(blurred);
        ph_digest_begin(out_digest, ctx, PH_ALGO_RADIAL);
        return PH_SUCCESS;
    }
    /* The transform, and the whole point of it: it decorrelates neighbouring angles and
     * compresses 180 numbers into the 40 that carry the shape of the profile. */
    double coefficients[PH_RADIAL_COEFFS];
    ph_error_t err =
        ph_dct1d_partial(projection_variances, projections, PH_RADIAL_COEFFS, coefficients);

    ph_arena_release(ctx, arena_mark);
    free(blurred);

    if (err != PH_SUCCESS) {
        return ph_fail(ctx, err, __func__, "DCT failed");
    }

    /* Quantised DCT coefficients, PH_RADIAL_COEFFS of them whatever the angle count:
     * compare with ph_radial_similarity(). Nothing past this point can fail, so the
     * caller's digest is written only on success. */
    ph_digest_begin(out_digest, ctx, PH_ALGO_RADIAL);

    quantize(coefficients, PH_RADIAL_COEFFS, out_digest->data);
    return PH_SUCCESS;
}
