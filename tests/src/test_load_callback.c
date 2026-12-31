#include "libphash.h"
#include "test_macros.h"

#include <stddef.h>
#include <string.h>

typedef struct {
    const uint8_t *data;
    size_t left;
    int fail;
} reader_t;

static ptrdiff_t read_chunk(void *user, uint8_t *dst, size_t capacity) {
    reader_t *r = user;
    if (!r->left) {
        return r->fail ? -1 : 0;
    }
    size_t n = r->left < capacity ? r->left : capacity;
    if (n > 2) {
        n = 2;
    }
    memcpy(dst, r->data, n);
    r->data += n;
    r->left -= n;
    return (ptrdiff_t)n;
}

static ptrdiff_t overreport(void *user, uint8_t *dst, size_t capacity) {
    (void)user;
    (void)dst;
    return (ptrdiff_t)capacity + 1;
}

static void test_callback(ph_context_t *ctx) {
    static const uint8_t data[] = "P6\n2 1\n255\nabcdef";
    size_t n = sizeof(data) - 1;
    reader_t r = {0};
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_load_from_callback(NULL, read_chunk, &r, n));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_load_from_callback(ctx, read_chunk, &r, 0));
    ASSERT_INT_EQ(PH_ERR_IO, ph_load_from_callback(ctx, read_chunk, &r, SIZE_MAX));
    ASSERT_STR_EQ("empty image stream", ph_get_last_error_message(ctx));
    ASSERT_INT_EQ(PH_ERR_IO, ph_load_from_callback(ctx, overreport, NULL, n));
    /* Cross the initial 16 KiB allocation and reach EOF below the limit. */
    static const uint8_t large[17000] = "P6\n100 56\n255\n";
    r = (reader_t){large, sizeof(large), 0};
    ASSERT_OK(ph_load_from_callback(ctx, read_chunk, &r, sizeof(large) + 1));
    r = (reader_t){data, n, 0};
    ASSERT_OK(ph_load_from_callback(ctx, read_chunk, &r, n));
    ASSERT_INT_EQ(1, ph_is_loaded(ctx));
    r = (reader_t){data, n, 0};
    ASSERT_INT_EQ(PH_ERR_IMAGE_TOO_LARGE, ph_load_from_callback(ctx, read_chunk, &r, n - 1));
    ASSERT_INT_EQ(0, ph_is_loaded(ctx));
    r = (reader_t){data, n, 1};
    ASSERT_INT_EQ(PH_ERR_IO, ph_load_from_callback(ctx, read_chunk, &r, n));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_load_from_callback(ctx, NULL, NULL, n));
}

int main(void) {
    ph_context_t *ctx;
    ASSERT_OK(ph_create(&ctx));
    test_callback(ctx);
    ph_free(ctx);
    return 0;
}
