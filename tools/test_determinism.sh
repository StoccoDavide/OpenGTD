#!/bin/sh
# Determinism and save/load continuation test.
# 1. Runs the same seed twice: the monthly grid hashes must be identical.
# 2. Loads a mid-game save of run 1 and continues: hashes must match run 1 from then on.
# Usage: tools/test_determinism.sh [seed] [ticks]
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SEED="${1:-4242}"; TICKS="${2:-12000}"
cd "$ROOT"
rm -rf run/tests/det1 run/tests/det2 run/tests/det3
tools/headless_run.sh det1 "$TICKS" "$SEED" tests/headless/sim -g > run/tests/det1.log 2>&1 || true
grep "GTD_HASH" run/tests/det1.log | sed 's/.*GTD_HASH/GTD_HASH/' > run/tests/det1.hashes
tools/headless_run.sh det2 "$TICKS" "$SEED" tests/headless/sim -g > run/tests/det2.log 2>&1 || true
grep "GTD_HASH" run/tests/det2.log | sed 's/.*GTD_HASH/GTD_HASH/' > run/tests/det2.hashes
if ! cmp -s run/tests/det1.hashes run/tests/det2.hashes; then echo "FAIL: same seed gives different hashes"; diff run/tests/det1.hashes run/tests/det2.hashes | head; exit 1; fi
N=$(wc -l < run/tests/det1.hashes)
[ "$N" -ge 4 ] || { echo "FAIL: too few monthly hashes ($N)"; tail -5 run/tests/det1.log; exit 1; }
# Pick the second dated save and resume from it.
SAVE="$ROOT/$(ls run/tests/det1/save/gtd_*.sav | sort | sed -n 2p)"
DATE=$(basename "$SAVE" .sav | sed 's/gtd_//')
tools/headless_run.sh det3 "$TICKS" "$SEED" tests/headless/resume -g "$SAVE" > run/tests/det3.log 2>&1 || true
grep "GTD_HASH" run/tests/det3.log | sed 's/.*GTD_HASH/GTD_HASH/' > run/tests/det3.hashes
# Every hash line of run 3 must appear in run 1 (same date, same hash) until run 1 ends.
FAIL=0
MATCHED=0
while read -r line; do
	d=$(echo "$line" | sed 's/.*date=//')
	if grep -q "date=$d\$" run/tests/det1.hashes; then
		MATCHED=$((MATCHED + 1))
		grep -qx "$line" run/tests/det1.hashes || { echo "FAIL: resumed state differs at date $d"; echo " run1: $(grep "date=$d\$" run/tests/det1.hashes | head -1)"; echo " run3: $line"; FAIL=1; }
	fi
done < run/tests/det3.hashes
[ $FAIL -eq 0 ] || exit 1
[ $MATCHED -ge 2 ] || { echo "FAIL: resumed run produced only $MATCHED comparable hashes"; cat run/tests/det3.hashes; exit 1; }
echo "PASS: $N identical monthly hashes; resume from date $DATE matches on $MATCHED dates"
