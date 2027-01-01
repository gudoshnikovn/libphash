#!/usr/bin/env bash
# Adds the documentation of earlier minor versions to the built site, each under its own
# /X.Y/. An archive is an asset of the last release of its minor version, packed by
# scripts/site/archive_site.py and verified here against its SHA-256. A failed download or
# a digest that does not match fails the script, so the site is not published without it.
# site.yml runs it before the upload to GitHub Pages; `make site` does not.
#
# Usage: scripts/site/add_archives.sh <built site dir> [<base URL>]
#        scripts/site/add_archives.sh build/site file:///path/to/downloads
#                                 # archives from <base URL>/<tag>/<file>, to try one locally
set -euo pipefail

SITE="${1:?usage: $0 <built site dir> [<base URL>]}"
BASE="${2:-https://github.com/gudoshnikovn/libphash/releases/download}"

if command -v sha256sum >/dev/null 2>&1; then
    sha256() { sha256sum "$1" | cut -d' ' -f1; }
else
    sha256() { shasum -a 256 "$1" | cut -d' ' -f1; }
fi

WORK_DIR="$(mktemp -d)"
trap 'rm -rf "$WORK_DIR"' EXIT

# add <X.Y> <release version> <SHA-256>
add() {
    local url="$BASE/v$2/libphash-$2-site.tar.gz" archive="$WORK_DIR/$1.tar.gz" actual
    if ! curl -fsSL --retry 3 -o "$archive" "$url"; then
        echo "!!! add_archives.sh: cannot download the $1 documentation from $url" >&2
        exit 1
    fi
    actual="$(sha256 "$archive")"
    if [ "$actual" != "$3" ]; then
        echo "!!! add_archives.sh: $url has SHA-256 $actual, expected $3" >&2
        exit 1
    fi
    tar -xzf "$archive" -C "$SITE"
    if [ ! -f "$SITE/$1/index.html" ]; then
        echo "!!! add_archives.sh: $url has no $1/index.html" >&2
        exit 1
    fi
    echo "==> site: $SITE/$1/index.html"
}

add 2.0 2.0.3 27ffbb6f0826533e07acbafe95cabc71fcc8bbd9c1ea347142919690c79324e7
