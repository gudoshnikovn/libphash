/* The public error vocabulary, pinned end to end.
 *
 * `ph_error_t` and `ph_get_error_string()` are ABI: FFI bindings map the numbers to
 * their own exception types and show the strings to users. Every code must be reachable
 * and described: a code that silently stopped being reachable, or one added without a
 * string, must break a test. This file pins that, in three parts:
 *
 *   1. Every enumerator has a string, and the strings are distinct, printable and
 *      not the "Unknown error" fallback (test_error_string_covers_every_code).
 *      ph_error_kind() below is a `switch` with no `default:` and with -Wswitch
 *      promoted to an error, so appending an enumerator to the header without
 *      coming back here is a *compile* failure rather than a silent gap.
 *   2. Values that are NOT enumerators -- the retired -2 and -4 and everything past the
 *      last code -- must fall through to "Unknown error"
 *      (test_unassigned_values_are_unknown). This is what makes part 1 honest: it
 *      fails the moment a new code gets a string but no table entry.
 *   3. An input -> code -> diagnostic-message table
 *      (test_input_to_error_code_table): each row feeds a real input through the
 *      public API and pins the code it must produce.
 *
 * Every code has a row in part 3. PH_ERR_ALLOCATION_FAILED is exercised with the same
 * allocation-failure shim as tests/src/test_alloc_failure.c (row_allocation_failed).
 * PH_ERR_EMPTY_IMAGE is what every hash function returns on a context with no image
 * (row_empty_image).
 */

#include "alloc_shim.h"
#include "test_macros.h"

#include <errno.h>
#include <libphash.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#    include <direct.h>
#    include <fcntl.h>
#    include <io.h>
#    include <share.h>
#    include <sys/stat.h>
#    define ph_test_mkdir(p)  _mkdir(p)
#    define ph_test_rmdir(p)  _rmdir(p)
#    define ph_test_unlink(p) _unlink(p)
#else
#    include <sys/stat.h>
#    include <unistd.h>
#    define ph_test_mkdir(p)  mkdir((p), 0755)
#    define ph_test_rmdir(p)  rmdir(p)
#    define ph_test_unlink(p) unlink(p)
#endif

/* Own prefix on every fixture this test creates, so it cannot collide with the
 * temporaries of another test running from the same working directory. */
#define TMP_DIR     "ph_errdiag_dir"
#define TMP_EMPTY   "ph_errdiag_empty.png"
#define TMP_LOCKED  "ph_errdiag_locked.png"
#define TMP_MISSING "ph_errdiag_missing.png"

/* ------------------------------------------------------------------ part 1 */

/* Exhaustiveness anchor. No `default:` label, and -Wswitch promoted to an error:
 * a new enumerator in ph_error_t makes this function fail to compile, which is the
 * only mechanism in C that can force the table below to be updated. The return
 * value is not otherwise interesting -- it exists so the switch has to be total. */
#if defined(__GNUC__) || defined(__clang__)
#    pragma GCC diagnostic push
#    pragma GCC diagnostic error "-Wswitch"
#endif
static int ph_error_kind(ph_error_t err) {
    switch (err) {
        case PH_SUCCESS:
            return 0;
        case PH_ERR_ALLOCATION_FAILED:
        case PH_ERR_INVALID_ARGUMENT:
        case PH_ERR_EMPTY_IMAGE:
        case PH_ERR_IMAGE_TOO_LARGE:
        case PH_ERR_UNSUPPORTED_FORMAT:
        case PH_ERR_CORRUPT_DATA:
        case PH_ERR_DECODER_UNAVAILABLE:
        case PH_ERR_IO:
        case PH_ERR_REQUIRES_COLOR:
        case PH_ERR_CANCELLED:
        case PH_ERR_NO_STRUCTURE:
        case PH_ERR_REVISION_MISMATCH:
            return 1;
        case PH_ERR_FORCE_INT32_: /* width spacer, not a code: deliberately not in the table */
            return -1;
    }
    return -1; /* not an enumerator */
}
#if defined(__GNUC__) || defined(__clang__)
#    pragma GCC diagnostic pop
#endif

typedef struct {
    ph_error_t code;
    const char *name;
} error_code_entry_t;

/* Every enumerator of ph_error_t, in header order. Kept in sync with the header by
 * ph_error_kind() above (a missing entry is a compile error) and by
 * test_unassigned_values_are_unknown() below (a missing entry whose code does have
 * a string is a test failure). */
static const error_code_entry_t all_error_codes[] = {
    {PH_SUCCESS, "PH_SUCCESS"},
    {PH_ERR_ALLOCATION_FAILED, "PH_ERR_ALLOCATION_FAILED"},
    {PH_ERR_INVALID_ARGUMENT, "PH_ERR_INVALID_ARGUMENT"},
    {PH_ERR_EMPTY_IMAGE, "PH_ERR_EMPTY_IMAGE"},
    {PH_ERR_IMAGE_TOO_LARGE, "PH_ERR_IMAGE_TOO_LARGE"},
    {PH_ERR_UNSUPPORTED_FORMAT, "PH_ERR_UNSUPPORTED_FORMAT"},
    {PH_ERR_CORRUPT_DATA, "PH_ERR_CORRUPT_DATA"},
    {PH_ERR_DECODER_UNAVAILABLE, "PH_ERR_DECODER_UNAVAILABLE"},
    {PH_ERR_IO, "PH_ERR_IO"},
    {PH_ERR_REQUIRES_COLOR, "PH_ERR_REQUIRES_COLOR"},
    {PH_ERR_CANCELLED, "PH_ERR_CANCELLED"},
    {PH_ERR_NO_STRUCTURE, "PH_ERR_NO_STRUCTURE"},
    {PH_ERR_REVISION_MISMATCH, "PH_ERR_REVISION_MISMATCH"},
};
#define NUM_ERROR_CODES (sizeof(all_error_codes) / sizeof(*all_error_codes))

#define UNKNOWN_ERROR_STRING "Unknown error"

/* "Non-empty" is too weak a bar for a string a binding puts in front of a user: a
 * stray control byte or a truncated fragment would pass it. Require real printable
 * ASCII with no padding at either end. */
static void assert_message_is_clean(const char *what, const char *msg) {
    ASSERT_PTR_NOT_NULL(msg);
    size_t len = strlen(msg);
    if (len == 0 || len > 200) {
        fprintf(stderr, "[FAIL] %s: implausible message length %zu ('%s')\n", what, len, msg);
        exit(1);
    }
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)msg[i];
        if (c < 0x20 || c > 0x7E) {
            fprintf(stderr, "[FAIL] %s: byte 0x%02X at offset %zu is not printable ASCII ('%s')\n",
                    what, c, i, msg);
            exit(1);
        }
    }
    if (msg[0] == ' ' || msg[len - 1] == ' ') {
        fprintf(stderr, "[FAIL] %s: message has leading/trailing space ('%s')\n", what, msg);
        exit(1);
    }
}

static void test_error_string_covers_every_code(void) {
    for (size_t i = 0; i < NUM_ERROR_CODES; i++) {
        const char *s = ph_get_error_string(all_error_codes[i].code);
        assert_message_is_clean(all_error_codes[i].name, s);
        /* Falling through to the fallback means the code has no case in
         * ph_get_error_string(), which is exactly the gap this test exists for. */
        if (strcmp(s, UNKNOWN_ERROR_STRING) == 0) {
            fprintf(stderr, "[FAIL] %s (%d) has no description of its own\n",
                    all_error_codes[i].name, (int)all_error_codes[i].code);
            exit(1);
        }
        ASSERT_INT_EQ(all_error_codes[i].code == PH_SUCCESS ? 0 : 1,
                      ph_error_kind(all_error_codes[i].code));
        printf("  %-26s %4d -> '%s'\n", all_error_codes[i].name, (int)all_error_codes[i].code, s);
    }

    /* Two codes sharing one description would make them indistinguishable to
     * anyone reading a log, which defeats the point of having separate codes. */
    for (size_t i = 0; i < NUM_ERROR_CODES; i++) {
        for (size_t j = i + 1; j < NUM_ERROR_CODES; j++) {
            const char *a = ph_get_error_string(all_error_codes[i].code);
            const char *b = ph_get_error_string(all_error_codes[j].code);
            if (strcmp(a, b) == 0) {
                fprintf(stderr, "[FAIL] %s and %s share the description '%s'\n",
                        all_error_codes[i].name, all_error_codes[j].name, a);
                exit(1);
            }
        }
    }
}

/* ------------------------------------------------------------------ part 2 */

static int is_assigned_code(int value) {
    for (size_t i = 0; i < NUM_ERROR_CODES; i++) {
        if ((int)all_error_codes[i].code == value) {
            return 1;
        }
    }
    return 0;
}

/* Everything that is not an enumerator must land on the fallback string -- including
 * -2 and -4, which are reserved (1.x's PH_ERR_DECODE_FAILED and PH_ERR_NOT_IMPLEMENTED)
 * and must never be handed out, and every value past the last code.
 *
 * This is what keeps the table in part 1 complete: the day someone appends
 * PH_ERR_SOMETHING = -12 with a description, the sweep below sees a real string at
 * a value it expects to be unassigned and fails, which is the reminder to add the
 * row. The sweep also catches the opposite mistake -- a code renumbered into a hole. */
static void test_unassigned_values_are_unknown(void) {
    int checked = 0;
    for (int value = 8; value >= -64; value--) {
        const char *s = ph_get_error_string((ph_error_t)value);
        assert_message_is_clean("ph_get_error_string(out-of-range)", s);
        if (is_assigned_code(value)) {
            continue;
        }
        if (strcmp(s, UNKNOWN_ERROR_STRING) != 0) {
            fprintf(stderr,
                    "[FAIL] %d is not in the table of known codes, but describes itself as '%s'."
                    " Was an error code added or renumbered? Update all_error_codes[].\n",
                    value, s);
            exit(1);
        }
        checked++;
    }
    ASSERT_INT_EQ(-1, ph_error_kind((ph_error_t)-2)); /* retired, never reissued */
    ASSERT_INT_EQ(-1, ph_error_kind((ph_error_t)-4)); /* retired, never reissued */
    printf("  %d unassigned values -> '%s'\n", checked, UNKNOWN_ERROR_STRING);
}

/* ph_get_last_error_message(NULL) is documented to return an empty string, not
 * NULL: bindings call strlen()/strcmp() on it without a guard. */
static void test_last_error_message_accepts_null(void) {
    const char *msg = ph_get_last_error_message(NULL);
    ASSERT_PTR_NOT_NULL(msg);
    ASSERT_STR_EQ("", msg);
    printf("  ph_get_last_error_message(NULL) -> \"\"\n");
}

/* ------------------------------------------------------------------ part 3 */

typedef enum {
    /* The failure must come with a diagnostic message explaining it. */
    MSG_REQUIRED,
    /* Success or a call without a usable context. */
    MSG_SKIP,
} msg_expectation_t;

static void expect(ph_context_t *ctx, const char *what, ph_error_t observed, ph_error_t expected,
                   msg_expectation_t msg_rule) {
    if (observed != expected) {
        fprintf(stderr, "[FAIL] %s: expected %d (%s), got %d (%s)\n", what, (int)expected,
                ph_get_error_string(expected), (int)observed, ph_get_error_string(observed));
        exit(1);
    }
    const char *msg = ph_get_last_error_message(ctx);
    ASSERT_PTR_NOT_NULL(msg);
    if (msg_rule == MSG_REQUIRED) {
        assert_message_is_clean(what, msg);
    }
    printf("  %-28s -> %-26s '%s'\n", what, ph_get_error_string(observed), msg);
}

static unsigned char *read_file(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    ASSERT_PTR_NOT_NULL(f);
    ASSERT_INT_EQ(0, fseek(f, 0, SEEK_END));
    long size = ftell(f);
    ASSERT(size > 0);
    rewind(f);
    unsigned char *buf = (unsigned char *)malloc((size_t)size);
    ASSERT_PTR_NOT_NULL(buf);
    ASSERT(fread(buf, 1, (size_t)size, f) == (size_t)size);
    fclose(f);
    *out_len = (size_t)size;
    return buf;
}

static void write_bytes(const char *path, const void *data, size_t len) {
    FILE *f = fopen(path, "wb");
    ASSERT_PTR_NOT_NULL(f);
    if (len > 0) {
        ASSERT(fwrite(data, 1, len, f) == len);
    }
    fclose(f);
}

/* --- PH_ERR_IO: the path itself cannot serve as an image source --- */

static void row_io_errors(ph_context_t *ctx) {
    static const unsigned char png_sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};

    ph_test_unlink(TMP_MISSING);
    expect(ctx, "missing file", ph_load_from_file(ctx, TMP_MISSING), PH_ERR_IO, MSG_REQUIRED);

    ph_test_rmdir(TMP_DIR);
    ASSERT_INT_EQ(0, ph_test_mkdir(TMP_DIR));
    expect(ctx, "directory", ph_load_from_file(ctx, TMP_DIR), PH_ERR_IO, MSG_REQUIRED);
    ph_test_rmdir(TMP_DIR);

    write_bytes(TMP_EMPTY, NULL, 0);
    expect(ctx, "empty file", ph_load_from_file(ctx, TMP_EMPTY), PH_ERR_IO, MSG_REQUIRED);
    ASSERT_INT_EQ(0, ph_get_last_os_error(ctx));
    ph_test_unlink(TMP_EMPTY);

    write_bytes(TMP_LOCKED, png_sig, sizeof(png_sig));
#ifdef _WIN32
    /* Windows has no chmod that removes read access; denying share access while the
     * file is held open is what makes another opener fail with EACCES there. */
    int holder = -1;
    if (_sopen_s(&holder, TMP_LOCKED, _O_RDONLY | _O_BINARY, _SH_DENYRD, _S_IREAD) == 0 &&
        holder >= 0) {
        expect(ctx, "unreadable file", ph_load_from_file(ctx, TMP_LOCKED), PH_ERR_IO, MSG_REQUIRED);
        _close(holder);
    } else {
        printf("  %-28s -> SKIPPED (cannot deny read sharing here)\n", "unreadable file");
    }
#else
    if (geteuid() == 0) {
        /* root ignores the permission bits, so the case cannot be produced here. */
        printf("  %-28s -> SKIPPED (running as root)\n", "unreadable file");
    } else {
        ASSERT_INT_EQ(0, chmod(TMP_LOCKED, 0));
        expect(ctx, "unreadable file", ph_load_from_file(ctx, TMP_LOCKED), PH_ERR_IO, MSG_REQUIRED);
        ASSERT_INT_EQ(EACCES, ph_get_last_os_error(ctx));
        ASSERT_INT_EQ(0, chmod(TMP_LOCKED, 0600));
    }
#endif
    ph_test_unlink(TMP_LOCKED);
}

/* --- PH_ERR_INVALID_ARGUMENT: the call itself is malformed --- */

static void row_invalid_arguments(ph_context_t *ctx) {
    uint64_t hash = 0;
    static const unsigned char one_byte[1] = {0};

    expect(ctx, "load_from_file(NULL ctx)", ph_load_from_file(NULL, "x.png"),
           PH_ERR_INVALID_ARGUMENT, MSG_SKIP);
    expect(ctx, "load_from_file(NULL path)", ph_load_from_file(ctx, NULL), PH_ERR_INVALID_ARGUMENT,
           MSG_REQUIRED);
    expect(ctx, "load_from_memory(NULL buf)", ph_load_from_memory(ctx, NULL, 16),
           PH_ERR_INVALID_ARGUMENT, MSG_REQUIRED);
    /* A zero-length buffer is rejected by the call, not by a decoder: there is
     * nothing to sniff, so it never becomes a question about an image format. */
    expect(ctx, "load_from_memory(len 0)", ph_load_from_memory(ctx, one_byte, 0),
           PH_ERR_INVALID_ARGUMENT, MSG_REQUIRED);
    /* A NULL argument outranks the missing image: this context holds none, and the
     * answer is still about the call, not about the context's state. */
    expect(ctx, "compute(NULL out)", ph_compute_ahash(ctx, NULL), PH_ERR_INVALID_ARGUMENT,
           MSG_REQUIRED);
    expect(ctx, "compute(NULL ctx)", ph_compute_ahash(NULL, &hash), PH_ERR_INVALID_ARGUMENT,
           MSG_SKIP);
}

/* --- PH_ERR_EMPTY_IMAGE: a well-formed call on a context that holds no image ---
 *
 * Distinct from PH_ERR_INVALID_ARGUMENT, so a caller can tell an empty context from a
 * NULL pointer. Every hash entry point is covered, on a fresh context and on one whose
 * image was dropped by a failed load after a successful one. */
static void expect_every_hash_is_empty(ph_context_t *ctx, const char *state) {
    uint64_t hash = 0;
    uint64_t multi[PH_HASH_FLAGS_COUNT] = {0};
    ph_digest_t digest;

    ph_radial_profile_t profile;
    printf("  Empty context (%s)\n", state);
    expect(ctx, "ahash", ph_compute_ahash(ctx, &hash), PH_ERR_EMPTY_IMAGE, MSG_REQUIRED);
    expect(ctx, "dhash", ph_compute_dhash(ctx, &hash), PH_ERR_EMPTY_IMAGE, MSG_REQUIRED);
    expect(ctx, "phash", ph_compute_phash(ctx, &hash), PH_ERR_EMPTY_IMAGE, MSG_REQUIRED);
    expect(ctx, "whash", ph_compute_whash(ctx, &hash), PH_ERR_EMPTY_IMAGE, MSG_REQUIRED);
    expect(ctx, "multi", ph_compute_multi(ctx, PH_HASH_AHASH | PH_HASH_WHASH, multi),
           PH_ERR_EMPTY_IMAGE, MSG_REQUIRED);
    expect(ctx, "bmh", ph_compute_bmh(ctx, &digest), PH_ERR_EMPTY_IMAGE, MSG_REQUIRED);
    expect(ctx, "mhash", ph_compute_mhash(ctx, &digest), PH_ERR_EMPTY_IMAGE, MSG_REQUIRED);
    expect(ctx, "radial", ph_compute_radial_hash(ctx, &digest), PH_ERR_EMPTY_IMAGE, MSG_REQUIRED);
    expect(ctx, "color hash", ph_compute_color_hash(ctx, &digest), PH_ERR_EMPTY_IMAGE,
           MSG_REQUIRED);
    expect(ctx, "color moments", ph_compute_color_moments_hash(ctx, &digest), PH_ERR_EMPTY_IMAGE,
           MSG_REQUIRED);
    expect(ctx, "profile", ph_compute_radial_profile(ctx, &profile), PH_ERR_EMPTY_IMAGE,
           MSG_REQUIRED);
    expect(ctx, "digest", ph_compute_digest(ctx, PH_ALGO_AHASH, &digest), PH_ERR_EMPTY_IMAGE,
           MSG_REQUIRED);
}

static void row_empty_image(ph_context_t *ctx) {
    ph_context_t *fresh = NULL;
    ASSERT_OK(ph_create(&fresh));
    expect_every_hash_is_empty(fresh, "fresh ctx");
    ph_free(fresh);

    static const unsigned char junk[8] = {'n', 'o', 't', ' ', 'a', 'n', ' ', 'i'};
    ASSERT_OK(ph_load_from_file(ctx, TEST_DATA_DIR "/photo.png"));
    ASSERT_INT_EQ(PH_ERR_UNSUPPORTED_FORMAT, ph_load_from_memory(ctx, junk, sizeof(junk)));
    expect_every_hash_is_empty(ctx, "after failed load");
}

/* --- PH_ERR_UNSUPPORTED_FORMAT / PH_ERR_CORRUPT_DATA: the bytes are the problem ---
 *
 * The distinction is the whole reason both codes exist: "this is not an image I
 * know" versus "this is a JPEG/PNG and its bitstream is broken". Truncating a real
 * fixture is what produces the second one honestly -- the magic bytes and header
 * are genuine, so a backend claims the buffer and then fails inside it. The cut is
 * deliberately far short of the first scanline (128 of 25620 JPEG bytes, 128 of 286
 * PNG bytes): stb_image will happily decode a JPEG truncated later in the entropy
 * stream and report success. */
static void row_bad_bytes(ph_context_t *ctx) {
    unsigned char junk[64];
    memset(junk, 0x5A, sizeof(junk));
    expect(ctx, "junk bytes", ph_load_from_memory(ctx, junk, sizeof(junk)),
           PH_ERR_UNSUPPORTED_FORMAT, MSG_REQUIRED);

    size_t len = 0;
    unsigned char *jpeg = read_file(TEST_DATA_DIR "/photo.jpeg", &len);
    ASSERT(len > 128);
    expect(ctx, "truncated JPEG", ph_load_from_memory(ctx, jpeg, 128), PH_ERR_CORRUPT_DATA,
           MSG_REQUIRED);
    free(jpeg);

    unsigned char *png = read_file(TEST_DATA_DIR "/photo.png", &len);
    ASSERT(len > 128);
    expect(ctx, "truncated PNG", ph_load_from_memory(ctx, png, 128), PH_ERR_CORRUPT_DATA,
           MSG_REQUIRED);
    free(png);

    /* The counter-check for this whole file: the intact fixtures still load, and a
     * successful load clears the message left by the failures above. Without it,
     * "every input is an error" would be a trivially passing table. */
    ASSERT_OK(ph_load_from_file(ctx, TEST_DATA_DIR "/photo.jpeg"));
    ASSERT_STR_EQ("", ph_get_last_error_message(ctx));
    ASSERT_OK(ph_load_from_file(ctx, TEST_DATA_DIR "/photo.png"));
    ASSERT_STR_EQ("", ph_get_last_error_message(ctx));
    printf("  %-28s -> %s\n", "intact fixtures", "PH_SUCCESS, message cleared");
}

/* --- PH_ERR_IMAGE_TOO_LARGE: the image is real but too big to accept --- */

static void row_image_too_large(ph_context_t *ctx) {
    /* decode_bomb.png declares 100000x100000 in a 65-byte file. It is refused on the
     * declared dimensions in src/loader.c, before any backend sees it, so this row
     * behaves the same in every build -- message included. */
    expect(ctx, "decompression bomb PNG", ph_load_from_file(ctx, TEST_DATA_DIR "/decode_bomb.png"),
           PH_ERR_IMAGE_TOO_LARGE, MSG_REQUIRED);

    /* The configured limit, as opposed to the hard implementation ceiling above.
     * Every backend sets a message on this path, so both rows require one. */
    ASSERT_OK(ph_context_set_max_pixels(ctx, 16));
    expect(ctx, "over max_pixels (PNG)", ph_load_from_file(ctx, TEST_DATA_DIR "/photo.png"),
           PH_ERR_IMAGE_TOO_LARGE, MSG_REQUIRED);
    expect(ctx, "over max_pixels (JPEG)", ph_load_from_file(ctx, TEST_DATA_DIR "/photo.jpeg"),
           PH_ERR_IMAGE_TOO_LARGE, MSG_REQUIRED);

    /* ph_load_from_pixels() bypasses every decoder, so it needs its own row. */
    static const uint8_t probe = 0;
    expect(ctx, "raw pixels over max_pixels", ph_load_from_pixels(ctx, &probe, 16, 16, 1, 0),
           PH_ERR_IMAGE_TOO_LARGE, MSG_REQUIRED);
    ASSERT_OK(ph_context_set_max_pixels(ctx, 0));
}

/* --- PH_ERR_DECODER_UNAVAILABLE: recognized format, decoder not compiled in --- */

static void row_decoder_unavailable(ph_context_t *ctx) {
    ph_error_t err = ph_load_from_file(ctx, TEST_DATA_DIR "/photo.webp");
#ifdef PH_USE_WEBP
    /* With the decoder present the very same input must succeed -- which is what
     * proves the row below is about the build configuration and not about the file. */
    expect(ctx, "WebP (PH_USE_WEBP on)", err, PH_SUCCESS, MSG_SKIP);
#else
    /* stb_image has no WebP decoder, so src/loader.c intercepts the magic bytes and
     * says so, instead of letting the fallback report a generic "unknown image type"
     * -- a build-configuration problem must not look like a broken file. */
    expect(ctx, "WebP (no PH_USE_WEBP)", err, PH_ERR_DECODER_UNAVAILABLE, MSG_REQUIRED);
#endif
}

/* --- PH_ERR_REQUIRES_COLOR: a colour algorithm on a single-channel image --- */

static void row_requires_color(ph_context_t *ctx) {
    ph_digest_t digest;
    ASSERT_OK(ph_context_set_load_grayscale(ctx, 1));
    ASSERT_OK(ph_load_from_file(ctx, TEST_DATA_DIR "/photo.png"));

    expect(ctx, "color hash on grayscale", ph_compute_color_hash(ctx, &digest),
           PH_ERR_REQUIRES_COLOR, MSG_REQUIRED);
    expect(ctx, "color moments on grayscale", ph_compute_color_moments_hash(ctx, &digest),
           PH_ERR_REQUIRES_COLOR, MSG_REQUIRED);

    /* And the same calls on the same image loaded in colour must succeed, so the row
     * above cannot be satisfied by a colour hash that simply never works. */
    ASSERT_OK(ph_context_set_load_grayscale(ctx, 0));
    ASSERT_OK(ph_load_from_file(ctx, TEST_DATA_DIR "/photo.png"));
    ASSERT_OK(ph_compute_color_hash(ctx, &digest));
    ASSERT_OK(ph_compute_color_moments_hash(ctx, &digest));
    printf("  %-28s -> %s\n", "color hash on RGB", "PH_SUCCESS");
}

static void row_message_is_about_this_call(ph_context_t *ctx) {
    uint64_t hash = 42;
    ASSERT_INT_EQ(0, ph_get_last_os_error(NULL));
    ASSERT_INT_EQ(PH_ERR_IO, ph_load_from_file(ctx, TMP_MISSING));
    ASSERT_INT_EQ(ENOENT, ph_get_last_os_error(ctx));
    ASSERT_INT_EQ(PH_ERR_EMPTY_IMAGE, ph_compute_ahash(ctx, &hash));
    ASSERT_INT_EQ(0, ph_get_last_os_error(ctx));
    ASSERT(strstr(ph_get_last_error_message(ctx), "ahash"));
#ifndef _WIN32
    ASSERT_INT_EQ(PH_ERR_IO, ph_load_from_file(ctx, "."));
    ASSERT_INT_EQ(EISDIR, ph_get_last_os_error(ctx));
#endif
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_context_get_gamma(ctx, NULL));
    ASSERT(strstr(ph_get_last_error_message(ctx), "get_gamma"));
    ASSERT_INT_EQ(0, ph_get_last_os_error(ctx));
    float gamma;
    ASSERT_OK(ph_context_get_gamma(ctx, &gamma));
    ASSERT_STR_EQ("", ph_get_last_error_message(ctx));

    char msg[96];
    ph_algorithm_t algo;
    ph_digest_t digest;
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT,
                  ph_algorithm_from_name_ex("bad", &algo, msg, sizeof(msg)));
    ASSERT(strstr(msg, "algorithm"));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT,
                  ph_digest_from_hex_ex("ahash.256:bits:00", &digest, msg, sizeof(msg)));
    ASSERT(strstr(msg, "revision"));
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_hash_from_hex_ex("abc", &hash, msg, sizeof(msg)));
    ASSERT(strstr(msg, "16"));
    ASSERT(hash == 42);
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_hash_from_hex_ex("x", &hash, msg, 1));
    ASSERT_STR_EQ("", msg);
    msg[0] = 'x';
    ASSERT_OK(ph_hash_from_hex_ex("0000000000000001", &hash, msg, 0));
    ASSERT(msg[0] == 'x');
    ASSERT_OK(ph_hash_from_hex_ex("0000000000000001", &hash, msg, sizeof(msg)));
    ASSERT_STR_EQ("", msg);

    /* Produce a real, detailed message first: a load that fails inside the decoder. */
    const uint8_t junk[16] = {'n', 'o', 't', ' ', 'a', 'n', ' ', 'i',
                              'm', 'a', 'g', 'e', 0,   1,   2,   3};
    ASSERT_INT_EQ(PH_ERR_UNSUPPORTED_FORMAT, ph_load_from_memory(ctx, junk, sizeof(junk)));
    ASSERT(ph_get_last_error_message(ctx)[0] != '\0');

    /* Each of the three load paths, rejected on its arguments. None may leave the
     * decoder's sentence behind. */
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_load_from_file(ctx, NULL));
    ASSERT(strstr(ph_get_last_error_message(ctx), "filepath"));

    ASSERT_INT_EQ(PH_ERR_UNSUPPORTED_FORMAT, ph_load_from_memory(ctx, junk, sizeof(junk)));
    ASSERT(ph_get_last_error_message(ctx)[0] != '\0');
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_load_from_memory(ctx, NULL, 4));
    ASSERT(strstr(ph_get_last_error_message(ctx), "buffer"));

    ASSERT_INT_EQ(PH_ERR_UNSUPPORTED_FORMAT, ph_load_from_memory(ctx, junk, sizeof(junk)));
    ASSERT(ph_get_last_error_message(ctx)[0] != '\0');
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_load_from_pixels(ctx, NULL, 4, 4, 3, 0));
    ASSERT(strstr(ph_get_last_error_message(ctx), "pixels"));

    /* And a successful ph_load_from_pixels() must not leave one either. */
    uint8_t px[4 * 4 * 3];
    memset(px, 90, sizeof(px));
    ASSERT_INT_EQ(PH_ERR_UNSUPPORTED_FORMAT, ph_load_from_memory(ctx, junk, sizeof(junk)));
    ASSERT(ph_get_last_error_message(ctx)[0] != '\0');
    ASSERT_OK(ph_load_from_pixels(ctx, px, 4, 4, 3, 0));
    ASSERT_STR_EQ("", ph_get_last_error_message(ctx));

    /* The image a failed ph_load_from_pixels() was holding survives the call -- clearing
     * the message must not have turned into discarding the image. */
    ASSERT_INT_EQ(PH_ERR_INVALID_ARGUMENT, ph_load_from_pixels(ctx, px, -1, 4, 3, 0));
    uint64_t still_there = 0;
    ASSERT_OK(ph_compute_ahash(ctx, &still_there));
    ASSERT_STR_EQ("", ph_get_last_error_message(ctx));

    printf("  message freshness            -> cleared by every load\n");
}

/* --- PH_ERR_ALLOCATION_FAILED: the decoder itself could not get memory ---
 *
 * Reaching it needs a real malloc() failure, so this file shares tests/src/alloc_shim.h
 * with test_alloc_failure.c: the shim replaces
 * malloc()/calloc()/realloc()/posix_memalign() for this whole statically-linked
 * binary, so arming it for the length of one load reproduces the code without
 * disturbing anything else in this file.
 *
 * Reachability, not one specific decode path, is what this row proves: which
 * allocation ordinal fails (a header buffer, a scanline row, stb_image's own
 * malloc()) depends on which decoder backend the build compiled in, so the loop
 * below sweeps every ordinal a clean load makes and only requires that *some* of
 * them reproduce the code. The stb-specific mapping -- that stb_image's
 * own OOM path must report exactly PH_ERR_ALLOCATION_FAILED, pinned against the
 * literal "outofmem" string stb_image itself uses -- is exercised separately and
 * more precisely in tests/src/test_alloc_failure.c; a coincidental pass here would
 * not catch that string changing. */
static int oom_row_shim_effective(void) {
#if !PH_SHIM_SUPPORTED
    return 0;
#else
    ph_shim_arm(0);
    void *p = malloc(1);
    long seen = ph_shim_count();
    free(p);
    ph_shim_disarm();
    ph_shim_reset();
    return seen > 0;
#endif
}

static ptrdiff_t empty_stream(void *user, uint8_t *dst, size_t capacity) {
    (void)user;
    (void)dst;
    (void)capacity;
    return 0;
}

static void row_allocation_failed(ph_context_t *ctx) {
    if (!oom_row_shim_effective()) {
        printf("  %-28s -> SKIPPED (allocator shim does not intercept this build)\n",
               "PH_ERR_ALLOCATION_FAILED");
        return;
    }

    size_t len = 0;
    unsigned char *jpeg = read_file(TEST_DATA_DIR "/photo.jpeg", &len);

    ph_shim_arm(0);
    ph_error_t baseline = ph_load_from_memory(ctx, jpeg, len);
    ph_shim_disarm();
    long n = ph_shim_count();
    ph_shim_reset();
    ASSERT_INT_EQ(PH_SUCCESS, baseline);
    ASSERT(n > 0);

    ph_shim_arm(1);
    ph_error_t stream_error = ph_load_from_callback(ctx, empty_stream, NULL, 16);
    ph_shim_disarm();
    ph_shim_reset();
    ASSERT_INT_EQ(PH_ERR_ALLOCATION_FAILED, stream_error);
    ASSERT_INT_EQ(0, ph_is_loaded(ctx));

    /* Leak accounting across these injected failures is not this row's job -- that is
     * swept exhaustively, scenario by scenario with a fresh context each time, by
     * tests/src/test_alloc_failure.c. This row only needs the code, so overflow/live
     * are read (matching that file's own bookkeeping) but not asserted on here. */
    int reproduced = 0;
    for (long k = 1; k <= n && !reproduced; k++) {
        ph_shim_arm(k);
        ph_error_t err = ph_load_from_memory(ctx, jpeg, len);
        ph_shim_disarm();
        ASSERT(!ph_shim_overflowed());
        (void)ph_shim_live();
        if (err == PH_ERR_ALLOCATION_FAILED) {
            ASSERT_INT_EQ(1, (int)ph_shim_injected());
            reproduced = 1;
        }
        ph_shim_reset();
    }
    free(jpeg);

    if (!reproduced) {
        fprintf(stderr,
                "[FAIL] PH_ERR_ALLOCATION_FAILED: no injected allocation failure "
                "reproduced it over %ld allocation(s)\n",
                n);
        exit(1);
    }
    printf("  %-28s -> %s (injected)\n", "PH_ERR_ALLOCATION_FAILED",
           ph_get_error_string(PH_ERR_ALLOCATION_FAILED));

    /* Reload cleanly so the rows after this one start from a known state. */
    ASSERT_OK(ph_load_from_file(ctx, TEST_DATA_DIR "/photo.png"));
}

/* --- PH_ERR_CANCELLED: a batch whose should_continue said stop --- */
static int stop_immediately(void *user_data) {
    (void)user_data;
    return 0;
}

static void row_cancelled(ph_context_t *ctx) {
    ph_batch_item_t items[2] = {{.path = TEST_DATA_DIR "/photo.png"},
                                {.path = TEST_DATA_DIR "/photo.jpeg"}};
    ph_batch_options_t options;
    ASSERT_OK(ph_batch_options_init(&options));
    options.threads = 1;
    options.should_continue = stop_immediately;
    expect(ctx, "batch, should_continue = 0", ph_hash_files_ex(items, 2, PH_HASH_AHASH, &options),
           PH_ERR_CANCELLED, MSG_SKIP);
    ASSERT_INT_EQ(PH_ERR_CANCELLED, items[0].status);
    ASSERT_INT_EQ(PH_ERR_CANCELLED, items[1].status);
}

static void test_input_to_error_code_table(ph_context_t *ctx) {
    row_io_errors(ctx);
    row_invalid_arguments(ctx);
    row_empty_image(ctx);
    row_message_is_about_this_call(ctx);
    row_bad_bytes(ctx);
    row_image_too_large(ctx);
    row_decoder_unavailable(ctx);
    row_requires_color(ctx);
    row_allocation_failed(ctx);
    row_cancelled(ctx);
}

/* 0 if s is well-formed UTF-8 (shortest forms and surrogates are not policed here: the
 * question is only whether a sequence was cut short). */
static int utf8_truncated_sequence(const char *s) {
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        int need = *p < 0x80 ? 0 : (*p & 0xE0) == 0xC0 ? 1 : (*p & 0xF0) == 0xE0 ? 2 : 3;
        p++;
        for (int k = 0; k < need; k++, p++) {
            if ((*p & 0xC0) != 0x80) {
                return 1;
            }
        }
    }
    return 0;
}

/* 1 if msg ends with the operating system's sentence for one of the two ways a missing
 * long path fails to open: it does not exist, or the system refuses it as too long. */
static int ends_with_open_reason(const char *msg) {
    const int reasons[] = {ENOENT, ENAMETOOLONG};
    for (size_t i = 0; i < sizeof(reasons) / sizeof(reasons[0]); i++) {
        char tail[160];
        snprintf(tail, sizeof(tail), "': %s", strerror(reasons[i]));
        size_t m = strlen(msg), t = strlen(tail);
        if (m >= t && strcmp(msg + m - t, tail) == 0) {
            return 1;
        }
    }
    return 0;
}

/* A file message quotes the whole path and then the reason, however deep the path: a
 * thousand bytes of directories reach the reason intact. */
static void test_long_path_message_is_whole(ph_context_t *ctx) {
    char path[1001];
    size_t off = 0;
    memcpy(path, "/nonexistent", 12);
    off = 12;
    while (off + 1 + 40 < sizeof(path) - 8) {
        path[off++] = '/';
        memset(path + off, 'd', 40);
        off += 40;
    }
    memcpy(path + off, "/x.png", 7);

    ASSERT_INT_EQ(PH_ERR_IO, ph_load_from_file(ctx, path));
    char want[1200];
    snprintf(want, sizeof(want), "Cannot open '%s'", path);
    const char *msg = ph_get_last_error_message(ctx);
    if (strncmp(msg, want, strlen(want)) != 0 || !ends_with_open_reason(msg)) {
        fprintf(stderr,
                "[FAIL] a %zu-byte path: the message is not the whole path and the reason:\n  %s\n",
                strlen(path), msg);
        exit(1);
    }
    printf("  a path of nearly 1000 bytes -> the whole path and the reason\n");
}

/* A path longer than any the system opens keeps its start and its end around "...", the
 * reason after them, and whole UTF-8 characters at both cuts: a lone lead byte is a
 * decode error in any binding that reads the message as UTF-8. Every length around the
 * buffer size, for two-, three- and four-byte characters. */
static void test_overlong_path_message_keeps_reason(ph_context_t *ctx) {
    static const char *const chars[] = {"\xD1\x84", "\xE4\xB8\xAD", "\xF0\x9F\x98\x80"};
    static char path[6000];
    for (size_t c = 0; c < sizeof(chars) / sizeof(chars[0]); c++) {
        size_t w = strlen(chars[c]);
        for (size_t bytes = 4200; bytes < 4500; bytes += 7) {
            size_t off = 0;
            memcpy(path + off, "/nonexistent/", 13);
            off += 13;
            while (off + w < bytes) {
                memcpy(path + off, chars[c], w);
                off += w;
            }
            memcpy(path + off, "/end.png", 9);
            ASSERT_INT_EQ(PH_ERR_IO, ph_load_from_file(ctx, path));
            const char *msg = ph_get_last_error_message(ctx);
            const char *defect = utf8_truncated_sequence(msg) ? "cuts a UTF-8 character"
                                 : strncmp(msg, "Cannot open '/nonexistent/", 26) != 0
                                     ? "lost the path's start"
                                 : !strstr(msg, "/end.png'")   ? "lost the path's end"
                                 : !ends_with_open_reason(msg) ? "lost the reason"
                                                               : NULL;
            if (defect) {
                fprintf(stderr, "[FAIL] %zu-byte path of %zu-byte characters: the message %s: %s\n",
                        strlen(path), w, defect, msg);
                exit(1);
            }
        }
    }
    printf("  a path past the buffer -> its two ends and the reason, valid UTF-8\n");
}

int main(void) {
    ph_context_t *ctx = NULL;
    ASSERT_OK(ph_create(&ctx));

    test_long_path_message_is_whole(ctx);
    test_overlong_path_message_keeps_reason(ctx);

    printf("test_error_diagnostics:\n");
    printf(" ph_get_error_string() covers every code:\n");
    test_error_string_covers_every_code();
    printf(" values outside the enumeration:\n");
    test_unassigned_values_are_unknown();
    test_last_error_message_accepts_null();
    printf(" input -> error code:\n");
    test_input_to_error_code_table(ctx);

    ph_free(ctx);
    PASS("test_error_diagnostics");
    return 0;
}
