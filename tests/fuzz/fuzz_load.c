#include "libphash.h"

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* libFuzzer harness for the whole untrusted-input path: probe arbitrary bytes, decode them
 * from memory and, for a share of the inputs, through a read callback, then hash what was
 * decoded, under a configuration that the input itself chooses.
 *
 * An input no format claims fails its load at once, so it is also read as the two other
 * things a caller may not control: digest text, and a pixel view whose layout and strides
 * come from the first bytes. One harness and one corpus cover all of it, and those inputs
 * stay cheap.
 *
 * The configuration comes from the input's last bytes, which are *also* passed to the
 * decoder: every format the library reads ignores bytes after its end marker (or
 * reports truncation either way), so a plain image file is a working seed as it is,
 * and mutating the tail explores configurations while the image still decodes. Only
 * inputs long enough to carry a configuration get one; shorter inputs run with the
 * defaults, so short-input coverage is not lost.
 *
 * One algorithm per input, also chosen by the tail: each costs about as much as the
 * decode, and running all of them on every input would spend most of the budget on
 * hashing the same reduced buffer. Over a corpus every algorithm is reached.
 *
 * The oracle, beyond crashes and sanitizer reports: a successful load has positive
 * dimensions and 1 or 3 channels; a probe that succeeds agrees with the load on the
 * dimensions; a callback load ends as the memory load does, or with the error its reader
 * or limit causes; digest text that parses survives being written and parsed again; and
 * hashing is deterministic -- the same call on the same context returns the same result
 * twice. A violation aborts. */

/* Bytes taken from the end of the input to choose the configuration. */
enum {
    CONFIG_BYTES = 8,
};

/* Every value below is valid for its setter, except where `raw` selects the raw byte:
 * that share of inputs exercises the setters' own range checks. Radial and mHash take
 * small sets instead of their full ranges, whose top end costs tens of milliseconds an
 * iteration without reaching any code a smaller value does not. */
static const int k_radial_projections[] = {40, 90, 180, 360};
static const int k_radial_samples[] = {2, 16, 128, 256};
static const float k_radial_sigma[] = {0.5f, 1.0f, 3.5f, 21.0f};
static const int k_mhash_size[] = {62, 128, 256, 512};
static const float k_mhash_alpha[] = {1.5f, 2.0f, 2.5f, 3.0f};
static const float k_gamma[] = {0.5f, 1.0f, 2.2f, 1000.0f};

struct config {
    const uint8_t *b; /* CONFIG_BYTES bytes, or NULL for the defaults */
};

static unsigned bits(const struct config *c, int byte, int shift, unsigned mask) {
    return c->b ? ((unsigned)c->b[byte] >> shift) & mask : 0u;
}

static void configure(ph_context_t *ctx, const struct config *c) {
    /* Without a cap this runs at the library default (256 MP), so a corpus entry with a
     * huge decoded-size header (a valid PNG/JPEG can claim gigapixel dimensions in a
     * few bytes) spends the time budget on one allocation instead of on decoder logic.
     * 4 MP is larger than every seed in tests/fuzz/seeds/. */
    (void)ph_context_set_max_pixels(ctx, 4 * 1024 * 1024);
    if (!c->b) {
        return;
    }
    /* One input in sixteen passes raw bytes to some setters instead. 9, not 0 or 15: the
     * last bytes of a real file are often 0x00 or 0xFF. */
    int raw = bits(c, 6, 4, 15u) == 9u;

    /* Load-time options: all four decode scales, grayscale or colour, with or without
     * EXIF orientation, every alpha mode. */
    (void)ph_context_set_decode_scale(ctx, (ph_decode_scale_t)bits(c, 0, 0, 3u));
    (void)ph_context_set_load_grayscale(ctx, (int)bits(c, 0, 2, 1u));
    (void)ph_context_set_auto_orient(ctx, !bits(c, 0, 3, 1u));
    (void)ph_context_set_alpha_mode(ctx, (ph_alpha_mode_t)(raw ? c->b[6] : bits(c, 0, 4, 3u)));

    /* Algorithm parameters. */
    int reduction = 4 + (int)bits(c, 1, 0, 7u) % 5;                   /* 4..8 */
    int dct = reduction + (int)bits(c, 1, 3, 31u) % (33 - reduction); /* reduction..32 */
    (void)ph_context_set_phash_params(ctx, raw ? c->b[5] : dct, reduction);
    (void)ph_context_set_block_params(ctx, raw ? c->b[4] : 2 + (int)bits(c, 2, 0, 31u));
    (void)ph_context_set_whash_mode(ctx, (ph_whash_mode_t)bits(c, 2, 5, 1u));
    (void)ph_context_set_whash_remove_max_haar_ll(ctx, (int)bits(c, 2, 6, 1u));
    (void)ph_context_set_radial_params(ctx, k_radial_projections[bits(c, 3, 0, 3u)],
                                       k_radial_samples[bits(c, 3, 2, 3u)],
                                       k_radial_sigma[bits(c, 3, 4, 3u)]);
    (void)ph_context_set_gamma(ctx, k_gamma[bits(c, 3, 6, 3u)]);
    (void)ph_context_set_mhash_params(ctx, k_mhash_alpha[bits(c, 4, 0, 3u)],
                                      (float)bits(c, 4, 2, 3u), k_mhash_size[bits(c, 4, 4, 3u)]);
    (void)ph_context_set_gray_weights(ctx, (int)bits(c, 5, 0, 15u), (int)bits(c, 5, 4, 15u),
                                      (int)bits(c, 6, 0, 15u) + 1);
}

static void check(int condition) {
    if (!condition) {
        abort();
    }
}

static void hash_once(ph_context_t *ctx, unsigned which) {
    uint64_t h1 = 0, h2 = 0;
    ph_digest_t d1, d2;
    ph_error_t e1, e2;
    switch (which) {
#define U64(fn)                                        \
    e1 = fn(ctx, &h1);                                 \
    e2 = fn(ctx, &h2);                                 \
    check(e1 == e2 && (e1 != PH_SUCCESS || h1 == h2)); \
    break
#define DIGEST(fn)                                                              \
    memset(&d1, 0, sizeof(d1));                                                 \
    memset(&d2, 0, sizeof(d2));                                                 \
    e1 = fn(ctx, &d1);                                                          \
    e2 = fn(ctx, &d2);                                                          \
    check(e1 == e2 && (e1 != PH_SUCCESS || memcmp(&d1, &d2, sizeof(d1)) == 0)); \
    break
        case 0:
            U64(ph_compute_ahash);
        case 1:
            U64(ph_compute_dhash);
        case 2:
            U64(ph_compute_phash);
        case 3:
            U64(ph_compute_whash);
        case 4:
            DIGEST(ph_compute_mhash);
        case 5:
            DIGEST(ph_compute_color_hash);
        case 6:
            DIGEST(ph_compute_bmh);
        case 7:
            DIGEST(ph_compute_color_moments_hash);
        case 8:
            DIGEST(ph_compute_radial_hash);
        default: {
            /* ph_compute_multi() over any subset of the four uint64_t algorithms, including
             * the empty one, against the same algorithms one at a time. */
            uint32_t flags = which & 0xFu;
            uint64_t multi[PH_HASH_FLAGS_COUNT] = {0};
            if (ph_compute_multi(ctx, flags, multi) == PH_SUCCESS) {
                int slot = 0;
                for (unsigned bit = 0; bit < PH_HASH_FLAGS_COUNT; bit++) {
                    if (!(flags & (1u << bit))) {
                        continue;
                    }
                    static ph_error_t (*const single[])(ph_context_t *, uint64_t *) = {
                        ph_compute_ahash, ph_compute_dhash, ph_compute_phash, ph_compute_whash};
                    check(single[bit](ctx, &h1) == PH_SUCCESS && h1 == multi[slot]);
                    slot++;
                }
            }
            break;
        }
#undef U64
#undef DIGEST
    }
}

struct reader {
    const uint8_t *data;
    size_t left;
    size_t chunk;  /* the most bytes one call returns */
    ptrdiff_t end; /* returned once the data is spent: 0 for EOF, or a failure */
};

static ptrdiff_t read_some(void *user, uint8_t *dst, size_t capacity) {
    struct reader *r = user;
    if (!r->left) {
        /* Above capacity, a count is a failure as a negative one is. */
        return r->end > 0 ? (ptrdiff_t)capacity + 1 : r->end;
    }
    size_t n = r->left < r->chunk ? r->left : r->chunk;
    n = n < capacity ? n : capacity;
    memcpy(dst, r->data, n);
    r->data += n;
    r->left -= n;
    return (ptrdiff_t)n;
}

/* Loads through a callback. Returns whether the whole input was offered within the limit, in
 * which case *err must be what a memory load gives. */
static int load_from_callback(ph_context_t *ctx, const uint8_t *data, size_t size,
                              const struct config *c, ph_error_t *err) {
    struct reader r = {data, size, 1 + 37 * (size_t)bits(c, 5, 0, 255u), 0};
    size_t part = size * bits(c, 6, 0, 255u) / 256; /* below size */
    switch (bits(c, 4, 6, 3u)) {
        case 1: /* the reader fails partway */
            r.left = part;
            r.end = bits(c, 2, 7, 1u) ? 1 : -1;
            *err = ph_load_from_callback(ctx, read_some, &r, size);
            check(*err == PH_ERR_IO && !ph_is_loaded(ctx));
            return 0;
        case 2: /* the limit is below the size */
            *err = ph_load_from_callback(ctx, read_some, &r, part ? part : 1);
            check(*err == PH_ERR_IMAGE_TOO_LARGE && !ph_is_loaded(ctx));
            return 0;
        default:
            *err = ph_load_from_callback(ctx, read_some, &r, size + bits(c, 2, 7, 1u));
            check(ph_is_loaded(ctx) == (*err == PH_SUCCESS));
            return 1;
    }
}

static void parse_digest(const uint8_t *data, size_t size) {
    char *text = malloc(size + 1);
    if (!text) {
        return;
    }
    if (size) {
        memcpy(text, data, size);
    }
    text[size] = '\0';
    char message[32], again[PH_DIGEST_HEX_BUFFER_SIZE];
    ph_digest_t a, b;
    memset(&a, 0, sizeof(a));
    memset(&b, 0, sizeof(b));
    ph_error_t err = ph_digest_from_hex_ex(text, &a, message, size % (sizeof(message) + 1));
    check(ph_digest_from_hex(text, &b) == err && memcmp(&a, &b, sizeof(a)) == 0);
    if (err == PH_SUCCESS) {
        memset(&b, 0, sizeof(b));
        check(ph_digest_to_hex(&a, again, sizeof(again)) == PH_SUCCESS);
        check(ph_digest_from_hex(again, &b) == PH_SUCCESS && memcmp(&a, &b, sizeof(a)) == 0);
    }
    free(text);
}

static ptrdiff_t magnitude(ptrdiff_t v) { return v < 0 ? -v : v; }

/* Bytes that describe a pixel view, at the start of the input. The samples are the bytes
 * after them, repeated. */
enum {
    VIEW_BYTES = 10,
};

static ph_error_t load_pixels(ph_context_t *ctx, const uint8_t *data, size_t size) {
    if (size <= VIEW_BYTES) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    static const int k_bits[] = {8, 16, 8, 12};
    static const int k_channels[] = {1, 2, 3, 3, 4, 4, 4, 4};
    static const ptrdiff_t k_extreme[] = {PTRDIFF_MIN, PTRDIFF_MIN + 1, PTRDIFF_MAX};
    /* One value past each valid range as well: format 8, orientations 0 and 9, sizes 0 and -1. */
    ph_pixel_layout_t layout;
    check(ph_pixel_layout_init(&layout, sizeof(layout)) == PH_SUCCESS);
    layout.format = (ph_pixel_format_t)(data[0] % 9);
    layout.bits_per_channel = k_bits[data[1] & 3];
    layout.premultiplied = data[2] & 1;
    layout.orientation = data[3] % 10;
    layout.reserved = data[2] == 0xFE;
    const int w = data[4] % 34 - 1, h = data[5] % 34 - 1;
    layout.pixel_stride = data[6] < 128 ? data[6] : data[6] - 256;
    layout.row_stride = (data[7] | data[8] << 8) % 2048 - 1024;
    if (data[9] & 1) {
        layout.pixel_stride = 0;
    }
    if (data[9] & 2) {
        layout.row_stride = 0;
    }
    /* A stride whose reach overflows must be refused before the view is read. */
    const int extreme_x = (data[9] >> 2) == 1, extreme_y = (data[9] >> 2) == 2;
    if (extreme_x) {
        layout.pixel_stride = k_extreme[data[6] % 3];
    } else if (extreme_y) {
        layout.row_stride = k_extreme[data[6] % 3];
    }
    const int refused = (extreme_x && w > 1) || (extreme_y && h > 1);

    /* The allocation is exactly the bytes the view addresses, so that ASan sees one byte more. */
    size_t span = 1, origin = 0;
    if (!refused && w > 0 && h > 0) {
        const ptrdiff_t pixel =
            k_channels[data[0] % 9 % 8] * (layout.bits_per_channel == 16 ? 2 : 1);
        const ptrdiff_t step = w > 1 && layout.pixel_stride ? layout.pixel_stride : pixel;
        const ptrdiff_t row = h > 1 && layout.row_stride ? layout.row_stride : w * magnitude(step);
        const ptrdiff_t reach_x = (w - 1) * magnitude(step), reach_y = (h - 1) * magnitude(row);
        span = (size_t)(reach_x + reach_y + pixel);
        origin = (size_t)((step < 0 ? reach_x : 0) + (row < 0 ? reach_y : 0));
    }
    uint8_t *pixels = malloc(span);
    if (!pixels) {
        return PH_ERR_ALLOCATION_FAILED;
    }
    for (size_t i = 0; i < span; i++) {
        pixels[i] = data[VIEW_BYTES + i % (size - VIEW_BYTES)];
    }
    ph_error_t err = ph_load_from_pixels_ex(ctx, pixels + origin, w, h, &layout);
    free(pixels);
    check(!refused || err == PH_ERR_INVALID_ARGUMENT);
    if (err == PH_SUCCESS) {
        int lw = 0, lh = 0, channels = 0;
        ph_context_get_dimensions(ctx, &lw, &lh, &channels);
        check((lw == w && lh == h) || (lw == h && lh == w));
    }
    return err;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    ph_image_info_t probed;
    check(ph_image_info_init(&probed, sizeof(probed)) == PH_SUCCESS);
    const ph_format_t format = ph_detect_format(data, size);
    const int probe_ok = ph_probe_memory(data, size, &probed) == PH_SUCCESS;
    if (probe_ok) {
        check(format != PH_FORMAT_UNKNOWN && probed.format == format);
        check(probed.width > 0 && probed.height > 0 && probed.channels > 0);
        check(probed.orientation >= 1 && probed.orientation <= 8);
    }

    ph_context_t *ctx = NULL;
    if (ph_create(&ctx) != PH_SUCCESS) {
        return 0;
    }
    struct config c = {size >= 2 * CONFIG_BYTES ? data + size - CONFIG_BYTES : NULL};
    configure(ctx, &c);

    /* A quarter of the inputs per way of reading; a quarter load from memory only. */
    ph_error_t streamed = PH_SUCCESS;
    const int comparable = bits(&c, 4, 6, 3u) && load_from_callback(ctx, data, size, &c, &streamed);
    ph_error_t err = ph_load_from_memory(ctx, data, size);
    check(!comparable || streamed == err);

    int w = 0, h = 0, channels = 0;
    if (err == PH_SUCCESS) {
        ph_context_get_dimensions(ctx, &w, &h, &channels);
        /* Only at full scale; an EXIF orientation may have swapped the axes. */
        if (probe_ok && !bits(&c, 0, 0, 3u)) {
            check((w == probed.width && h == probed.height) ||
                  (w == probed.height && h == probed.width));
        }
    } else if (format == PH_FORMAT_UNKNOWN) {
        parse_digest(data, size);
        err = load_pixels(ctx, data, size);
    }
    if (err == PH_SUCCESS) {
        ph_context_get_dimensions(ctx, &w, &h, &channels);
        check(w > 0 && h > 0 && (channels == 1 || channels == 3));
        /* 9 algorithms + 16 ph_compute_multi() masks: algorithms get 9 of 25 shares. */
        hash_once(ctx, (unsigned)((c.b ? c.b[7] : size) % 25u));
    }

    ph_free(ctx);
    return 0;
}
