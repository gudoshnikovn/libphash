#include "context.h"
#include "image/image.h"
#include "libphash.h"
#include "loader.h"
#include "test_macros.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void test_jpeg_loading() {
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));

    // Test loading valid JPEG
    ASSERT_OK(ph_load_from_file(ctx, TEST_DATA_DIR "/photo.jpeg"));
    ASSERT_PTR_NOT_NULL(ctx);
    ASSERT_INT_EQ(1, ph_is_loaded(ctx));

    int w, h, ch;
    ph_context_get_dimensions(ctx, &w, &h, &ch);
    printf("JPEG Loader stats: w=%d, h=%d, ch=%d, turbo_active=%d\n", w, h, ch,
           ph_get_build_features()->native_jpeg);

    ph_free(ctx);
    printf("test_jpeg_loading: PASSED\n");
}

void test_png_loading() {
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));

    // Test loading valid PNG
    ASSERT_OK(ph_load_from_file(ctx, TEST_DATA_DIR "/photo.png"));
    ASSERT_PTR_NOT_NULL(ctx);

    int w, h, ch;
    ph_context_get_dimensions(ctx, &w, &h, &ch);
    ASSERT_INT_EQ(100, w);
    ASSERT_INT_EQ(100, h);

    printf("PNG Loader stats: w=%d, h=%d, ch=%d, png_active=%d\n", w, h, ch,
           ph_get_build_features()->native_png);

    ph_free(ctx);
    printf("test_png_loading: PASSED\n");
}

// Branches on the runtime capability check rather than the PH_USE_WEBP compile-time
// macro: under CMake, that macro is a PRIVATE define on the `phash` target and isn't
// visible here, so it wouldn't reliably reflect how the library itself was built.
void test_webp_loading_or_unavailable() {
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));

    ph_error_t err = ph_load_from_file(ctx, TEST_DATA_DIR "/photo.webp");

    if (ph_get_build_features()->native_webp) {
        ASSERT_INT_EQ(PH_SUCCESS, err);
        int w, h, ch;
        ph_context_get_dimensions(ctx, &w, &h, &ch);
        printf("WebP Loader stats: w=%d, h=%d, ch=%d, webp_active=1\n", w, h, ch);
        ASSERT_INT_EQ(3, ch); // WebP decodes to RGB by default in our implementation
    } else {
        // A real WebP file is recognized by its RIFF/WEBP magic, but with no WebP
        // decoder compiled in (and stb_image having no WebP support to fall back
        // to), this must be reported as "decoder unavailable", not a generic or
        // corrupt-data failure.
        ASSERT_INT_EQ(PH_ERR_DECODER_UNAVAILABLE, err);
        ASSERT(strlen(ph_get_last_error_message(ctx)) > 0);
    }

    ph_free(ctx);
    printf("test_webp_loading_or_unavailable: PASSED\n");
}

void test_corrupted_loading() {
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));

    // Loading a truncated/garbled-but-recognizable file must be reported as
    // corrupt data specifically, not a generic decode failure, and should leave
    // a non-empty diagnostic message behind.
    ph_error_t err = ph_load_from_file(ctx, TEST_DATA_DIR "/corrupted.jpg");
    ASSERT_INT_EQ(PH_ERR_CORRUPT_DATA, err);
    ASSERT(strlen(ph_get_last_error_message(ctx)) > 0);

    // A missing file is an I/O problem, distinct from a decode failure.
    err = ph_load_from_file(ctx, TEST_DATA_DIR "/non_existent.jpg");
    ASSERT_INT_EQ(PH_ERR_IO, err);
    ASSERT(strlen(ph_get_last_error_message(ctx)) > 0);

    ph_free(ctx);
    printf("test_corrupted_loading: PASSED\n");
}

void test_grayscale_loading() {
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));

    // Enable grayscale loading
    ph_context_set_load_grayscale(ctx, 1);

    // Load JPEG
    ASSERT_OK(ph_load_from_file(ctx, TEST_DATA_DIR "/photo.jpeg"));
    int w, h, ch;
    ph_context_get_dimensions(ctx, &w, &h, &ch);
    ASSERT_INT_EQ(1, ch); // Should be 1 despite image being RGB

    // Load PNG
    ASSERT_OK(ph_load_from_file(ctx, TEST_DATA_DIR "/photo.png"));
    ph_context_get_dimensions(ctx, &w, &h, &ch);
    ASSERT_INT_EQ(1, ch);

    ph_free(ctx);
    printf("test_grayscale_loading: PASSED\n");
}

void test_memory_loading() {
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));

    // Read photo.png into memory manually
    FILE *f = fopen(TEST_DATA_DIR "/photo.png", "rb");
    ASSERT_PTR_NOT_NULL(f);
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *buf = malloc(size);
    ASSERT_PTR_NOT_NULL(buf);
    ASSERT_MSG(fread(buf, 1, (size_t)size, f) == (size_t)size, "short read of photo.png");
    fclose(f);

    // Load from memory
    ASSERT_OK(ph_load_from_memory(ctx, buf, size));
    int w, h, ch;
    ph_context_get_dimensions(ctx, &w, &h, &ch);
    ASSERT_INT_EQ(100, w);
    ASSERT_INT_EQ(100, h);

    free(buf);
    ph_free(ctx);
    printf("test_memory_loading: PASSED\n");
}

void test_loader_edge_cases() {
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));

    // 1. NULL/Empty buffer
    ph_error_t err = ph_load_from_memory(ctx, NULL, 0);
    if (err == PH_SUCCESS) {
        fprintf(stderr, "[FAIL] test_loader_edge_cases - NULL buffer should fail\n");
        exit(1);
    }

    err = ph_load_from_memory(ctx, (const uint8_t *)"not empty", 0);
    if (err == PH_SUCCESS) {
        fprintf(stderr, "[FAIL] test_loader_edge_cases - Zero length should fail\n");
        exit(1);
    }

    // 2. Unknown format (magic not matching any backend, and not recognized by
    // stb_image's fallback either) must report PH_ERR_UNSUPPORTED_FORMAT.
    uint8_t garbage[11] = "garbage!!!";
    err = ph_load_from_memory(ctx, garbage, 10);
    ASSERT_INT_EQ(PH_ERR_UNSUPPORTED_FORMAT, err);

    // 3. ph_free_image(NULL) check (internal call coverage)
    ph_free_image(NULL);

    ph_free(ctx);
    printf("test_loader_edge_cases: PASSED\n");
}

// stb_image is the registered last-resort backend in ph_decode_buffer()
// (src/loader.c), giving BMP/GIF/TGA/PSD/HDR/PNM support for free. These are
// hand-crafted minimal fixtures (not committed binary files) so the test doesn't
// depend on any external tool to regenerate them.

// Minimal valid 2x2 24-bit BMP, BITMAPINFOHEADER, bottom-up (positive height).
static const uint8_t bmp_bottomup[] = {
    0x42, 0x4D, 0x46, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x36, 0x00, 0x00, 0x00,
    0x28, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x01, 0x00,
    0x18, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0x00,
    0x00, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00, 0xFF, 0x00, 0x00, 0x00};

// Same image, but with a negative height in the DIB header -- a legitimate
// top-down BMP encoding. The max_pixels pre-check must use the height's
// magnitude: a straight cast of stbi_info's signed height to uint64_t would wrap
// to a huge value and reject every top-down BMP as PH_ERR_IMAGE_TOO_LARGE
// regardless of its actual size.
static const uint8_t bmp_topdown[] = {
    0x42, 0x4D, 0x46, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x36, 0x00, 0x00, 0x00,
    0x28, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0xFE, 0xFF, 0xFF, 0xFF, 0x01, 0x00,
    0x18, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0x00,
    0x00, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00, 0xFF, 0x00, 0x00, 0x00};

// Minimal valid 1x1 GIF89a (single static frame, no animation).
static const uint8_t mini_gif[] = {0x47, 0x49, 0x46, 0x38, 0x39, 0x61, 0x01, 0x00, 0x01, 0x00, 0x80,
                                   0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0x21, 0xF9, 0x04,
                                   0x01, 0x00, 0x00, 0x00, 0x00, 0x2C, 0x00, 0x00, 0x00, 0x00, 0x01,
                                   0x00, 0x01, 0x00, 0x00, 0x02, 0x02, 0x44, 0x01, 0x00, 0x3B};

void test_stb_fallback_formats() {
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));

    ph_image_info_t info;
    ASSERT_OK(ph_image_info_init(&info, sizeof(info)));
    ASSERT_OK(ph_probe_memory(bmp_topdown, sizeof(bmp_topdown), &info));
    ASSERT_INT_EQ(PH_FORMAT_BMP, info.format);
    ASSERT_INT_EQ(2, info.height);
    ASSERT_OK(ph_probe_memory(mini_gif, sizeof(mini_gif), &info));
    ASSERT_INT_EQ(PH_FORMAT_GIF, info.format);
    ASSERT_INT_EQ(1, info.has_alpha);
    uint8_t opaque[sizeof(mini_gif)];
    memcpy(opaque, mini_gif, sizeof(opaque));
    opaque[22] = 0;
    ASSERT_OK(ph_probe_memory(opaque, sizeof(opaque), &info));
    ASSERT_INT_EQ(0, info.has_alpha);
    ASSERT_OK(ph_load_from_memory(ctx, bmp_bottomup, sizeof(bmp_bottomup)));
    int w, h, ch;
    ph_context_get_dimensions(ctx, &w, &h, &ch);
    ASSERT_INT_EQ(2, w);
    ASSERT_INT_EQ(2, h);

    ASSERT_OK(ph_load_from_memory(ctx, bmp_topdown, sizeof(bmp_topdown)));
    ph_context_get_dimensions(ctx, &w, &h, &ch);
    ASSERT_INT_EQ(2, w);
    ASSERT_INT_EQ(2, h);

    ASSERT_OK(ph_load_from_memory(ctx, mini_gif, sizeof(mini_gif)));
    ph_context_get_dimensions(ctx, &w, &h, &ch);
    ASSERT_INT_EQ(1, w);
    ASSERT_INT_EQ(1, h);

    ph_free(ctx);
    printf("test_stb_fallback_formats: PASSED\n");
}

// The remaining formats stb_image provides: TGA, PNM/PPM (P5 and P6), HDR, PSD.
// Each fixture below is hand-built against the exact parsing stb_image.h does for that
// format (stbi__tga_info/stbi__tga_test, stbi__hdr_load, stbi__psd_load).

// Minimal 2x2 uncompressed 24bpp TGA (image type 2, no colormap, no RLE). BGR pixel
// order, origin bottom-left (the TGA default -- image descriptor byte is 0).
static const uint8_t tga_2x2[] = {0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                                  0x00, 0x00, 0x02, 0x00, 0x02, 0x00, 0x18, 0x00, 0x00, 0x00,
                                  0xFF, 0x00, 0xFF, 0x00, 0xFF, 0x00, 0x00, 0xFF, 0xFF, 0xFF};

// Minimal 2x2 binary PGM (P5, grayscale): "P5\n2 2\n255\n" + 4 raw gray bytes.
static const uint8_t pgm_p5_2x2[] = {0x50, 0x35, 0x0A, 0x32, 0x20, 0x32, 0x0A, 0x32,
                                     0x35, 0x35, 0x0A, 0x00, 0x40, 0x80, 0xFF};

// Minimal 2x2 binary PPM (P6, RGB): "P6\n2 2\n255\n" + 4 raw RGB triples.
static const uint8_t ppm_p6_2x2[] = {0x50, 0x36, 0x0A, 0x32, 0x20, 0x32, 0x0A, 0x32,
                                     0x35, 0x35, 0x0A, 0xFF, 0x00, 0x00, 0x00, 0xFF,
                                     0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF};

// Minimal 2x2 Radiance HDR (RGBE): "#?RADIANCE" signature, mandatory
// "FORMAT=32-bit_rle_rgbe" token, blank line, "-Y 2 +X 2" resolution string, then raw
// (non run-length-encoded) RGBE data -- stb_image only takes the RLE scanline path for
// width in [8, 32768), so a 2-pixel-wide image goes through the flat read.
static const uint8_t hdr_2x2[] = {
    0x23, 0x3F, 0x52, 0x41, 0x44, 0x49, 0x41, 0x4E, 0x43, 0x45, 0x0A, 0x46, 0x4F, 0x52, 0x4D, 0x41,
    0x54, 0x3D, 0x33, 0x32, 0x2D, 0x62, 0x69, 0x74, 0x5F, 0x72, 0x6C, 0x65, 0x5F, 0x72, 0x67, 0x62,
    0x65, 0x0A, 0x0A, 0x2D, 0x59, 0x20, 0x32, 0x20, 0x2B, 0x58, 0x20, 0x32, 0x0A, 0x80, 0x00, 0x00,
    0x80, 0x00, 0x80, 0x00, 0x80, 0x00, 0x00, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80};

// Minimal 2x2 uncompressed 8-bit RGB PSD: "8BPS" signature, version 1, 3 channels,
// zero-length color-mode/image-resources/layer-mask sections, compression = none, then
// raw per-channel planes (R plane, then G, then B -- PSD stores channels separately,
// not interleaved).
static const uint8_t psd_2x2[] = {0x38, 0x42, 0x50, 0x53, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00,
                                  0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02,
                                  0x00, 0x08, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                                  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0x00, 0x80, 0x40,
                                  0x00, 0xFF, 0x80, 0x40, 0x00, 0x00, 0x80, 0x40};

// Minimal 2x2 uncompressed RGB Softimage PIC: magic + 84-byte filler + "PICT" marker
// (92 bytes in total), 2x2
// resolution, then a single non-chained uncompressed packet covering the R/G/B
// channels (channel mask 0xE0 -- no alpha, so comp comes back 3).
static const uint8_t pic_2x2[] = {
    0x53, 0x80, 0xF6, 0x34, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x50, 0x49,
    0x43, 0x54, 0x00, 0x02, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x08, 0x00, 0xE0, 0xFF, 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF};

void test_stb_extended_fallback_formats() {
    /* stb_image removed Softimage PIC support by 2.34. */
    ph_context_t *pic_ctx = NULL;
    ASSERT_OK(ph_create(&pic_ctx));
    ASSERT_INT_EQ(PH_ERR_UNSUPPORTED_FORMAT,
                  ph_load_from_memory(pic_ctx, pic_2x2, sizeof(pic_2x2)));
    ph_free(pic_ctx);

    struct {
        const char *name;
        const uint8_t *data;
        size_t len;
        int expect_w, expect_h, expect_min_ch;
    } cases[] = {
        {"tga", tga_2x2, sizeof(tga_2x2), 2, 2, 3},
        {"pgm (P5)", pgm_p5_2x2, sizeof(pgm_p5_2x2), 2, 2, 1},
        {"ppm (P6)", ppm_p6_2x2, sizeof(ppm_p6_2x2), 2, 2, 3},
        {"hdr", hdr_2x2, sizeof(hdr_2x2), 2, 2, 3},
        {"psd", psd_2x2, sizeof(psd_2x2), 2, 2, 3},
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        ph_context_t *ctx = NULL;
        ASSERT_OK(ph_create(&ctx));

        ph_image_info_t metadata;
        ASSERT_OK(ph_image_info_init(&metadata, sizeof(metadata)));
        ASSERT_OK(ph_probe_memory(cases[i].data, cases[i].len, &metadata));
        ASSERT_INT_EQ(cases[i].expect_w, metadata.width);
        ASSERT_INT_EQ(cases[i].expect_h, metadata.height);
        ASSERT_STR_EQ("stb", ph_format_decoder(metadata.format));
        ph_error_t err = ph_load_from_memory(ctx, cases[i].data, cases[i].len);
        if (err != PH_SUCCESS) {
            fprintf(stderr, "[FAIL] test_stb_extended_fallback_formats: %s failed with %d (%s)\n",
                    cases[i].name, err, ph_get_error_string(err));
            exit(1);
        }

        int w, h, ch;
        ph_context_get_dimensions(ctx, &w, &h, &ch);
        if (w != cases[i].expect_w || h != cases[i].expect_h || ch < cases[i].expect_min_ch) {
            fprintf(stderr,
                    "[FAIL] test_stb_extended_fallback_formats: %s decoded to %dx%d ch=%d, "
                    "expected %dx%d ch>=%d\n",
                    cases[i].name, w, h, ch, cases[i].expect_w, cases[i].expect_h,
                    cases[i].expect_min_ch);
            exit(1);
        }
        ASSERT_INT_EQ(1, ph_is_loaded(ctx));

        if (cases[i].data == hdr_2x2) {
            /* hdr/stb/2 reconstructs the midpoint of each RGBE interval. */
            static const uint8_t expected[] = {186, 15, 15,  15,  186, 15,
                                               15,  15, 186, 186, 186, 186};
            ASSERT_INT_EQ(3, ch);
            ASSERT_INT_EQ(0, memcmp(ctx->image.raw_rgb, expected, sizeof(expected)));
        }

        // Every one of these is a real color image, so a hash that needs color data
        // must succeed on it, the same contract exercised for BMP/GIF above.
        uint64_t hash = 0;
        ASSERT_OK(ph_compute_ahash(ctx, &hash));

        ph_free(ctx);
    }

    printf("test_stb_extended_fallback_formats: PASSED\n");
}

// Grayscale loading through the stb_image fallback, which is the one decoder path that
// cannot be configured away: BMP and GIF have no native backend in any build, so this
// exercises `*ch = req_comp` in ph_decode_stb_mem() (src/loader.c) whatever the native
// decoders are compiled in. The native JPEG/PNG grayscale paths are covered elsewhere in
// this file; in a stb-only build those tests hit this code too.
//
// Only the channel count is asserted against a reference: stb_image converts to gray with
// its own coefficients, so its pixel values are deliberately not compared with
// ph_to_grayscale()'s -- see check_png_backend_parity() for why that exactness is asked of
// libpng and not of stb.
void test_grayscale_via_stb_fallback() {
    struct {
        const char *name;
        const uint8_t *data;
        size_t len;
        int w, h;
    } cases[] = {
        {"bmp bottom-up", bmp_bottomup, sizeof(bmp_bottomup), 2, 2},
        {"bmp top-down", bmp_topdown, sizeof(bmp_topdown), 2, 2},
        {"gif", mini_gif, sizeof(mini_gif), 1, 1},
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        ph_context_t *ctx = NULL;
        ASSERT_OK(ph_create(&ctx));
        ASSERT_OK(ph_context_set_load_grayscale(ctx, 1));

        ph_error_t err = ph_load_from_memory(ctx, cases[i].data, cases[i].len);
        if (err != PH_SUCCESS) {
            fprintf(stderr, "[FAIL] test_grayscale_via_stb_fallback: %s failed with %d (%s)\n",
                    cases[i].name, err, ph_get_error_string(err));
            exit(1);
        }

        int w, h, ch;
        ph_context_get_dimensions(ctx, &w, &h, &ch);
        ASSERT_INT_EQ(cases[i].w, w);
        ASSERT_INT_EQ(cases[i].h, h);
        ASSERT_INT_EQ(1, ch); // the whole point: the request was honoured
        ASSERT_INT_EQ(1, ph_is_loaded(ctx));

        // A single-channel image really is single-channel as far as the rest of the
        // library is concerned: grayscale hashes work, colour ones refuse.
        uint64_t hash = 0;
        ASSERT_OK(ph_compute_ahash(ctx, &hash));
        ph_digest_t d;
        ASSERT_INT_EQ(PH_ERR_REQUIRES_COLOR, ph_compute_color_hash(ctx, &d));

        // Same buffer without the flag must come back with colour channels, so that the
        // assertion above is about the request and not about the fixture. The exact count
        // is the format's business -- stb hands back 3 for the BMPs and 4 for the GIF --
        // so what matters here is only that it is not 1.
        ph_context_t *rgb_ctx = NULL;
        ASSERT_OK(ph_create(&rgb_ctx));
        ASSERT_OK(ph_context_set_load_grayscale(rgb_ctx, 0));
        ASSERT_OK(ph_load_from_memory(rgb_ctx, cases[i].data, cases[i].len));
        int rw, rh, rc;
        ph_context_get_dimensions(rgb_ctx, &rw, &rh, &rc);
        ASSERT(rc >= 3);

        ph_free(rgb_ctx);
        ph_free(ctx);
    }

    printf("test_grayscale_via_stb_fallback: PASSED\n");
}

// "Only the first frame is decoded" is the documented contract for animated GIF (see
// ph_load_from_memory() in include/libphash.h). gif_two_frames below has two *visibly different*
// solid-color frames (red, then blue); gif_frame1_only is a separately hand-built single-frame GIF
// holding just the first one. If ph_load_from_memory() on the animated file ever started decoding
// the wrong frame -- last frame instead of first, for instance -- the two would stop
// matching while this test kept passing on either wrong answer alone, which is why the
// comparison is against a real "frame 1 only" fixture and not just against a known RGBA
// tuple.
//
// LZW-encoded with a minimal general-purpose GIF/LZW encoder (Python, not committed).
static const uint8_t gif_two_frames[] = {
    0x47, 0x49, 0x46, 0x38, 0x39, 0x61, 0x02, 0x00, 0x02, 0x00, 0x80, 0x00, 0x00, 0xFF,
    0x00, 0x00, 0x00, 0x00, 0xFF, 0x21, 0xF9, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x2C,
    0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x02, 0x00, 0x00, 0x02, 0x02, 0x84, 0x51, 0x00,
    0x21, 0xF9, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x2C, 0x00, 0x00, 0x00, 0x00, 0x02,
    0x00, 0x02, 0x00, 0x00, 0x02, 0x02, 0x8C, 0x53, 0x00, 0x3B};

static const uint8_t gif_frame1_only[] = {
    0x47, 0x49, 0x46, 0x38, 0x39, 0x61, 0x02, 0x00, 0x02, 0x00, 0x80, 0x00, 0x00, 0xFF, 0x00,
    0x00, 0x00, 0x00, 0xFF, 0x21, 0xF9, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x2C, 0x00, 0x00,
    0x00, 0x00, 0x02, 0x00, 0x02, 0x00, 0x00, 0x02, 0x02, 0x84, 0x51, 0x00, 0x3B};

// Same "first frame only" contract, for the native WebP decoder path: webp_anim_two_frames
// is a real animated WebP (built with `img2webp`, libwebp 1.6.0) holding a 4x4 red frame
// then a 4x4 blue one; webp_frame1_only is a standalone lossless WebP (built with `cwebp`)
// of just the red frame. The two encoders produce different containers -- VP8X+ANIM+ANMF
// for the animated file, a bare VP8L chunk for the standalone one -- which is deliberate:
// it means a passing comparison cannot be an accident of identical bytes, only of decoding
// to the same pixels.
static const uint8_t webp_anim_two_frames[] = {
    0x52, 0x49, 0x46, 0x46, 0x84, 0x00, 0x00, 0x00, 0x57, 0x45, 0x42, 0x50, 0x56, 0x50, 0x38, 0x58,
    0x0A, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x03, 0x00, 0x00, 0x41, 0x4E,
    0x49, 0x4D, 0x06, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x41, 0x4E, 0x4D, 0x46,
    0x28, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x03, 0x00, 0x00,
    0x64, 0x00, 0x00, 0x02, 0x56, 0x50, 0x38, 0x4C, 0x0F, 0x00, 0x00, 0x00, 0x2F, 0x03, 0xC0, 0x00,
    0x00, 0x07, 0x10, 0xE5, 0x8F, 0xFE, 0x07, 0x22, 0xA2, 0xFF, 0x01, 0x00, 0x41, 0x4E, 0x4D, 0x46,
    0x28, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x03, 0x00, 0x00,
    0x64, 0x00, 0x00, 0x00, 0x56, 0x50, 0x38, 0x4C, 0x0F, 0x00, 0x00, 0x00, 0x2F, 0x03, 0xC0, 0x00,
    0x00, 0x07, 0x10, 0xD1, 0xFE, 0xFE, 0x07, 0x22, 0xA2, 0xFF, 0x01, 0x00};

static const uint8_t webp_frame1_only[] = {0x52, 0x49, 0x46, 0x46, 0x1C, 0x00, 0x00, 0x00, 0x57,
                                           0x45, 0x42, 0x50, 0x56, 0x50, 0x38, 0x4C, 0x0F, 0x00,
                                           0x00, 0x00, 0x2F, 0x03, 0xC0, 0x00, 0x00, 0x07, 0x10,
                                           0xE5, 0x8F, 0xFE, 0x07, 0x22, 0xA2, 0xFF, 0x01, 0x00};

static uint64_t hash_of_buffer(const uint8_t *data, size_t len) {
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    ASSERT_OK(ph_load_from_memory(ctx, data, len));
    uint64_t hash = 0;
    ASSERT_OK(ph_compute_ahash(ctx, &hash));
    ph_free(ctx);
    return hash;
}

void test_animated_gif_first_frame_only() {
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    ASSERT_OK(ph_load_from_memory(ctx, gif_two_frames, sizeof(gif_two_frames)));

    int w, h, ch;
    ph_context_get_dimensions(ctx, &w, &h, &ch);
    ASSERT_INT_EQ(2, w);
    ASSERT_INT_EQ(2, h);
    ph_free(ctx);

    // The hash of the two-frame file must equal the hash of the standalone
    // first-frame-only file, and not just "some" stable value.
    uint64_t hash_multi = hash_of_buffer(gif_two_frames, sizeof(gif_two_frames));
    uint64_t hash_frame1 = hash_of_buffer(gif_frame1_only, sizeof(gif_frame1_only));
    ASSERT_INT_EQ(0, ph_hamming_distance(hash_multi, hash_frame1));

    printf("test_animated_gif_first_frame_only: PASSED\n");
}

// Animated WebP is refused, as documented on ph_load_from_memory(): this backend calls
// WebPGetInfo() + WebPDecodeRGBInto(), libwebp's *simple* decode API,
// which has no bitstream to decode at the RIFF top level for a VP8X+ANIM container --
// the actual pixels are one level down, in per-frame ANMF chunks, reachable only through
// the demux API (WebPAnimDecoder / WebPDemuxer), which this backend does not link. The
// dimension query still succeeds (VP8X carries the canvas size), but the decode call
// itself fails, so an animated WebP is refused outright rather than decoding its first
// frame. The fixture is a real two-frame file built with `img2webp` (libwebp 1.6.0).
// Decoding the first frame would mean linking libwebp's demux library and decoding
// through WebPAnimDecoder.
void test_webp_animated_first_frame_only_or_skip() {
    if (!ph_get_build_features()->native_webp) {
        printf("test_webp_animated_first_frame_only_or_skip: SKIPPED (no WebP decoder in "
               "this build)\n");
        return;
    }

    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    ph_error_t err = ph_load_from_memory(ctx, webp_anim_two_frames, sizeof(webp_anim_two_frames));
    ASSERT_INT_EQ(PH_ERR_CORRUPT_DATA, err);
    ph_free(ctx);

    // The standalone single-frame fixture (same pixels, no ANIM container) decodes fine,
    // confirming the failure above is about the container, not the fixture being broken.
    ph_context_t *ctx2 = NULL;
    ASSERT_OK(ph_create(&ctx2));
    ASSERT_OK(ph_load_from_memory(ctx2, webp_frame1_only, sizeof(webp_frame1_only)));
    ph_free(ctx2);

    printf("test_webp_animated_first_frame_only_or_skip: PASSED (documents a real gap: "
           "animated WebP is rejected, not decoded to its first frame -- see comment)\n");
}

// TIFF is not supported (README.md says so: stb_image has no TIFF support). Both byte
// orders reach ph_can_read_stb() -- which accepts every
// magic except WebP's -- so they fall through to stb_image, which recognizes neither
// signature and fails with its generic "unknown image type", landing on
// PH_ERR_UNSUPPORTED_FORMAT and not some other/generic error.
void test_tiff_unsupported() {
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));

    static const uint8_t tiff_le[] = {0x49, 0x49, 0x2A, 0x00, 0x08, 0x00, 0x00, 0x00};
    ph_error_t err = ph_load_from_memory(ctx, tiff_le, sizeof(tiff_le));
    ASSERT_INT_EQ(PH_ERR_UNSUPPORTED_FORMAT, err);
    ASSERT(strlen(ph_get_last_error_message(ctx)) > 0);

    static const uint8_t tiff_be[] = {0x4D, 0x4D, 0x00, 0x2A, 0x00, 0x00, 0x00, 0x08};
    err = ph_load_from_memory(ctx, tiff_be, sizeof(tiff_be));
    ASSERT_INT_EQ(PH_ERR_UNSUPPORTED_FORMAT, err);
    ASSERT(strlen(ph_get_last_error_message(ctx)) > 0);

    ph_free(ctx);
    printf("test_tiff_unsupported: PASSED\n");
}

void test_bmp_negative_height_not_too_large() {
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));

    // Default max_pixels (256 Mpix) must not reject a 2x2 top-down BMP just
    // because its header height is negative.
    ph_error_t err = ph_load_from_memory(ctx, bmp_topdown, sizeof(bmp_topdown));
    ASSERT_INT_EQ(PH_SUCCESS, err);

    // Same fixture via ph_load_from_file(), which reaches the same pre-check
    // through the shared decode path.
    const char *tmp_path = "/tmp/libphash_test_topdown.bmp";
    FILE *f = fopen(tmp_path, "wb");
    if (f) {
        fwrite(bmp_topdown, 1, sizeof(bmp_topdown), f);
        fclose(f);
        err = ph_load_from_file(ctx, tmp_path);
        ASSERT_INT_EQ(PH_SUCCESS, err);
        remove(tmp_path);
    }

    ph_free(ctx);
    printf("test_bmp_negative_height_not_too_large: PASSED\n");
}

// The per-dimension cap is not a PNG matter: any format can declare an absurd aspect
// ratio that slips under the area limit and still asks the decoder for a single
// enormous row. BMP is the case reachable in every build -- it has no native backend,
// so it always goes through stb_image.
static void patch_bmp_dimensions(uint8_t *hdr, int32_t w, int32_t h) {
    for (int i = 0; i < 4; i++) {
        hdr[18 + i] = (uint8_t)(((uint32_t)w >> (8 * i)) & 0xFF);
        hdr[22 + i] = (uint8_t)(((uint32_t)h >> (8 * i)) & 0xFF);
    }
}

void test_bmp_extreme_aspect_ratio_rejected() {
    uint8_t bmp[sizeof(bmp_bottomup)];
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));

    // 2000000 x 10 = 20 Mpix, comfortably inside the default 256 Mpix area limit,
    // yet twice the per-dimension cap.
    memcpy(bmp, bmp_bottomup, sizeof(bmp));
    patch_bmp_dimensions(bmp, 2000000, 10);
    ASSERT_INT_EQ(PH_ERR_IMAGE_TOO_LARGE, ph_load_from_memory(ctx, bmp, sizeof(bmp)));
    ASSERT_INT_EQ(0, ph_is_loaded(ctx));

    // Tall variant of the same shape.
    memcpy(bmp, bmp_bottomup, sizeof(bmp));
    patch_bmp_dimensions(bmp, 10, 2000000);
    ASSERT_INT_EQ(PH_ERR_IMAGE_TOO_LARGE, ph_load_from_memory(ctx, bmp, sizeof(bmp)));

    // Disabling the area limit must not lift the dimension cap with it.
    ph_context_set_max_pixels(ctx, 0);
    memcpy(bmp, bmp_bottomup, sizeof(bmp));
    patch_bmp_dimensions(bmp, 2000000, 10);
    ASSERT_INT_EQ(PH_ERR_IMAGE_TOO_LARGE, ph_load_from_memory(ctx, bmp, sizeof(bmp)));

    // A top-down BMP declares a negative height; its magnitude is what the cap is
    // applied to, so this must be rejected for its size and not for its sign.
    memcpy(bmp, bmp_bottomup, sizeof(bmp));
    patch_bmp_dimensions(bmp, 10, -2000000);
    ASSERT_INT_EQ(PH_ERR_IMAGE_TOO_LARGE, ph_load_from_memory(ctx, bmp, sizeof(bmp)));

    // Exactly at the cap is allowed through the size check; the load still fails,
    // on the truncated pixel data, which is a different and honest complaint.
    memcpy(bmp, bmp_bottomup, sizeof(bmp));
    patch_bmp_dimensions(bmp, 1000000, 1);
    ASSERT(ph_load_from_memory(ctx, bmp, sizeof(bmp)) != PH_ERR_IMAGE_TOO_LARGE);

    ph_free(ctx);
    printf("test_bmp_extreme_aspect_ratio_rejected: PASSED\n");
}

// The stb_image fallback reports failures as an English sentence, not a code, so
// src/loader.c has to recognize the sentence that means "nothing here looked like an
// image" and separate it from every sentence that means "recognized, but broken". That
// mapping is pinned to the literals in vendor/stb_image.h, and it fails silently: a
// reworded string in a vendored update would quietly turn every unsupported buffer into
// PH_ERR_CORRUPT_DATA.
//
// This test is therefore meant to break on a vendor bump. If it does, re-read the
// strings out of the new stb_image.h and update ph_stb_unsupported_reasons[] in
// src/loader.c -- do not relax the assertions.
void test_stb_failure_classification() {
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));

    // Not any format stb_image tests for: "unknown image type" -> unsupported.
    const uint8_t junk[] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
                            0x88, 0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF};
    ASSERT_INT_EQ(PH_ERR_UNSUPPORTED_FORMAT, ph_load_from_memory(ctx, junk, sizeof(junk)));

    // A BMP whose DIB header size is nonsense stops looking like a BMP at all, so it
    // reaches the same "unknown image type" and must land on the same code.
    uint8_t bmp[sizeof(bmp_bottomup)];
    memcpy(bmp, bmp_bottomup, sizeof(bmp));
    bmp[14] = 0x99; // DIB header size
    ASSERT_INT_EQ(PH_ERR_UNSUPPORTED_FORMAT, ph_load_from_memory(ctx, bmp, sizeof(bmp)));

    // The other half of the mapping, which is what a silent degradation would collapse
    // into: a recognized format that cannot be decoded stays PH_ERR_CORRUPT_DATA. This
    // BMP is well-formed down to its bit depth, which is 7.
    memcpy(bmp, bmp_bottomup, sizeof(bmp));
    bmp[28] = 7;
    bmp[29] = 0;
    ASSERT_INT_EQ(PH_ERR_CORRUPT_DATA, ph_load_from_memory(ctx, bmp, sizeof(bmp)));

    // A failure always leaves a reason behind, whichever side of the mapping it took.
    ASSERT(ph_get_last_error_message(ctx) != NULL);
    ASSERT(ph_get_last_error_message(ctx)[0] != '\0');

    ph_free(ctx);
    printf("test_stb_failure_classification: PASSED\n");
}

static unsigned char *read_whole_file(const char *path, size_t *out_size) {
    FILE *f = fopen(path, "rb");
    ASSERT_PTR_NOT_NULL(f);
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    ASSERT(size > 0);
    unsigned char *buf = (unsigned char *)malloc((size_t)size);
    ASSERT_PTR_NOT_NULL(buf);
    ASSERT(fread(buf, 1, (size_t)size, f) == (size_t)size);
    fclose(f);
    *out_size = (size_t)size;
    return buf;
}

// A PNG asked for as gray decodes, with the requested channel count, and the native
// backend's gray is the library's own ph_to_grayscale() applied to the RGB decode of the
// same file, byte for byte -- so a build's PNG decoder does not change what gets hashed.
static void check_png_backend_parity(const char *path) {
    size_t size = 0;
    unsigned char *buf = read_whole_file(path, &size);

    int rw = 0, rh = 0, rc = 0;
    ph_error_t err = PH_SUCCESS;
    uint8_t *rgb =
        ph_decode_buffer(buf, size, &rw, &rh, &rc, 0, 0, PH_DECODE_SCALE_FULL, &err, NULL, 0);
    ASSERT_PTR_NOT_NULL(rgb);
    ASSERT_INT_EQ(PH_SUCCESS, err);
    ASSERT_INT_EQ(3, rc);

    int gw = 0, gh = 0, gc = 0;
    err = PH_SUCCESS;
    uint8_t *gray =
        ph_decode_buffer(buf, size, &gw, &gh, &gc, 1, 0, PH_DECODE_SCALE_FULL, &err, NULL, 0);
    ASSERT_PTR_NOT_NULL(gray);
    ASSERT_INT_EQ(PH_SUCCESS, err);

    // Same geometry, and exactly the channel count that was asked for.
    ASSERT_INT_EQ(rw, gw);
    ASSERT_INT_EQ(rh, gh);
    ASSERT_INT_EQ(1, gc);

    if (ph_get_build_features()->native_png) {
        // The native backend must reproduce the library's own conversion
        // byte for byte. (stb_image, the fallback backend, converts with its
        // own coefficients, so this exactness is only required of libpng.)
        size_t num_pixels = (size_t)rw * (size_t)rh;
        uint8_t *reference = (uint8_t *)malloc(num_pixels);
        ASSERT_PTR_NOT_NULL(reference);
        ph_to_grayscale(NULL, rgb, rw, rh, rc, reference);
        for (size_t i = 0; i < num_pixels; i++) {
            if (gray[i] != reference[i]) {
                fprintf(stderr,
                        "[FAIL] %s: decoder grayscale differs from ph_to_grayscale at "
                        "pixel %zu (%d vs %d)\n",
                        path, i, (int)gray[i], (int)reference[i]);
                exit(1);
            }
        }
        free(reference);
    }

    ph_free_image(rgb);
    ph_free_image(gray);
    free(buf);
}

// Consequence of the byte-level parity above, checked at the level a user sees:
// a hash taken from the decoder's grayscale output equals the hash taken from the
// RGB decode, so switching PNG backends cannot move a stored hash.
static void check_png_gray_hash_parity(const char *path) {
    if (!ph_get_build_features()->native_png) {
        return; // stb_image uses different conversion coefficients; see above.
    }

    ph_context_t *rgb_ctx = NULL;
    ph_context_t *gray_ctx = NULL;
    ASSERT_OK(ph_create(&rgb_ctx));
    ASSERT_OK(ph_create(&gray_ctx));
    ph_context_set_load_grayscale(rgb_ctx, 0);
    ph_context_set_load_grayscale(gray_ctx, 1);
    ASSERT_OK(ph_load_from_file(rgb_ctx, path));
    ASSERT_OK(ph_load_from_file(gray_ctx, path));

    uint64_t a_rgb = 0, a_gray = 0, d_rgb = 0, d_gray = 0, p_rgb = 0, p_gray = 0;
    ASSERT_OK(ph_compute_ahash(rgb_ctx, &a_rgb));
    ASSERT_OK(ph_compute_ahash(gray_ctx, &a_gray));
    ASSERT_OK(ph_compute_dhash(rgb_ctx, &d_rgb));
    ASSERT_OK(ph_compute_dhash(gray_ctx, &d_gray));
    ASSERT_OK(ph_compute_phash(rgb_ctx, &p_rgb));
    ASSERT_OK(ph_compute_phash(gray_ctx, &p_gray));

    ASSERT_INT_EQ(0, ph_hamming_distance(a_rgb, a_gray));
    ASSERT_INT_EQ(0, ph_hamming_distance(d_rgb, d_gray));
    ASSERT_INT_EQ(0, ph_hamming_distance(p_rgb, p_gray));

    ph_free(rgb_ctx);
    ph_free(gray_ctx);
}

void test_png_grayscale_backend_parity() {
    check_png_backend_parity(TEST_DATA_DIR "/photo.png");
    check_png_backend_parity(TEST_DATA_DIR "/photo_complex.png");
    check_png_gray_hash_parity(TEST_DATA_DIR "/photo.png");
    check_png_gray_hash_parity(TEST_DATA_DIR "/photo_complex.png");
    printf("test_png_grayscale_backend_parity: PASSED\n");
}

// A broken PNG must be reported with the decoder's own reason, not swallowed: a
// discarded return code would turn every cause into a bare -8.
void test_png_decode_error_is_reported() {
    size_t size = 0;
    unsigned char *buf = read_whole_file(TEST_DATA_DIR "/photo.png", &size);
    ASSERT(size > 64);

    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));

    for (int gray = 0; gray <= 1; gray++) {
        ph_context_set_load_grayscale(ctx, gray);
        // Valid signature and IHDR, truncated body: recognized as PNG, undecodable.
        ph_error_t err = ph_load_from_memory(ctx, buf, 40);
        ASSERT_INT_EQ(PH_ERR_CORRUPT_DATA, err);
        ASSERT(strlen(ph_get_last_error_message(ctx)) > 0);
    }

    ph_free(ctx);
    free(buf);
    printf("test_png_decode_error_is_reported: PASSED\n");
}

/* A truncated file gets the same answer in every build. stb_image (the only JPEG/PNG
 * decoder of a minimal build) on its own decodes what it can of a half-downloaded file
 * and reports success -- a pHash 30 bits away from the real one at 5 % of the bytes --
 * while the native decoders call the same bytes corrupt; the container-completeness
 * check gives it the native decoders' answer. */
static void check_truncations(const char *path, int format_available) {
    size_t size = 0;
    unsigned char *full = read_whole_file(path, &size);
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));

    static const int percent[] = {99, 90, 75, 50, 25, 10, 5};
    for (size_t i = 0; i < sizeof(percent) / sizeof(percent[0]); i++) {
        size_t cut = size * (size_t)percent[i] / 100;
        ph_error_t err = ph_load_from_memory(ctx, full, cut);
        ph_error_t want = format_available ? PH_ERR_CORRUPT_DATA : PH_ERR_DECODER_UNAVAILABLE;
        if (err != want) {
            fprintf(stderr, "[FAIL] %s cut to %d%% (%zu of %zu bytes): expected %d, got %d\n", path,
                    percent[i], cut, size, (int)want, (int)err);
            exit(1);
        }
        ASSERT_INT_EQ(0, ph_is_loaded(ctx));
    }

    /* Bytes after the container's end are not truncation: the image loads and hashes as
     * the intact file does. */
    if (format_available) {
        uint64_t intact = 0, padded = 0;
        ASSERT_OK(ph_load_from_memory(ctx, full, size));
        ASSERT_OK(ph_compute_ahash(ctx, &intact));
        unsigned char *longer = (unsigned char *)malloc(size + 64);
        ASSERT_PTR_NOT_NULL(longer);
        memcpy(longer, full, size);
        memset(longer + size, 0xA5, 64);
        ASSERT_OK(ph_load_from_memory(ctx, longer, size + 64));
        ASSERT_OK(ph_compute_ahash(ctx, &padded));
        ASSERT_UINT64_EQ(intact, padded);
        free(longer);
    }

    ph_free(ctx);
    free(full);
}

/* Native decoders can reject these inputs before the common completeness
 * check runs. Exercise that check independently of the decoder. */
static void test_jpeg_marker_boundaries(void) {
    static const uint8_t markers[] = {
        0xFF, 0xD8, 0x12, 0xFF, 0xFF, 0x01, 0xFF, 0xD0, 0xFF, 0x00, 0xFF, 0xE1,
        0,    4,    0xFF, 0xD9, /* embedded EOI inside a segment */
        0xFF, 0xDA, 0,    2,    0x12, 0xFF, 0,    0xD9, 0xFF, 0xD4, 0xFF, 0xD9};
    for (size_t n = 0; n < sizeof(markers); n++) {
        ASSERT(!ph_jpeg_reaches_eoi(markers, n));
    }
    ASSERT(ph_jpeg_reaches_eoi(markers, sizeof(markers)));
    static const uint8_t short_segment[] = {0xFF, 0xD8, 0xFF, 0xE0, 0, 1, 0xFF, 0xD9};
    ASSERT(!ph_jpeg_reaches_eoi(short_segment, sizeof(short_segment)));
    ASSERT(!ph_jpeg_reaches_eoi(markers + 1, sizeof(markers) - 1));
    ASSERT(!ph_jpeg_reaches_eoi(markers + 3, sizeof(markers) - 3));
    PASS("test_jpeg_marker_boundaries");
}

void test_truncated_input_rejected_in_every_build() {
    check_truncations(TEST_DATA_DIR "/photo.jpeg", 1);
    check_truncations(TEST_DATA_DIR "/photo.png", 1);
    check_truncations(TEST_DATA_DIR "/photo_complex.png", 1);
    check_truncations(TEST_DATA_DIR "/photo.webp", ph_get_build_features()->native_webp);

    /* An EXIF thumbnail carries its own end-of-image marker. It must not stand in for the
     * main image's: splice one into a JPEG and cut the main image short. */
    size_t size = 0;
    unsigned char *full = read_whole_file(TEST_DATA_DIR "/photo.jpeg", &size);
    static const unsigned char app1_with_eoi[] = {0xFF, 0xE1, 0x00, 0x0C, 'E',  'x',  'i',
                                                  'f',  0x00, 0x00, 0xFF, 0xD8, 0xFF, 0xD9};
    size_t spliced_len = size + sizeof(app1_with_eoi);
    unsigned char *spliced = (unsigned char *)malloc(spliced_len);
    ASSERT_PTR_NOT_NULL(spliced);
    memcpy(spliced, full, 2);
    memcpy(spliced + 2, app1_with_eoi, sizeof(app1_with_eoi));
    memcpy(spliced + 2 + sizeof(app1_with_eoi), full + 2, size - 2);
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    ASSERT_OK(ph_load_from_memory(ctx, spliced, spliced_len));
    ASSERT_INT_EQ(PH_ERR_CORRUPT_DATA, ph_load_from_memory(ctx, spliced, spliced_len / 2));
    ph_free(ctx);
    free(spliced);
    free(full);

    printf("test_truncated_input_rejected_in_every_build: PASSED\n");
}

static uint32_t png_crc32(const uint8_t *p, size_t n) {
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) {
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
        }
    }
    return c ^ 0xFFFFFFFFu;
}

static void put_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

/* A header that stb_image refuses for its size is too large, not corrupt, and every
 * build says so. stb checks the size inside stbi_info(), so the header never reaches the
 * library's own pixel-limit check and the refusal arrives as the reason "too large",
 * which must map to PH_ERR_IMAGE_TOO_LARGE, as the native PNG decoders answer the same
 * header; the stb build pins the literal (a vendor bump that rewords it fails here). */
void test_stb_too_large_is_image_too_large() {
    static const uint32_t sides[] = {20000, 46341, 65536};
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    for (size_t i = 0; i < sizeof(sides) / sizeof(sides[0]); i++) {
        /* Signature, IHDR, an empty IDAT (libpng reads the header up to the first IDAT
         * before it judges the size), IEND. */
        uint8_t png[8 + 25 + 12 + 12];
        static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
        memcpy(png, sig, 8);
        uint8_t *ihdr = png + 8;
        put_be32(ihdr, 13);
        memcpy(ihdr + 4, "IHDR", 4);
        put_be32(ihdr + 8, sides[i]);
        put_be32(ihdr + 12, sides[i]);
        ihdr[16] = 8; /* bit depth */
        ihdr[17] = 2; /* RGB */
        ihdr[18] = ihdr[19] = ihdr[20] = 0;
        put_be32(ihdr + 21, png_crc32(ihdr + 4, 17));
        uint8_t *idat = ihdr + 25;
        put_be32(idat, 0);
        memcpy(idat + 4, "IDAT", 4);
        put_be32(idat + 8, png_crc32(idat + 4, 4));
        uint8_t *iend = idat + 12;
        put_be32(iend, 0);
        memcpy(iend + 4, "IEND", 4);
        put_be32(iend + 8, png_crc32(iend + 4, 4));

        ph_error_t err = ph_load_from_memory(ctx, png, sizeof(png));
        if (err != PH_ERR_IMAGE_TOO_LARGE) {
            fprintf(stderr, "[FAIL] %ux%u PNG header: expected %d, got %d (%s)\n",
                    (unsigned)sides[i], (unsigned)sides[i], (int)PH_ERR_IMAGE_TOO_LARGE, (int)err,
                    ph_get_last_error_message(ctx));
            exit(1);
        }
    }
    ph_free(ctx);
    printf("test_stb_too_large_is_image_too_large: PASSED\n");
}

/* PNM is decoded by stb_image in every build, so these reach the stb path's own limit
 * checks even where PNG and JPEG go to native decoders. */
static size_t build_pnm(uint8_t *out, size_t cap, const char *magic, unsigned w, unsigned h,
                        size_t body) {
    int n = snprintf((char *)out, cap, "%s\n%u %u\n255\n", magic, w, h);
    ASSERT(n > 0 && (size_t)n + body <= cap);
    memset(out + n, 0x80, body);
    return (size_t)n + body;
}

void test_stb_path_limits() {
    uint8_t buf[64];
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));

    /* A 4x3 grey PGM: loads, and is refused one pixel under its size by the header check. */
    size_t n = build_pnm(buf, sizeof(buf), "P5", 4, 3, 12);
    ASSERT_OK(ph_load_from_memory(ctx, buf, n));
    ASSERT_OK(ph_context_set_max_pixels(ctx, 11));
    ASSERT_INT_EQ(PH_ERR_IMAGE_TOO_LARGE, ph_load_from_memory(ctx, buf, n));

    /* 30000 x 30000 RGB: within the pixel ceiling with no limit of the caller's own, but its
     * 2.7e9 bytes are more than stb_image allocates; its "too large" reason maps to
     * PH_ERR_IMAGE_TOO_LARGE. Only the header is present -- it is refused before any
     * allocation. */
    ASSERT_OK(ph_context_set_max_pixels(ctx, 0));
    n = build_pnm(buf, sizeof(buf), "P6", 30000, 30000, 8);
    ph_error_t err = ph_load_from_memory(ctx, buf, n);
    ASSERT_MSG(err == PH_ERR_IMAGE_TOO_LARGE, "30000x30000 PPM: %d (%s)", err,
               ph_get_last_error_message(ctx));

    ph_free(ctx);
    PASS("test_stb_path_limits");
}

// A decoder can accept a header that declares zero width or height -- stb_image's HDR
// reader takes "+X 0", or "+X X 4", whose width strtol() reads as 0 -- and return an
// image with no pixels. A load never succeeds with one: every hash would describe nothing.
static void test_zero_dimension_rejected(void) {
    static const char *const headers[] = {
        "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 4 +X 0\n",
        "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 4 +X X 4\n",
        "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 0 +X 4\n",
    };
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    for (size_t i = 0; i < sizeof(headers) / sizeof(headers[0]); i++) {
        uint8_t buf[256];
        size_t n = strlen(headers[i]);
        memcpy(buf, headers[i], n);
        memset(buf + n, 0x80, 64); /* pixel data, should the decoder read any */
        n += 64;
        ph_error_t err = ph_load_from_memory(ctx, buf, n);
        ASSERT_MSG(err == PH_ERR_CORRUPT_DATA, "header %zu: %d (%s)", i, err,
                   ph_get_last_error_message(ctx));
        int w = -1, h = -1;
        ph_context_get_dimensions(ctx, &w, &h, NULL);
        ASSERT_INT_EQ(0, w);
        ASSERT_INT_EQ(0, h);
    }
    ph_free(ctx);
    PASS("test_zero_dimension_rejected");
}

// An image whose pixel data stops short of what its header declares is corrupt, in every
// format: a decoder that hands back the image anyway hands back pixels nobody wrote, and
// the hash of the same bytes would differ from load to load. Every cut of the TGA and HDR
// fixtures above that keeps the header and loses some pixel data: uncompressed TGA rows
// and flat (width below 8) HDR pixels are each read as one block.
static void test_truncated_pixel_data_rejected(void) {
    struct {
        const char *name;
        const uint8_t *data;
        size_t len, header_len;
    } cases[] = {
        {"tga", tga_2x2, sizeof(tga_2x2), 18},
        {"hdr", hdr_2x2, sizeof(hdr_2x2), 45},
    };

    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        for (size_t n = cases[i].header_len; n < cases[i].len; n++) {
            ph_error_t err = ph_load_from_memory(ctx, cases[i].data, n);
            ASSERT_MSG(err == PH_ERR_CORRUPT_DATA, "%s cut to %zu of %zu bytes: %d (%s)",
                       cases[i].name, n, cases[i].len, err, ph_get_last_error_message(ctx));
            ASSERT_INT_EQ(0, ph_is_loaded(ctx));
        }
    }
    ph_free(ctx);
    PASS("test_truncated_pixel_data_rejected");
}

/* Simulate a decoder accepting a header the metadata probe cannot parse. */
static void test_metadata_fallback(void) {
    const uint8_t header[] = {0xFF, 0xD8};
    for (int channels = 1; channels <= 4; channels++) {
        ph_image_info_t info;
        ph_describe_decoded_image(header, sizeof(header), 23, 17, channels, &info);
        ASSERT_INT_EQ(PH_FORMAT_JPEG, info.format);
        ASSERT_INT_EQ(23, info.width);
        ASSERT_INT_EQ(17, info.height);
        ASSERT_INT_EQ(channels, info.channels);
        ASSERT_INT_EQ(channels % 2 == 0, info.has_alpha);
        ASSERT_INT_EQ(1, info.orientation);
    }
}

int main() {
    test_metadata_fallback();
    test_stb_path_limits();
    test_jpeg_marker_boundaries();
    test_truncated_input_rejected_in_every_build();
    test_stb_too_large_is_image_too_large();
    test_jpeg_loading();
    test_png_loading();
    test_webp_loading_or_unavailable();
    test_corrupted_loading();
    test_grayscale_loading();
    test_png_grayscale_backend_parity();
    test_png_decode_error_is_reported();
    test_memory_loading();
    test_loader_edge_cases();
    test_stb_fallback_formats();
    test_stb_extended_fallback_formats();
    test_animated_gif_first_frame_only();
    test_webp_animated_first_frame_only_or_skip();
    test_tiff_unsupported();
    test_grayscale_via_stb_fallback();
    test_bmp_negative_height_not_too_large();
    test_bmp_extreme_aspect_ratio_rejected();
    test_stb_failure_classification();
    test_zero_dimension_rejected();
    test_truncated_pixel_data_rejected();
    return 0;
}
