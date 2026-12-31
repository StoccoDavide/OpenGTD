#!/bin/sh
# Download the OpenGFX base graphics set (GPLv2) into build/baseset.
# Usage: tools/fetch_opengfx.sh [build-dir]
set -e
BUILD_DIR="${1:-build}"
mkdir -p "$BUILD_DIR/baseset"
TMP="$(mktemp -d)"
curl -sSLf -o "$TMP/opengfx.zip" https://cdn.openttd.org/opengfx-releases/7.1/opengfx-7.1-all.zip
unzip -o -q "$TMP/opengfx.zip" -d "$TMP"
cp "$TMP/opengfx-7.1.tar" "$BUILD_DIR/baseset/"
rm -rf "$TMP"
echo "OpenGFX installed in $BUILD_DIR/baseset"
