#!/usr/bin/env bash
# Read the pristine file location and checksum from one Vendored version line.
# The branch is a single path component. The file may be in a subdirectory.
stb_source() {
    local line pattern
    line=$(grep -F "\`vendor/$1\`" "$NOTICES" | grep -F '* **Vendored version:**') || return 1
    pattern='upstream path `([a-zA-Z0-9_.-]+/[a-zA-Z0-9_.-]+)/([a-zA-Z0-9_.-]+)/([a-zA-Z0-9_./-]+)`; upstream commit `([0-9a-f]{40})`; upstream SHA-256 `([0-9a-f]{64})`'
    [[ $line =~ $pattern ]] || return 1
    local base="https://raw.githubusercontent.com/${BASH_REMATCH[1]}"
    printf '%s\t%s\t%s\t%s\t%s\n' "$base/${BASH_REMATCH[2]}/${BASH_REMATCH[3]}" \
        "$base/${BASH_REMATCH[4]}/${BASH_REMATCH[3]}" "${BASH_REMATCH[4]}" \
        "${BASH_REMATCH[5]}" "$line"
}
