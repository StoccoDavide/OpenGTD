#!/bin/sh
# Balance run (docs/opengtd/BALANCE.md): a reasonable player builds a grid with its own money at the
# start of a free game and plays it for some years; prints the build line and one line per game year.
# Usage: tools/balance.sh <name> <start year> <seed> <years> <gtd_balance arguments...>
# Example: tools/balance.sh b1950 1950 4242 10 auto
# Full log in run/tests/<name>.log; it has a monthly GTD_HASH line (determinism reference, tests/fixtures/).
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
NAME="$1"; YEAR="$2"; SEED="$3"; YEARS="$4"; shift 4
DIR="$ROOT/run/tests/scripts/$NAME"
mkdir -p "$DIR"
# BALANCE_PLAY=0: the player never invests again after the first build (reliability neglected).
if [ "${BALANCE_PLAY:-1}" = 0 ]; then
	printf 'gtd_balance_report\ngtd_hash\nschedule on-next-calendar-month scripts/monthly.scr\n' > "$DIR/monthly.scr"
else
	cp "$ROOT/tests/headless/balance/monthly.scr" "$DIR/"
fi
# BALANCE_TARIFF=<percent>: the player sets this tariff after building (default 100 %).
TARIFF_CMD=""
[ -z "$BALANCE_TARIFF" ] || TARIFF_CMD="gtd_tariff $BALANCE_TARIFF\n"
printf "gtd_company\ngtd_balance %s\n${TARIFF_CMD}gtd_balance_report\nschedule on-next-calendar-month scripts/monthly.scr\n" "$*" > "$DIR/game_start.scr"
# 74 ticks per day; a month more so that the last February report is printed.
TICKS=$((YEARS * 365 * 74 + 35 * 74))
OPENGTD_EXTRA_CFG="${OPENGTD_EXTRA_CFG:-[difficulty]\nindustry_density = 0}" "$ROOT/tools/headless_run.sh" "$NAME" "$TICKS" "$SEED" "$DIR" -g -t "$YEAR" > "$ROOT/run/tests/$NAME.log" 2>&1
grep -E "GTD_BALANCE_BUILD|GTD_BALANCE (PASS|FAIL)|GTD_LICENCE revoked" "$ROOT/run/tests/$NAME.log" | sed 's/.*GTD_/GTD_/'
grep "GTD_BALANCE_YEAR .* month=2 " "$ROOT/run/tests/$NAME.log" | sed 's/.*GTD_/GTD_/'
