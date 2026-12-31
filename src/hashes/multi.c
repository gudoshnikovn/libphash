#include "context.h"
#include "hashes/hashes.h"

#include <string.h>

PH_API ph_error_t ph_compute_multi(ph_context_t *ctx, uint32_t flags, uint64_t out[]) {
    if (!ctx || !out || flags == 0 || (flags & ~(uint32_t)PH_HASH_FLAGS_ALL)) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__,
                       "expected output and nonzero supported hash flags");
    }
    if (!ctx->image.is_loaded) {
        return ph_fail(ctx, PH_ERR_EMPTY_IMAGE, __func__, "load an image first");
    }

    int idx = 0;
    ph_error_t err;

    if (flags & PH_HASH_AHASH) {
        if ((err = ph_compute_ahash(ctx, &out[idx])) != PH_SUCCESS) {
            return err;
        }
        idx++;
    }
    if (flags & PH_HASH_DHASH) {
        if ((err = ph_compute_dhash(ctx, &out[idx])) != PH_SUCCESS) {
            return err;
        }
        idx++;
    }
    if (flags & PH_HASH_PHASH) {
        if ((err = ph_compute_phash(ctx, &out[idx])) != PH_SUCCESS) {
            return err;
        }
        idx++;
    }
    if (flags & PH_HASH_WHASH) {
        if ((err = ph_compute_whash(ctx, &out[idx])) != PH_SUCCESS) {
            return err;
        }
        idx++;
    }

    return PH_SUCCESS;
}

PH_API ph_error_t ph_compute_digests(ph_context_t *ctx, const ph_algorithm_t *algorithms,
                                     size_t count, ph_digest_t *digests, ph_error_t *statuses) {
    ph_clear_last_error(ctx);
    if (!ctx || !algorithms || !count || !digests || !statuses ||
        count > SIZE_MAX / sizeof(*digests)) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__,
                       "expected nonempty input and output arrays");
    }
    if (!ph_is_loaded(ctx)) {
        return ph_fail(ctx, PH_ERR_EMPTY_IMAGE, __func__, "no image loaded");
    }
    for (size_t i = 0; i < count; i++) {
        statuses[i] = ph_compute_digest(ctx, algorithms[i], &digests[i]);
        if (statuses[i] != PH_SUCCESS) {
            memset(&digests[i], 0, sizeof(*digests));
        }
    }
    ph_clear_last_error(ctx);
    return PH_SUCCESS;
}
