#!/usr/bin/env bash
# Fails unless a release tag agrees with the tree it tags, and prints that release's notes.
#
# The tag without its leading `v` and without a pre-release suffix (everything from the
# first `-`: v2.1.0-rc1 is a pre-release of 2.1.0) must be the project() version of
# CMakeLists.txt, which names the archives. A final tag must also have its section in
# CHANGELOG.md. A pre-release needs none: its notes are its own section when there is one
# and a pointer to CHANGELOG.md otherwise.
#
# The notes go to stdout, everything else to stderr. An empty tag, as in a release.yml run
# started by hand, passes and prints no notes.
#
# Usage: scripts/release/check_release_tag.sh <tag>
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
TAG="${1?usage: check_release_tag.sh <tag>}"

if [ -z "$TAG" ]; then
    echo "check_release_tag.sh: no tag, nothing to check" >&2
    exit 0
fi

RELEASE="${TAG#v}"
VERSION=$("$ROOT_DIR/scripts/build/gen_version.sh" "$ROOT_DIR/CMakeLists.txt")
if [ "${RELEASE%%-*}" != "$VERSION" ]; then
    echo "!!! tag $TAG is for version ${RELEASE%%-*}, but CMakeLists.txt has project(... VERSION $VERSION)" >&2
    echo "    Set the version in CMakeLists.txt and tag that commit, or use a tag v$VERSION or v$VERSION-<suffix>." >&2
    exit 1
fi

NOTES=$(awk -v heading="## [$RELEASE]" '
    index($0, heading) == 1 { found = 1; print; next }
    found && /^## \[/ { exit }
    found { print }
' "$ROOT_DIR/CHANGELOG.md")
if [ -z "$NOTES" ]; then
    case "$RELEASE" in
        *-*) NOTES="See CHANGELOG.md for details." ;;
        *)
            echo "!!! CHANGELOG.md has no section \"## [$RELEASE]\" for tag $TAG" >&2
            echo "    Rename \"## [Unreleased]\" to \"## [$RELEASE] - <date>\" and tag that commit." >&2
            exit 1
            ;;
    esac
fi
echo "check_release_tag.sh: $TAG matches version $VERSION" >&2
printf '%s\n' "$NOTES"
