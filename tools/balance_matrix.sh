#!/bin/sh
# The balance matrix of docs/opengtd/BALANCE.md: a reasonable player in 1950, 1975, 2000 and 2020
# with two seeds each, plus comparison runs (reliability neglected, coal against gas under the
# carbon price, a battery in 2020). Runs in parallel; prints the yearly lines of each run and a
# summary table (markdown).
# Usage: tools/balance_matrix.sh [years, default 10] [output directory, default run/tests/balance]
# With BALANCE_SUMMARY_ONLY=1 only the summary of an earlier run is printed.
# With BALANCE_LONG=1 it adds long games (30 to 40 years: the player keeps expanding, reinforcing
# and winning back towns; a long game must stay solvent and keep its licence).
# With BALANCE_TARIFFS="100 120 ..." it adds a 1950 and a 1990 game of 20 years at each tariff.
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
Y="${1:-10}"
OUT="${2:-run/tests/balance}"
if [ "${BALANCE_SUMMARY_ONLY:-0}" = 0 ]; then
rm -rf "$OUT"
mkdir -p "$OUT"
job() { # name year seed args...
	N="$1"; shift
	tools/balance.sh "bal_$N" "$@" > "$OUT/$N.txt" 2>&1
}
for S in 4242 31337; do
	job "auto_1950_$S" 1950 $S "$Y" auto &
	job "auto_1975_$S" 1975 $S "$Y" auto &
	job "auto_2000_$S" 2000 $S "$Y" auto &
	job "auto_2020_$S" 2020 $S "$Y" auto &
done
wait
S=4242
BALANCE_PLAY=0 job "passive_1950" 1950 $S "$Y" coal 850 &
BALANCE_PLAY=0 job "neglect_1950" 1950 $S "$Y" coal 1300 &
BALANCE_PLAY=0 job "passive_2000" 2000 $S "$Y" ccgt 850 &
BALANCE_PLAY=0 job "neglect_2000" 2000 $S "$Y" ccgt 1300 &
job "coal_2005" 2005 $S "$Y" coal &
job "ccgt_2005" 2005 $S "$Y" ccgt &
job "coal_2020" 2020 $S "$Y" coal &
job "ccgt_2020" 2020 $S "$Y" ccgt &
wait
job "battery_2020" 2020 $S "$Y" ccgt 850 2 2 1 &
job "wind_1990" 1990 $S "$Y" ccgt 850 2 0 0 &
job "nuclear_1975" 1975 $S "$Y" nuclear &
job "coal_2000_15y" 2000 $S 15 coal &
job "ccgt_2000_15y" 2000 $S 15 ccgt &
wait
if [ "${BALANCE_LONG:-0}" = 1 ]; then
	job "long_1950_40y" 1950 $S 40 auto &
	job "long_1975_30y" 1975 $S 30 auto &
	job "long_1990_35y" 1990 $S 35 auto &
	job "long_2020_30y" 2020 $S 30 auto &
	job "long_1950_40y_31337" 1950 31337 40 auto &
	wait
fi
for T in ${BALANCE_TARIFFS:-}; do
	BALANCE_TARIFF=$T job "tariff_1950_20y_$T" 1950 $S 20 auto &
	BALANCE_TARIFF=$T job "tariff_1990_20y_$T" 1990 $S 20 auto &
done
wait
fi
for f in "$OUT"/*.txt; do
	echo "== $(basename "$f" .txt)"
	awk '
	/GTD_BALANCE_BUILD/ { for (i = 2; i <= NF; i++) { split($i, kv, "="); if (kv[1] ~ /^(tech|units|capacity|wind|solar|battery|peak|spent)$/) printf "%s ", $i } print "" }
	/GTD_BALANCE (PASS|FAIL)/ { print }
	/GTD_BALANCE_YEAR/ {
		for (i = 2; i <= NF; i++) { split($i, kv, "="); v[kv[1]] = kv[2] }
		printf "  %s money=%s loan=%s sales=%s fuel=%s maint=%s pen=%s carbon=%s reg=%s constr=%s int=%s total=%s rel=%s events=%s pop=%s peak=%s firm=%s wind=%s solar=%s co2=%s\n",
			v["year"] - 1, v["money"], v["loan"], v["sales"], v["fuel"], v["maint"], v["penalties"], v["carbon"], v["regulator"], v["construction"], v["interest"], v["total"], v["reliability"], v["events_12m"], v["population"], v["peak_mw"], v["firm_mw"], v["wind_mwh"], v["solar_mwh"], v["co2_t"]
	}' "$f"
done
echo
echo "| Run | Plant at start | Spent | Net cash (money - loan) at end | Lowest money | Payback year | Operating profit last year | Sales last year | Fuel | Carbon | Penalties | Regulator | Reliability last year | Population | Peak / firm MW |"
echo "|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|"
for f in "$OUT"/*.txt; do
	awk -v name="$(basename "$f" .txt)" '
	/GTD_BALANCE_BUILD/ { for (i = 2; i <= NF; i++) { split($i, kv, "="); b[kv[1]] = kv[2] } plant = b["units"] "x" b["tech"] (b["wind"] > 0 ? " +" b["wind"] "w" : "") (b["solar"] > 0 ? " +" b["solar"] "s" : "") (b["battery"] > 0 ? " +" b["battery"] "b" : ""); spent = b["spent"] }
	/GTD_BALANCE FAIL/ { plant = plant " (FAIL)" }
	/GTD_LICENCE revoked/ { for (i = 2; i <= NF; i++) { split($i, kv, "="); if (kv[1] == "reason") revoked = kv[2] } }
	/GTD_BALANCE_YEAR/ {
		for (i = 2; i <= NF; i++) { split($i, kv, "="); v[kv[1]] = kv[2] }
		lastyear = v["year"]
		cum += v["total"]
		n++
		if (n == 1 || v["money"] + 0 < low) low = v["money"] + 0
		net = v["money"] - v["loan"]
		if (n > 1 && payback == "" && net >= 0) payback = v["year"] - 1
		last = sprintf("%d | %d | %d | %d | %d | %d | %d.%d%% | %d | %d / %d", v["total"] + v["construction"], v["sales"], v["fuel"], v["carbon"], v["penalties"], v["regulator"], v["reliability"] / 10, v["reliability"] % 10, v["population"], v["peak_mw"], v["firm_mw"])
	}
	END { if (revoked != "") plant = plant " (REVOKED " revoked " in " lastyear ")"
		printf "| %s | %s | %d | %d | %d | %s | %s |\n", name, plant, spent, net, low, (payback == "" ? "never" : payback), last }' "$f"
done
