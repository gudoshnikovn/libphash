# Local patches to the copied-in stb headers

The upstream paths, commits, hashes and patch status are pinned in `THIRD-PARTY-NOTICES.md`.

| File | Upstream | Patch | What it changes |
|---|---|---|---|
| `stb_image.h` | nothings/stb v2.34, `2186693` | `stb_image.h.patch` | An allocation failure in the zlib entry points and in the allocating format probes is reported through `stbi_failure_reason()` as `"outofmem"` instead of being lost or overwritten; truncated flat HDR pixels fail decoding and signed BMP height checks accept top-down images. |
| `stb_image_resize2.h` | nothings/stb_image_resize v2.51, `a4f303e` | `stb_image_resize2.h.patch` | Remove a shared test-only write and copy four-byte SIMD output safely at unaligned addresses. |

Every change is also marked in the file itself with
`/* libphash local patch (not upstream): ... */`. The reasoning is in
`docs/development.md` ("Known vendor patch").

`scripts/vendor/check_stb_patches.sh` (run in CI) downloads each upstream file at its recorded
commit, checks its hash, applies any recorded patch and requires the result to be the vendored
file byte for byte.

## Updating a header

1. Download the new upstream file into a scratch directory and record its commit.
2. If patched, apply the patch there: `patch -p1 < vendor/patches/<file>.patch`. Resolve any
   rejected hunk by hand, keeping the `libphash local patch` markers.
3. Copy the result over `vendor/<file>` and regenerate any required patch from the pristine
   upstream file: `diff -u --label a/<file> --label b/<file> <upstream> vendor/<file> > vendor/patches/<file>.patch`.
4. Record the upstream path (owner/repo/branch/file), commit, patch or `none`, and both hashes in `THIRD-PARTY-NOTICES.md`, run
   `scripts/vendor/check_stb_patches.sh` and `scripts/vendor/check_stb_freshness.sh`, and run `test_alloc_failure` and
   `test_stb_failure_classification` under `make debug && make test` — the second pins
   the error strings `src/loader.c` matches against.

The vendored files are not run through clang-format: a reformatted file no longer
matches upstream line for line, and the patch would stop applying.
