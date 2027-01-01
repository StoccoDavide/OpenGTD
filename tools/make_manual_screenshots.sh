#!/bin/sh
# Regenerate the screenshots of docs/opengtd/MANUAL.md headlessly (null video driver with the
# 'blit' option, console 'screenshot' command in scripts from tests/headless/shots/) and crop
# them with sips (macOS only); ImageMagick, when installed, stores them as palette PNGs.
# Usage: tools/make_manual_screenshots.sh   (uses build/opengtd, or $OPENGTD_BIN)
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
OUT="$ROOT/docs/opengtd/img"
mkdir -p "$OUT" run/tests

shot() { # name save -> prints the screenshot file
	rm -rf "run/tests/shot_$1/screenshot"
	tools/headless_run.sh "shot_$1" 2400 1 "tests/headless/shots/$1" -b 8bpp-optimized -r 1024x640 -v "null:ticks=2400,blit" -g "$ROOT/scenario/$2" > "run/tests/shot_$1.log" 2>&1
	ls -t "run/tests/shot_$1/screenshot/"*.png 2>/dev/null | head -1
}
crop() { # source name width height x y
	[ -f "$1" ] || { echo "FAIL no screenshot for $2"; return 1; }
	sips -c "$4" "$3" --cropOffset "$6" "$5" "$1" --out "$OUT/$2.png" > /dev/null || return 1
	# The game renders with a 256 colour palette; keep the crop a palette PNG (small) when ImageMagick is there.
	if command -v convert > /dev/null; then convert "$OUT/$2.png" -colors 256 "PNG8:$OUT/$2.png"; fi
	echo "$OUT/$2.png $(wc -c < "$OUT/$2.png") bytes"
}

# Tutorial after the auto-play: toolbar, structure window and overview.
F=$(shot toolbar opengtd_tutorial.sav)
crop "$F" toolbar 1024 560 0 0
crop "$F" structure 550 266 474 28
crop "$F" overview 550 250 474 293
F=$(shot loading opengtd_tutorial.sav); crop "$F" loading 800 480 112 60
F=$(shot town opengtd_tutorial.sav); crop "$F" town 328 272 0 28
F=$(shot story opengtd_tutorial.sav); crop "$F" story 1024 490 0 0
F=$(shot planner opengtd_weak_region.sav); crop "$F" planner 1024 600 0 20
F=$(shot stability opengtd_tutorial_stability.sav); crop "$F" stability 640 400 192 40
