#!/bin/sh
# Build the OpenGTD installers for the host platform in one go.
#   macOS:   OpenGTD DMG (bundle with OpenGFX/OpenSFX/OpenMSX, scenarios and docs)
#   Linux:   .deb (Debian/Ubuntu), .rpm (Fedora/RHEL) or .tar.xz (others), FHS layout under /usr
#            pass -DOPTION_PACKAGE_DEPENDENCIES=ON for a portable .tar.xz with bundled libraries
#   Windows: ZIP + NSIS installer (run from Git Bash in a Visual Studio developer prompt,
#            with vcpkg: pass -DCMAKE_TOOLCHAIN_FILE=... -DVCPKG_TARGET_TRIPLET=x64-windows-static)
#
# Usage: tools/package.sh [build-dir] [extra cmake arguments...]
#   build-dir defaults to build-release (relative paths are relative to the source root).
# The base sets (OpenGFX, OpenSFX, OpenMSX) are copied from build/baseset when present, else downloaded.
# Produced files are written to <build-dir>/bundles and listed at the end.
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="build-release"
if [ $# -gt 0 ] && [ "${1#-}" = "$1" ]; then BUILD="$1"; shift; fi
case "$BUILD" in /*) ;; *) BUILD="$ROOT/$BUILD";; esac

mkdir -p "$BUILD/baseset"
# OpenMSX is a directory (music sets are not searched inside tars).
for SET in opengfx-8.0.tar opensfx-1.0.3.tar openmsx-0.4.2; do
	if [ ! -e "$BUILD/baseset/$SET" ] && [ -e "$ROOT/build/baseset/$SET" ]; then
		cp -R "$ROOT/build/baseset/$SET" "$BUILD/baseset/"
		echo "$SET copied from build/baseset"
	fi
done
# Downloads only the sets still missing.
"$ROOT/tools/fetch_basesets.sh" "$BUILD"

GENERATOR=""
if command -v ninja > /dev/null 2>&1; then GENERATOR="-G Ninja"; fi

PLATFORM_ARGS=""
case "$(uname -s)" in
	Linux) PLATFORM_ARGS="-DCMAKE_INSTALL_PREFIX=/usr" ;;
	MINGW*|MSYS*|CYGWIN*) PLATFORM_ARGS="-DOPTION_USE_NSIS=ON" ;;
esac

if command -v nproc > /dev/null 2>&1; then JOBS=$(nproc); else JOBS=$(sysctl -n hw.ncpu 2> /dev/null || echo 4); fi

# shellcheck disable=SC2086
cmake -S "$ROOT" -B "$BUILD" $GENERATOR -DCMAKE_BUILD_TYPE=Release $PLATFORM_ARGS "$@"
cmake --build "$BUILD" -j "$JOBS" --target openttd

rm -rf "$BUILD/bundles"
(cd "$BUILD" && cpack)

echo
echo "Produced packages:"
for f in "$BUILD"/bundles/*; do
	case "$f" in *.sha256) continue;; esac
	ls -l "$f"
done
