#!/bin/sh
# Fetch the third-party c64avc decoder at its pinned revision and build the
# host driver against it. The decoder (GPL-3.0) is fetched here, never vendored
# into this repository. Output: harness/build/decval
#
# Needs: git, a C compiler (cc). Reproducible: the revision is pinned.
set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
BUILD="$HERE/build"
REPO="https://github.com/wdijahah/bmw-cic-mmi.git"
REV="0c9c3b160d7c8b5ddc32083ad2b8d2b08844048f"
SRC="$BUILD/bmw-cic-mmi/com/c64avc/src"

mkdir -p "$BUILD"

if [ ! -d "$BUILD/bmw-cic-mmi/.git" ]; then
    # Fetch exactly the pinned commit, shallow.
    git init -q "$BUILD/bmw-cic-mmi"
    git -C "$BUILD/bmw-cic-mmi" remote add origin "$REPO" 2>/dev/null || true
    git -C "$BUILD/bmw-cic-mmi" fetch -q --depth 1 origin "$REV"
    git -C "$BUILD/bmw-cic-mmi" checkout -q "$REV"
else
    git -C "$BUILD/bmw-cic-mmi" checkout -q "$REV"
fi

if [ ! -d "$SRC" ]; then
    echo "error: c64avc source not found at $SRC" >&2
    echo "the upstream layout may have changed at revision $REV" >&2
    exit 1
fi

# Portable-C path only: the c64x/ assembly is gated behind _TMS320C6X and is
# not compiled here. This is the reference decoder, host-built.
CC=${CC:-cc}
"$CC" -O2 -std=gnu99 -Wall -I "$SRC" \
    "$HERE/driver.c" "$SRC"/c64avc_*.c \
    -o "$BUILD/decval"

echo "built $BUILD/decval against c64avc @ $REV"
