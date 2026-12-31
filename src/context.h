#ifndef PH_CONTEXT_H
#define PH_CONTEXT_H

/* The context: struct ph_context and its configuration. */

#include "arena.h"
#include "libphash.h"

#include <stddef.h>
#include <stdint.h>

/* Max length (including NUL) of the diagnostic message stashed by a failed load. A file
 * message quotes the caller's path, so the buffer holds the longest path POSIX open()
 * accepts (PATH_MAX, 4096 on Linux, 1024 on macOS) and a reason after it. Its 4 KiB a
 * context is half the area grid's 8 KiB. */
#define PH_LAST_ERROR_MAX (4096 + 256)

/* Side of the shared area-average grid: see ph_area_downscale(). Every working size it
 * serves directly -- 32 (pHash), 16 (wHash), 8 (aHash) -- divides it. */
#define PH_AREA_GRID 32

/* Internal Context Structure */
struct ph_context {
    // Uploaded image data
    struct {
        uint8_t *raw_rgb;
        uint8_t *gray_cache;
        // Exact area sums of the gray image on a PH_AREA_GRID square grid; see
        // ph_area_downscale(). Valid while area_grid_valid, dropped with the gray cache.
        uint64_t area_grid[PH_AREA_GRID * PH_AREA_GRID];
        int area_grid_valid;
        int width;
        int height;
        int channels;
        int is_loaded;
        ph_image_info_t source;
    } image;

    /* Read-only queries can update diagnostics through this pointer. Keep the
     * storage in the same allocation. Contexts never move after ph_create. */
    struct ph_diagnostics {
        int os_error;
        char message[PH_LAST_ERROR_MAX];
    } diagnostic_storage, *diagnostics;

    // User-defined configuration parameters. Plain values only, no pointers: the batch
    // API copies it by value from a caller's template context into each worker's.
    ph_config_t config;

    // Scratch arena for the algorithms' working buffers; its fields are src/arena.c's.
    ph_arena_t arena;
};

static inline void ph_clear_last_error(const ph_context_t *ctx) {
    if (ctx) {
        ctx->diagnostics->message[0] = '\0';
        ctx->diagnostics->os_error = 0;
    }
}

ph_error_t ph_fail(const ph_context_t *ctx, ph_error_t code, const char *function,
                   const char *reason);

/* Drops the image the context is holding, its caches and the last error. Every load from
 * encoded bytes calls this first, so a failed one never leaves the previous image visible.
 * The pixel loads keep the previous image when they fail and do not call it. */
void ph_reset_loaded_image(ph_context_t *ctx);

/* Fills a configuration with the defaults of a freshly created context (src/core.c). */
static inline void ph_config_init_defaults(ph_config_t *config) {
    (void)ph_config_init(config, sizeof(*config));
}

#endif /* PH_CONTEXT_H */
