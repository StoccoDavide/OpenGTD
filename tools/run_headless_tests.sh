#!/bin/sh
# All OpenGTD headless game tests. Exit code 0 when everything passes.
# Usage: tools/run_headless_tests.sh   (uses build/opengtd, or $OPENGTD_BIN)
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
FAIL=0
S="$ROOT/run/tests/scripts"
mkdir -p "$S"
check() { # name, pattern, log
	if grep -q "$2" "$3"; then echo "PASS $1"; else echo "FAIL $1"; FAIL=1; grep "GTD_" "$3" | sed 's/.*GTD_/  GTD_/' | tail -5; fi
}
run() { # name ticks seed script-or-dir [args]
	N="$1"; shift
	tools/headless_run.sh "$N" "$@" > "run/tests/$N.log" 2>&1
	echo "run/tests/$N.log"
}

# Step 2: build/demolish and save/load round trip.
printf 'gtd_company\ngtd_selftest\ngtd_hash\nsave rt\n' > "$S/selftest.scr"
L=$(run selftest 30 4242 "$S/selftest.scr" -g); check "build/demolish selftest" "GTD_SELFTEST PASS" "$L"
H1=$(grep GTD_HASH "$L" | sed 's/.*GTD_HASH //' | cut -d' ' -f1)
[ -n "$H1" ] || { echo "FAIL no hash from selftest"; FAIL=1; H1=missing; }
printf 'gtd_hash\n' > "$S/hash.scr"
L=$(run roundtrip 1 4242 "$S/hash.scr" -g "$ROOT/run/tests/selftest/save/rt.sav"); check "save/load round trip" "GTD_HASH $H1" "$L"

# Step 3-6: simulation serves the town.
L=$(run sim 4000 4242 tests/headless/sim -g); check "grid serves town" "GTD_TOWN 3 supplier=0 pop=[0-9]* demand=[1-9][0-9]* served=[1-9]" "$L"
check "electricity sales booked" "GTD_LEDGER company=0 tariff=100 sales=[1-9]" "$L"

# Step 7: governor tuning.
L=$(run dyn_good 5000 4242 tests/headless/dyn_good -g); check "well tuned governors stay stable" "collapses=0 " "$L"
L=$(run dyn_bad 5000 4242 tests/headless/dyn_bad -g); check "badly tuned governors collapse" "collapses=[1-9]" "$L"

# Step 8: route planner.
L=$(run plan 20 4242 tests/headless/plan -g); check "route planner" "GTD_PLANTEST PASS" "$L"

# Step 9: scenarios.
L=$(run tutorial 9000 4242 tests/headless/tutorial -g); check "tutorial completes" "steps=6 steps_done=6 story_pages=8 " "$L"
# Tutorial "Stability and governors": retuned governors finish it; untouched governors keep collapsing the region.
L=$(run tutorial_stability 9000 4242 tests/headless/tutorial_stability -g); check "stability tutorial completes" "steps=3 steps_done=3 story_pages=5 " "$L"
L=$(run stability_untouched 9000 4242 tests/headless/stability_untouched -g)
LAST=$(grep "GTD_SCENARIO_STATE" "$L" | tail -1); LASTR=$(grep "GTD_REPORT" "$L" | tail -1)
case "$LAST" in *steps_done=1\ *) case "$LASTR" in *collapses=[5-9][0-9][0-9]\ *) echo "PASS untuned stability tutorial keeps collapsing";; *) echo "FAIL untuned stability tutorial keeps collapsing: $LASTR"; FAIL=1;; esac;; *) echo "FAIL untuned stability tutorial stuck at step 2: $LAST"; FAIL=1;; esac
# Tutorial "Economy and public opinion".
L=$(run tutorial_economy 12000 4242 tests/headless/tutorial_economy -g); check "economy tutorial completes" "steps=4 steps_done=4 story_pages=6 " "$L"
L=$(run weak_fixed 9000 4242 tests/headless/weak_fixed -g)
LAST=$(grep "GTD_TOWN 26" "$L" | tail -1)
case "$LAST" in *reliability=1000*) echo "PASS weak region recovers after retuning";; *) echo "FAIL weak region recovers after retuning: $LAST"; FAIL=1;; esac
printf 'gtd_report\n' > "$S/report.scr"
L=$(run load_tutorial 30 1 "$S/report.scr" -g "$ROOT/scenario/opengtd_tutorial.sav"); check "tutorial scenario loads" "scenario=1 step=0" "$L"
L=$(run load_weak 30 1 "$S/report.scr" -g "$ROOT/scenario/opengtd_weak_region.sav"); check "weak scenario loads" "scenario=2 step=0" "$L"
L=$(run load_stability 30 1 "$S/report.scr" -g "$ROOT/scenario/opengtd_tutorial_stability.sav"); check "stability tutorial scenario loads" "scenario=3 step=0" "$L"
L=$(run load_economy 30 1 "$S/report.scr" -g "$ROOT/scenario/opengtd_tutorial_economy.sav"); check "economy tutorial scenario loads" "scenario=4 step=0" "$L"
# The shipped tutorial scenarios can be played to the end (the autoplay acts like a player, through commands).
L=$(run play_tutorial 9000 1 tests/headless/play_scenario -g "$ROOT/scenario/opengtd_tutorial.sav"); check "shipped tutorial completes" "scenario=1 step=6 steps=6 steps_done=6 story_pages=8 " "$L"
L=$(run play_stability 9000 1 tests/headless/play_scenario -g "$ROOT/scenario/opengtd_tutorial_stability.sav"); check "shipped stability tutorial completes" "scenario=3 step=3 steps=3 steps_done=3 story_pages=5 " "$L"
L=$(run play_economy 12000 1 tests/headless/play_scenario -g "$ROOT/scenario/opengtd_tutorial_economy.sav"); check "shipped economy tutorial completes" "scenario=4 step=4 steps=4 steps_done=4 story_pages=6 " "$L"
L=$(run play_weak 2300 1 tests/headless/play_scenario -g "$ROOT/scenario/opengtd_weak_region.sav"); check "weak region shows its story page" "scenario=2 step=0 steps=0 steps_done=0 story_pages=1 " "$L"

# Meshed grid built by the planner, with test-only reduced ratings: overload trips and cascades.
L=$(run stress 12000 4242 tests/headless/stress -g); check "overload trips in game" "trips=[1-9]" "$L"
check "cascades in game" "cascade_rounds=[1-9]" "$L"
grep GTD_HASH "$L" | sed 's/.*GTD_HASH/GTD_HASH/' > run/tests/stress1.hashes
L=$(run stress_again 12000 4242 tests/headless/stress -g)
grep GTD_HASH "$L" | sed 's/.*GTD_HASH/GTD_HASH/' > run/tests/stress2.hashes
if [ -s run/tests/stress1.hashes ] && cmp -s run/tests/stress1.hashes run/tests/stress2.hashes; then echo "PASS stress grid deterministic"; else echo "FAIL stress grid deterministic"; FAIL=1; fi

# Player commands through the command system: phase shifter, tariff, governor.
L=$(run cmdtest 5 4242 tests/headless/cmdtest -g); check "phase shifter, tariff and governor commands" "GTD_CMDTEST PASS" "$L"

# A savegame written by unmodified OpenTTD 16.0 loads, gets a grid and round trips.
L=$(run oldsave 3000 1 tests/headless/oldsave -g "$ROOT/tests/fixtures/openttd16_baseline.sav"); check "OpenTTD 16.0 save loads and accepts a grid" "GTD_BUILDTEST PASS" "$L"
H2=$(grep GTD_HASH "$L" | tail -1 | sed 's/.*GTD_HASH //' | cut -d' ' -f1)
[ -n "$H2" ] || { echo "FAIL no hash from old save run"; FAIL=1; H2=missing; }
L=$(run oldsave_rt 1 1 "$S/hash.scr" -g "$ROOT/run/tests/oldsave/save/oldsave_converted.sav"); check "converted old save round trip" "GTD_HASH $H2" "$L"

# Society: towns grow on their own when they receive reliable power (no transport needed).
LG=$(run growth_grid 30000 4242 tests/headless/sim -g)
LN=$(run growth_nogrid 30000 4242 tests/headless/nogrid -g)
PG=$(grep "GTD_TOWNPOP 3 " "$LG" | tail -1 | sed -E 's/.*houses=([0-9]+).*/\1/')
PN=$(grep "GTD_TOWNPOP 3 " "$LN" | tail -1 | sed -E 's/.*houses=([0-9]+).*/\1/')
if [ -n "$PG" ] && [ -n "$PN" ] && [ "$PG" -gt "$PN" ]; then echo "PASS powered town grows faster ($PG vs $PN houses)"; else echo "FAIL powered town grows faster (grid=$PG nogrid=$PN houses)"; FAIL=1; fi
check "powered town has full service level" "GTD_TOWNPOP 3 .*service=5" "$LG"

# Probe: on a meshed grid every line flow agrees with the bus angles, flow = B * (theta_a - theta_b - shift),
# and the reference (slack) bus of every island sits at 0.
L=$(run probe 2500 4242 tests/headless/probe -g)
if awk '
/GTD_PROBE_LINE / {
	for (i = 1; i <= NF; i++) { split($i, kv, "="); v[kv[1]] = kv[2] }
	if (v["in_service"] == 1) {
		n++
		f = v["flow_kw"] + 0; af = f < 0 ? -f : f
		expect = v["b_mmw"] * (v["theta_a_urad"] - v["theta_b_urad"] - v["shift_urad"]) / 1000000
		d = expect - f; if (d < 0) d = -d
		if (d > 100 + af / 200) { bad++; print "  mismatch: expected_kw=" expect " " $0 }
		if (af > 1000) loaded++
		out[v["a"]] += f; out[v["b"]] -= f; tol[v["a"]] += 20 + af / 200; tol[v["b"]] += 20 + af / 200
	}
}
/GTD_PROBE_BUS / {
	for (i = 1; i <= NF; i++) { split($i, kv, "="); v[kv[1]] = kv[2] }
	inj[v["tile"]] = v["inj_kw"]; buses++
}
/GTD_PROBE_ISLAND / {
	for (i = 1; i <= NF; i++) { split($i, kv, "="); v[kv[1]] = kv[2] }
	islands++
	if (v["slack_theta_urad"] != 0) { bad++; print "  reference bus not at 0: " $0 }
}
/GTD_PROBE_TEXT / { text++ }
END {
	# Kirchhoff: the net injection of every bus leaves through its lines.
	for (t in inj) { d = inj[t] - out[t]; if (d < 0) d = -d; if (d > 100 + tol[t]) { bad++; print "  unbalanced bus " t ": injection_kw=" inj[t] " outflow_kw=" out[t] } }
	printf "  lines=%d loaded=%d buses=%d islands=%d text=%d bad=%d\n", n, loaded, buses, islands, text, bad
	exit !(n > 0 && loaded > 0 && buses > 0 && islands > 0 && text > 0 && bad == 0)
}' "$L"; then echo "PASS probe: flows match angle differences, buses balance, reference angle 0"; else echo "FAIL probe: flows match angle differences, buses balance, reference angle 0"; FAIL=1; fi

# Economy: a first connection paid from the default loan (1950 prices) fits the loan and makes a profit in its third year.
L=$(run econ 82000 4242 tests/headless/econ -g); check "first connection fits the loan" "GTD_ECONTEST PASS" "$L"
LASTFIN=$(grep "GTD_FINANCE company=0" "$L" | tail -1)
PROFIT=$(echo "$LASTFIN" | sed -E 's/.*last_year: .* total=(-?[0-9]+).*/\1/')
if [ -n "$PROFIT" ] && [ "$PROFIT" -gt 0 ]; then echo "PASS grid company profitable in year 3 (profit $PROFIT)"; else echo "FAIL grid company profitable in year 3: $LASTFIN"; FAIL=1; fi

# Grid statistics: monthly history recorded and restored by a save/load round trip.
SV=$(grep "GTD_SAVED" "$LG" | tail -1 | sed 's/.*GTD_SAVED //')
HS=$(grep -E "GTD_HASH|GTD_SAVED" "$LG" | tail -2 | head -1 | sed 's/.*GTD_HASH //' | cut -d' ' -f1)
printf 'gtd_hash\ngtd_stats\n' > "$S/stats.scr"
L=$(run stats_rt 1 1 "$S/stats.scr" -g "$ROOT/run/tests/growth_grid/save/$SV.sav")
check "grid statistics round trip" "GTD_HASH $HS" "$L"
check "grid statistics recorded" "GTD_STATS_MONTH company=0 ago=1 demand=[1-9][0-9]* served=[1-9][0-9]* thermal=[1-9]" "$L"

# Line types: build cost and limit per type, storms, standard vs heavy overload, upgrade; save/load round trip.
L=$(run linetest 30 4242 tests/headless/linetest -g); check "line types build, storms, heavy vs standard, upgrade" "GTD_LINETEST PASS" "$L"
check "every line type built" "GTD_LINETYPES light=[1-9][0-9]* standard=[1-9][0-9]* heavy=[1-9][0-9]* cable=[1-9][0-9]*" "$L"
HL=$(grep GTD_HASH "$L" | tail -1 | sed 's/.*GTD_HASH //' | cut -d' ' -f1)
TL=$(grep GTD_LINETYPES "$L" | tail -1 | sed 's/.*GTD_LINETYPES //')
[ -n "$HL" ] || { echo "FAIL no hash from line type test"; FAIL=1; HL=missing; }
printf 'gtd_hash\ngtd_linetypes\n' > "$S/linetypes.scr"
L=$(run linetest_rt 1 4242 "$S/linetypes.scr" -g "$ROOT/run/tests/linetest/save/linetest.sav"); check "line types save/load round trip" "GTD_HASH $HL" "$L"
check "line types restored" "GTD_LINETYPES $TL" "$L"
# Savegames from before line types load with every span standard.
L=$(run linetypes_old 1 1 "$S/linetypes.scr" -g "$ROOT/scenario/opengtd_weak_region.sav"); check "old save spans are standard" "GTD_LINETYPES light=0 standard=[1-9][0-9]* heavy=0 cable=0 interconnectors=0" "$L"

# Interconnectors: import when short, export of surplus, economic dispatch, frequency support; save/load; determinism.
L=$(run ictest 8000 4242 tests/headless/ictest -g); check "interconnector imports, exports, dispatch and nadir" "GTD_ICTEST PASS" "$L"
HI=$(grep GTD_HASH "$L" | head -1 | sed 's/.*GTD_HASH //' | cut -d' ' -f1)
[ -n "$HI" ] || { echo "FAIL no hash from interconnector test"; FAIL=1; HI=missing; }
L2=$(run ictest_rt 1 4242 "$S/linetypes.scr" -g "$ROOT/run/tests/ictest/save/ictest.sav"); check "interconnector save/load round trip" "GTD_HASH $HI" "$L2"
check "interconnector restored" "GTD_LINETYPES .*interconnectors=1 levels=3" "$L2"
grep GTD_HASH "$L" | sed 's/.*GTD_HASH/GTD_HASH/' > run/tests/ictest1.hashes
L=$(run ictest_again 8000 4242 tests/headless/ictest -g)
grep GTD_HASH "$L" | sed 's/.*GTD_HASH/GTD_HASH/' > run/tests/ictest2.hashes
if [ "$(wc -l < run/tests/ictest1.hashes)" -ge 3 ] && cmp -s run/tests/ictest1.hashes run/tests/ictest2.hashes; then echo "PASS interconnector grid deterministic"; else echo "FAIL interconnector grid deterministic"; FAIL=1; fi
# Player-built power plants (DECISIONS 52-56): siting rules over the whole map, unlock years,
# merit order dispatch and pumped hydro on a map without any power station industry, save/load, determinism.
L=$(run plants_siting 5 4242 tests/headless/plants_siting -g -t 2020); check "plants: siting rules hold on every tile of the map" "GTD_PLANTTEST siting PASS" "$L"
L=$(run plants_1950 5 4242 tests/headless/plants_year -g -t 1950); check "plants: unlocks in 1950" "GTD_PLANTTEST_YEAR year=1950 coal=ok oil=ok ocgt=locked ccgt=locked hydro=ok nuclear=locked pumped=ok wind=locked solar=locked battery=locked$" "$L"
L=$(run plants_1965 5 4242 tests/headless/plants_year -g -t 1965); check "plants: unlocks in 1965" "GTD_PLANTTEST_YEAR year=1965 coal=ok oil=ok ocgt=ok ccgt=locked hydro=ok nuclear=ok pumped=ok wind=locked solar=locked battery=locked$" "$L"
L=$(run plants_2020 5 4242 tests/headless/plants_year -g -t 2020); check "plants: all available in 2020" "GTD_PLANTTEST_YEAR year=2020 coal=ok oil=ok ocgt=ok ccgt=ok hydro=ok nuclear=ok pumped=ok wind=ok solar=ok battery=ok$" "$L"
export OPENGTD_EXTRA_CFG='[difficulty]\nindustry_density = 0'
# A new company in 1950 builds a coal plant, substations and the line with its own money (maximum loan).
L=$(run plants_starter 5000 4242 tests/headless/plants_starter -g -t 1950); check "plants: starter coal grid affordable with the maximum loan" "GTD_PLANTTEST starter PASS" "$L"
LAST=$(grep "GTD_TOWN " "$L" | tail -1)
case "$LAST" in *supplier=0\ *served=[1-9]*reliability=1000\ *) echo "PASS plants: starter grid supplies the town reliably";; *) echo "FAIL plants: starter grid supplies the town reliably: $LAST"; FAIL=1;; esac
L=$(run plants 12000 4242 tests/headless/plants -g -t 2020); check "plants: cheap first, pumped hydro charges at night and generates at the peak" "GTD_PLANTTEST dispatch PASS" "$L"
LAST=$(grep "GTD_TOWN " "$L" | tail -1)
if grep -q "type=industry" "$L"; then echo "FAIL plants: map without power station industries"; FAIL=1; else case "$LAST" in *supplier=0\ *served=[1-9]*reliability=1000\ *) echo "PASS plants: town supplied without power station industries";; *) echo "FAIL plants: town supplied without power station industries: $LAST"; FAIL=1;; esac; fi
grep GTD_HASH "$L" | sed 's/.*GTD_HASH/GTD_HASH/' > run/tests/plants1.hashes
L2=$(run plants_again 12000 4242 tests/headless/plants -g -t 2020)
unset OPENGTD_EXTRA_CFG
grep GTD_HASH "$L2" | sed 's/.*GTD_HASH/GTD_HASH/' > run/tests/plants2.hashes
if [ "$(wc -l < run/tests/plants1.hashes)" -ge 3 ] && cmp -s run/tests/plants1.hashes run/tests/plants2.hashes; then echo "PASS plants: deterministic"; else echo "FAIL plants: deterministic"; FAIL=1; fi
HP=$(grep GTD_HASH "$L" | head -1 | sed 's/.*GTD_HASH //' | cut -d' ' -f1)
printf 'gtd_hash\ngtd_plants\n' > "$S/plants_rt.scr"
L=$(run plants_rt 1 1 "$S/plants_rt.scr" -g "$ROOT/run/tests/plants/save/plants.sav"); check "plants: save/load round trip" "GTD_HASH $HP" "$L"
check "plants: technologies restored after load" "GTD_PLANTINFO .* type=pumped " "$L"
# Resume from a mid-game save: ramps, hydro water and storage continue exactly.
SAVE="$ROOT/$(ls run/tests/plants/save/gtd_*.sav 2>/dev/null | sort | sed -n 2p)"
L=$(run plants_resume 12000 4242 tests/headless/resume -g "$SAVE")
grep GTD_HASH "$L" | sed 's/.*GTD_HASH/GTD_HASH/' > run/tests/plants3.hashes
MATCHED=0; DIFF=0
while read -r line; do
	d=$(echo "$line" | sed 's/.*date=//')
	if grep -q "date=$d\$" run/tests/plants1.hashes; then
		MATCHED=$((MATCHED + 1))
		grep -qx "$line" run/tests/plants1.hashes || DIFF=1
	fi
done < run/tests/plants3.hashes
if [ $DIFF -eq 0 ] && [ $MATCHED -ge 2 ]; then echo "PASS plants: resume from save matches ($MATCHED dates)"; else echo "FAIL plants: resume from save (matched=$MATCHED differs=$DIFF)"; FAIL=1; fi

# Determinism and resume.
if tools/test_determinism.sh 4242 12000 > run/tests/determinism.log 2>&1; then echo "PASS determinism and resume"; else echo "FAIL determinism and resume"; cat run/tests/determinism.log; FAIL=1; fi

exit $FAIL
