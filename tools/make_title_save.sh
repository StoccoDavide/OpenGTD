#!/bin/sh
# Regenerate the main menu background game (media/baseset/opntitle.dat, the file name OpenTTD
# loads for its title game): a small 2020 map where a power company supplies the towns from a
# gas plant, wind and solar farms, plus a substation, lines and a battery around the largest town
# (console commands 'gtd_balance auto' and 'gtd_showcase'), with no vehicles. The main view of the
# save is centred on the largest town, which is where the main menu shows it.
# Usage: tools/make_title_save.sh [seed]   (uses build/opengtd, or $OPENGTD_BIN)
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SEED="${1:-2}"
cd "$ROOT"
mkdir -p run/tests
rm -f run/tests/mk_title/save/opengtd_title.sav
OPENGTD_EXTRA_CFG='[game_creation]\nmap_x = 7\nmap_y = 7\n[difficulty]\nindustry_density = 1\nnumber_towns = 1' \
	tools/headless_run.sh mk_title 3000 "$SEED" tests/headless/mk_title -g -t 2020 > run/tests/mk_title.log 2>&1
grep "GTD_BALANCE\|GTD_SHOWCASE\|GTD_TITLE_SIGNS" run/tests/mk_title.log
SAVE=run/tests/mk_title/save/opengtd_title.sav
[ -f "$SAVE" ] || { echo "FAIL no title save, see run/tests/mk_title.log"; exit 1; }
cp "$SAVE" media/baseset/opntitle.dat
echo "media/baseset/opntitle.dat $(wc -c < media/baseset/opntitle.dat) bytes"
