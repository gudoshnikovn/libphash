#ifndef PH_STRUCTS_H
#define PH_STRUCTS_H

/* The size protocol of the public structs that start with `size_t struct_size`, one place
 * for every function that initializes, fills or reads one. `known` is the size of the
 * struct this library was compiled with; the caller's may be larger, if its header is
 * newer. ph_batch_options_t keeps the protocol of 2.0, which ignores what it does not
 * know. */

#include "libphash.h"

#include <string.h>

static inline int ph_is_zero(const void *data, size_t size) {
    const uint8_t *p = data;
    for (size_t i = 0; i < size; i++) {
        if (p[i]) {
            return 0;
        }
    }
    return 1;
}

/* Whether a caller's struct can be read: large enough, and nothing set past `known`. A
 * nonzero byte there is an option this library cannot honor. */
static inline int ph_struct_is_readable(const void *in, size_t known) {
    const uint8_t *bytes = in;
    size_t size;
    if (!in) {
        return 0;
    }
    memcpy(&size, in, sizeof(size));
    return size >= known && ph_is_zero(bytes + known, size - known);
}

/* Fills all `size` bytes of a caller's struct: the known fields from `in`, zero after them,
 * and the caller's size, so that the result can be passed back to a reader. */
static inline ph_error_t ph_struct_write(void *out, size_t size, const void *in, size_t known) {
    if (!out || size < known) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    memset(out, 0, size);
    memcpy(out, in, known);
    memcpy(out, &size, sizeof(size));
    return PH_SUCCESS;
}

#endif /* PH_STRUCTS_H */
