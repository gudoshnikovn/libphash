#include "digest.h"
#include "safety.h"

#include <math.h>
#include <stddef.h> // For size_t
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#if defined(_MSC_VER)
#    include <intrin.h>
#endif

/* One 64-bit popcount. GCC and Clang lower the builtin to the POPCNT instruction on x86-64
 * (the build's SSE4.2 baseline includes it) and to CNT on arm64; MSVC's intrinsic always
 * emits POPCNT on x64. */
static inline int popcount64(uint64_t x) {
#if defined(__GNUC__) || defined(__clang__)
    return __builtin_popcountll(x);
#elif defined(_MSC_VER) && defined(_M_X64)
    return (int)__popcnt64(x); /* at most 64 */
#else
    int count = 0;
    while (x) {
        x &= (x - 1);
        count++;
    }
    return count;
#endif
}

PH_API int ph_hamming_distance(uint64_t hash1, uint64_t hash2) { return popcount64(hash1 ^ hash2); }

/* Shared tail of ph_hamming_distance_digest(): plain byte-at-a-time XOR + popcount. Used
 * both for the bytes the word loop leaves, and standalone (over the whole digest) by
 * ph_hamming_distance_digest_scalar(), which exists only so
 * tests/src/test_simd_equivalence.c can compare the two against each other. */
static int hamming_scalar_tail(const uint8_t *a, const uint8_t *b, size_t len, size_t start,
                               int total) {
    for (size_t i = start; i < len; i++) {
        uint8_t x = a[i] ^ b[i];
#if defined(__GNUC__) || defined(__clang__)
        total += __builtin_popcount(x);
#else
        while (x) {
            x &= (x - 1);
            total++;
        }
#endif
    }
    return total;
}

int ph_hamming_distance_digest_scalar(const ph_digest_t *a, const ph_digest_t *b) {
    if (!ph_digests_comparable_as(a, b, PH_DIGEST_KIND_BITS)) {
        return -1;
    }
    return hamming_scalar_tail(a->data, b->data, a->size, 0, 0);
}

static int hamming_bytes(const uint8_t *a, const uint8_t *b, size_t len) {
    int total = 0;
    size_t i = 0;
    for (; i + 8 <= len; i += 8) {
        uint64_t wa, wb;
        memcpy(&wa, &a[i], sizeof(wa));
        memcpy(&wb, &b[i], sizeof(wb));
        total += popcount64(wa ^ wb);
    }
    return hamming_scalar_tail(a, b, len, i, total);
}

/* Eight bytes at a time, then the byte tail. The words are read with memcpy(): the digest's
 * bytes are neither aligned nor typed for a uint64_t load, and the compiler turns the copy
 * into a plain load. Hand-written vector paths (AVX2, NEON) would buy nothing here: a digest
 * is at most 128 bytes, the loop is already vectorised by the compiler where that pays, and
 * measured on arm64 a NEON version was within a nanosecond either way. */
PH_API int ph_hamming_distance_digest(const ph_digest_t *a, const ph_digest_t *b) {
    if (!ph_digests_comparable_as(a, b, PH_DIGEST_KIND_BITS)) {
        return -1;
    }

    return hamming_bytes(a->data, b->data, a->size);
}

static double l2_bytes(const uint8_t *a, const uint8_t *b, int size, int wide) {
    if (wide) {
        double sum = 0;
        for (int i = 0; i + 1 < size; i += 2) {
            double va = ph_read_i16_be(&a[i]) / (double)PH_VECTOR16_SCALE;
            double vb = ph_read_i16_be(&b[i]) / (double)PH_VECTOR16_SCALE;
            double diff = va - vb;
            sum += diff * diff;
        }
        return sqrt(sum);
    }

    double sum = 0;
    for (int i = 0; i < size; i++) {
        double diff = a[i] - b[i];
        sum += diff * diff;
    }
    return sqrt(sum);
}

/* Euclidean distance over a feature vector, in the features' own units.
 *
 * Two encodings reach here. PH_DIGEST_KIND_VECTOR is one unsigned byte per feature.
 * PH_DIGEST_KIND_VECTOR16 is one signed 16-bit big-endian fixed-point number per feature,
 * in units of 1/PH_VECTOR16_SCALE -- which is what ColorMoments emits, because
 * the third moment has a sign. The two must not be conflated: reading a 16-bit vector as
 * bytes treats each feature's high and low halves as separate features, so a difference of
 * one level in the high byte and one of 1/128 in the low byte would count the same.
 *
 * A digest tagged PH_DIGEST_KIND_UNSPECIFIED -- what a hand-filled FFI struct holds -- is
 * read as bytes. It is only when one
 * side says VECTOR16 that the pairs are decoded, and then the other side must agree or be
 * unspecified. */
PH_API double ph_l2_distance(const ph_digest_t *a, const ph_digest_t *b) {
    if (ph_digest_kind_is(a, PH_DIGEST_KIND_VECTOR16) ||
        ph_digest_kind_is(b, PH_DIGEST_KIND_VECTOR16)) {
        if (!ph_digests_comparable_as(a, b, PH_DIGEST_KIND_VECTOR16)) {
            return -1.0;
        }
        /* Half a feature is not a feature: an odd length is a malformed digest. */
        if (a->size % 2 != 0) {
            return -1.0;
        }

        return l2_bytes(a->data, b->data, a->size, 1);
    }
    if (!ph_digests_comparable_as(a, b, PH_DIGEST_KIND_VECTOR)) {
        return -1.0;
    }
    return l2_bytes(a->data, b->data, a->size, 0);
}

PH_API double ph_similarity(uint64_t a, uint64_t b) {
    int dist = ph_hamming_distance(a, b);
    return 1.0 - (dist / 64.0);
}

PH_API double ph_similarity_digest(const ph_digest_t *a, const ph_digest_t *b) {
    if (!ph_digests_comparable_as(a, b, PH_DIGEST_KIND_BITS)) {
        return -1.0;
    }

    int dist = ph_hamming_distance_digest(a, b);
    if (dist < 0) {
        return -1.0;
    }

    double total_bits = a->size * 8.0;
    return 1.0 - (dist / total_bits);
}

/* Peak of cross-correlation, the comparison the radial hash's source specifies.
 *
 * Zauner 3.2.3 gives it as pHash's own ph_crosscorr(): the Pearson correlation of the two
 * digests is computed at every cyclic shift of the second one, and the largest of those
 * is the score. The maximisation over shifts is the whole point -- a rotation of the
 * image cyclically shifts the radial variance vector, and taking the best shift is what
 * turns that into a match instead of a mismatch.
 *
 * Worth stating plainly, because the maths does not quite say what the name suggests: the
 * shift is applied to the DCT coefficients, and a cyclic shift of a vector is not a cyclic
 * shift of its DCT. What that buys in practice is tolerance to a few degrees of rotation
 * and an exact match on a half turn -- not invariance to an arbitrary one. Measured in
 * tests/src/test_radial.c and docs/algorithm-provenance.md section 7.
 *
 * Degenerate input: a digest whose bytes are all equal has zero variance and no Pearson
 * correlation is defined against it. ph_compute_radial_hash() emits one (all zeroes) for
 * an image with no angular structure, and never otherwise: a real digest is quantised
 * onto 0..255 by its own minimum and maximum. Any score for such a pair would be
 * invented -- 1.0 would declare two unrelated faint or flat images a perfect match -- so
 * the answer is PH_ERR_NO_STRUCTURE, and the caller decides what "no data" means.
 */
static ph_error_t radial_peak(const uint8_t *a, const uint8_t *b, int n, int mirror,
                              double *out_pcc) {
    _Static_assert(PH_DIGEST_MAX_BYTES <= sizeof(ph_radial_profile_t), "cyclic buffer too small");
    /* Exactly, in integers. The bytes are whole numbers, so with sums over i of a_i, b_i,
     * a_i^2, b_i^2 and, at shift d, a_i * b_(i-d):
     *
     *   sum (a_i - mean_a)(b_(i-d) - mean_b) = (n * sum a_i b_(i-d) - sum a * sum b) / n
     *   sum (a_i - mean_a)^2                 = (n * sum a^2 - (sum a)^2) / n
     *
     * and the n cancels between numerator and denominator. Each of these is an exact
     * integer -- at most 180 bytes of at most 255, so every one stays below 2^31 and their
     * products in int64_t -- and the variances do not depend on the shift: a cyclic shift
     * permutes the terms of a sum of squares without changing it. The peak is taken over
     * the exact numerators, and the one division and one square root come last. Rounding
     * therefore happens twice, not at every one of the n^2 additions a floating-point sum
     * would make, and the result does not depend on the order of any sum: no compiler, SIMD
     * width or FMA contraction can move it. */
    int64_t sum_a = 0, sum_b = 0, sum_aa = 0, sum_bb = 0;
    for (int i = 0; i < n; i++) {
        sum_a += a[i];
        sum_b += b[i];
        sum_aa += a[i] * a[i];
        sum_bb += b[i] * b[i];
    }
    const int64_t var_a = n * sum_aa - sum_a * sum_a;
    const int64_t var_b = n * sum_bb - sum_b * sum_b;
    if (var_a <= 0 || var_b <= 0) {
        return PH_ERR_NO_STRUCTURE;
    }

    /* b twice over, so b_((i - d) mod n) is b2[i + n - d] and the inner loop has no
     * modulo in it. */
    uint8_t b2[2 * sizeof(ph_radial_profile_t)];
    int64_t peak_num = INT64_MIN;
    for (int reverse = 0; reverse <= mirror; reverse++) {
        for (int i = 0; i < n; i++) {
            b2[i] = b2[i + n] = b[reverse ? n - 1 - i : i];
        }
        for (int d = 0; d < n; d++) {
            const uint8_t *bd = b2 + n - d;
            /* Each product fits 16 bits (255^2 = 65025) and the sum, at most 180 of them, 24:
             * byte by byte into a 16-bit product is what the compiler widens in one SIMD
             * multiply-accumulate. */
            uint32_t dot = 0;
            for (int i = 0; i < n; i++) {
                dot += (uint16_t)(a[i] * bd[i]);
            }
            const int64_t num = n * (int64_t)dot - sum_a * sum_b;
            if (num > peak_num) {
                peak_num = num;
            }
        }
    }

    /* Each variance is below 2^31, so it converts to double exactly; their product is
     * rounded once. */
    double peak = (double)peak_num / sqrt((double)var_a * (double)var_b);

    /* Rounding can carry a perfect correlation a hair past 1.0; the contract says [-1, 1]
     * and callers compare it against a threshold, so keep it there. */
    if (peak > 1.0) {
        peak = 1.0;
    }
    if (peak < -1.0) {
        peak = -1.0;
    }
    *out_pcc = peak;
    return PH_SUCCESS;
}

PH_API ph_error_t ph_radial_similarity(const ph_digest_t *a, const ph_digest_t *b,
                                       double *out_pcc) {
    if (!out_pcc || !a || !b) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    if (ph_digest_revisions_differ(a, b)) {
        return PH_ERR_REVISION_MISMATCH;
    }
    if (!ph_digests_comparable_as(a, b, PH_DIGEST_KIND_COEFFICIENTS)) {
        return PH_ERR_INVALID_ARGUMENT;
    }

    return radial_peak(a->data, b->data, a->size, 0, out_pcc);
}

PH_API ph_error_t ph_radial_profile_similarity(const ph_radial_profile_t *a,
                                               const ph_radial_profile_t *b, int include_mirror,
                                               double *out_pcc) {
    if (!a || !b || !out_pcc) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    return radial_peak(a->data, b->data, sizeof(a->data), include_mirror != 0, out_pcc);
}

static const char PH_HEX_DIGITS[] = "0123456789abcdef";

/* The text form of a digest is "[<algorithm>.<revision>:]<kind>:<hex>", the first part
 * present exactly when the digest states a revision. The kind names are the lowercase
 * suffixes of the ph_digest_kind_t enumerators, indexed by value, so a binding can derive
 * them from the header mechanically; the algorithm names are ph_algorithm_name()'s. */
static const char *const PH_DIGEST_KIND_NAMES[] = {
    "unspecified", "bits", "coefficients", "vector", "histogram", "vector16",
};
#define PH_DIGEST_KIND_COUNT (sizeof(PH_DIGEST_KIND_NAMES) / sizeof(*PH_DIGEST_KIND_NAMES))

PH_API const char *ph_digest_kind_name(ph_digest_kind_t kind) {
    return (unsigned)kind < PH_DIGEST_KIND_COUNT ? PH_DIGEST_KIND_NAMES[kind] : "unknown";
}

_Static_assert(PH_DIGEST_KIND_COUNT == PH_DIGEST_KIND_VECTOR16 + 1,
               "every digest kind needs a name in its text form");
/* The longest algorithm and revision part: the longest name and a uint8_t revision. */
#define PH_DIGEST_TEXT_ALGO_MAX (sizeof("color_moments.255:") - 1)
_Static_assert(PH_DIGEST_TEXT_ALGO_MAX + sizeof("coefficients:") - 1 + PH_DIGEST_MAX_BYTES * 2 +
                       1 ==
                   PH_DIGEST_HEX_BUFFER_SIZE,
               "PH_DIGEST_HEX_BUFFER_SIZE must fit the longest algorithm and kind names");

PH_API ph_error_t ph_digest_to_hex(const ph_digest_t *d, char *out, size_t out_size) {
    /* size == 0 is accepted here and renders as a bare prefix: ph_digest_from_hex() of
     * that produces such a digest, so rejecting it would break the round trip. */
    if (!ph_digest_is_valid(d) || !out || d->kind >= PH_DIGEST_KIND_COUNT ||
        (d->revision != 0 && d->algorithm >= PH_ALGORITHM_COUNT)) {
        return PH_ERR_INVALID_ARGUMENT;
    }

    char algo[PH_DIGEST_TEXT_ALGO_MAX + 1] = "";
    if (d->revision != 0) {
        snprintf(algo, sizeof(algo), "%s.%d:", ph_algorithm_name(d->algorithm), d->revision);
    }
    size_t algo_len = strlen(algo);
    const char *name = PH_DIGEST_KIND_NAMES[d->kind];
    size_t name_len = strlen(name);
    size_t needed = algo_len + name_len + 1 + d->size * 2u + 1;
    if (out_size < needed) {
        return PH_ERR_INVALID_ARGUMENT;
    }

    memcpy(out, algo, algo_len);
    memcpy(out + algo_len, name, name_len);
    out[algo_len + name_len] = ':';
    char *hex = out + algo_len + name_len + 1;
    for (size_t i = 0; i < d->size; i++) {
        hex[i * 2] = PH_HEX_DIGITS[(d->data[i] >> 4) & 0x0F];
        hex[i * 2 + 1] = PH_HEX_DIGITS[d->data[i] & 0x0F];
    }
    hex[d->size * 2] = '\0';
    return PH_SUCCESS;
}

static int ph_hex_nibble(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

PH_API ph_error_t ph_digest_from_hex(const char *text, ph_digest_t *out) {
    return ph_digest_from_hex_ex(text, out, NULL, 0);
}

PH_API ph_error_t ph_digest_from_hex_ex(const char *text, ph_digest_t *out, char *message,
                                        size_t capacity) {
    if (!text || !out) {
        ph_set_err_msg(message, capacity, "text and out are required");
        return PH_ERR_INVALID_ARGUMENT;
    }

    const char *colon = strchr(text, ':');
    if (!colon) {
        ph_set_err_msg(message, capacity, "missing colon after digest prefix");
        return PH_ERR_INVALID_ARGUMENT;
    }
    /* A dot before the first colon makes it the algorithm and revision part: no kind name
     * has one. */
    ph_algorithm_t algo = PH_ALGO_AHASH;
    int revision = 0;
    const char *dot = memchr(text, '.', (size_t)(colon - text));
    if (dot) {
        char algo_name[PH_DIGEST_TEXT_ALGO_MAX + 1];
        size_t algo_len = (size_t)(dot - text);
        if (algo_len >= sizeof(algo_name)) {
            ph_set_err_msg(message, capacity, "algorithm name too long");
            return PH_ERR_INVALID_ARGUMENT;
        }
        memcpy(algo_name, text, algo_len);
        algo_name[algo_len] = '\0';
        if (ph_algorithm_from_name(algo_name, &algo) != PH_SUCCESS) {
            ph_set_err_msg(message, capacity, "unknown algorithm name");
            return PH_ERR_INVALID_ARGUMENT;
        }
        /* 1 to 255 in decimal, no leading zero: one text per digest. */
        const char *digits = dot + 1;
        if (digits == colon || *digits == '0' || colon - digits > 3) {
            ph_set_err_msg(message, capacity, "expected revision 1..255 without leading zeros");
            return PH_ERR_INVALID_ARGUMENT;
        }
        for (const char *c = digits; c < colon; c++) {
            if (*c < '0' || *c > '9') {
                ph_set_err_msg(message, capacity, "revision must be decimal");
                return PH_ERR_INVALID_ARGUMENT;
            }
            revision = revision * 10 + (*c - '0');
        }
        if (revision > UINT8_MAX) {
            ph_set_err_msg(message, capacity, "revision exceeds 255");
            return PH_ERR_INVALID_ARGUMENT;
        }
        text = colon + 1;
        colon = strchr(text, ':');
        if (!colon) {
            ph_set_err_msg(message, capacity, "missing colon after digest kind");
            return PH_ERR_INVALID_ARGUMENT;
        }
    }
    size_t name_len = (size_t)(colon - text); /* colon is within text */
    size_t kind = 0;
    while (kind < PH_DIGEST_KIND_COUNT &&
           !(strlen(PH_DIGEST_KIND_NAMES[kind]) == name_len &&
             memcmp(PH_DIGEST_KIND_NAMES[kind], text, name_len) == 0)) {
        kind++;
    }
    if (kind == PH_DIGEST_KIND_COUNT) {
        ph_set_err_msg(message, capacity, "unknown digest kind");
        return PH_ERR_INVALID_ARGUMENT;
    }

    const char *hex = colon + 1;
    size_t len = strlen(hex);
    if (len % 2 != 0 || len / 2 > PH_DIGEST_MAX_BYTES) {
        ph_set_err_msg(message, capacity,
                       "expected an even number of hex digits within the digest capacity");
        return PH_ERR_INVALID_ARGUMENT;
    }

    /* Decode into a local first: a malformed string must leave `out` untouched. */
    ph_digest_t decoded;
    size_t n_bytes = len / 2;
    for (size_t i = 0; i < n_bytes; i++) {
        int hi = ph_hex_nibble(hex[i * 2]);
        int lo = ph_hex_nibble(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) {
            ph_set_err_msg(message, capacity, "invalid hex digit in digest");
            return PH_ERR_INVALID_ARGUMENT;
        }
        decoded.data[i] = (uint8_t)((hi << 4) | lo);
    }
    memset(decoded.data + n_bytes, 0, PH_DIGEST_MAX_BYTES - n_bytes);
    decoded.size = (uint8_t)n_bytes;
    decoded.kind = (uint8_t)kind;
    decoded.algorithm = (uint8_t)algo;    /* below PH_ALGORITHM_COUNT; 0 without the part */
    decoded.revision = (uint8_t)revision; /* at most UINT8_MAX, checked above */
    memset(decoded.reserved, 0, sizeof(decoded.reserved));
    *out = decoded;
    ph_set_err_msg(message, capacity, "");
    return PH_SUCCESS;
}

PH_API ph_error_t ph_hash_to_hex(uint64_t hash, char *out, size_t out_size) {
    if (!out || out_size < 17) {
        return PH_ERR_INVALID_ARGUMENT;
    }

    for (int i = 0; i < 8; i++) {
        uint8_t byte = (uint8_t)(hash >> ((7 - i) * 8));
        out[i * 2] = PH_HEX_DIGITS[(byte >> 4) & 0x0F];
        out[i * 2 + 1] = PH_HEX_DIGITS[byte & 0x0F];
    }
    out[16] = '\0';
    return PH_SUCCESS;
}

PH_API ph_error_t ph_hash_from_hex(const char *hex, uint64_t *out) {
    return ph_hash_from_hex_ex(hex, out, NULL, 0);
}

PH_API ph_error_t ph_hash_from_hex_ex(const char *hex, uint64_t *out, char *message,
                                      size_t capacity) {
    if (!hex || !out) {
        ph_set_err_msg(message, capacity, "hex and out are required");
        return PH_ERR_INVALID_ARGUMENT;
    }
    uint64_t value = 0;
    for (int i = 0; i < 16; i++) {
        int nibble = ph_hex_nibble(hex[i]); /* also stops at a NUL before the 16th digit */
        if (nibble < 0) {
            ph_set_err_msg(message, capacity, "expected 16 hexadecimal digits");
            return PH_ERR_INVALID_ARGUMENT;
        }
        value = (value << 4) | (uint64_t)nibble;
    }
    if (hex[16] != '\0') {
        ph_set_err_msg(message, capacity, "more than 16 hexadecimal digits");
        return PH_ERR_INVALID_ARGUMENT;
    }
    *out = value;
    ph_set_err_msg(message, capacity, "");
    return PH_SUCCESS;
}

PH_API ph_error_t ph_digest_vector16_value(const ph_digest_t *digest, size_t index, double *value) {
    if (!value || !ph_digest_is_valid(digest) || digest->kind != PH_DIGEST_KIND_VECTOR16 ||
        digest->size % 2 || index >= digest->size / 2u) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    *value = ph_read_i16_be(digest->data + 2 * index) / (double)PH_VECTOR16_SCALE;
    return PH_SUCCESS;
}

/* Validate once per pair of shapes. Columns share a shape across all rows. */
static ph_error_t comparison_shape(const ph_digest_t *a, const ph_digest_t *b) {
    if (ph_digest_revisions_differ(a, b)) {
        return PH_ERR_REVISION_MISMATCH;
    }
    if (a->kind != b->kind || a->kind == PH_DIGEST_KIND_UNSPECIFIED ||
        a->kind >= PH_DIGEST_KIND_COUNT ||
        !ph_digests_comparable_as(a, b, (ph_digest_kind_t)a->kind) ||
        (a->kind == PH_DIGEST_KIND_VECTOR16 && a->size % 2 != 0)) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    return PH_SUCCESS;
}

static ph_error_t compare_bytes(const ph_digest_t *shape, const uint8_t *a, const uint8_t *b,
                                double *score) {
    switch (shape->kind) {
        case PH_DIGEST_KIND_BITS:
            *score = hamming_bytes(a, b, shape->size);
            return PH_SUCCESS;
        case PH_DIGEST_KIND_COEFFICIENTS:
            return radial_peak(a, b, shape->size, 0, score);
        case PH_DIGEST_KIND_HISTOGRAM:
            return ph_histogram_bytes(a, b, shape->size, score);
        default: /* The two validated vector encodings. */
            *score = l2_bytes(a, b, shape->size, shape->kind == PH_DIGEST_KIND_VECTOR16);
            return PH_SUCCESS;
    }
}

PH_API ph_error_t ph_digest_compare(const ph_digest_t *a, const ph_digest_t *b, double *score) {
    if (!a || !b || !score) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    ph_error_t status = comparison_shape(a, b);
    return status == PH_SUCCESS ? compare_bytes(a, a->data, b->data, score) : status;
}

PH_API ph_error_t ph_hamming_distance_many(uint64_t query, const uint64_t *hashes, size_t count,
                                           uint8_t *distances, size_t capacity) {
    if (count > capacity || count > SIZE_MAX / sizeof(*hashes) ||
        (count && (!hashes || !distances))) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    for (size_t i = 0; i < count; i++) {
        distances[i] = (uint8_t)popcount64(query ^ hashes[i]); /* At most 64. */
    }
    return PH_SUCCESS;
}

PH_API ph_error_t ph_hamming_distance_pairs(const uint64_t *left, size_t left_count,
                                            const uint64_t *right, size_t right_count,
                                            uint8_t *distances, size_t capacity) {
    if (left_count != right_count || left_count > capacity ||
        left_count > SIZE_MAX / sizeof(*left) || (left_count && (!left || !right || !distances))) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    for (size_t i = 0; i < left_count; i++) {
        distances[i] = (uint8_t)popcount64(left[i] ^ right[i]); /* At most 64. */
    }
    return PH_SUCCESS;
}

static int valid_outputs(size_t count, double *scores, ph_error_t *statuses, size_t capacity) {
    return count <= capacity && count <= SIZE_MAX / sizeof(*scores) &&
           count <= SIZE_MAX / sizeof(*statuses) && (!count || (scores && statuses));
}

static ph_error_t compare_array(const ph_digest_t *left, int pairs, const ph_digest_t *right,
                                size_t count, double *scores, ph_error_t *statuses,
                                size_t capacity) {
    if (!valid_outputs(count, scores, statuses, capacity) || count > SIZE_MAX / sizeof(*right) ||
        (count && (!left || !right))) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    for (size_t i = 0; i < count; i++) {
        statuses[i] = ph_digest_compare(&left[pairs ? i : 0], &right[i], &scores[i]);
        if (statuses[i] != PH_SUCCESS) {
            scores[i] = nan("");
        }
    }
    return PH_SUCCESS;
}

PH_API ph_error_t ph_digest_compare_many(const ph_digest_t *query, const ph_digest_t *digests,
                                         size_t count, double *scores, ph_error_t *statuses,
                                         size_t capacity) {
    return compare_array(query, 0, digests, count, scores, statuses, capacity);
}

PH_API ph_error_t ph_digest_compare_pairs(const ph_digest_t *left, size_t left_count,
                                          const ph_digest_t *right, size_t right_count,
                                          double *scores, ph_error_t *statuses, size_t capacity) {
    if (left_count != right_count) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    return compare_array(left, 1, right, left_count, scores, statuses, capacity);
}

static int column_shape(const ph_batch_column_t *c, ph_digest_t *shape) {
    if (!c || c->struct_size < sizeof(*c) || !c->digest_size ||
        c->digest_size > PH_DIGEST_MAX_BYTES || c->count > SIZE_MAX / c->digest_size ||
        (c->count && (!c->data || !c->statuses)) || (unsigned)c->algorithm >= PH_ALGORITHM_COUNT ||
        (unsigned)c->kind >= PH_DIGEST_KIND_COUNT) {
        return 0;
    }
    /* The bounds above fit the metadata fields of ph_digest_t. */
    shape->size = (uint8_t)c->digest_size;
    shape->kind = (uint8_t)c->kind;
    shape->algorithm = (uint8_t)c->algorithm;
    shape->revision = c->revision;
    return 1;
}

static ph_error_t compare_columns(const ph_digest_t *query, const ph_batch_column_t *left,
                                  const ph_batch_column_t *right, double *scores,
                                  ph_error_t *statuses, size_t capacity) {
    ph_digest_t a, b;
    if (!column_shape(right, &b) || !valid_outputs(right->count, scores, statuses, capacity)) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    if (left) {
        if (!column_shape(left, &a) || left->count != right->count) {
            return PH_ERR_INVALID_ARGUMENT;
        }
        query = &a;
    }
    if (!right->count) {
        return PH_SUCCESS;
    }
    if (!query) {
        return PH_ERR_INVALID_ARGUMENT;
    }

    ph_error_t compatible = comparison_shape(query, &b);
    for (size_t i = 0; i < right->count; i++) {
        ph_error_t status = left ? left->statuses[i] : PH_SUCCESS;
        if (status == PH_SUCCESS) {
            status = right->statuses[i];
        }
        if (status == PH_SUCCESS) {
            status = compatible;
        }
        if (status == PH_SUCCESS) {
            const uint8_t *bytes = left ? left->data + i * left->digest_size : query->data;
            status = compare_bytes(&b, bytes, right->data + i * right->digest_size, &scores[i]);
        }
        if (status != PH_SUCCESS) {
            scores[i] = nan("");
        }
        statuses[i] = status;
    }
    return PH_SUCCESS;
}

PH_API ph_error_t ph_batch_column_compare_many(const ph_digest_t *query,
                                               const ph_batch_column_t *column, double *scores,
                                               ph_error_t *statuses, size_t capacity) {
    return compare_columns(query, NULL, column, scores, statuses, capacity);
}

PH_API ph_error_t ph_batch_column_compare_pairs(const ph_batch_column_t *left,
                                                const ph_batch_column_t *right, double *scores,
                                                ph_error_t *statuses, size_t capacity) {
    if (!left) {
        return PH_ERR_INVALID_ARGUMENT;
    }
    return compare_columns(NULL, left, right, scores, statuses, capacity);
}
