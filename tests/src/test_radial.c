#include "context.h"
#include "hashes/hashes.h"
#include "libphash.h"
#include "test_macros.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void test_bilinear_unit() {
    uint8_t img[9] = {0, 100, 200, 50, 150, 250, 100, 200, 255}; // 3x3 image
    // (0,0)=0, (1,0)=100, (2,0)=200
    // (0,1)=50, (1,1)=150, (2,1)=250
    // (0,2)=100, (1,2)=200, (2,2)=255

    // Outer pixel centres belong to the line.
    ASSERT_FLOAT_EQ(0.0, ph_get_pixel_bilinear(img, 3, 3, 0.0f, 0.0f), 0.1);
    ASSERT_FLOAT_EQ(150.0, ph_get_pixel_bilinear(img, 3, 3, 1.0f, 1.0f), 0.1);

    // Halfway between (0,0) and (1,0) -> 50.0
    ASSERT_FLOAT_EQ(50.0, ph_get_pixel_bilinear(img, 3, 3, 0.5f, 0.0f), 0.1);

    // Center of (0,0),(1,0),(0,1),(1,1) -> (0+100+50+150)/4 = 300/4 = 75.0
    ASSERT_FLOAT_EQ(75.0, ph_get_pixel_bilinear(img, 3, 3, 0.5f, 0.5f), 0.1);

    // Out of bounds
    ASSERT_FLOAT_EQ(-1.0, ph_get_pixel_bilinear(img, 3, 3, -0.1f, 0.0f), 0.1);
    ASSERT_FLOAT_EQ(200.0, ph_get_pixel_bilinear(img, 3, 3, 2.0f, 0.0f), 0.1);

    PASS("test_bilinear_unit");
}

void test_projection_variance_unit() {
    uint8_t img[16];
    memset(img, 128, sizeof(img));
    // Uniform image -> variance should be 0
    double var = ph_projection_variance(img, 4, 4, 2.0, 2.0, 2.0, 1.0f, 0.0f, 4);
    ASSERT_FLOAT_EQ(0.0, var, 0.01);

    // Non-uniform image
    memset(img, 0, sizeof(img));
    img[5] = 255; // (1,1)
    img[6] = 255; // (2,1)
    var = ph_projection_variance(img, 4, 4, 2.0, 1.0, 2.0, 1.0f, 0.0f, 4);
    ASSERT(var > 0.0);

    // A line with no sample inside the image
    ASSERT_FLOAT_EQ(0.0, ph_projection_variance(img, 4, 4, 1000, 1000, 10, 1.0f, 0.0f, 10), 0);

    PASS("test_projection_variance_unit");
}

typedef struct {
    uint8_t *px;
    int w, h;
} image_t_rot;

static void radial_of_file(const char *path, ph_digest_t *out) {
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    ASSERT_MSG(ph_load_from_file(ctx, path) == PH_SUCCESS, "%s", path);
    ASSERT_OK(ph_compute_radial_hash(ctx, out));
    ph_free(ctx);
}

/* The contract of the comparison the algorithm's source specifies. */
void test_radial_similarity_contract() {
    ph_digest_t a, b;
    memset(&a, 0, sizeof a);
    memset(&b, 0, sizeof b);
    a.size = b.size = 8;
    for (int i = 0; i < 8; i++) {
        a.data[i] = (uint8_t)(10 * i);
        b.data[i] = (uint8_t)(10 * i);
    }

    double pcc = -9.0;
    ASSERT_OK(ph_radial_similarity(&a, &b, &pcc));
    ASSERT_FLOAT_EQ(1.0, pcc, 1e-9); /* a digest against itself */

    /* Symmetric, unlike pHash's own ph_crosscorr() -- see the note in src/compare.c. */
    double back = -9.0;
    for (int i = 0; i < 8; i++) {
        b.data[i] = (uint8_t)(200 - 7 * i);
    }
    ASSERT_OK(ph_radial_similarity(&a, &b, &pcc));
    ASSERT_OK(ph_radial_similarity(&b, &a, &back));
    ASSERT_FLOAT_EQ(pcc, back, 1e-9);
    ASSERT(pcc >= -1.0 && pcc <= 1.0);

    /* A flat digest -- what an image with no angular structure produces -- has no score
     * against anything, itself included, and the output is left alone. */
    ph_digest_t flat1, flat2;
    memset(&flat1, 0, sizeof flat1);
    memset(&flat2, 0, sizeof flat2);
    flat1.size = flat2.size = 8;
    pcc = -9.0;
    ASSERT_INT_EQ(PH_ERR_NO_STRUCTURE, ph_radial_similarity(&flat1, &flat2, &pcc));
    ASSERT_INT_EQ(PH_ERR_NO_STRUCTURE, ph_radial_similarity(&flat1, &a, &pcc));
    ASSERT_INT_EQ(PH_ERR_NO_STRUCTURE, ph_radial_similarity(&a, &flat1, &pcc));
    ASSERT_FLOAT_EQ(-9.0, pcc, 1e-9);

    /* Rejections leave the output untouched. */
    pcc = -9.0;
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_radial_similarity(NULL, &a, &pcc));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_radial_similarity(&a, NULL, &pcc));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_radial_similarity(&a, &b, NULL));
    b.size = 7;
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_radial_similarity(&a, &b, &pcc));
    b.size = 8;
    a.size = 0;
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_radial_similarity(&a, &b, &pcc));
    a.size = PH_DIGEST_MAX_BYTES + 1;
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_radial_similarity(&a, &b, &pcc));
    ASSERT_FLOAT_EQ(-9.0, pcc, 1e-9);

    PASS("test_radial_similarity_contract");
}

/* The digest is not a bit vector, so the comparison has to be the source's own.
 * Measured on these fixtures: an identical copy 1.0000, the same photo with its
 * colours changed 0.9980, an unrelated image 0.6908. */
void test_radial_with_real_rotation() {
    ph_digest_t orig, copy, other;

    radial_of_file(TEST_DATA_DIR "/photo.jpeg", &orig);
    radial_of_file(TEST_DATA_DIR "/photo_copy.jpeg", &copy);
    radial_of_file(TEST_DATA_DIR "/photo_complex.png", &other);

    ASSERT_INT_EQ(PH_RADIAL_COEFFS, orig.size);

    double same = 0.0, unrelated = 0.0;
    ASSERT_OK(ph_radial_similarity(&orig, &copy, &same));
    ASSERT_OK(ph_radial_similarity(&orig, &other, &unrelated));

    if (same < PH_RADIAL_PCC_THRESHOLD) {
        fprintf(stderr, "FAIL: an identical copy scores only %.4f\n", same);
        exit(1);
    }
    if (unrelated >= PH_RADIAL_PCC_THRESHOLD) {
        fprintf(stderr, "FAIL: an unrelated image scores %.4f, at or above the threshold\n",
                unrelated);
        exit(1);
    }

    printf("test_radial_with_real_rotation: PASSED (copy %.4f, unrelated %.4f)\n", same, unrelated);
}

/* Fixed-frame rotation on a photograph. Exact half turns preserve every pixel. */
static image_t_rot rotate_about_centre(const uint8_t *src, int w, int h, double deg) {
    image_t_rot o;
    o.w = w;
    o.h = h;
    o.px = (uint8_t *)calloc((size_t)w * h * 3, 1);
    ASSERT_PTR_NOT_NULL(o.px);
    /* Exact turns preserve the outermost rows and columns too. */
    if (deg == 0.0 || deg == 180.0) {
        size_t n = (size_t)w * h;
        for (size_t i = 0; i < n; i++) {
            size_t j = deg == 0.0 ? i : n - 1 - i;
            memcpy(o.px + 3 * i, src + 3 * j, 3);
        }
        return o;
    }
    double a = deg * M_PI / 180.0, ca = cos(a), sa = sin(a);
    double cx = (w - 1) / 2.0, cy = (h - 1) / 2.0;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            double dx = x - cx, dy = y - cy;
            double sx = cx + dx * ca + dy * sa;
            double sy = cy - dx * sa + dy * ca;
            if (sx < 0 || sy < 0 || sx >= w - 1 || sy >= h - 1) {
                continue;
            }
            int x0 = (int)sx, y0 = (int)sy;
            double fx = sx - x0, fy = sy - y0;
            for (int c = 0; c < 3; c++) {
                double p = src[((size_t)y0 * w + x0) * 3 + c] * (1 - fx) * (1 - fy) +
                           src[((size_t)y0 * w + x0 + 1) * 3 + c] * fx * (1 - fy) +
                           src[((size_t)(y0 + 1) * w + x0) * 3 + c] * (1 - fx) * fy +
                           src[((size_t)(y0 + 1) * w + x0 + 1) * 3 + c] * fx * fy;
                o.px[((size_t)y * w + x) * 3 + c] = (uint8_t)(p + 0.5);
            }
        }
    }
    return o;
}

static void radial_of_pixels(const image_t_rot *im, ph_digest_t *out) {
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    ASSERT_OK(ph_load_from_pixels(ctx, im->px, im->w, im->h, 3, 0));
    ASSERT_OK(ph_compute_radial_hash(ctx, out));
    ph_free(ctx);
}

static double pcc_at(const uint8_t *px, int w, int h, const ph_digest_t *ref, double deg) {
    image_t_rot r = rotate_about_centre(px, w, h, deg);
    ph_digest_t d;
    radial_of_pixels(&r, &d);
    double p = 0.0;
    ASSERT_OK(ph_radial_similarity(ref, &d, &p));
    free(r.px);
    return p;
}

void test_radial_rotation_on_a_photograph() {
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    ASSERT_OK(ph_load_from_file(ctx, TEST_DATA_DIR "/photo.jpeg"));
    int w = ctx->image.width, h = ctx->image.height;
    uint8_t *px = (uint8_t *)malloc((size_t)w * h * 3);
    ASSERT_PTR_NOT_NULL(px);
    memcpy(px, ctx->image.raw_rgb, (size_t)w * h * 3);
    ph_free(ctx);

    /* The reference goes through the same resampler at zero degrees, so what follows
     * measures the rotation rather than the interpolator. */
    image_t_rot ref_img = rotate_about_centre(px, w, h, 0.0);
    ph_digest_t ref;
    radial_of_pixels(&ref_img, &ref);
    free(ref_img.px);

    ph_digest_t other;
    radial_of_file(TEST_DATA_DIR "/photo_complex.png", &other);
    double unrelated = 0.0;
    ASSERT_OK(ph_radial_similarity(&ref, &other, &unrelated));

    double p1 = pcc_at(px, w, h, &ref, 1.0);
    double p2 = pcc_at(px, w, h, &ref, 2.0);
    double p3 = pcc_at(px, w, h, &ref, 3.0);
    double p15 = pcc_at(px, w, h, &ref, 15.0);
    double p90 = pcc_at(px, w, h, &ref, 90.0);
    double p180 = pcc_at(px, w, h, &ref, 180.0);
    free(px);

    printf("  radial vs rotation: 1deg %.4f  2deg %.4f  3deg %.4f  15deg %.4f  90deg %.4f  "
           "180deg %.4f  (unrelated %.4f)\n",
           p1, p2, p3, p15, p90, p180, unrelated);

    /* Small rotations match, and so does an exact half turn. */
    if (p1 < PH_RADIAL_PCC_THRESHOLD || p2 < PH_RADIAL_PCC_THRESHOLD ||
        p3 < PH_RADIAL_PCC_THRESHOLD || p180 < PH_RADIAL_PCC_THRESHOLD) {
        fprintf(stderr,
                "FAIL: a small rotation or a half turn no longer matches (%.4f / %.4f / %.4f / "
                "%.4f against a threshold of %.2f)\n",
                p1, p2, p3, p180, PH_RADIAL_PCC_THRESHOLD);
        exit(1);
    }
    /* Large ones do not, and that boundary is pinned: it is a property of the transform,
     * not something a different comparison could fix. */
    if (p15 >= PH_RADIAL_PCC_THRESHOLD || p90 >= PH_RADIAL_PCC_THRESHOLD) {
        fprintf(stderr,
                "FAIL: 15 or 90 degrees now scores %.4f / %.4f -- if the representation was "
                "changed to survive a shift, this test should assert invariance instead\n",
                p15, p90);
        exit(1);
    }

    PASS("test_radial_rotation_on_a_photograph");
}

void test_radial_sees_banner_ends() {
    enum {
        W = 200,
        H = 30,
    };

    static uint8_t base[W * H], edited[W * H];
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            base[y * W + x] = (uint8_t)((x * 37 + y * 91 + x * y) % 256);
        }
    }
    memcpy(edited, base, sizeof(base));

    for (int y = 0; y < H; y++) {
        for (int x = 0; x < 60; x++) {
            edited[y * W + x] = (uint8_t)(255 - base[y * W + x]);
        }
    }

    ph_digest_t a, b;
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    ASSERT_OK(ph_load_from_pixels(ctx, base, W, H, 1, 0));
    ASSERT_OK(ph_compute_radial_hash(ctx, &a));
    ph_free(ctx);
    ASSERT_OK(ph_create(&ctx));
    ASSERT_OK(ph_load_from_pixels(ctx, edited, W, H, 1, 0));
    ASSERT_OK(ph_compute_radial_hash(ctx, &b));
    ph_free(ctx);

    ASSERT_INT_EQ(PH_RADIAL_COEFFS, a.size);
    ASSERT(memcmp(a.data, b.data, a.size) != 0);

    ASSERT_INT_EQ(2, a.revision);
    ASSERT(memchr(a.data, 255, a.size) != NULL);
    ASSERT(memchr(a.data, 0, a.size) != NULL);

    /* The transposed strip is a different picture and must hash differently. */
    static uint8_t transposed[W * H];
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            transposed[x * H + y] = base[y * W + x];
        }
    }
    ph_digest_t t;
    ASSERT_OK(ph_create(&ctx));
    ASSERT_OK(ph_load_from_pixels(ctx, transposed, H, W, 1, 0));
    ASSERT_OK(ph_compute_radial_hash(ctx, &t));
    ph_free(ctx);
    ASSERT(memcmp(a.data, t.data, a.size) != 0);

    PASS("test_radial_sees_banner_ends");
}

/* The projection count at both ends of its accepted range.
 *
 * The count is the number of angles only -- the digest is always
 * PH_RADIAL_COEFFS bytes of DCT coefficients -- so the two bounds mean different things
 * and both need checking. The lower one is hard: a DCT of an n-element vector has n
 * coefficients, so fewer angles than coefficients cannot produce the hash at all. The
 * upper one is a cost limit, not a correctness one, and the test for it is convergence:
 * the ceiling has to lie past the point where extra angles stop carrying information, so
 * the digest barely moves between a fine grid and the ceiling. */
void test_radial_projection_count_bounds() {
    enum {
        SIDE = 64,
    };

    static uint8_t px[SIDE * SIDE];
    for (int y = 0; y < SIDE; y++) {
        for (int x = 0; x < SIDE; x++) {
            px[y * SIDE + x] = (uint8_t)((x * 97 + y * 13 + (x * y) / 3) % 256);
        }
    }

    static const int counts[] = {PH_RADIAL_MIN_PROJECTIONS, PH_RADIAL_PROJECTIONS, 1440,
                                 PH_RADIAL_MAX_PROJECTIONS};
    ph_digest_t d[4];
    for (unsigned i = 0; i < sizeof(counts) / sizeof(counts[0]); i++) {
        ph_context_t *ctx = NULL;
        ASSERT_OK(ph_create(&ctx));
        ASSERT_OK(ph_context_set_radial_params(ctx, counts[i], SIDE, PH_RADIAL_DEFAULT_SIGMA));
        ASSERT_OK(ph_load_from_pixels(ctx, px, SIDE, SIDE, 1, 0));
        memset(&d[i], 0xAA, sizeof(d[i]));
        ASSERT_OK(ph_compute_radial_hash(ctx, &d[i]));
        /* The digest width does not follow the angle count, at either end. */
        ASSERT_INT_EQ(PH_RADIAL_COEFFS, d[i].size);
        ph_free(ctx);
    }

    /* One below the lower bound is refused by the setter, and the configuration it
     * refuses is left alone -- so the hash computed afterwards is still the default's. */
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT,
                  ph_context_set_radial_params(ctx, PH_RADIAL_MIN_PROJECTIONS - 1, 128,
                                               PH_RADIAL_DEFAULT_SIGMA));
    ASSERT_OK(ph_load_from_pixels(ctx, px, SIDE, SIDE, 1, 0));
    ph_digest_t after_refusal;
    ASSERT_OK(ph_compute_radial_hash(ctx, &after_refusal));
    ph_free(ctx);
    ASSERT(memcmp(d[1].data, after_refusal.data, PH_RADIAL_COEFFS) == 0);

    double coarse = 0.0, fine = 0.0;
    ASSERT_OK(ph_radial_similarity(&d[1], &d[2], &coarse));
    ASSERT_OK(ph_radial_similarity(&d[2], &d[3], &fine));
    printf("  radial angle convergence: 180 vs 1440 %.5f, 1440 vs %d %.5f\n", coarse,
           PH_RADIAL_MAX_PROJECTIONS, fine);
    ASSERT(fine > 0.999);
    ASSERT(fine > coarse);

    PASS("test_radial_projection_count_bounds");
}

static void radial_of_gray(const uint8_t *px, int side, ph_digest_t *out) {
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    ASSERT_OK(ph_load_from_pixels(ctx, px, side, side, 1, 0));
    ASSERT_OK(ph_compute_radial_hash(ctx, out));
    ph_free(ctx);
}

static int digest_is_all_zero(const ph_digest_t *d) {
    for (int i = 0; i < d->size; i++) {
        if (d->data[i] != 0) {
            return 0;
        }
    }
    return 1;
}

/* Structure is judged relative to the image's own contrast. Stripes one grey level either
 * side of 128, eight pixels apart, carry a clear orientation, so vertical and horizontal
 * ones get digests of their own and do not match. An image that is blank, or the same
 * along every line through its centre, gets the all-zero digest, and no score is defined
 * against it. */
void test_radial_structure_is_relative_to_contrast() {
    enum {
        SIDE = 128,
    };

    static uint8_t vert[SIDE * SIDE], horiz[SIDE * SIDE], flat[SIDE * SIDE], disc[SIDE * SIDE];
    for (int y = 0; y < SIDE; y++) {
        for (int x = 0; x < SIDE; x++) {
            vert[y * SIDE + x] = (uint8_t)((x / 4) % 2 ? 129 : 127);
            horiz[y * SIDE + x] = (uint8_t)((y / 4) % 2 ? 129 : 127);
            flat[y * SIDE + x] = 90;
            int dx = x - SIDE / 2, dy = y - SIDE / 2;
            disc[y * SIDE + x] = (uint8_t)(dx * dx + dy * dy < 30 * 30 ? 160 : 96);
        }
    }

    ph_digest_t dv, dh, df, dd;
    radial_of_gray(vert, SIDE, &dv);
    radial_of_gray(horiz, SIDE, &dh);
    radial_of_gray(flat, SIDE, &df);
    radial_of_gray(disc, SIDE, &dd);

    ASSERT(!digest_is_all_zero(&dv));
    ASSERT(!digest_is_all_zero(&dh));
    double pcc = 0.0;
    ASSERT_OK(ph_radial_similarity(&dv, &dh, &pcc));
    printf("  faint vertical vs horizontal stripes: %.3f\n", pcc);
    ASSERT(pcc < PH_RADIAL_PCC_THRESHOLD);

    ASSERT(digest_is_all_zero(&df));
    /* Diagonals have more background beyond the disc than axes do. */
    ASSERT(!digest_is_all_zero(&dd));
    ASSERT_INT_EQ(PH_ERR_NO_STRUCTURE, ph_radial_similarity(&df, &dd, &pcc));
    ASSERT_INT_EQ(PH_ERR_NO_STRUCTURE, ph_radial_similarity(&df, &dv, &pcc));

    PASS("test_radial_structure_is_relative_to_contrast");
}

/* The definition, term by term in long double: the Pearson correlation of a with b
 * cyclically shifted by d, the largest over every d. */
static long double radial_by_definition(const ph_digest_t *a, const ph_digest_t *b) {
    const int n = a->size;
    long double mean_a = 0, mean_b = 0;
    for (int i = 0; i < n; i++) {
        mean_a += a->data[i];
        mean_b += b->data[i];
    }
    mean_a /= n;
    mean_b /= n;
    long double var_a = 0, var_b = 0;
    for (int i = 0; i < n; i++) {
        var_a += (a->data[i] - mean_a) * (a->data[i] - mean_a);
        var_b += (b->data[i] - mean_b) * (b->data[i] - mean_b);
    }
    long double peak = -2;
    for (int d = 0; d < n; d++) {
        long double num = 0;
        for (int i = 0; i < n; i++) {
            num += (a->data[i] - mean_a) * (b->data[(i - d + n) % n] - mean_b);
        }
        long double r = num / sqrtl(var_a * var_b);
        if (r > peak) {
            peak = r;
        }
    }
    return peak;
}

/* On random digests of every length a coefficient digest can have, the score is the
 * definition's to 1e-12, and the same both ways round, bit for bit: the shifts of b
 * against a are those of a against b. */
static void test_radial_similarity_matches_definition(void) {
    ph_test_rng_t rng = ph_test_rng(0x5AD1A1u);
    long double worst = 0;
    for (int n = 2; n <= PH_DIGEST_MAX_BYTES; n++) {
        for (int trial = 0; trial < 40; trial++) {
            ph_digest_t a, b;
            memset(&a, 0, sizeof(a));
            memset(&b, 0, sizeof(b));
            a.size = b.size = (uint8_t)n;
            a.kind = b.kind = PH_DIGEST_KIND_COEFFICIENTS;
            /* Half the trials over a narrow range, as a real digest's neighbouring
             * coefficients often are, so near-equal bytes are covered too. */
            const int span = trial % 2 ? 256 : 4;
            for (int i = 0; i < n; i++) {
                a.data[i] = (uint8_t)(ph_test_rng_byte(&rng) % span);
                b.data[i] = (uint8_t)(ph_test_rng_byte(&rng) % span);
            }
            a.data[0] = 0; /* never constant: a structureless digest is refused */
            a.data[1] = 3;
            b.data[0] = 3;
            b.data[1] = 0;
            double ab = 0, ba = 0;
            ASSERT_OK(ph_radial_similarity(&a, &b, &ab));
            ASSERT_OK(ph_radial_similarity(&b, &a, &ba));
            if (ab != ba) {
                fprintf(stderr, "[FAIL] n=%d trial %d: sim(a,b)=%.17g but sim(b,a)=%.17g\n", n,
                        trial, ab, ba);
                exit(1);
            }
            long double diff = fabsl((long double)ab - radial_by_definition(&a, &b));
            if (diff > worst) {
                worst = diff;
            }
            if (diff > 1e-12L) {
                fprintf(stderr, "[FAIL] n=%d trial %d: %.17g against the definition's %.17Lg\n", n,
                        trial, ab, radial_by_definition(&a, &b));
                exit(1);
            }
        }
    }
    printf("test_radial_similarity_matches_definition: PASSED (largest difference %.3Lg)\n", worst);
}

/* Replicating each pixel into a 2x2 block must be undone exactly before blur.
 * A fixed 128-point grid or a full-resolution blur breaks this equivalence
 * with the explicitly configured reference. */
static void test_radial_working_grid(void) {
    enum {
        W = 321,
        H = 256,
    };

    static uint8_t src[W * H], large[4 * W * H];
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            uint8_t v = (uint8_t)((x * y + 7 * x + 13 * y) % 256);
            src[y * W + x] = v;
            int j = 4 * y * W + 2 * x;
            large[j] = large[j + 1] = large[j + 2 * W] = large[j + 2 * W + 1] = v;
        }
    }
    ph_context_t *ctx = NULL;
    ph_digest_t a, b;
    ASSERT_OK(ph_create(&ctx));
    ASSERT_OK(ph_load_from_pixels(ctx, large, 2 * W, 2 * H, 1, 0));
    ASSERT_OK(ph_compute_radial_hash(ctx, &a));
    ASSERT_OK(ph_load_from_pixels(ctx, src, W, H, 1, 0));
    ASSERT_OK(ph_context_set_radial_params(ctx, 180, W, 1.0f));
    ASSERT_OK(ph_compute_radial_hash(ctx, &b));
    ASSERT(!digest_is_all_zero(&b));
    ASSERT(memcmp(a.data, b.data, a.size) == 0);
    ph_free(ctx);
    int w = 512, h = 701;
    ph_radial_size(&w, &h);
    ASSERT_INT_EQ(256, w);
    ASSERT_INT_EQ(351, h);
    w = 127;
    h = 5000;
    ph_radial_size(&w, &h);
    ASSERT_INT_EQ(127, w);
    ASSERT_INT_EQ(5000, h);
    ASSERT_INT_EQ(PH_RADIAL_MAX_SAMPLES, ph_radial_samples(w, h));
    PASS("test_radial_working_grid");
}

static void test_profile(void) {
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    ph_radial_profile_t a = {.data = {1}}, b = {.revision = 1};
    double score = -1;
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_compute_radial_profile(NULL, &a));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_compute_radial_profile(ctx, NULL));
    ASSERT_INT_EQ(PH_ERR_EMPTY_IMAGE, ph_compute_radial_profile(ctx, &a));
    ASSERT_INT_EQ(1, a.data[0]);
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_radial_profile_similarity(NULL, &b, 0, &score));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_radial_profile_similarity(&a, NULL, 0, &score));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_radial_profile_similarity(&a, &b, 0, NULL));
    const uint8_t revision = ph_algorithm_revision(PH_ALGO_RADIAL);
    const uint8_t zero[sizeof(a.data)] = {0};
    uint8_t flat[16] = {0};
    for (int w = 1; w <= 4; w++) {
        ASSERT_OK(ph_load_from_pixels(ctx, flat, w, 4, 1, 0));
        ASSERT_OK(ph_compute_radial_profile(ctx, &a));
        ASSERT(memcmp(a.data, zero, sizeof(zero)) == 0);
        ASSERT_INT_EQ(revision, a.revision);
        ASSERT(!a.reserved[0] && !a.reserved[1] && !a.reserved[2]);
        b = a;
        ASSERT_INT_EQ(PH_ERR_NO_STRUCTURE, ph_radial_profile_similarity(&a, &b, 1, &score));
        ASSERT(score == -1);
    }
    ASSERT_OK(ph_load_from_file(ctx, TEST_DATA_DIR "/photo.jpeg"));
    ASSERT_OK(ph_compute_radial_profile(ctx, &a));
    ASSERT_OK(ph_context_set_radial_params(ctx, 90, 12, 1.0f));
    ASSERT_OK(ph_compute_radial_profile(ctx, &b));
    ASSERT(memcmp(&a, &b, sizeof(a)) == 0);
    ASSERT_INT_EQ(revision, a.revision);

    /* A profile from another release, one never computed, and one from a later layout. */
    score = -1;
    b.revision++;
    ASSERT_INT_EQ(PH_ERR_REVISION_MISMATCH, ph_radial_profile_similarity(&a, &b, 0, &score));
    ASSERT_INT_EQ(PH_ERR_REVISION_MISMATCH, ph_radial_profile_similarity(&b, &a, 1, &score));
    ASSERT_OK(ph_radial_profile_similarity(&b, &b, 0, &score));
    score = -1;
    b.revision = 0;
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_radial_profile_similarity(&a, &b, 0, &score));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_radial_profile_similarity(&b, &a, 0, &score));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_radial_profile_similarity(&b, &b, 0, &score));
    for (int i = 0; i < 3; i++) {
        b = a;
        b.reserved[i] = 1;
        ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_radial_profile_similarity(&a, &b, 0, &score));
        ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_radial_profile_similarity(&b, &a, 0, &score));
    }
    ASSERT(score == -1);
    b = a;
    for (int i = 0; i < 180; i++) {
        b.data[i] = a.data[(179 - i + 17) % 180];
    }
    ASSERT_OK(ph_radial_profile_similarity(&a, &b, 0, &score));
    ASSERT(score < 0.999);
    ASSERT_OK(ph_radial_profile_similarity(&a, &b, 1, &score));
    ASSERT_FLOAT_EQ(1.0, score, 1e-12);
    const int angles[] = {1, 5, 30, 90, 137};
    ph_context_t *turned = NULL;
    ASSERT_OK(ph_create(&turned));
    for (size_t i = 0; i < sizeof(angles) / sizeof(angles[0]); i++) {
        image_t_rot r =
            rotate_about_centre(ctx->image.raw_rgb, ctx->image.width, ctx->image.height, angles[i]);
        ASSERT_OK(ph_load_from_pixels(turned, r.px, r.w, r.h, 3, 0));
        ASSERT_OK(ph_compute_radial_profile(turned, &b));
        free(r.px);
        ASSERT_OK(ph_radial_profile_similarity(&a, &b, 0, &score));
        printf("  profile %d degrees: %.5f\n", angles[i], score);
        ASSERT(score > 0.95);
    }
    ph_free(turned);
    ph_free(ctx);
    PASS("test_profile");
}

/* The profile is the variance along each diameter of the largest centred circle, from edge to
 * edge, mapped affinely onto 0..255. */
static void test_profile_follows_the_definition(void) {
    enum {
        W = 40,
        H = 31,
        ANGLES = 180,
    };

    uint8_t px[W * H];
    ph_test_rng_t rng = ph_test_rng(11);
    for (int i = 0; i < W * H; i++) {
        px[i] = ph_test_rng_byte(&rng);
    }
    ph_context_t *ctx = NULL;
    ph_radial_profile_t profile;
    ASSERT_OK(ph_create(&ctx));
    ASSERT_OK(ph_context_set_radial_params(ctx, 180, 0, 0.5f));
    ASSERT_OK(ph_load_from_pixels(ctx, px, W, H, 1, 0));
    ASSERT_OK(ph_compute_radial_profile(ctx, &profile));
    uint8_t *work = ph_radial_prepare(ctx, W, H);
    ASSERT_PTR_NOT_NULL(work);
    double v[ANGLES], low = DBL_MAX, high = 0;
    for (int i = 0; i < ANGLES; i++) {
        v[i] =
            ph_projection_variance(work, W, H, (W - 1) / 2.0, (H - 1) / 2.0, (H - 1) / 2.0,
                                   (float)cos(i * M_PI / ANGLES), (float)sin(i * M_PI / ANGLES), H);
        low = fmin(low, v[i]);
        high = fmax(high, v[i]);
    }
    for (int i = 0; i < ANGLES; i++) {
        double expected = 255 * (v[i] - low) / (high - low);
        ASSERT_MSG(fabs(expected - profile.data[i]) < 1.01, "angle %d: %d, expected %f", i,
                   profile.data[i], expected);
    }
    free(work);

    /* A cone looks the same along every diameter. What spread is left comes from the pixel
     * grid; it is not structure, and the profile is all zero. */
    uint8_t cone[H * H];
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < H; x++) {
            double r = hypot(x - H / 2, y - H / 2);
            cone[y * H + x] = (uint8_t)(r < H / 2 ? 250 - 10 * r : 100);
        }
    }
    ASSERT_OK(ph_load_from_pixels(ctx, cone, H, H, 1, 0));
    ASSERT_OK(ph_compute_radial_profile(ctx, &profile));
    for (int i = 0; i < ANGLES; i++) {
        ASSERT_MSG(profile.data[i] == 0, "angle %d: %d", i, profile.data[i]);
    }
    ph_free(ctx);
    PASS("test_profile_follows_the_definition");
}

/* The digest depends on gamma, in both directions, and 1 gives the default's back. */
static void test_radial_gamma_changes_the_digest(void) {
    ph_context_t *ctx = NULL;
    ph_digest_t plain, bent;
    ASSERT_OK(ph_create(&ctx));
    ASSERT_OK(ph_load_from_file(ctx, TEST_DATA_DIR "/photo.jpeg"));
    ASSERT_OK(ph_compute_radial_hash(ctx, &plain));
    static const float gammas[] = {0.5f, 2.0f};
    for (int i = 0; i < 2; i++) {
        ASSERT_OK(ph_context_set_gamma(ctx, gammas[i]));
        ASSERT_OK(ph_compute_radial_hash(ctx, &bent));
        ASSERT(memcmp(plain.data, bent.data, plain.size) != 0);
    }
    ASSERT_OK(ph_context_set_gamma(ctx, 1.0f));
    ASSERT_OK(ph_compute_radial_hash(ctx, &bent));
    ASSERT(memcmp(plain.data, bent.data, plain.size) == 0);
    ph_free(ctx);
    PASS("test_radial_gamma_changes_the_digest");
}

int main() {
    test_radial_gamma_changes_the_digest();
    test_profile();
    test_profile_follows_the_definition();
    test_radial_working_grid();
    test_bilinear_unit();
    test_radial_sees_banner_ends();
    test_radial_projection_count_bounds();
    test_projection_variance_unit();
    test_radial_similarity_contract();
    test_radial_similarity_matches_definition();
    test_radial_structure_is_relative_to_contrast();
    test_radial_with_real_rotation();
    test_radial_rotation_on_a_photograph();
    return 0;
}
