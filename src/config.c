#include "context.h"
#include "hashes/hashes.h"
#include "image/image.h"
#include "safety.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* Every ph_context_set_* below returns ph_error_t. Contract, uniform across all of
 * them: valid input -> PH_SUCCESS; invalid input -> PH_ERR_INVALID_ARGUMENT with the
 * configuration left exactly as it was. No partial application, no clamping and no
 * silent fallback to defaults -- a caller that cannot see its argument was refused ends
 * up hashing with a configuration it did not ask for, and an out-of-range parameter
 * would reach the hash computation and touch memory never sized for it.
 *
 * Deliberately NOT marked PH_NODISCARD, unlike the ph_compute_ and ph_load_ family. These
 * setters are routinely called for their effect in sequences where the arguments are
 * compile-time constants known to be valid (see ph_create() below, the benchmark harness
 * and most tests); requiring every such call site to consume the result would produce a
 * large number of warnings that carry no information. Callers passing runtime values are
 * expected to check the return; callers passing literals are not forced to. */
static ph_error_t set_gamma(ph_context_t *ctx, ph_config_t *config, float gamma) {
    /* isfinite() has to come first: every comparison against NaN is false, so
     * `gamma <= PH_GAMMA_EPSILON` alone would accept NAN (and INFINITY, which is above
     * the epsilon). The bounds keep the exponent applied to a pixel meaningful (gamma
     * is applied per image, normalised by the buffer's own maximum; see ph_apply_gamma()
     * in src/image/color.c). The upper bound keeps it inside a range symmetric about
     * 1.0; see PH_GAMMA_MAX. */
    if (!isfinite(gamma) || gamma <= PH_GAMMA_EPSILON || gamma > PH_GAMMA_MAX) {
        snprintf(ctx->diagnostics->message, sizeof(ctx->diagnostics->message),
                 "gamma=%g, expected (%g, %g]", (double)gamma, (double)PH_GAMMA_MIN_EXCLUSIVE,
                 (double)PH_GAMMA_MAX);
        return PH_ERR_INVALID_ARGUMENT;
    }

    config->gamma = gamma;
    return PH_SUCCESS;
}

PH_API ph_error_t ph_context_set_gamma(ph_context_t *ctx, float gamma) {
    if (!ctx) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    ph_clear_last_error(ctx);
    return set_gamma(ctx, &ctx->config, gamma);
}

PH_API void ph_context_get_dimensions(const ph_context_t *ctx, int *width, int *height,
                                      int *channels) {
    if (!ctx) {
        return;
    }
    if (width) {
        *width = ctx->image.width;
    }
    if (height) {
        *height = ctx->image.height;
    }
    if (channels) {
        *channels = ctx->image.channels;
    }
}

PH_API int ph_is_loaded(const ph_context_t *ctx) { return (ctx && ctx->image.raw_rgb) ? 1 : 0; }

PH_API ph_error_t ph_context_get_gray_weights(const ph_context_t *ctx, int *r, int *g, int *b) {
    ph_clear_last_error(ctx);
    if (!ctx || !r || !g || !b) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "output pointers must not be NULL");
    }
    *r = ctx->config.gray_r;
    *g = ctx->config.gray_g;
    *b = ctx->config.gray_b;
    return PH_SUCCESS;
}

static ph_error_t set_gray_weights(ph_context_t *ctx, ph_config_t *config, int r, int g, int b) {
    /* A negative weight is not a "dark" channel, it is a channel that subtracts
     * luminance -- the grayscale shift assumes non-negative weights summing to
     * PH_GRAY_WEIGHT_SCALE and would produce out-of-range intermediate values. Rejected rather than
     * interpreted. The sum is accumulated in long long because three int weights can
     * overflow int even when each of them is individually valid. */
    if (r < 0 || g < 0 || b < 0) {
        snprintf(ctx->diagnostics->message, sizeof(ctx->diagnostics->message),
                 "gray_weights=(%d, %d, %d), expected nonnegative weights with sum 1..%lld", r, g,
                 b, PH_GRAY_WEIGHT_MAX_SUM);
        return PH_ERR_INVALID_ARGUMENT;
    }

    long long sum = (long long)r + g + b; /* three ints can overflow an int */
    /* sum == 0 is an error, not a silent reset to the BT.601 defaults: "0, 0, 0" must not
     * install a configuration the caller never asked for. */
    if (sum <= 0 || sum > PH_GRAY_WEIGHT_MAX_SUM) {
        snprintf(ctx->diagnostics->message, sizeof(ctx->diagnostics->message),
                 "gray_weights=(%d, %d, %d), expected nonnegative weights with sum 1..%lld", r, g,
                 b, PH_GRAY_WEIGHT_MAX_SUM);
        return PH_ERR_INVALID_ARGUMENT;
    }

    /* Each share is at most PH_GRAY_WEIGHT_SCALE: an int. */
    config->gray_r = (int)(((long long)r * PH_GRAY_WEIGHT_SCALE) / sum);
    config->gray_g = (int)(((long long)g * PH_GRAY_WEIGHT_SCALE) / sum);
    config->gray_b = PH_GRAY_WEIGHT_SCALE - config->gray_r - config->gray_g;

    return PH_SUCCESS;
}

PH_API ph_error_t ph_context_set_gray_weights(ph_context_t *ctx, int r, int g, int b) {
    if (!ctx) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    ph_clear_last_error(ctx);
    if (set_gray_weights(ctx, &ctx->config, r, g, b)) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    ph_drop_gray_cache(ctx);
    return PH_SUCCESS;
}

static ph_error_t set_phash_params(ph_context_t *ctx, ph_config_t *config, int dct_size,
                                   int reduction_size) {
    /* Upper bounds are hard limits of the pHash implementation:
     * dct_size <= PH_DCT_MAX_SIZE and reduction_size <= PH_DCT_MAX_REDUCTION_SIZE
     * (the hash must fit into 64 bits). Out-of-range input is rejected without
     * touching the configuration; it is never clamped.
     * Lower bound on reduction_size is PH_DCT_MIN_REDUCTION_SIZE: below it most unrelated
     * images share a hash (measurement next to the constant). */
    if (dct_size < PH_PHASH_DCT_SIZE_MIN || dct_size > PH_DCT_MAX_SIZE) {
        snprintf(ctx->diagnostics->message, sizeof(ctx->diagnostics->message),
                 "phash_dct_size=%d, expected %d..%d", dct_size, PH_PHASH_DCT_SIZE_MIN,
                 PH_PHASH_DCT_SIZE_MAX);
        return PH_ERR_INVALID_ARGUMENT;
    }
    if (reduction_size < PH_DCT_MIN_REDUCTION_SIZE || reduction_size > PH_DCT_MAX_REDUCTION_SIZE ||
        reduction_size > dct_size) {
        snprintf(ctx->diagnostics->message, sizeof(ctx->diagnostics->message),
                 "phash_reduction_size=%d, expected %d..%d and <= dct_size (%d)", reduction_size,
                 PH_DCT_MIN_REDUCTION_SIZE, PH_DCT_MAX_REDUCTION_SIZE, dct_size);
        return PH_ERR_INVALID_ARGUMENT;
    }
    config->phash_dct_size = dct_size;
    config->phash_reduction_size = reduction_size;
    return PH_SUCCESS;
}

PH_API ph_error_t ph_context_set_phash_params(ph_context_t *ctx, int dct_size, int reduction_size) {
    if (!ctx) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    ph_clear_last_error(ctx);
    return set_phash_params(ctx, &ctx->config, dct_size, reduction_size);
}

static ph_error_t set_radial_params(ph_context_t *ctx, ph_config_t *config, int projections,
                                    int samples, float sigma) {
    /* projections: the number of angles. At least PH_RADIAL_COEFFS of them, because the
     * hash is that many DCT coefficients of the vector they form.
     * samples: at least PH_RADIAL_MIN_SAMPLES, because a single sample per projection has
     * zero variance by definition and yields the all-zero digest for every image.
     * Both are capped where the digest has converged, so that one call costs tens of
     * milliseconds at most.
     * sigma: the Gaussian blur applied before the projections are taken. Must be
     * finite and strictly positive -- ph_gaussian_blur_sigma() leaves its output
     * unwritten otherwise -- and at most PH_RADIAL_MAX_SIGMA, above which its kernel
     * radius would be silently narrower than requested.
     * Derivations are next to PH_RADIAL_MIN_PROJECTIONS / PH_RADIAL_MAX_PROJECTIONS /
     * PH_RADIAL_MIN_SAMPLES / PH_RADIAL_MAX_SAMPLES / PH_RADIAL_MAX_SIGMA. */
    if (projections < PH_RADIAL_MIN_PROJECTIONS || projections > PH_RADIAL_MAX_PROJECTIONS) {
        snprintf(ctx->diagnostics->message, sizeof(ctx->diagnostics->message),
                 "radial_projections=%d, expected %d..%d", projections, PH_RADIAL_MIN_PROJECTIONS,
                 PH_RADIAL_MAX_PROJECTIONS);
        return PH_ERR_INVALID_ARGUMENT;
    }
    if ((samples != PH_RADIAL_AUTO_SAMPLES && samples < PH_RADIAL_MIN_SAMPLES) ||
        samples > PH_RADIAL_MAX_SAMPLES) {
        snprintf(ctx->diagnostics->message, sizeof(ctx->diagnostics->message),
                 "radial_samples=%d, expected %d..%d", samples, PH_RADIAL_MIN_SAMPLES,
                 PH_RADIAL_MAX_SAMPLES);
        return PH_ERR_INVALID_ARGUMENT;
    }
    if (!isfinite(sigma) || !(sigma > PH_RADIAL_SIGMA_MIN_EXCLUSIVE) ||
        sigma > PH_RADIAL_MAX_SIGMA) {
        snprintf(ctx->diagnostics->message, sizeof(ctx->diagnostics->message),
                 "radial_sigma=%g, expected (0, %g]", (double)sigma, (double)PH_RADIAL_MAX_SIGMA);
        return PH_ERR_INVALID_ARGUMENT;
    }
    config->radial_projections = projections;
    config->radial_samples = samples;
    config->radial_sigma = sigma;
    return PH_SUCCESS;
}

PH_API ph_error_t ph_context_set_radial_params(ph_context_t *ctx, int projections, int samples,
                                               float sigma) {
    if (!ctx) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    ph_clear_last_error(ctx);
    if (samples == PH_RADIAL_AUTO_SAMPLES) {
        snprintf(ctx->diagnostics->message, sizeof(ctx->diagnostics->message),
                 "radial_samples=%d, expected %d..%d", samples, PH_RADIAL_MIN_SAMPLES,
                 PH_RADIAL_MAX_SAMPLES);
        return PH_ERR_INVALID_ARGUMENT;
    }
    return set_radial_params(ctx, &ctx->config, projections, samples, sigma);
}

static ph_error_t set_mhash_params(ph_context_t *ctx, ph_config_t *config, float alpha, float level,
                                   int size) {
    /* alpha and level are pHash's own two parameters and set the kernel's scale through
     * sigma = 4 * alpha^level; the kernel is 2*sigma+1 on a side and must stay inside the
     * fixed buffer, which is what caps them. size is the preset the image is normalised
     * to, at least two pixels per block of the 31x31 grid and at most 4096 -- above that
     * the correlation stops being worth its cost long before it stops being meaningful.
     * Rejected values leave the configuration untouched, as everywhere else. */
    if (!(alpha > PH_MHASH_ALPHA_MIN_EXCLUSIVE) || !isfinite(alpha)) {
        snprintf(ctx->diagnostics->message, sizeof(ctx->diagnostics->message),
                 "mhash_alpha=%g, expected finite and > 1", (double)alpha);
        return PH_ERR_INVALID_ARGUMENT;
    }
    if (!(level >= PH_MHASH_LEVEL_MIN) || !isfinite(level)) {
        snprintf(ctx->diagnostics->message, sizeof(ctx->diagnostics->message),
                 "mhash_level=%g, expected finite and >= 0", (double)level);
        return PH_ERR_INVALID_ARGUMENT;
    }
    if (size < PH_MH_MIN_IMAGE_SIZE || size > PH_MH_MAX_IMAGE_SIZE) {
        snprintf(ctx->diagnostics->message, sizeof(ctx->diagnostics->message),
                 "mhash_size=%d, expected %d..%d", size, PH_MH_MIN_IMAGE_SIZE,
                 PH_MH_MAX_IMAGE_SIZE);
        return PH_ERR_INVALID_ARGUMENT;
    }

    double sigma = 4.0 * pow((double)alpha, (double)level);
    if (!(sigma >= 1.0) || 2.0 * sigma + 1.0 > PH_MH_MAX_KERNEL_SIDE) {
        snprintf(ctx->diagnostics->message, sizeof(ctx->diagnostics->message),
                 "mhash_alpha=%g, mhash_level=%g, expected kernel side <= %d", (double)alpha,
                 (double)level, PH_MH_MAX_KERNEL_SIDE);
        return PH_ERR_INVALID_ARGUMENT;
    }

    config->mhash_alpha = alpha;
    config->mhash_level = level;
    config->mhash_size = size;
    return PH_SUCCESS;
}

PH_API ph_error_t ph_context_set_mhash_params(ph_context_t *ctx, float alpha, float level,
                                              int size) {
    if (!ctx) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    ph_clear_last_error(ctx);
    return set_mhash_params(ctx, &ctx->config, alpha, level, size);
}

static ph_error_t set_block_params(ph_context_t *ctx, ph_config_t *config, int block_size) {
    /* block_size^2 bits have to fit into a ph_digest_t; see PH_BLOCK_MAX_SIZE. Lower bound
     * is PH_BLOCK_MIN_SIZE, not 1: a single block's mean equals itself, the median-of-one
     * always compares >= true, and the digest is the fixed 0x01 for every image. */
    if (block_size < PH_BLOCK_MIN_SIZE || block_size > PH_BLOCK_MAX_SIZE) {
        snprintf(ctx->diagnostics->message, sizeof(ctx->diagnostics->message),
                 "block_size=%d, expected %d..%d", block_size, PH_BLOCK_MIN_SIZE,
                 PH_BLOCK_MAX_SIZE);
        return PH_ERR_INVALID_ARGUMENT;
    }
    config->block_size = block_size;
    return PH_SUCCESS;
}

PH_API ph_error_t ph_context_set_block_params(ph_context_t *ctx, int block_size) {
    if (!ctx) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    ph_clear_last_error(ctx);
    return set_block_params(ctx, &ctx->config, block_size);
}

static void set_load_grayscale(ph_config_t *config, int enable) {
    /* A boolean flag: any int is a valid argument, normalized to 0/1. There is nothing to
     * reject, so this never fails for a non-NULL context. */
    config->load_grayscale = enable ? 1 : 0;
}

PH_API ph_error_t ph_context_set_load_grayscale(ph_context_t *ctx, int enable) {
    if (!ctx) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    ph_clear_last_error(ctx);
    set_load_grayscale(&ctx->config, enable);
    return PH_SUCCESS;
}

static void set_auto_orient(ph_config_t *config, int enable) {
    config->auto_orient = enable ? 1 : 0;
}

PH_API ph_error_t ph_context_set_auto_orient(ph_context_t *ctx, int enable) {
    if (!ctx) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    ph_clear_last_error(ctx);
    set_auto_orient(&ctx->config, enable);
    return PH_SUCCESS;
}

static ph_error_t set_alpha_mode(ph_context_t *ctx, ph_config_t *config, ph_alpha_mode_t mode) {
    /* Only the declared enumerators, for the reason given in ph_context_set_whash_mode(). */
    if (mode != PH_ALPHA_BLEND_GREY && mode != PH_ALPHA_BLEND_WHITE &&
        mode != PH_ALPHA_BLEND_BLACK && mode != PH_ALPHA_IGNORE) {
        snprintf(ctx->diagnostics->message, sizeof(ctx->diagnostics->message),
                 "alpha_mode=%d, expected 0..3", (int)mode);
        return PH_ERR_INVALID_ARGUMENT;
    }
    config->alpha_mode = mode;
    return PH_SUCCESS;
}

PH_API ph_error_t ph_context_set_alpha_mode(ph_context_t *ctx, ph_alpha_mode_t mode) {
    if (!ctx) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    ph_clear_last_error(ctx);
    return set_alpha_mode(ctx, &ctx->config, mode);
}

static ph_error_t set_whash_mode(ph_context_t *ctx, ph_config_t *config, ph_whash_mode_t mode) {
    /* An enum argument is not a guarantee: in C any int value can be passed through an
     * enum parameter, and FFI callers routinely do. Only the declared enumerators are
     * accepted -- ph_compute_whash() dispatches on this field, so an unknown value would
     * silently pick whichever branch the comparison happened to take. */
    if (mode != PH_WHASH_FAST && mode != PH_WHASH_FULL) {
        snprintf(ctx->diagnostics->message, sizeof(ctx->diagnostics->message),
                 "whash_mode=%d, expected 0 or 1", (int)mode);
        return PH_ERR_INVALID_ARGUMENT;
    }
    config->whash_mode = mode;
    return PH_SUCCESS;
}

PH_API ph_error_t ph_context_set_whash_mode(ph_context_t *ctx, ph_whash_mode_t mode) {
    if (!ctx) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    ph_clear_last_error(ctx);
    return set_whash_mode(ctx, &ctx->config, mode);
}

static void set_whash_remove_max_haar_ll(ph_config_t *config, int enable) {
    config->whash_remove_max_haar_ll = enable ? 1 : 0;
}

PH_API ph_error_t ph_context_set_whash_remove_max_haar_ll(ph_context_t *ctx, int enable) {
    if (!ctx) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    ph_clear_last_error(ctx);
    set_whash_remove_max_haar_ll(&ctx->config, enable);
    return PH_SUCCESS;
}

static void set_max_pixels(ph_config_t *config, uint64_t max_pixels) {
    /* Every uint64_t is a valid request, 0 included ("no limit of my own"). No upper
     * bound is enforced here on purpose: the implementation ceiling
     * PH_MAX_SUPPORTED_PIXELS is applied where the limit is used, by
     * ph_exceeds_pixel_limit(), so a caller can ask for more than the library
     * supports and simply gets PH_ERR_IMAGE_TOO_LARGE at load time. Rejecting it here
     * would duplicate that policy in two places. */
    config->max_pixels = max_pixels;
}

PH_API ph_error_t ph_context_set_max_pixels(ph_context_t *ctx, uint64_t max_pixels) {
    if (!ctx) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    ph_clear_last_error(ctx);
    set_max_pixels(&ctx->config, max_pixels);
    return PH_SUCCESS;
}

static ph_error_t set_decode_scale(ph_context_t *ctx, ph_config_t *config,
                                   ph_decode_scale_t scale) {
    /* Same rule as ph_context_set_whash_mode(): an enum parameter is not a guarantee in
     * C, and this value is dispatched on directly by the JPEG backend. */
    if (scale != PH_DECODE_SCALE_FULL && scale != PH_DECODE_SCALE_HALF &&
        scale != PH_DECODE_SCALE_QUARTER && scale != PH_DECODE_SCALE_EIGHTH) {
        snprintf(ctx->diagnostics->message, sizeof(ctx->diagnostics->message),
                 "decode_scale=%d, expected 0..3", (int)scale);
        return PH_ERR_INVALID_ARGUMENT;
    }
    config->decode_scale = scale;
    return PH_SUCCESS;
}

PH_API ph_error_t ph_context_set_decode_scale(ph_context_t *ctx, ph_decode_scale_t scale) {
    if (!ctx) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    ph_clear_last_error(ctx);
    return set_decode_scale(ctx, &ctx->config, scale);
}

/* The configuration of a freshly created context. Shared with ph_digest_info(), which
 * answers for "the defaults" without creating a context. */
PH_API ph_error_t ph_config_init(ph_config_t *config, size_t size) {
    if (!config || size < sizeof(*config)) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    memset(config, 0, sizeof(*config));
    config->struct_size = size;
    config->gray_r = PH_DEFAULT_GRAY_R;
    config->gray_g = PH_DEFAULT_GRAY_G;
    config->gray_b = PH_DEFAULT_GRAY_B;
    config->phash_dct_size = PH_DEFAULT_PHASH_DCT_SIZE;
    config->phash_reduction_size = PH_DEFAULT_PHASH_REDUCTION_SIZE;
    config->mhash_alpha = PH_DEFAULT_MHASH_ALPHA;
    config->mhash_level = PH_DEFAULT_MHASH_LEVEL;
    config->mhash_size = PH_DEFAULT_MHASH_SIZE;
    config->radial_projections = PH_DEFAULT_RADIAL_PROJECTIONS;
    config->radial_samples = PH_DEFAULT_RADIAL_SAMPLES;
    config->radial_sigma = PH_DEFAULT_RADIAL_SIGMA;
    config->block_size = PH_DEFAULT_BLOCK_SIZE;
    config->whash_mode = PH_DEFAULT_WHASH_MODE;
    config->whash_remove_max_haar_ll = PH_DEFAULT_WHASH_REMOVE_MAX_HAAR_LL;
    config->max_pixels = PH_DEFAULT_MAX_PIXELS;
    config->decode_scale = PH_DEFAULT_DECODE_SCALE;

    /* Optimization Default: disabled by default for compatibility with
     * ColorHash and custom weights. */
    config->load_grayscale = PH_DEFAULT_LOAD_GRAYSCALE;
    config->alpha_mode = PH_DEFAULT_ALPHA_MODE;
    /* Applying EXIF/WebP-metadata orientation defaults to on: an image hashed
     * "as the sensor stored it" instead of "as it displays" is a correctness
     * bug, not a neutral choice. See ph_context_set_auto_orient(). */
    config->auto_orient = PH_DEFAULT_AUTO_ORIENT;
    config->gamma = PH_DEFAULT_GAMMA;
    return PH_SUCCESS;
}

PH_API ph_error_t ph_context_get_config(const ph_context_t *ctx, ph_config_t *config) {
    ph_clear_last_error(ctx);
    if (!ctx || !config || config->struct_size < sizeof(*config)) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__,
                       "expected initialized output with sufficient struct_size");
    }
    size_t size = config->struct_size;
    *config = ctx->config;
    config->struct_size = size;
    return PH_SUCCESS;
}

PH_API ph_error_t ph_context_set_config(ph_context_t *ctx, const ph_config_t *config) {
    if (!ctx) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    ph_clear_last_error(ctx);
    if (!config) {
        ph_set_err_msg(ctx->diagnostics->message, sizeof(ctx->diagnostics->message),
                       "config must not be NULL");
        return PH_ERR_INVALID_ARGUMENT;
    }
    if (config->struct_size < sizeof(*config)) {
        snprintf(ctx->diagnostics->message, sizeof(ctx->diagnostics->message),
                 "struct_size=%zu, expected at least %zu", config->struct_size, sizeof(*config));
        return PH_ERR_INVALID_ARGUMENT;
    }

    /* Validate into a private copy before committing any change. */
    ph_config_t candidate = {0};
    if (set_gamma(ctx, &candidate, config->gamma) != PH_SUCCESS ||
        set_gray_weights(ctx, &candidate, config->gray_r, config->gray_g, config->gray_b) !=
            PH_SUCCESS ||
        set_phash_params(ctx, &candidate, config->phash_dct_size, config->phash_reduction_size) !=
            PH_SUCCESS ||
        set_radial_params(ctx, &candidate, config->radial_projections, config->radial_samples,
                          config->radial_sigma) != PH_SUCCESS ||
        set_mhash_params(ctx, &candidate, config->mhash_alpha, config->mhash_level,
                         config->mhash_size) != PH_SUCCESS ||
        set_block_params(ctx, &candidate, config->block_size) != PH_SUCCESS ||
        set_whash_mode(ctx, &candidate, config->whash_mode) != PH_SUCCESS ||
        set_decode_scale(ctx, &candidate, config->decode_scale) != PH_SUCCESS ||
        set_alpha_mode(ctx, &candidate, config->alpha_mode) != PH_SUCCESS) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    set_whash_remove_max_haar_ll(&candidate, config->whash_remove_max_haar_ll);
    set_max_pixels(&candidate, config->max_pixels);
    set_load_grayscale(&candidate, config->load_grayscale);
    set_auto_orient(&candidate, config->auto_orient);
    candidate.struct_size = sizeof(candidate);
    ph_drop_gray_cache(ctx);
    ctx->config = candidate;
    return PH_SUCCESS;
}

PH_API ph_error_t ph_context_get_gamma(const ph_context_t *ctx, float *gamma) {
    ph_clear_last_error(ctx);
    if (!ctx || !gamma) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "output pointers must not be NULL");
    }
    *gamma = ctx->config.gamma;
    return PH_SUCCESS;
}

PH_API ph_error_t ph_context_get_phash_params(const ph_context_t *ctx, int *phash_dct_size,
                                              int *phash_reduction_size) {
    ph_clear_last_error(ctx);
    if (!ctx || !phash_dct_size || !phash_reduction_size) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "output pointers must not be NULL");
    }
    *phash_dct_size = ctx->config.phash_dct_size;
    *phash_reduction_size = ctx->config.phash_reduction_size;
    return PH_SUCCESS;
}

PH_API ph_error_t ph_context_get_radial_params(const ph_context_t *ctx, int *radial_projections,
                                               int *radial_samples, float *radial_sigma) {
    ph_clear_last_error(ctx);
    if (!ctx || !radial_projections || !radial_samples || !radial_sigma) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "output pointers must not be NULL");
    }
    *radial_projections = ctx->config.radial_projections;
    *radial_samples = ctx->config.radial_samples;
    *radial_sigma = ctx->config.radial_sigma;
    return PH_SUCCESS;
}

PH_API ph_error_t ph_context_get_mhash_params(const ph_context_t *ctx, float *mhash_alpha,
                                              float *mhash_level, int *mhash_size) {
    ph_clear_last_error(ctx);
    if (!ctx || !mhash_alpha || !mhash_level || !mhash_size) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "output pointers must not be NULL");
    }
    *mhash_alpha = ctx->config.mhash_alpha;
    *mhash_level = ctx->config.mhash_level;
    *mhash_size = ctx->config.mhash_size;
    return PH_SUCCESS;
}

PH_API ph_error_t ph_context_get_block_params(const ph_context_t *ctx, int *block_size) {
    ph_clear_last_error(ctx);
    if (!ctx || !block_size) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "output pointers must not be NULL");
    }
    *block_size = ctx->config.block_size;
    return PH_SUCCESS;
}

PH_API ph_error_t ph_context_get_whash_mode(const ph_context_t *ctx, ph_whash_mode_t *whash_mode) {
    ph_clear_last_error(ctx);
    if (!ctx || !whash_mode) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "output pointers must not be NULL");
    }
    *whash_mode = ctx->config.whash_mode;
    return PH_SUCCESS;
}

PH_API ph_error_t ph_context_get_whash_remove_max_haar_ll(const ph_context_t *ctx,
                                                          int *whash_remove_max_haar_ll) {
    ph_clear_last_error(ctx);
    if (!ctx || !whash_remove_max_haar_ll) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "output pointers must not be NULL");
    }
    *whash_remove_max_haar_ll = ctx->config.whash_remove_max_haar_ll;
    return PH_SUCCESS;
}

PH_API ph_error_t ph_context_get_max_pixels(const ph_context_t *ctx, uint64_t *max_pixels) {
    ph_clear_last_error(ctx);
    if (!ctx || !max_pixels) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "output pointers must not be NULL");
    }
    *max_pixels = ctx->config.max_pixels;
    return PH_SUCCESS;
}

PH_API ph_error_t ph_context_get_decode_scale(const ph_context_t *ctx,
                                              ph_decode_scale_t *decode_scale) {
    ph_clear_last_error(ctx);
    if (!ctx || !decode_scale) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "output pointers must not be NULL");
    }
    *decode_scale = ctx->config.decode_scale;
    return PH_SUCCESS;
}

PH_API ph_error_t ph_context_get_load_grayscale(const ph_context_t *ctx, int *load_grayscale) {
    ph_clear_last_error(ctx);
    if (!ctx || !load_grayscale) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "output pointers must not be NULL");
    }
    *load_grayscale = ctx->config.load_grayscale;
    return PH_SUCCESS;
}

PH_API ph_error_t ph_context_get_alpha_mode(const ph_context_t *ctx, ph_alpha_mode_t *alpha_mode) {
    ph_clear_last_error(ctx);
    if (!ctx || !alpha_mode) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "output pointers must not be NULL");
    }
    *alpha_mode = ctx->config.alpha_mode;
    return PH_SUCCESS;
}

PH_API ph_error_t ph_context_get_auto_orient(const ph_context_t *ctx, int *auto_orient) {
    ph_clear_last_error(ctx);
    if (!ctx || !auto_orient) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "output pointers must not be NULL");
    }
    *auto_orient = ctx->config.auto_orient;
    return PH_SUCCESS;
}
