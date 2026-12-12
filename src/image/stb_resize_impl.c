/* stb's own code, not ours: the stricter warnings the library is built with
 * (CMakeLists.txt, PHASH_LIBRARY_WARNING_CANDIDATES) are silenced for this file, which
 * holds nothing else. */
#if defined(__GNUC__)
#    pragma GCC diagnostic ignored "-Wcast-qual"
#    pragma GCC diagnostic ignored "-Wfloat-equal"
#    pragma GCC diagnostic ignored "-Wcast-align"
#    pragma GCC diagnostic ignored "-Wdouble-promotion"
#    pragma GCC diagnostic ignored "-Wconversion"
#    pragma GCC diagnostic ignored "-Wsign-conversion"
#    pragma GCC diagnostic ignored "-Wundef" /* x86: tests __ARM_NEON_FP without defined() */
#endif

#include <string.h> /* memcpy for unaligned SIMD output */

#define STB_IMAGE_RESIZE_IMPLEMENTATION
#include "../../vendor/stb_image_resize2.h"
