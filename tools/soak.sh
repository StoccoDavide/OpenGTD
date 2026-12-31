#!/bin/sh
# Long headless games with an active grid on several seeds; fails on crash or missing reports.
# Usage: tools/soak.sh [ticks] [seeds...]
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TICKS="${1:-200000}"; shift
SEEDS="${*:-1 4242 31337 777}"
cd "$ROOT"
RC=0
for s in $SEEDS; do
	OUT="run/tests/soak_$s.log"
	tools/headless_run.sh "soak_$s" "$TICKS" "$s" tests/headless/soak -g > "$OUT" 2>&1
	CODE=$?
	N=$(grep -c "GTD_REPORT" "$OUT")
	LAST=$(grep "GTD_REPORT" "$OUT" | tail -1 | sed 's/.*GTD_REPORT/GTD_REPORT/')
	echo "seed $s exit=$CODE reports=$N $LAST"
	if [ "$CODE" -ne 0 ] || [ "$N" -lt 2 ]; then RC=1; grep -i "assert\|error\|crash" "$OUT" | head -5; fi
done
exit $RC
