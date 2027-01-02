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
crop "$F" toolbar 1024 600 0 0
crop "$F" structure 525 265 0 75
crop "$F" overview 540 250 0 341
F=$(shot loading opengtd_tutorial.sav); crop "$F" loading 800 480 112 60
F=$(shot town opengtd_tutorial.sav); crop "$F" town 328 272 0 28
F=$(shot story opengtd_tutorial.sav); crop "$F" story 1024 490 0 0
F=$(shot planner opengtd_weak_region.sav); crop "$F" planner 1024 600 0 20
F=$(shot stability opengtd_tutorial_stability.sav); crop "$F" stability 640 400 192 40

# Generated maps (seed 4242): player-built plants, line types and statistics in 2020, the
# interconnector in 1950 (where its test scene is complete).
shotg() { # name ticks [extra args] -> runs the shot scripts; screenshots are picked with shotfile
	n="$1"; t="$2"; shift 2
	rm -rf "run/tests/shot_$n/screenshot"
	tools/headless_run.sh "shot_$n" "$t" 4242 "tests/headless/shots/$n" -b 8bpp-optimized -r 1024x640 -v "null:ticks=$t,blit" -g "$@" > "run/tests/shot_$n.log" 2>&1
}
shotfile() { # name screenshot-name -> the screenshot file
	ls "run/tests/shot_$1/screenshot/$2.png" 2>/dev/null
}
shotg plants 16000 -t 2020
crop "$(shotfile plants plants_nuclear)" plant_nuclear 525 130 0 28
crop "$(shotfile plants plants_picker)" plant_picker 875 200 0 28
crop "$(shotfile plants plants_picker)" plants 880 360 140 230
# Line types around a town on a hilly map (gtd_linescene), at the interface scale of 1x.
export OPENGTD_EXTRA_CFG='gui_scale = 100\n[game_creation]\nvariety = 5\n[difficulty]\nterrain_type = 4'
shotg lines 3400 -t 2020
unset OPENGTD_EXTRA_CFG
crop "$(shotfile lines lines_normal)" linetypes 1024 600 0 20
crop "$(shotfile lines lines_in2x_standard_heavy)" linetypes_closeup 800 440 112 100
shotg interconnector 6000; crop "$(shotfile interconnector interconnector)" interconnector 525 100 0 28
shotg stats_co2 14000 -t 2020; crop "$(shotfile stats_co2 stats_co2)" stats_co2 852 292 0 28
mkdir -p "$OUT/round2"; shotg contracts 3000 -t 1990; crop "$(shotfile contracts contracts)" round2/contracts_window 702 256 0 26
# The industry window has no console command to open it, so it has no screenshot.

# Main menu and About window (docs/opengtd/img/branding/). The main menu has no calendar, so the
# null driver runs the screenshot script after the last tick ('endscript'); the About window is
# shot in a game after a few months, slowed down ('sleep') so that its credits have scrolled in.
rm -rf run/tests/shot_menu run/tests/shot_about
tools/headless_run.sh shot_menu 50 1 tests/headless/shots/menu -r 1280x720 -v "null:ticks=50,blit,endscript=menu.scr" > run/tests/shot_menu.log 2>&1
tools/headless_run.sh shot_about 9000 1 tests/headless/shots/about -r 1280x720 -v "null:ticks=9000,blit,sleep=3" -g > run/tests/shot_about.log 2>&1
mkdir -p "$OUT/branding"
crop "run/tests/shot_menu/screenshot/menu.png" branding/menu_after 900 500 0 0
crop "run/tests/shot_about/screenshot/about.png" branding/about 920 600 180 60
