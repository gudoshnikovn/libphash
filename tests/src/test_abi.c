#include "libphash.h"
#include "test_macros.h"

#include <stddef.h>
#include <stdio.h>

/* Layout of the public structs is part of the ABI: a consumer compiled against one
 * libphash.h and linked with another shared library of the same soname reads these
 * fields at the offsets it was compiled with. This file pins them, so that a layout
 * change shows up as a failing test in the diff that makes it rather than as a
 * consumer reading garbage. A change here is a new major version. */

/* This file is also built a second time with -fshort-enums (test_abi_short_enums in the
 * Makefile and in CMake), which is the flag that shrinks an enum without a spacer. It
 * must therefore stay header-only: it calls no library function, because that second
 * binary is deliberately not ABI-compatible with the library it would link against. */

/* The extensible structs of 2.1, checked by the compiler, so that a cross-compiler for a
 * target without a sysroot can check them too. The models: LP64 and LLP64 (the same
 * offsets, since no public field is a long), and 32 bits with uint64_t aligned to 4 (i386
 * System V) or to 8 (Arm, Windows).
 *
 * A struct ends where its last field does: a field appended after implicit padding would
 * fill it and leave sizeof unchanged, and struct_size could not tell the two versions
 * apart. */
typedef struct {
    char c;
    uint64_t v;
} align_u64_t;

enum {
    U64_ALIGN = offsetof(align_u64_t, v),
};

#define ENDS_WITH(T, last) \
    _Static_assert(sizeof(T) == offsetof(T, last) + sizeof(((T *)0)->last), #T " ends in padding")
#define AT(T, field, bits64, bits32)                                                  \
    _Static_assert(offsetof(T, field) == (sizeof(void *) == 8 ? (bits64) : (bits32)), \
                   #T "." #field " moved")
#define SIZE(T, bits64, bits32) \
    _Static_assert(sizeof(T) == (sizeof(void *) == 8 ? (bits64) : (bits32)), #T " changed size")

_Static_assert(sizeof(size_t) == sizeof(void *) && sizeof(ptrdiff_t) == sizeof(void *),
               "a data model these offsets do not cover");

AT(ph_config_t, struct_size, 0, 0);
AT(ph_config_t, gamma, 8, 4);
AT(ph_config_t, gray_r, 12, 8);
AT(ph_config_t, gray_g, 16, 12);
AT(ph_config_t, gray_b, 20, 16);
AT(ph_config_t, load_grayscale, 24, 20);
AT(ph_config_t, alpha_mode, 28, 24);
AT(ph_config_t, auto_orient, 32, 28);
AT(ph_config_t, mhash_alpha, 36, 32);
AT(ph_config_t, mhash_level, 40, 36);
AT(ph_config_t, mhash_size, 44, 40);
AT(ph_config_t, phash_dct_size, 48, 44);
AT(ph_config_t, phash_reduction_size, 52, 48);
AT(ph_config_t, radial_projections, 56, 52);
AT(ph_config_t, radial_samples, 60, 56);
AT(ph_config_t, radial_sigma, 64, 60);
AT(ph_config_t, block_size, 68, 64);
AT(ph_config_t, whash_mode, 72, 68);
AT(ph_config_t, whash_remove_max_haar_ll, 76, 72);
AT(ph_config_t, max_pixels, 80, 72 + U64_ALIGN);
AT(ph_config_t, decode_scale, 88, 80 + U64_ALIGN);
AT(ph_config_t, reserved, 92, 84 + U64_ALIGN);
SIZE(ph_config_t, 96, 88 + U64_ALIGN);
ENDS_WITH(ph_config_t, reserved);

AT(ph_image_info_t, struct_size, 0, 0);
AT(ph_image_info_t, format, 8, 4);
AT(ph_image_info_t, width, 12, 8);
AT(ph_image_info_t, height, 16, 12);
AT(ph_image_info_t, channels, 20, 16);
AT(ph_image_info_t, has_alpha, 24, 20);
AT(ph_image_info_t, orientation, 28, 24);
AT(ph_image_info_t, applied_orientation, 32, 28);
AT(ph_image_info_t, reserved, 36, 32);
SIZE(ph_image_info_t, 40, 36);
ENDS_WITH(ph_image_info_t, reserved);

AT(ph_pixel_layout_t, struct_size, 0, 0);
AT(ph_pixel_layout_t, format, 8, 4);
AT(ph_pixel_layout_t, bits_per_channel, 12, 8);
AT(ph_pixel_layout_t, premultiplied, 16, 12);
AT(ph_pixel_layout_t, row_stride, 24, 16);
AT(ph_pixel_layout_t, pixel_stride, 32, 20);
AT(ph_pixel_layout_t, orientation, 40, 24);
AT(ph_pixel_layout_t, reserved, 44, 28);
SIZE(ph_pixel_layout_t, 48, 32);
ENDS_WITH(ph_pixel_layout_t, reserved);

AT(ph_digest_column_t, struct_size, 0, 0);
AT(ph_digest_column_t, data, 8, 4);
AT(ph_digest_column_t, statuses, 16, 8);
AT(ph_digest_column_t, count, 24, 12);
AT(ph_digest_column_t, digest_size, 32, 16);
AT(ph_digest_column_t, algorithm, 40, 20);
AT(ph_digest_column_t, kind, 44, 24);
AT(ph_digest_column_t, revision, 48, 28);
AT(ph_digest_column_t, reserved, 49, 29);
SIZE(ph_digest_column_t, 56, 36);
ENDS_WITH(ph_digest_column_t, reserved);

AT(ph_batch_run_options_t, struct_size, 0, 0);
AT(ph_batch_run_options_t, threads, 8, 4);
AT(ph_batch_run_options_t, should_continue, 16, 8);
AT(ph_batch_run_options_t, on_progress, 24, 12);
AT(ph_batch_run_options_t, on_item_done, 32, 16);
AT(ph_batch_run_options_t, user_data, 40, 20);
SIZE(ph_batch_run_options_t, 48, 24);
ENDS_WITH(ph_batch_run_options_t, user_data);

AT(ph_build_features_t, struct_size, 0, 0);
AT(ph_build_features_t, simd, 8, 4);
AT(ph_build_features_t, zlib, 16, 8);
AT(ph_build_features_t, threads, 24, 12);
AT(ph_build_features_t, mock, 28, 16);
AT(ph_build_features_t, native_jpeg, 32, 20);
AT(ph_build_features_t, native_png, 36, 24);
AT(ph_build_features_t, native_webp, 40, 28);
AT(ph_build_features_t, description, 48, 32);
SIZE(ph_build_features_t, 56, 36);
ENDS_WITH(ph_build_features_t, description);

/* All bytes, so the same on every target. */
AT(ph_radial_profile_t, data, 0, 0);
AT(ph_radial_profile_t, revision, 180, 180);
AT(ph_radial_profile_t, reserved, 181, 181);
SIZE(ph_radial_profile_t, 184, 184);
_Static_assert(_Alignof(ph_radial_profile_t) == 1, "ph_radial_profile_t is all bytes");

/* Array elements, whose size never changes. */
SIZE(ph_batch_buffer_t, 16, 8);
SIZE(ph_batch_pixels_t, 24, 16);

/* Every public enum is 4 bytes wide whatever -fshort-enums says: that width is the type
 * of every ph_error_t return value and of the batch structs' `status` field. */
static void test_public_enums_are_32_bit(void) {
    ASSERT_INT_EQ(4, (int)sizeof(ph_format_t));
    ASSERT_INT_EQ(4, (int)sizeof(ph_pixel_format_t));
    ASSERT_INT_EQ(4, (int)sizeof(ph_error_t));
    ASSERT_INT_EQ(4, (int)sizeof(ph_digest_kind_t));
    ASSERT_INT_EQ(4, (int)sizeof(ph_hash_flags_t));
    ASSERT_INT_EQ(4, (int)sizeof(ph_whash_mode_t));
    ASSERT_INT_EQ(4, (int)sizeof(ph_decode_scale_t));
    ASSERT_INT_EQ(4, (int)sizeof(ph_alpha_mode_t));
    ASSERT_INT_EQ(4, (int)sizeof(ph_algorithm_t));
    PASS("test_public_enums_are_32_bit");
}

/* The hash arrays in the batch structs are sized by their own capacity, not by
 * PH_HASH_FLAGS_COUNT, so adding a uint64_t algorithm inside 2.x does not move `status`
 * or change the struct size. */
static void test_batch_hash_capacity_is_decoupled_from_flag_count(void) {
    ASSERT_INT_EQ(8, PH_BATCH_HASHES_CAPACITY);
    ASSERT(PH_HASH_FLAGS_COUNT <= PH_BATCH_HASHES_CAPACITY);

    ph_batch_item_t item;
    ph_batch_buffer_item_t buffer_item;
    ASSERT_INT_EQ(PH_BATCH_HASHES_CAPACITY, (int)(sizeof(item.hashes) / sizeof(item.hashes[0])));
    ASSERT_INT_EQ(PH_BATCH_HASHES_CAPACITY,
                  (int)(sizeof(buffer_item.hashes) / sizeof(buffer_item.hashes[0])));
    PASS("test_batch_hash_capacity_is_decoupled_from_flag_count");
}

/* Field order holds on every target; the exact byte offsets below depend on pointer width
 * and on the target's uint64_t alignment, so they are pinned only for 64-bit targets,
 * which is every platform in the CI matrix. */
static void test_batch_struct_layout(void) {
    ASSERT_INT_EQ(0, (int)offsetof(ph_batch_item_t, path));
    ASSERT(offsetof(ph_batch_item_t, hashes) >= sizeof(const char *));
    ASSERT_INT_EQ(
        (int)(offsetof(ph_batch_item_t, hashes) + PH_BATCH_HASHES_CAPACITY * sizeof(uint64_t)),
        (int)offsetof(ph_batch_item_t, status));

    ASSERT_INT_EQ(0, (int)offsetof(ph_batch_buffer_item_t, buffer));
    ASSERT(offsetof(ph_batch_buffer_item_t, length) >= sizeof(const uint8_t *));
    ASSERT(offsetof(ph_batch_buffer_item_t, hashes) >=
           offsetof(ph_batch_buffer_item_t, length) + sizeof(size_t));
    ASSERT_INT_EQ((int)(offsetof(ph_batch_buffer_item_t, hashes) +
                        PH_BATCH_HASHES_CAPACITY * sizeof(uint64_t)),
                  (int)offsetof(ph_batch_buffer_item_t, status));

    if (sizeof(void *) == 8) {
        ASSERT_INT_EQ(8, (int)offsetof(ph_batch_item_t, hashes));
        ASSERT_INT_EQ(72, (int)offsetof(ph_batch_item_t, status));
        ASSERT_INT_EQ(80, (int)sizeof(ph_batch_item_t));

        ASSERT_INT_EQ(8, (int)offsetof(ph_batch_buffer_item_t, length));
        ASSERT_INT_EQ(16, (int)offsetof(ph_batch_buffer_item_t, hashes));
        ASSERT_INT_EQ(80, (int)offsetof(ph_batch_buffer_item_t, status));
        ASSERT_INT_EQ(88, (int)sizeof(ph_batch_buffer_item_t));
    } else {
        printf("[INFO] %d-bit target: exact batch struct offsets not pinned\n",
               (int)(sizeof(void *) * 8));
    }
    PASS("test_batch_struct_layout");
}

/* The options struct carries its own size, so later fields can be appended; the fields
 * that exist must still never move. */
static void test_batch_options_layout(void) {
    ASSERT_INT_EQ(0, (int)offsetof(ph_batch_options_t, struct_size));
    if (sizeof(void *) == 8) {
        ASSERT_INT_EQ(8, (int)offsetof(ph_batch_options_t, config));
        ASSERT_INT_EQ(16, (int)offsetof(ph_batch_options_t, threads));
        ASSERT_INT_EQ(24, (int)offsetof(ph_batch_options_t, should_continue));
        ASSERT_INT_EQ(32, (int)offsetof(ph_batch_options_t, on_progress));
        ASSERT_INT_EQ(40, (int)offsetof(ph_batch_options_t, user_data));
        ASSERT_INT_EQ(48, (int)sizeof(ph_batch_options_t));
    }
    PASS("test_batch_options_layout");
}

/* ph_digest_t is all bytes: the same offsets on every target, and alignment 1. */
static void test_digest_layout(void) {
    ASSERT_INT_EQ(136, (int)sizeof(ph_digest_t));
    ASSERT_INT_EQ(1, (int)_Alignof(ph_digest_t));
    ASSERT_INT_EQ(0, (int)offsetof(ph_digest_t, data));
    ASSERT_INT_EQ(128, (int)offsetof(ph_digest_t, size));
    ASSERT_INT_EQ(129, (int)offsetof(ph_digest_t, kind));
    ASSERT_INT_EQ(130, (int)offsetof(ph_digest_t, algorithm));
    ASSERT_INT_EQ(131, (int)offsetof(ph_digest_t, revision));
    ASSERT_INT_EQ(132, (int)offsetof(ph_digest_t, reserved));
    PASS("test_digest_layout");
}

int main(void) {
    test_public_enums_are_32_bit();
    test_digest_layout();
    test_batch_hash_capacity_is_decoupled_from_flag_count();
    test_batch_struct_layout();
    test_batch_options_layout();
    printf("test_abi: PASSED\n");
    return 0;
}
