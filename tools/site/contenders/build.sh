#!/usr/bin/env bash
# Builds the other libraries the site compares libphash with, each at a fixed version, into
# build/contenders/ (ignored by git), and the tool that runs the native ones
# (contenders.cpp). scripts/site/site.sh libraries calls it; the first run downloads and
# compiles (several minutes, most of it OpenCV), later runs reuse what is built.
#
#   OpenCV with the img_hash module of opencv_contrib, release OPENCV_VERSION: only the
#     modules img_hash needs, with its own bundled image decoders (OpenCV's default on
#     macOS and Windows), as an application that links OpenCV uses it.
#   pHash (aetilius/pHash) at commit PHASH_COMMIT, the original pHash library: CImg reads
#     the images, through libjpeg and libpng as its build sets up.
#   imagehash and pdqhash, Python packages pinned with their hashes in requirements.txt,
#     installed beside the site's own packages into build/contenders/venv/.
#
# A version is raised deliberately, here or in requirements.in and its lock, in its own
# commit, and docs/benchmarks/libraries.json measured again.
set -euo pipefail

OPENCV_VERSION=5.1.0
OPENCV_COMMIT=e4f78fbcf1a773fbed69e14500e8b734963eb585
OPENCV_CONTRIB_COMMIT=583c6a62d816f0cb696a61ee718c389022848bd0
PHASH_COMMIT=e5bdad184f88c6d0e43f188c634b5e2e10ab7779

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
OUT="$ROOT_DIR/build/contenders"
SRC="$OUT/src"
JOBS="$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)"
mkdir -p "$SRC"
cd "$ROOT_DIR"

# fetch <name> <repository> <commit>: the source tree at that commit, unpacked once.
fetch() {
    if [ ! -f "$SRC/$1/.commit" ] || [ "$(cat "$SRC/$1/.commit")" != "$3" ]; then
        echo "==> contenders: downloading $1 at $3"
        rm -rf "${SRC:?}/$1" && mkdir -p "$SRC/$1"
        curl -fsSL "https://github.com/$2/archive/$3.tar.gz" | tar -xz -C "$SRC/$1" --strip-components 1
        echo "$3" >"$SRC/$1/.commit"
    fi
}

fetch opencv opencv/opencv "$OPENCV_COMMIT"
fetch opencv_contrib opencv/opencv_contrib "$OPENCV_CONTRIB_COMMIT"
fetch pHash aetilius/pHash "$PHASH_COMMIT"

if [ ! -f "$OUT/opencv-install/.commit" ] ||
    [ "$(cat "$OUT/opencv-install/.commit")" != "$OPENCV_COMMIT $OPENCV_CONTRIB_COMMIT" ]; then
    echo "==> contenders: building OpenCV $OPENCV_VERSION"
    cmake -S "$SRC/opencv" -B "$OUT/opencv-build" -DCMAKE_BUILD_TYPE=Release \
        -DOPENCV_EXTRA_MODULES_PATH="$SRC/opencv_contrib/modules" \
        -DBUILD_LIST=core,imgproc,imgcodecs,img_hash -DBUILD_SHARED_LIBS=ON \
        -DBUILD_TESTS=OFF -DBUILD_PERF_TESTS=OFF -DBUILD_EXAMPLES=OFF -DBUILD_opencv_apps=OFF \
        -DBUILD_JAVA=OFF -DBUILD_opencv_python3=OFF -DWITH_FFMPEG=OFF -DWITH_OPENEXR=OFF \
        -DWITH_TIFF=OFF -DWITH_OPENJPEG=OFF -DWITH_JASPER=OFF -DWITH_IMGCODEC_HDR=OFF \
        -DCMAKE_INSTALL_PREFIX="$OUT/opencv-install" >/dev/null
    cmake --build "$OUT/opencv-build" -j "$JOBS" --target install >/dev/null
    echo "$OPENCV_COMMIT $OPENCV_CONTRIB_COMMIT" >"$OUT/opencv-install/.commit"
fi

if [ ! -f "$OUT/pHash-build/.commit" ] || [ "$(cat "$OUT/pHash-build/.commit")" != "$PHASH_COMMIT" ]; then
    echo "==> contenders: building pHash $PHASH_COMMIT"
    cmake -S "$SRC/pHash" -B "$OUT/pHash-build" -DCMAKE_BUILD_TYPE=Release \
        -DPHASH_DYNAMIC=OFF -DPHASH_STATIC=ON >/dev/null
    cmake --build "$OUT/pHash-build" -j "$JOBS" >/dev/null
    echo "$PHASH_COMMIT" >"$OUT/pHash-build/.commit"
fi

# Each library is a shared library of its own (pHash's static one aside), so the copies of
# libjpeg and libpng that libphash, OpenCV and pHash each link stay apart; in one static
# link, one copy would serve all three. libphash comes from the shared preset, the
# release build's sources and decoders.
cmake --preset shared >/dev/null
cmake --build --preset shared -j "$JOBS" --target phash >/dev/null
cmake --install "$ROOT_DIR/build/shared" --prefix "$OUT/libphash" >/dev/null

cmake -S "$ROOT_DIR/tools/site/contenders" -B "$OUT/tool" -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_PREFIX_PATH="$OUT/libphash;$OUT/opencv-install" -DPHASH_SOURCE="$SRC/pHash" \
    -DPHASH_BUILD="$OUT/pHash-build" >/dev/null
cmake --build "$OUT/tool" -j "$JOBS" >/dev/null

LOCK="$ROOT_DIR/tools/site/contenders/requirements.txt"
if ! cmp -s "$LOCK" "$OUT/venv/requirements.txt"; then
    echo "==> contenders: installing imagehash and pdqhash into build/contenders/venv/"
    rm -rf "$OUT/venv"
    uv venv --quiet --python "$ROOT_DIR/build/site-venv/bin/python" "$OUT/venv"
    uv pip sync --quiet --python "$OUT/venv/bin/python" --require-hashes \
        "$ROOT_DIR/scripts/site/site-requirements.txt" "$LOCK"
    cp "$LOCK" "$OUT/venv/requirements.txt"
fi
