#!/bin/sh
# Run OpenGTD headless (null video/sound/music drivers) in an isolated run directory.
# Usage: tools/headless_run.sh <name> <ticks> <seed> <console-script-file> [extra openttd args...]
# The console script is executed at game start (scripts/game_start.scr).
# Output of the grid debug category is printed to stderr.
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
NAME="$1"; TICKS="$2"; SEED="$3"; SCRIPT="$4"; shift 4
BIN="${OPENGTD_BIN:-$ROOT/build/openttd}"
DIR="$ROOT/run/tests/$NAME"
mkdir -p "$DIR/scripts" "$DIR/baseset" "$DIR/save"
[ -f "$DIR/baseset/opengfx-7.1.tar" ] || cp "$ROOT/build/baseset/opengfx-7.1.tar" "$DIR/baseset/"
printf '[gui]\nautosave = off\nautosave_on_exit = false\n[misc]\n' > "$DIR/openttd.cfg"
cp "$SCRIPT" "$DIR/scripts/game_start.scr"
cd "$DIR"
exec "$BIN" -c openttd.cfg -v null:ticks="$TICKS" -s null -m null -G "$SEED" -d grid=4 "$@"
