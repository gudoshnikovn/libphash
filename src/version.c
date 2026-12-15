#include "libphash.h"
#include "phash_version.h"

#include <string.h>

PH_API const char *ph_version(void) { return PH_VERSION_STRING; }

PH_API int ph_version_number(void) { return PH_VERSION_NUMBER; }

/* Every piece is decided by the preprocessor, so the whole line is one string literal:
 * nothing to allocate, nothing to get wrong at run time. The PH_USE_* and
 * PH_ENABLE_* macros are the same ones that select the code, so the line cannot claim
 * a backend that was not compiled in. */
#if defined(PH_USE_LIBJPEG_TURBO)
#    define PH_BUILD_JPEG "libjpeg-turbo"
#else
#    define PH_BUILD_JPEG "stb"
#endif
#if defined(PH_USE_LIBPNG)
#    define PH_BUILD_PNG "libpng"
#else
#    define PH_BUILD_PNG "stb"
#endif
#if defined(PH_USE_WEBP)
#    define PH_BUILD_WEBP "libwebp"
#else
#    define PH_BUILD_WEBP "none"
#endif
#if defined(PH_USE_ZLIB_NG)
#    define PH_BUILD_ZLIB "zlib-ng"
#elif defined(PH_USE_LIBPNG)
#    define PH_BUILD_ZLIB "zlib"
#else
#    define PH_BUILD_ZLIB "none"
#endif
#if defined(PH_ENABLE_THREADS)
#    define PH_BUILD_THREADS "on"
#else
#    define PH_BUILD_THREADS "off"
#endif
#if defined(__AVX2__)
#    define PH_BUILD_SIMD "avx2"
#elif defined(__SSE4_2__)
#    define PH_BUILD_SIMD "sse4.2"
#elif defined(__ARM_NEON) || defined(__ARM_NEON__)
#    define PH_BUILD_SIMD "neon"
#else
#    define PH_BUILD_SIMD "none"
#endif
#if defined(PH_ENABLE_MOCK_BACKEND)
#    define PH_BUILD_MOCK "on"
#else
#    define PH_BUILD_MOCK "off"
#endif

static const ph_build_features_t features = {
    .struct_size = sizeof(ph_build_features_t),
    .simd = PH_BUILD_SIMD,
    .zlib = PH_BUILD_ZLIB,
#ifdef PH_ENABLE_THREADS
    .threads = 1,
#endif
#ifdef PH_ENABLE_MOCK_BACKEND
    .mock = 1,
#endif
#ifdef PH_USE_LIBJPEG_TURBO
    .native_jpeg = 1,
#endif
#ifdef PH_USE_LIBPNG
    .native_png = 1,
#endif
#ifdef PH_USE_WEBP
    .native_webp = 1,
#endif
    .description = "version=" PH_VERSION_STRING " jpeg=" PH_BUILD_JPEG " png=" PH_BUILD_PNG
                   " webp=" PH_BUILD_WEBP " zlib=" PH_BUILD_ZLIB " threads=" PH_BUILD_THREADS
                   " simd=" PH_BUILD_SIMD " mock=" PH_BUILD_MOCK};

PH_API const ph_build_features_t *ph_get_build_features(void) { return &features; }

PH_API int ph_can_use_jpeg(void) { return features.native_jpeg; }

PH_API int ph_can_use_png(void) { return features.native_png; }

PH_API int ph_can_use_webp(void) { return features.native_webp; }

PH_API const char *ph_get_build_info(void) { return features.description; }

static const struct {
    const char *name;
    const char *decoder;
    const char *revision;
} formats[] = {
    [PH_FORMAT_UNKNOWN] = {"unknown", NULL, NULL},
    [PH_FORMAT_JPEG] = {"jpeg", PH_BUILD_JPEG, "jpeg/" PH_BUILD_JPEG "/1"},
    [PH_FORMAT_PNG] = {"png", PH_BUILD_PNG, "png/" PH_BUILD_PNG "/1"},
#ifdef PH_USE_WEBP
    [PH_FORMAT_WEBP] = {"webp", PH_BUILD_WEBP, "webp/" PH_BUILD_WEBP "/1"},
#else
    [PH_FORMAT_WEBP] = {"webp", NULL, NULL},
#endif
    [PH_FORMAT_BMP] = {"bmp", "stb", "bmp/stb/1"},
    [PH_FORMAT_GIF] = {"gif", "stb", "gif/stb/1"},
    [PH_FORMAT_TGA] = {"tga", "stb", "tga/stb/1"},
    [PH_FORMAT_PSD] = {"psd", "stb", "psd/stb/1"},
    [PH_FORMAT_HDR] = {"hdr", "stb", "hdr/stb/2"},
    [PH_FORMAT_PNM] = {"pnm", "stb", "pnm/stb/1"},
};

static size_t format_index(ph_format_t format) {
    return (unsigned)format < sizeof(formats) / sizeof(formats[0]) ? (size_t)format : 0;
}

PH_API const char *ph_format_name(ph_format_t format) { return formats[format_index(format)].name; }

PH_API const char *ph_format_decoder(ph_format_t format) {
    return formats[format_index(format)].decoder;
}

PH_API int ph_format_supported(ph_format_t format) { return ph_format_decoder(format) != NULL; }

/* Advance only the affected format/backend pair when decoded pixels change. */
PH_API const char *ph_decoder_revision(const char *format) {
    if (!format) {
        return NULL;
    }
    for (size_t i = 1; i < sizeof(formats) / sizeof(formats[0]); ++i) {
        if (strcmp(format, formats[i].name) == 0) {
            return formats[i].revision;
        }
    }
    return NULL;
}
