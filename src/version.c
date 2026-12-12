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

/* The same macros select the backends, so neither these nor ph_get_build_info() can claim
 * a decoder that was not compiled in. */
PH_API int ph_can_use_jpeg(void) {
#if defined(PH_USE_LIBJPEG_TURBO)
    return 1;
#else
    return 0;
#endif
}

PH_API int ph_can_use_png(void) {
#if defined(PH_USE_LIBPNG)
    return 1;
#else
    return 0;
#endif
}

PH_API int ph_can_use_webp(void) {
#if defined(PH_USE_WEBP)
    return 1;
#else
    return 0;
#endif
}

/* Advance only the affected format/backend pair when decoded pixels change. */
PH_API const char *ph_decoder_revision(const char *format) {
    if (!format) {
        return NULL;
    }
    if (strcmp(format, "jpeg") == 0) {
        return ph_can_use_jpeg() ? "jpeg/libjpeg-turbo/1" : "jpeg/stb/1";
    }
    if (strcmp(format, "png") == 0) {
        return ph_can_use_png() ? "png/libpng/1" : "png/stb/1";
    }
    if (strcmp(format, "webp") == 0) {
        return ph_can_use_webp() ? "webp/libwebp/1" : NULL;
    }

    static const struct {
        const char *format;
        const char *revision;
    } fallback[] = {
        {"bmp", "bmp/stb/1"}, {"gif", "gif/stb/1"}, {"tga", "tga/stb/1"}, {"psd", "psd/stb/1"},
        {"hdr", "hdr/stb/1"}, {"pic", "pic/stb/1"}, {"pnm", "pnm/stb/1"},
    };

    for (size_t i = 0; i < sizeof(fallback) / sizeof(fallback[0]); ++i) {
        if (strcmp(format, fallback[i].format) == 0) {
            return fallback[i].revision;
        }
    }
    return NULL;
}

PH_API const char *ph_get_build_info(void) {
    return "version=" PH_VERSION_STRING " jpeg=" PH_BUILD_JPEG " png=" PH_BUILD_PNG
           " webp=" PH_BUILD_WEBP " zlib=" PH_BUILD_ZLIB " threads=" PH_BUILD_THREADS
           " simd=" PH_BUILD_SIMD " mock=" PH_BUILD_MOCK;
}
