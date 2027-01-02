#!/bin/sh
# Historic name, kept for CI and docs: downloads all base sets shipped with OpenGTD
# (OpenGFX graphics, OpenSFX sounds, OpenMSX music) into <build-dir>/baseset.
# See tools/fetch_basesets.sh.
# Usage: tools/fetch_opengfx.sh [--force] [build-dir]
exec sh "$(dirname "$0")/fetch_basesets.sh" "$@"
