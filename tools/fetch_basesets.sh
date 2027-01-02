#!/bin/sh
# Download the free OpenTTD base sets shipped with OpenGTD into <build-dir>/baseset:
#   OpenGFX 8.0   base graphics (GPLv2)
#   OpenSFX 1.0.3 base sounds   (sounds CC BY-SA 3.0; other files GPLv2+ / CDDL 1.1)
#   OpenMSX 0.4.2 base music    (GPLv2)
# All three come from cdn.openttd.org; see docs/opengtd/dev/DECISIONS.md (decision 85).
# OpenGFX and OpenSFX are kept as tar files; OpenMSX is extracted into baseset/openmsx-<version>/,
# because the game does not look for music sets inside tar files.
# A set that is already present is not downloaded again; pass --force to re-download.
# The game picks OpenSFX/OpenMSX automatically when they are present (the best non-fallback set).
#
# Usage: tools/fetch_basesets.sh [--force] [build-dir]
#   (tools/fetch_opengfx.sh is the historic name and does the same.)
set -e
FORCE=0
if [ "$1" = "--force" ]; then FORCE=1; shift; fi
BUILD_DIR="${1:-build}"
mkdir -p "$BUILD_DIR/baseset"

extract_zip() {
	if command -v unzip > /dev/null 2>&1; then
		unzip -o -q "$1" -d "$2"
	elif command -v 7z > /dev/null 2>&1; then
		7z x -y -o"$2" "$1" > /dev/null
	else
		python3 -c 'import sys, zipfile; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])' "$1" "$2"
	fi
}

sha256_of() {
	if command -v sha256sum > /dev/null 2>&1; then
		sha256sum "$1" | cut -d ' ' -f 1
	elif command -v shasum > /dev/null 2>&1; then
		shasum -a 256 "$1" | cut -d ' ' -f 1
	else
		echo ""
	fi
}

# fetch <name> <cdn-dir> <version> <sha256 of the -all.zip> <tar|dir>
fetch() {
	NAME="$1"; DIR="$2"; VERSION="$3"; SHA256="$4"; MODE="$5"
	TAR="$DIR-$VERSION.tar"
	if [ "$MODE" = dir ]; then PRESENT="$BUILD_DIR/baseset/$DIR-$VERSION/license.txt"; else PRESENT="$BUILD_DIR/baseset/$TAR"; fi
	if [ "$FORCE" = 0 ] && [ -f "$PRESENT" ]; then
		echo "$NAME $VERSION already in $BUILD_DIR/baseset"
		return
	fi
	TMP="$(mktemp -d)"
	curl -sSLf -o "$TMP/set.zip" "https://cdn.openttd.org/$DIR-releases/$VERSION/$DIR-$VERSION-all.zip"
	ACTUAL="$(sha256_of "$TMP/set.zip")"
	if [ -z "$ACTUAL" ]; then
		echo "warning: no sha256sum/shasum available, $NAME download not verified" >&2
	elif [ "$ACTUAL" != "$SHA256" ]; then
		echo "error: $NAME $VERSION checksum mismatch (got $ACTUAL, expected $SHA256)" >&2
		rm -rf "$TMP"
		exit 1
	fi
	extract_zip "$TMP/set.zip" "$TMP"
	if [ "$MODE" = dir ]; then
		rm -rf "$BUILD_DIR/baseset/$DIR-$VERSION" "$BUILD_DIR/baseset/$TAR"
		tar -xf "$TMP/$TAR" -C "$BUILD_DIR/baseset"
	else
		cp "$TMP/$TAR" "$BUILD_DIR/baseset/"
	fi
	rm -rf "$TMP"
	echo "$NAME $VERSION installed in $BUILD_DIR/baseset"
}

fetch OpenGFX opengfx 8.0 43a0c1dabf39cb865394f3a6cc36d4da5c10ecfaaf55652043104806810903be tar
fetch OpenSFX opensfx 1.0.3 e0a218b7dd9438e701503b0f84c25a97c1c11b7c2f025323fb19d6db16ef3759 tar
fetch OpenMSX openmsx 0.4.2 5a4277a2e62d87f2952ea5020dc20fb2f6ffafdccf9913fbf35ad45ee30ec762 dir
