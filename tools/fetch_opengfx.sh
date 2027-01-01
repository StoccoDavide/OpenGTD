#!/bin/sh
# Download the OpenGFX base graphics set (GPLv2) into build/baseset.
# Usage: tools/fetch_opengfx.sh [build-dir]
set -e
BUILD_DIR="${1:-build}"
mkdir -p "$BUILD_DIR/baseset"
TMP="$(mktemp -d)"
curl -sSLf -o "$TMP/opengfx.zip" https://cdn.openttd.org/opengfx-releases/7.1/opengfx-7.1-all.zip
if command -v unzip > /dev/null 2>&1; then
	unzip -o -q "$TMP/opengfx.zip" -d "$TMP"
elif command -v 7z > /dev/null 2>&1; then
	7z x -y -o"$TMP" "$TMP/opengfx.zip" > /dev/null
else
	python3 -c 'import sys, zipfile; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])' "$TMP/opengfx.zip" "$TMP"
fi
cp "$TMP/opengfx-7.1.tar" "$BUILD_DIR/baseset/"
rm -rf "$TMP"
echo "OpenGFX installed in $BUILD_DIR/baseset"
