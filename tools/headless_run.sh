#!/bin/sh
# Run OpenGTD headless (null video/sound/music drivers) in an isolated run directory.
# Usage: tools/headless_run.sh <name> <ticks> <seed> <console-script-file-or-dir> [extra openttd args...]
# Optional: OPENGTD_EXTRA_CFG='[difficulty]\nterrain_type = 3' appends lines to the generated openttd.cfg.
# The console script is executed at game start (scripts/game_start.scr). When a directory is
# given, all its *.scr files are copied to scripts/ and its game_start.scr is the start script
# (other scripts can be scheduled with 'schedule on-next-calendar-month scripts/<name>.scr').
# Output of the grid debug category is printed to stderr.
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
NAME="$1"; TICKS="$2"; SEED="$3"; SCRIPT="$4"; shift 4
BIN="${OPENGTD_BIN:-$ROOT/build/opengtd}"
DIR="$ROOT/run/tests/$NAME"
mkdir -p "$DIR/scripts" "$DIR/baseset" "$DIR/save"
[ -f "$DIR/baseset/opengfx-7.1.tar" ] || cp "$ROOT/build/baseset/opengfx-7.1.tar" "$DIR/baseset/"
printf '[gui]\nautosave = off\nautosave_on_exit = false\n[misc]\n' > "$DIR/openttd.cfg"
# Extra configuration lines (e.g. map generation settings), with \n escapes: $OPENGTD_EXTRA_CFG.
[ -z "$OPENGTD_EXTRA_CFG" ] || printf '%b\n' "$OPENGTD_EXTRA_CFG" >> "$DIR/openttd.cfg"
if [ -d "$SCRIPT" ]; then
	cp "$SCRIPT"/*.scr "$DIR/scripts/"
else
	cp "$SCRIPT" "$DIR/scripts/game_start.scr"
fi
cd "$DIR"
exec "$BIN" -c openttd.cfg -v null:ticks="$TICKS" -s null -m null -G "$SEED" -d grid=4 "$@"
