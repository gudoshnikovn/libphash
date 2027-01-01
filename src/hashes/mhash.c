/* mHash -- Marr-Hildreth hash.
 *
 * Two sources, and they cover different halves of it.
 *
 * The OPERATOR is the Laplacian of Gaussian of D. Marr and E. Hildreth, "Theory of edge
 * detection", Proc. R. Soc. Lond. B 207:187-217, 1980. The kernel built below is the
 * sampled Mexican hat: (2 - A) * exp(-A/2), A being the squared distance from the centre
 * in units of the scale.
 *
 * The HASH built on top of it has no paper. It is pHash's ph_mh_imagehash(), by Evan
 * Klinger and David Starkweather, and Zauner (Diplomarbeit, FH Hagenberg 2010, section
 * 3.2.2) says plainly that the construction "has not been proposed previously". So for the
 * construction pHash's implementation is the primary source, not a reference
 * implementation of something else, and the steps and constants below are taken from it as
 * facts about the algorithm: blur at sigma 1, resize to 512x512, equalise over 256 levels,
 * correlate with the LoG kernel at alpha = 2 and level = 1, normalise the response, sum it
 * over 16x16 blocks into a 31x31 grid, and emit nine bits per 3x3 window of that grid at
 * stride 4 -- 64 windows, 576 bits, 72 bytes.
 *
 * Values are NOT bit-identical to pHash's and are not meant to be. Matching them would
 * mean reproducing CImg's recursive Deriche blur, its cubic resize and its equaliser
 * exactly; that is a lot of fragile work for a comparison nothing here can check, since
 * there is no pHash build to check against. What is reproduced is the construction and
 * every parameter of it. Where this code differs in kind:
 *
 *   - the blur is a truncated separable Gaussian at sigma 1, not Deriche's recursive
 *     approximation of one;
 *   - the resize to 512x512 fuses the Gaussian with a Mitchell
 *     filter, where pHash asks CImg for cubic interpolation.
 *
 * Note what this is not, despite the name: Marr and Hildreth detect edges as the
 * ZERO-CROSSINGS of the filtered image, and neither pHash nor this code looks for one.
 * The response is block-summed and thresholded against a local mean. The operator is
 * theirs; the edge detector is not being implemented.

 *
 * Bit order: MSB first within each byte, windows in raster order (see the packing loop
 * below), as pHash's ph_mh_imagehash() packs them; neither paper specifies a byte layout.
 */
#include "context.h"
#include "hashes/hashes.h"
#include "image/image.h"
#include "safety.h"

#include "detmath.h"

#include <stdlib.h>
#include <string.h>

/* alpha^level, through the library's own exp and log so that every platform gets the same
 * kernel. Rounding to float absorbs their error: a power that is exact in float comes out
 * exact, where the double can land just below it and lose a sample to the truncation in
 * ph_mh_kernel_half(). Overflow gives infinity. */
static float mh_pow(float alpha, float level) {
    return (float)ph_exp((double)level * ph_log((double)alpha));
}

int ph_mh_kernel_half(float alpha, float level) {
    float half = 4.0f * mh_pow(alpha, level);
    /* Written so that NaN fails, and ahead of the conversion, which is undefined for a
     * value outside int. */
    if (!(half >= 1.0f && 2.0f * half + 1.0f <= PH_MH_MAX_KERNEL_SIDE)) {
        return 0;
    }
    return (int)half;
}

int ph_mh_kernel(float alpha, float level, float *out, int max_side) {
    /* sigma here is the kernel's half-width in samples, not the width of a Gaussian:
     * pHash names it that and computes it as an integer, which is what fixes the kernel
     * at 17x17 for the defaults. */
    int sigma = ph_mh_kernel_half(alpha, level);
    if (!out || sigma == 0) {
        return 0;
    }
    int side = 2 * sigma + 1;
    if (side > max_side) {
        return 0;
    }

    float scale = mh_pow(alpha, -level);
    for (int y = 0; y < side; y++) {
        for (int x = 0; x < side; x++) {
            float xpos = scale * (float)(x - sigma);
            float ypos = scale * (float)(y - sigma);
            float a = xpos * xpos + ypos * ypos;
            /* exp in double of the float exponent, rounded once to the float tap. */
            out[y * side + x] = (2.0f - a) * (float)ph_exp((double)(-a / 2.0f));
        }
    }
    return side;
}

/* Block sums of the Marr-Hildreth response, without ever materialising the response.
 *
 * The definition is: correlate the image with the kernel, then sum the response over each
 * 16x16 block. Written out, the sum over one block is
 *
 *     B(by,bx) = SUM_{ky,kx} K[ky][kx] * SUM_{(y,x) in block} I(y+ky-half, x+kx-half)
 *
 * -- the kernel tap comes out of the inner sum, because it does not depend on the pixel.
 * What is left inside is a 16x16 box over the edge-replicated image, which an integral
 * image answers in four lookups. That turns 496*496*289 multiply-adds into 31*31*289,
 * 256 times fewer.
 *
 * It is also exact where a direct evaluation is not: the inner sums are integers and
 * only 289 terms are accumulated, in double, where evaluating the near-zero-sum kernel per
 * pixel in float adds large products that almost entirely cancel. The definition
 * evaluated in double gives the same digest on every image of the site's two corpora; in
 * float it gives another on a flat image, whose windows hold nine equal sums and so tie
 * with their mean, and rounding breaks the ties (docs/theory/mhash.md has the counts).
 *
 * `scratch` must hold ph_mh_block_sums_scratch(n, half) bytes. Returns nothing; `out` is
 * PH_MH_GRID * PH_MH_GRID floats. */
size_t ph_mh_block_sums_scratch(int n, int half) {
    size_t pad_n = ph_size(n) + 2 * ph_size(half);
    return (pad_n + 1) * (pad_n + 1) * sizeof(int64_t) + pad_n * pad_n;
}

void ph_mh_block_sums(const uint8_t *img, int n, int block, const float *kernel, int side,
                      uint8_t *scratch, float *out) {
    const int half = side / 2;
    const int pad_n = n + 2 * half;
    /* Sizes and offsets in size_t; the signed values are kept only where an edge is
     * clamped, which needs them to go negative. */
    const size_t pad = ph_size(pad_n);
    const size_t istride = pad + 1;
    /* The int64_t array goes first: the scratchpad is suitably aligned, and putting the
     * byte buffer first would leave it aligned only when pad_n * pad_n happens to be a
     * multiple of eight. */
    int64_t *integral = ph_arena_at(scratch, 0);
    uint8_t *padded = scratch + istride * istride * sizeof(int64_t);

    for (int y = 0; y < pad_n; y++) {
        int sy = y - half;
        if (sy < 0) {
            sy = 0;
        }
        if (sy >= n) {
            sy = n - 1;
        }
        const uint8_t *srow = &img[ph_size(sy) * ph_size(n)];
        uint8_t *drow = &padded[ph_size(y) * pad];
        for (int x = 0; x < pad_n; x++) {
            int sx = x - half;
            if (sx < 0) {
                sx = 0;
            }
            if (sx >= n) {
                sx = n - 1;
            }
            drow[x] = srow[sx];
        }
    }

    /* integral[y * istride + x] is the sum of padded[0..y-1][0..x-1]. */
    memset(integral, 0, istride * sizeof(int64_t));
    for (size_t y = 0; y < pad; y++) {
        int64_t row_sum = 0;
        integral[(y + 1) * istride] = 0;
        for (size_t x = 0; x < pad; x++) {
            row_sum += padded[y * pad + x];
            integral[(y + 1) * istride + (x + 1)] = integral[y * istride + (x + 1)] + row_sum;
        }
    }

    for (int by = 0; by < PH_MH_GRID; by++) {
        for (int bx = 0; bx < PH_MH_GRID; bx++) {
            int y0 = by * block;
            int x0 = bx * block;
            double sum = 0.0;
            for (int ky = 0; ky < side; ky++) {
                const float *krow = &kernel[ky * side];
                int ry = y0 + ky;
                const int64_t *top = &integral[ph_size(ry) * istride];
                const int64_t *bot = &integral[ph_size(ry + block) * istride];
                for (int kx = 0; kx < side; kx++) {
                    int rx = x0 + kx;
                    int64_t box = bot[rx + block] - bot[rx] - top[rx + block] + top[rx];
                    sum += (double)krow[kx] * (double)box;
                }
            }
            out[by * PH_MH_GRID + bx] = (float)sum;
        }
    }
}

PH_API ph_error_t ph_compute_mhash(ph_context_t *ctx, ph_digest_t *out_digest) {
    ph_clear_last_error(ctx);
    if (!ctx || !out_digest) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "output must not be NULL");
    }
    if (!ctx->image.is_loaded) {
        return ph_fail(ctx, PH_ERR_EMPTY_IMAGE, __func__, "load an image first");
    }

    const int n = ctx->config.mhash_size;
    if (n < PH_MH_MIN_IMAGE_SIZE || n > PH_MH_MAX_IMAGE_SIZE) {
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "invalid hash configuration");
    }
    /* The grid is always 31x31, so the digest is always 576 bits whatever the preset;
     * the block size follows from the preset instead. */
    const int block = n / PH_MH_GRID;
    const size_t npix = ph_size(n) * ph_size(n);

    uint8_t *gray = ph_get_gray(ctx);
    if (!gray) {
        return ph_fail(ctx, PH_ERR_ALLOCATION_FAILED, __func__, "cannot allocate hash workspace");
    }

    /* One arena request for everything. Two would not do: ph_get_scratchpad() may grow
     * the arena, which reallocates its backing buffer and invalidates any pointer already
     * handed out from it -- `norm` in particular. The block-sum scratch comes first: the
     * arena aligns only the start of the block, so the int64_t array must sit there and
     * the byte buffer, which needs no alignment, goes last. */
    const int kernel_half = ph_mh_kernel_half(ctx->config.mhash_alpha, ctx->config.mhash_level);
    size_t work_bytes = ph_mh_block_sums_scratch(n, kernel_half);
    ph_arena_mark_t arena_mark = ph_arena_mark(ctx);
    uint8_t *scratch = ph_get_scratchpad(ctx, work_bytes + npix);
    if (!scratch) {
        return ph_fail(ctx, PH_ERR_ALLOCATION_FAILED, __func__, "cannot allocate hash workspace");
    }
    uint8_t *work = scratch;
    uint8_t *norm = scratch + work_bytes;

    if (!ph_mhash_resize(gray, ctx->image.width, ctx->image.height, norm, n)) {
        ph_arena_release(ctx, arena_mark);
        return ph_fail(ctx, PH_ERR_ALLOCATION_FAILED, __func__, "cannot allocate hash workspace");
    }
    ph_equalize_histogram(norm, npix, PH_MH_EQUALIZE_LEVELS);

    /* 17x17 at the default alpha and level; ph_context_set_mhash_params() keeps the side
     * within PH_MH_MAX_KERNEL_SIDE, and ph_mh_kernel() refuses anything larger. */
    float kernel[PH_MH_MAX_KERNEL_SIDE * PH_MH_MAX_KERNEL_SIDE];
    int side = ph_mh_kernel(ctx->config.mhash_alpha, ctx->config.mhash_level, kernel,
                            PH_MH_MAX_KERNEL_SIDE);
    if (side <= 0) {
        ph_arena_release(ctx, arena_mark);
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "invalid hash configuration");
    }
    int half = side / 2;

    /* The source normalises the response to [0,1] before the block sums. That step is
     * dropped: the block sums are affine in the response, the window mean is affine in the
     * block sums, and `value > mean` is invariant under an affine map with positive scale,
     * so it cannot change a single bit. */
    /* The scratch was sized from the kernel half-width computed above; the kernel the
     * builder actually produced must agree, or the block sums would run off the end. */
    if (half != kernel_half) {
        ph_arena_release(ctx, arena_mark);
        return ph_fail(ctx, PH_ERR_INVALID_ARGUMENT, __func__, "invalid hash configuration");
    }
    float blocks[PH_MH_GRID * PH_MH_GRID];
    ph_mh_block_sums(norm, n, block, kernel, side, work, blocks);

    /* Nine bits per 3x3 window of the block grid, thresholded against the window's own
     * mean, packed most-significant bit first as the source packs them. Nothing past this
     * point can fail, so the caller's digest is written only on success. */
    ph_digest_begin(out_digest, ctx, PH_ALGO_MHASH);
    int bit = 0;
    for (int wy = 0; wy < PH_MH_WINDOWS_PER_AXIS; wy++) {
        for (int wx = 0; wx < PH_MH_WINDOWS_PER_AXIS; wx++) {
            int oy = wy * PH_MH_WINDOW_STRIDE;
            int ox = wx * PH_MH_WINDOW_STRIDE;
            float window[PH_MH_WINDOW * PH_MH_WINDOW];
            float sum = 0.0f;
            for (int y = 0; y < PH_MH_WINDOW; y++) {
                for (int x = 0; x < PH_MH_WINDOW; x++) {
                    float v = blocks[(oy + y) * PH_MH_GRID + (ox + x)];
                    window[y * PH_MH_WINDOW + x] = v;
                    sum += v;
                }
            }
            float mean = sum / (float)(PH_MH_WINDOW * PH_MH_WINDOW);
            for (int i = 0; i < PH_MH_WINDOW * PH_MH_WINDOW; i++) {
                if (window[i] > mean) {
                    out_digest->data[bit / 8] |= (uint8_t)(0x80u >> (bit % 8));
                }
                bit++;
            }
        }
    }

    ph_arena_release(ctx, arena_mark);
    return PH_SUCCESS;
}
