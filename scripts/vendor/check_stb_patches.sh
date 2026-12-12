#!/usr/bin/env bash
# Verify the pinned download, apply any explicitly recorded patch, then check
# the vendored bytes and checksum. Missing patch metadata is an error.
# Exit status: 0 all match; 1 a mismatch (named on stderr); 2 the check could not run
# (no recorded commit or hash, download failed, a tool missing).
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
NOTICES="$ROOT/THIRD-PARTY-NOTICES.md"
. "$(dirname "${BASH_SOURCE[0]}")/stb_source.sh" || exit 2
WORK=$(mktemp -d) || { echo "check_stb_patches: mktemp failed" >&2; exit 2; }
trap 'rm -rf "$WORK"' EXIT
STATUS=0

cannot_run() {
    echo "check_stb_patches: $*" >&2
    exit 2
}

if command -v sha256sum > /dev/null 2>&1; then
    sha256() { sha256sum "$1" | cut -d' ' -f1; }
elif command -v shasum > /dev/null 2>&1; then
    sha256() { shasum -a 256 "$1" | cut -d' ' -f1; }
else
    cannot_run "neither sha256sum nor shasum is installed"
fi
command -v patch > /dev/null 2>&1 || cannot_run "patch is not installed"

check_one() {
    local name="$1" vendored_hash
    local pinned_url commit upstream_hash notice
    IFS=$'\t' read -r _ pinned_url commit upstream_hash notice < <(stb_source "$name") || cannot_run "invalid upstream metadata for $name in $NOTICES"
    vendored_hash=$(sed -n "s/.*\`vendor\/${name}\`, SHA-256 \`\([0-9a-f]\{64\}\)\`.*/\1/p" <<<"$notice")
    [ -n "$vendored_hash" ] || cannot_run "no vendored hash for $name"

    mkdir -p "$WORK/$name.d"
    curl -fsSL --retry 3 --max-time 60 -o "$WORK/$name.d/$name" "$pinned_url" \
        || cannot_run "could not download $pinned_url"

    local got
    got=$(sha256 "$WORK/$name.d/$name")
    if [ "$got" != "$upstream_hash" ]; then
        echo "check_stb_patches: upstream $name at $commit has SHA-256 $got, THIRD-PARTY-NOTICES.md records $upstream_hash" >&2
        STATUS=1
        return
    fi
    if [[ $notice == *'local patch: none)' ]]; then
        [[ ! -e "$ROOT/vendor/patches/$name.patch" ]] || cannot_run "unexpected patch for $name"
    elif [[ $notice != *"local patch: \`vendor/patches/$name.patch\`)" ]]; then
        cannot_run "missing or invalid patch metadata for $name"
    elif ! (cd "$WORK/$name.d" && patch -p1 -s --no-backup-if-mismatch < "$ROOT/vendor/patches/$name.patch"); then
        echo "check_stb_patches: vendor/patches/$name.patch does not apply to upstream $name at $commit" >&2
        STATUS=1
        return
    fi
    if ! cmp -s "$WORK/$name.d/$name" "$ROOT/vendor/$name"; then
        echo "check_stb_patches: upstream $name at $commit with recorded changes is not vendor/$name" >&2
        STATUS=1
        return
    fi
    got=$(sha256 "$ROOT/vendor/$name")
    if [ "$got" != "$vendored_hash" ]; then
        echo "check_stb_patches: vendor/$name has SHA-256 $got, THIRD-PARTY-NOTICES.md records $vendored_hash" >&2
        STATUS=1
        return
    fi
    echo "check_stb_patches: vendor/$name verified at $commit"
}

check_one "stb_image.h"
check_one "stb_image_resize2.h"
exit $STATUS
