#!/bin/sh
# All OpenGTD headless game tests. Exit code 0 when everything passes.
# Usage: tools/run_headless_tests.sh   (uses build/opengtd, or $OPENGTD_BIN)
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
FAIL=0
S="$ROOT/run/tests/scripts"
mkdir -p "$S"
check() { # name, pattern, log
	if grep -q "$2" "$3"; then echo "PASS $1"; else echo "FAIL $1"; FAIL=1; grep "GTD_" "$3" | sed 's/.*GTD_/  GTD_/' | tail -5; diag "$3"; fi
}
diag() { # log: on a failure, the last lines of the run that are not grid test output (errors, crash, exit code)
	grep -v "GTD_[A-Z_]* " "$1" | tail -4 | sed 's/^/  | /'
	grep "GTD_EXIT" "$1" | sed 's/^/  | /'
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
# Every run ends with its exit code, so a crash or a missing binary is visible instead of a silent empty log.
check "run reports its exit code" "^GTD_EXIT rc=0$" "$L"
OPENGTD_BIN="$ROOT/run/tests/no_such_binary" tools/headless_run.sh no_binary 1 1 "$S/selftest.scr" > run/tests/no_binary.log 2>&1
check "missing binary reported" "^GTD_EXIT rc=127 " run/tests/no_binary.log
printf 'gtd_hash\n' > "$S/hash.scr"
L=$(run roundtrip 1 4242 "$S/hash.scr" -g "$ROOT/run/tests/selftest/save/rt.sav"); check "save/load round trip" "GTD_HASH $H1" "$L"

# Step 3-6: simulation serves the town.
L=$(run sim 4000 4242 tests/headless/sim -g); check "grid serves town" "GTD_TOWN 3 supplier=0 pop=[0-9]* demand=[1-9][0-9]* served=[1-9]" "$L"
check "electricity sales booked" "GTD_LEDGER company=0 tariff=100 sales=[1-9]" "$L"
# Power stations run without any player transport: their fuel is bought on the market and booked.
check "market fuel bought for generation" "GTD_REPORT .*fuel_delivered=0 fuel_from_stock=0 fuel_bought=[1-9]" "$L"
check "market fuel booked in the ledger" "GTD_LEDGER company=0 tariff=[0-9]* sales=[0-9]* fuel=[1-9]" "$L"

# Solar, battery and wind on a renewable island over half a year, with a forced storm.
# Started in 2015: wind, solar and batteries unlock in 1980, 2000 and 2010 in free play (DECISIONS 54).
L=$(run renew 13800 4242 tests/headless/renew -g -t 2015)
if awk -v solar=4 -f tests/headless/renew/check.awk "$L" > run/tests/renew.check; then sed 's/^PASS /PASS renew: /' run/tests/renew.check | grep PASS; else sed -E 's/^(PASS|FAIL) /\1 renew: /' run/tests/renew.check; FAIL=1; fi

# Step 7: governor tuning.
L=$(run dyn_good 5000 4242 tests/headless/dyn_good -g); check "well tuned governors stay stable" "collapses=0 " "$L"
L=$(run dyn_bad 5000 4242 tests/headless/dyn_bad -g); check "badly tuned governors collapse" "collapses=[1-9]" "$L"

# Step 8: route planner.
L=$(run plan 20 4242 tests/headless/plan -g); check "route planner" "GTD_PLANTEST PASS" "$L"
# Route command: the opposition surcharge is in the test cost; a refusing town at one end builds nothing.
L=$(run regress_route 5 4242 tests/headless/regress_route -g); check "route command test cost equals execution, no partial build" "GTD_REGRESS route_opposition PASS" "$L"

# Step 9: scenarios.
# Seven steps since round 2: the last one fails the power station on purpose and needs reserve (DECISIONS 85).
L=$(run tutorial 9000 4242 tests/headless/tutorial -g); check "tutorial completes" "steps=7 steps_done=7 story_pages=9 " "$L"
# While a tutorial runs there are no random unit failures, storms or regulator verdicts (DECISIONS 85).
LAST=$(grep "GTD_REPORT " "$L" | tail -1)
case "$LAST" in *" storm_faults=0 "*unit_trips=0) echo "PASS tutorial: no random outages or storm faults";; *) echo "FAIL tutorial: no random outages or storm faults: $LAST"; FAIL=1;; esac
# Tutorial "Stability and governors": retuned governors finish it; untouched governors keep collapsing the region.
L=$(run tutorial_stability 9000 4242 tests/headless/tutorial_stability -g); check "stability tutorial completes" "steps=3 steps_done=3 story_pages=5 " "$L"
L=$(run stability_year 27000 4242 tests/headless/stability_untouched -g)
# A year in a tutorial that is never finished (collapsing all the time): no random unit failure or
# storm fault, and the regulator neither fines nor warns (DECISIONS 85).
LASTR=$(grep "GTD_REPORT" "$L" | tail -1)
case "$LASTR" in *" storm_faults=0 "*unit_trips=0) echo "PASS stability tutorial: a year without random outages or storm faults";; *) echo "FAIL stability tutorial: a year without random outages or storm faults: $LASTR"; FAIL=1;; esac
N=$(grep -c "GTD_LEDGER company=0" "$L")
if [ "$N" -lt 11 ] || grep "GTD_LEDGER company=0" "$L" | grep -qv " regulator=0 "; then echo "FAIL stability tutorial: regulator does not assess a tutorial ($N months)"; FAIL=1; else echo "PASS stability tutorial: regulator does not assess a tutorial ($N months)"; fi
L=$(run stability_untouched 9000 4242 tests/headless/stability_untouched -g)
LAST=$(grep "GTD_SCENARIO_STATE" "$L" | tail -1); LASTR=$(grep "GTD_REPORT" "$L" | tail -1)
case "$LAST" in *steps_done=1\ *) case "$LASTR" in *collapses=[5-9][0-9][0-9]\ *) echo "PASS untuned stability tutorial keeps collapsing";; *) echo "FAIL untuned stability tutorial keeps collapsing: $LASTR"; FAIL=1;; esac;; *) echo "FAIL untuned stability tutorial stuck at step 2: $LAST"; FAIL=1;; esac
# Tutorial "Economy and public opinion".
L=$(run tutorial_economy 12000 4242 tests/headless/tutorial_economy -g); check "economy tutorial completes" "steps=4 steps_done=4 story_pages=6 " "$L"
L=$(run weak_fixed 9000 4242 tests/headless/weak_fixed -g)
# The scripts of weak_fixed, plants_starter and plants switch forced outages off (gtd_outages 0, test only):
# they test stability and dispatch; outages are tested by regress_outages (DECISIONS 72).
LAST=$(grep "GTD_TOWN 26" "$L" | tail -1)
case "$LAST" in *reliability=1000*) echo "PASS weak region recovers after retuning";; *) echo "FAIL weak region recovers after retuning: $LAST"; FAIL=1;; esac
printf 'gtd_report\n' > "$S/report.scr"
L=$(run load_tutorial 30 1 "$S/report.scr" -g "$ROOT/scenario/opengtd_tutorial.sav"); check "tutorial scenario loads" "scenario=1 step=0" "$L"
L=$(run load_weak 30 1 "$S/report.scr" -g "$ROOT/scenario/opengtd_weak_region.sav"); check "weak scenario loads" "scenario=2 step=0" "$L"
L=$(run load_stability 30 1 "$S/report.scr" -g "$ROOT/scenario/opengtd_tutorial_stability.sav"); check "stability tutorial scenario loads" "scenario=3 step=0" "$L"
L=$(run load_economy 30 1 "$S/report.scr" -g "$ROOT/scenario/opengtd_tutorial_economy.sav"); check "economy tutorial scenario loads" "scenario=4 step=0" "$L"
# The shipped tutorial scenarios can be played to the end (the autoplay acts like a player, through commands).
L=$(run play_tutorial 9000 1 tests/headless/play_scenario -g "$ROOT/scenario/opengtd_tutorial.sav"); check "shipped tutorial completes" "scenario=1 step=7 steps=7 steps_done=7 story_pages=9 " "$L"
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

# News hygiene (assessment 1 #10): a grid that keeps tripping or collapsing for 13 months gets a
# bounded number of news items (throttled and summarised), not one per fault; no subsidies at all.
# news_check <name> <log> <min faults> <max grid fault news> <max news of all types>
news_check() {
	LAST=$(grep "GTD_NEWS " "$2" | tail -1)
	R=$(echo "$LAST" | awk -v minf="$3" -v maxg="$4" -v maxt="$5" '{ for (i = 1; i <= NF; i++) { split($i, kv, "="); v[kv[1]] = kv[2] }
		faults = v["trips"] + v["frequency_events"]
		ok = faults >= minf && v["grid_faults"] <= maxg && v["total"] <= maxt && v["summary_items"] >= 1
		printf "%s faults=%d grid_fault_news=%d grid_weather=%d grid_alerts=%d all_news=%d\n", ok ? "OK" : "BAD", faults, v["grid_faults"], v["grid_weather"], v["grid_alerts"], v["total"] }')
	case "$R" in OK*) echo "PASS news: $1 bounded over 13 months (${R#OK })";; *) echo "FAIL news: $1 bounded over 13 months (${R#BAD }): $LAST"; FAIL=1;; esac
}
L=$(run news 30000 4242 tests/headless/news -g)
news_check "overloaded grid" "$L" 1000 30 100
LAST=$(grep "GTD_NEWS " "$L" | tail -1)
case "$LAST" in *" subsidies=0 subsidy_pool=0 subsidy_duration=0 "*) echo "PASS no subsidies in a new game";; *) echo "FAIL no subsidies in a new game: $LAST"; FAIL=1;; esac
L=$(run news_collapse 30000 4242 tests/headless/news_collapse -g)
news_check "collapsing weak region" "$L" 1000 30 100
# The shipped scenario saves store subsidy_duration=1: still no subsidy is offered in 13 months.
L=$(run news_subsidy 30000 1 tests/headless/news_scenario -g "$ROOT/scenario/opengtd_tutorial_economy.sav")
check "scenario save with subsidies enabled in its settings" "GTD_NEWS .* subsidy_duration=[1-9]" "$L"
LAST=$(grep "GTD_NEWS " "$L" | tail -1)
case "$LAST" in *" subsidies=0 subsidy_pool=0 "*) echo "PASS no subsidy offered from a save that enables them";; *) echo "FAIL no subsidy offered from a save that enables them: $LAST"; FAIL=1;; esac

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
[ -n "$HL" ] || { echo "FAIL no hash from line type test"; FAIL=1; HL=missing; diag "$L"; }
printf 'gtd_hash\ngtd_linetypes\n' > "$S/linetypes.scr"
L=$(run linetest_rt 1 4242 "$S/linetypes.scr" -g "$ROOT/run/tests/linetest/save/linetest.sav"); check "line types save/load round trip" "GTD_HASH $HL" "$L"
check "line types restored" "GTD_LINETYPES $TL" "$L"
# Savegames from before line types load with every span standard.
L=$(run linetypes_old 1 1 "$S/linetypes.scr" -g "$ROOT/tests/fixtures/opengtd_weak_region_pre_linetypes.sav"); check "old save spans are standard" "GTD_LINETYPES light=0 standard=[1-9][0-9]* heavy=0 cable=0 interconnectors=0" "$L"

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
# The power station picker window lists every technology with its figures (GUI, read only; DECISIONS 85).
L=$(run plants_picker_2020 5 4242 tests/headless/plants_picker -g -t 2020); check "plant picker lists all technologies in 2020" "GTD_PICKER open=1 year=2020 rows=10 available=10$" "$L"
check "plant picker rows carry costs and a levelised cost" "GTD_PICKER_ROW tech=ccgt available=1 build=[1-9][0-9]* om=[1-9][0-9]* running_x100=[1-9][0-9]* lcoe_x100=[1-9][0-9]* load=600 lines=3$" "$L"
L=$(run plants_picker_1950 5 4242 tests/headless/plants_picker -g -t 1950); check "plant picker greys the technologies of later years in 1950" "GTD_PICKER open=1 year=1950 rows=10 available=4$" "$L"
export OPENGTD_EXTRA_CFG='[difficulty]\nindustry_density = 0'
# A new company in 1950 builds a coal plant, substations and the line with its own money (maximum loan).
L=$(run plants_starter 5000 4242 tests/headless/plants_starter -g -t 1950); check "plants: starter coal grid affordable with the maximum loan" "GTD_PLANTTEST starter PASS" "$L"
LAST=$(grep "GTD_TOWN " "$L" | tail -1)
case "$LAST" in *supplier=0\ *served=[1-9]*reliability=1000\ *) echo "PASS plants: starter grid supplies the town reliably";; *) echo "FAIL plants: starter grid supplies the town reliably: $LAST"; FAIL=1;; esac
L=$(run plants 12000 4242 tests/headless/plants -g -t 2020); check "plants: cheap first, pumped hydro charges at night and generates at the peak" "GTD_PLANTTEST dispatch PASS" "$L"
LAST=$(grep "GTD_TOWN " "$L" | tail -1)
if grep -q "type=industry" "$L"; then echo "FAIL plants: map without power station industries"; FAIL=1; else case "$LAST" in *supplier=0\ *served=[1-9]*reliability=1000\ *) echo "PASS plants: town supplied without power station industries";; *) echo "FAIL plants: town supplied without power station industries: $LAST"; FAIL=1;; esac; fi
grep GTD_HASH "$L" | sed 's/.*GTD_HASH/GTD_HASH/' > run/tests/plants1.hashes
# Carbon price in the merit order (decision 69): in 2030 coal's fuel alone is cheaper than the
# combined cycle's, but with the carbon price the combined cycle runs first and coal only tops up.
L=$(run plants_merit 5 4242 tests/headless/plants_merit -g -t 2030); check "plants: high carbon price puts gas before coal in the merit order" "GTD_PLANTTEST_COST .* fuel_cheap=coal cheap=ccgt" "$L"
check "plants: merit order dispatch with coal and combined cycle in 2030" "GTD_PLANTTEST dispatch PASS" "$L"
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
L=$(run plants_resume 12000 4242 tests/headless/resume_no_outages -g "$SAVE")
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
# Demand by era: demand per inhabitant 1950 < 2020, the winter peak moves later, hot summers peak in the afternoon.
L=$(run demand 2 4242 tests/headless/demand -g)
P1950=$(grep "GTD_DEMAND_CURVE year=1950 month=1 " "$L" | sed -E 's/.* peak=([0-9]+).*/\1/')
P2020=$(grep "GTD_DEMAND_CURVE year=2020 month=1 " "$L" | sed -E 's/.* peak=([0-9]+).*/\1/')
if [ -n "$P1950" ] && [ -n "$P2020" ] && [ "$P1950" -lt "$P2020" ]; then echo "PASS demand per inhabitant 1950 < 2020 ($P1950 vs $P2020)"; else echo "FAIL demand per inhabitant 1950 < 2020 ($P1950 vs $P2020)"; FAIL=1; fi
check "1950 peak in the evening" "GTD_DEMAND_CURVE year=1950 month=1 climate=0 peak=1000 peak_hour=18 " "$L"
check "2050 winter peak moves later (vehicle charging)" "GTD_DEMAND_CURVE year=2050 month=1 climate=0 .*peak_hour=20 " "$L"
check "2050 hot summer peaks in the afternoon (air conditioning)" "GTD_DEMAND_CURVE year=2050 month=7 climate=2 .*peak_hour=1[3-6] " "$L"
# The same game demands more in 2020 than in 1950 (town demand in game, same seed and grid).
L20=$(run sim2020 4000 4242 tests/headless/sim -g -t 2020)
D50=$(grep "GTD_DEMAND " "run/tests/sim.log" | tail -1 | sed -E 's/.*percap_peak_permille=([0-9]+).*/\1/')
D20=$(grep "GTD_DEMAND " "$L20" | tail -1 | sed -E 's/.*percap_peak_permille=([0-9]+).*/\1/')
if [ -n "$D50" ] && [ -n "$D20" ] && [ "$D50" -lt "$D20" ]; then echo "PASS in-game demand per inhabitant 1950 < 2020 ($D50 vs $D20)"; else echo "FAIL in-game demand per inhabitant 1950 < 2020 ($D50 vs $D20)"; FAIL=1; fi

# Industry demand: a supplied industry raises its production factor, unconnected industries decline.
L=$(run industry 30000 4242 tests/headless/industry -g)
IND=$(grep "GTD_SUPPLY_INDUSTRY [0-9]" "$L" | head -1 | sed -E 's/.*GTD_SUPPLY_INDUSTRY ([0-9]+) .*/\1/')
FS=$(grep "GTD_INDUSTRY $IND " "$L" | tail -1 | sed -E 's/.* factor=([0-9]+).*/\1/')
FU=$(grep "GTD_INDUSTRY .*supplier=255 " "$L" | tail -1 | sed -E 's/.* factor=([0-9]+).*/\1/')
if [ -n "$IND" ] && [ -n "$FS" ] && [ -n "$FU" ] && [ "$FS" -gt 1000 ] && [ "$FU" -lt 1000 ]; then echo "PASS supplied industry grows, unsupplied declines (factor $FS vs $FU)"; else echo "FAIL supplied industry grows, unsupplied declines (industry=$IND factor $FS vs $FU)"; FAIL=1; grep "GTD_INDUSTRY $IND " "$L" | tail -3; fi
check "supplied industry demand is served" "GTD_INDUSTRY $IND .*supplier=0 powered=\(9[89][0-9]\|1000\) " "$L"

# CO2: booked for thermal generation only; no carbon price in 1950, carbon price paid in 2010.
check "CO2 of thermal generation in 1950" "GTD_CARBON company=0 co2=[0-9]* last_co2=[1-9][0-9]* " "$LG"
check "no carbon price in 1950" "GTD_CARBON company=0 .* last_carbon_cost=0 price_per_100t=0 " "$LG"
L=$(run carbon 12000 4242 tests/headless/carbon -g -t 2010)
LASTC=$(grep "GTD_CARBON company=0 " "$L" | tail -1)
CO2=$(echo "$LASTC" | sed -E 's/.* last_co2=([0-9]+).*/\1/'); TH=$(echo "$LASTC" | sed -E 's/.* last_thermal=([0-9]+).*/\1/'); WI=$(echo "$LASTC" | sed -E 's/.* last_wind=([0-9]+).*/\1/')
# Map power stations emit 0.95 t/MWh (plant table, DECISIONS 66); both numbers are rounded to whole units.
if [ -n "$CO2" ] && [ "$CO2" -gt 0 ] && [ "$WI" -gt 0 ] && [ $((CO2 * 100 - TH * 95)) -le 100 ] && [ $((TH * 95 - CO2 * 100)) -le 100 ]; then echo "PASS CO2 is 0.95 t per MWh of thermal generation, wind adds none ($CO2 t, thermal $TH MWh, wind $WI MWh)"; else echo "FAIL CO2 only from thermal generation at 0.95 t/MWh: $LASTC"; FAIL=1; fi
check "carbon price paid in 2010" "GTD_CARBON company=0 .* last_carbon_cost=[1-9][0-9]* price_per_100t=[1-9]" "$L"
check "carbon price booked in the ledger" "GTD_LEDGER company=0 .* carbon=[1-9]" "$L"
check "CO2 target goal of the company" "GTD_CARBON company=0 .* step=3 goal=[0-9]" "$L"
# Save/load round trip of the new state, and determinism of a 2010 game.
SV=$(grep "GTD_SAVED" "$L" | tail -1 | sed 's/.*GTD_SAVED //')
HS=$(grep -E "GTD_HASH|GTD_SAVED" "$L" | tail -2 | head -1 | sed 's/.*GTD_HASH //' | cut -d' ' -f1)
L2=$(run carbon_rt 1 1 "$S/stats.scr" -g "$ROOT/run/tests/carbon/save/$SV.sav"); check "carbon and regulator state round trip" "GTD_HASH $HS" "$L2"
grep GTD_HASH "$L" | sed 's/.*GTD_HASH/GTD_HASH/' > run/tests/carbon1.hashes
L=$(run carbon_again 12000 4242 tests/headless/carbon -g -t 2010)
grep GTD_HASH "$L" | sed 's/.*GTD_HASH/GTD_HASH/' > run/tests/carbon2.hashes
if [ -s run/tests/carbon1.hashes ] && cmp -s run/tests/carbon1.hashes run/tests/carbon2.hashes; then echo "PASS 2010 game with carbon price deterministic"; else echo "FAIL 2010 game with carbon price deterministic"; FAIL=1; fi

# Reliability regulator: a grid with blackouts is fined (a reliable grid earns a bonus: checked on the balance runs below).
L=$(run reg_bad 12000 4242 tests/headless/reg_bad -g)
check "regulator fines a company with blackouts" "GTD_REGULATOR company=0 last_saidi=[1-9][0-9]* last_events=[0-9]* last_money=[1-9]" "$L"
check "sandbox scores and league tables" "GTD_SCORES company=0 value=[1-9][0-9]* reliability=[0-9]* population=[1-9][0-9]* growth=-*[0-9]* league_tables=3 league_elements=3" "$LG"

# Game rules (decisions 71-76).
# Map power station purchase and licence revocation (single player: end of game screen, commands refused).
L=$(run rules_test 5 4242 tests/headless/rules_test -g); check "a substation pays the book value of the map power station it takes over" "GTD_RULESTEST takeover PASS" "$L"
check "licence revocation refuses grid commands and shows the end of game screen" "GTD_RULESTEST licence PASS" "$L"
# Tariff: price elasticity of demand and the price cap make 300% less profitable than 100% (was about 13 times as profitable).
run rules_tariff 82000 4242 tests/headless/rules_tariff -g > /dev/null &
run rules_tariff300 82000 4242 tests/headless/rules_tariff300 -g > /dev/null &
# Licence review (decision 88): a company at 150 % from 1957 has its price cap cut in January 1960.
run rules_review 84000 4242 tests/headless/rules_review -g -t 1957 > /dev/null &
# Failure: a company stays insolvent (licence revoked after OpenTTD's 10 months of bankruptcy) or unreliable (12 months below 80% served).
run rules_insolvent 27000 4242 tests/headless/rules_insolvent -g > /dev/null &
run rules_unreliable 30000 4242 tests/headless/rules_unreliable -g > /dev/null &
# An interconnector without any plant loses money before 2005 (capacity fee, scarcity price).
run rules_import 30000 4242 tests/headless/rules_import -g -t 1990 > /dev/null &
# A town substation not connected to generation is neither a licence strike nor a declining town (like the blackout penalty).
run rules_orphan 22000 4242 tests/headless/rules_orphan -g > /dev/null &
wait
P100=$(grep "GTD_FINANCE company=0 year=1952" run/tests/rules_tariff.log | tail -1 | sed -E 's/.*last_year: .* total=(-?[0-9]+).*/\1/')
P300=$(grep "GTD_FINANCE company=0 year=1952" run/tests/rules_tariff300.log | tail -1 | sed -E 's/.*last_year: .* total=(-?[0-9]+).*/\1/')
if [ -n "$P100" ] && [ -n "$P300" ] && [ "$P100" -gt 0 ] && [ "$P300" -lt "$P100" ]; then echo "PASS tariff 300% earns less than 100% (yearly profit $P300 vs $P100)"; else echo "FAIL tariff 300% earns less than 100% (yearly profit $P300 vs $P100)"; FAIL=1; fi
check "tariff 300% lowers demand" "GTD_RULES company=0 .* tariff=300 avg_tariff=300 demand_permille=400 " run/tests/rules_tariff300.log
# The 1950 price cap is 150 % since decision 88 (was 200 %).
check "tariff above the price cap is clawed back" "GTD_RULES company=0 .* tariff=300 .*price_cap=150 .*last_regulator=[1-9]" run/tests/rules_tariff300.log
# The clawback news comes when it starts, then at most once a quarter (decision 88): about 36 months of clawback.
NPC=$(grep "GTD_NEWS " run/tests/rules_tariff300.log | tail -1 | sed -E 's/.* price_cap_items=([0-9]+).*/\1/')
if [ -n "$NPC" ] && [ "$NPC" -ge 2 ] && [ "$NPC" -le 14 ]; then echo "PASS price cap news throttled ($NPC items in 3 years)"; else echo "FAIL price cap news throttled ($NPC items in 3 years)"; FAIL=1; fi
# The overview's tariff projection: above the 150 % cap it shows a clawback, at the cap none; demand and growth fall with the price.
check "tariff projection: no clawback at the cap" "GTD_TARIFF_PREVIEW tariff=150 demand_permille=850 sales=[1-9][0-9]* clawback=0 " run/tests/rules_tariff.log
check "tariff projection: clawback above the cap" "GTD_TARIFF_PREVIEW tariff=160 demand_permille=[0-9]* sales=[1-9][0-9]* clawback=[1-9]" run/tests/rules_tariff.log
check "licence review cuts the cap of a high tariff" "GTD_LICENCE review company=0 months=[2-9][0-9] avg_tariff=150 cap_cut=20" run/tests/rules_review.log
check "cut price cap applies after the review" "GTD_RULES company=0 year=1960 month=2 .* price_cap=130 " run/tests/rules_review.log
check "price opposition builds up from the average tariff" "GTD_RULES_TOWN .* opp_price=[3-8][0-9][0-9] " run/tests/rules_tariff300.log
check "insolvency: OpenTTD warning months counted" "GTD_RULES company=0 .* months_bankrupt=[4-9] " run/tests/rules_insolvent.log
check "insolvency revokes the licence" "GTD_LICENCE revoked company=0 reason=insolvent" run/tests/rules_insolvent.log
check "unreliable supply: regulator warning" "GTD_LICENCE warning company=0 strikes=6" run/tests/rules_unreliable.log
check "unreliable supply revokes the licence" "GTD_LICENCE revoked company=0 reason=unreliable .*strikes=12" run/tests/rules_unreliable.log
# Game over window (assessment 2 #2): opens with the reason and the date of the revocation.
for R in unreliable insolvent; do
	D=$(grep "GTD_LICENCE revoked company=0 reason=$R" run/tests/rules_$R.log | head -1 | sed -E 's/.* date=([0-9]+).*/\1/')
	if [ -n "$D" ] && grep -q "GTD_GAMEOVER mode=revoked reason=$R date=$D score=[0-9]" run/tests/rules_$R.log; then echo "PASS game over window: licence revoked ($R) on its date"; else echo "FAIL game over window: licence revoked ($R) on its date ($D)"; FAIL=1; grep "GTD_GAMEOVER" run/tests/rules_$R.log; fi
done
H0=$(grep "GTD_RULES_TOWN 3 " run/tests/rules_unreliable.log | sed -E 's/.* houses=([0-9]+).*/\1/' | sort -n | tail -1)
H1=$(grep "GTD_RULES_TOWN 3 " run/tests/rules_unreliable.log | tail -1 | sed -E 's/.* houses=([0-9]+).*/\1/')
if [ -n "$H0" ] && [ -n "$H1" ] && [ "$H1" -lt "$H0" ] && grep -q "GTD_RULES_TOWN 3 .*poor_months=[7-9]" run/tests/rules_unreliable.log; then echo "PASS town with very poor supply declines ($H0 to $H1 houses)"; else echo "FAIL town with very poor supply declines ($H0 to $H1 houses)"; FAIL=1; fi
OT=$(grep "GTD_ORPHAN town=" run/tests/rules_orphan.log | sed -E 's/.*town=([0-9]+).*/\1/')
LASTO=$(grep "GTD_RULES company=0 " run/tests/rules_orphan.log | tail -1)
LASTT=$(grep "GTD_RULES_TOWN $OT " run/tests/rules_orphan.log | tail -1)
case "$LASTO $LASTT" in *month=10\ *strikes=0\ *reliability=0\ poor_months=0\ *) echo "PASS unconnected town substation: no licence strike, no decline";; *) echo "FAIL unconnected town substation: no licence strike, no decline: $LASTO $LASTT"; FAIL=1;; esac
check "import-only grid built" "GTD_IMPORTONLY .* PASS" run/tests/rules_import.log
OP=$(grep "GTD_FINANCE company=0 year=1991" run/tests/rules_import.log | tail -1 | sed -E 's/.*last_year: (.*)/\1/' | awk '{ for (i = 1; i <= NF; i++) { split($i, kv, "="); v[kv[1]] = kv[2] } print v["total"] + v["construction"] + v["interest"] }')
if [ -n "$OP" ] && [ "$OP" -lt 0 ]; then echo "PASS import-only grid loses money before 2005 (operating result $OP)"; else echo "FAIL import-only grid loses money before 2005 (operating result $OP)"; FAIL=1; fi
# Shipped scenarios start with sane money (the test helpers used to leave about 2^61).
for SCN in scenario/*.sav; do
	N=scn_money_$(basename "$SCN" .sav)
	printf 'gtd_rules\n' > "$S/rules.scr"
	L=$(run "$N" 1 1 "$S/rules.scr" -g "$ROOT/$SCN")
	M=$(grep "GTD_RULES company=0 " "$L" | head -1 | sed -E 's/.* money=(-?[0-9]+) .*/\1/')
	if [ -n "$M" ] && [ "$M" -gt 0 ] && [ "$M" -le 100000000 ]; then echo "PASS $(basename "$SCN") starts with sane money ($M)"; else echo "FAIL $(basename "$SCN") starts with sane money ($M)"; FAIL=1; fi
done

# Opposition can be won back (decision 85): structure cap, memory, goodwill, refusal message, community fund; save/load.
L=$(run society 5 4242 tests/headless/society -g); check "opposition: capped structures, memory, goodwill, refusal hint, community fund" "GTD_SOCIETYTEST PASS" "$L"
HSO=$(grep GTD_HASH "$L" | tail -1 | sed 's/.*GTD_HASH //' | cut -d' ' -f1)
[ -n "$HSO" ] || HSO=missing
printf 'gtd_hash\ngtd_rules\n' > "$S/society_rt.scr"
L=$(run society_rt 1 1 "$S/society_rt.scr" -g "$ROOT/run/tests/society/save/society.sav"); check "opposition state save/load round trip" "GTD_HASH $HSO" "$L"
check "goodwill and community fund restored" "GTD_RULES_TOWN .* opp_pylons=450 .* goodwill=200 fund=0 " "$L"

# Test money stays sane after the line scene (assessment 2: it set INT64_MAX / 4 and overflowed the status bar).
printf 'gtd_company\ngtd_linescene\ngtd_rules\n' > "$S/linescene_money.scr"
L=$(run linescene_money 3 4242 "$S/linescene_money.scr" -g)
M=$(grep "GTD_RULES company=0 " "$L" | head -1 | sed -E 's/.* money=(-?[0-9]+) .*/\1/')
if [ -n "$M" ] && [ "$M" -gt 0 ] && [ "$M" -le 100000000 ]; then echo "PASS test money after the line scene is sane ($M)"; else echo "FAIL test money after the line scene is sane ($M)"; FAIL=1; fi
# The balance player reinforces an overloaded line (decision 89): its spans rebuilt as light lines (test only), the trunk becomes heavy.
export OPENGTD_EXTRA_CFG='[difficulty]\nindustry_density = 0'
L=$(run balance_reinforce 7000 4242 tests/headless/balance_reinforce -g -t 2000)
unset OPENGTD_EXTRA_CFG
check "balance player reinforces an overloaded line" "GTD_BALANCE_REINFORCE year=2000 .* type=heavy result=OK" "$L"

# Regression tests of fixed grid bugs.
L=$(run regress_stale_plant 5 4242 tests/headless/regress_stale_plant -g -t 2015); check "demolished plant leaves the topology at once" "GTD_REGRESS stale_plant PASS" "$L"
L=$(run regress_thermal_reuse 5 4242 tests/headless/regress_thermal_reuse -g); check "plant of a reused non power station industry id is removed" "GTD_REGRESS thermal_reuse PASS" "$L"
# Governor command right after loading (unsaved topology still empty) tunes the same plants as after one grid hour.
L=$(run regress_governor_save 300 4242 tests/headless/regress_governor_save -g); check "governor regression save written" "GTD_STRESSBUILD routes=[1-9]" "$L"
L=$(run regress_governor_load 1 4242 tests/headless/regress_governor_load -g "$ROOT/run/tests/regress_governor_save/save/regress_gov.sav"); check "governor command after loading equals after one hour" "GTD_REGRESS governor_load PASS" "$L"
L=$(run regress_readonly_company 2 4242 tests/headless/regress_readonly_company -g); check "window texts of a company without grid activity create no ledger" "GTD_REGRESS readonly_company PASS" "$L"
L=$(run regress_thermal_orphan 2 4242 tests/headless/regress_thermal_orphan -g); check "power station without a substation has no owner and costs no maintenance" "GTD_REGRESS thermal_orphan PASS" "$L"
L=$(run regress_change_owner 2 4242 tests/headless/regress_change_owner -g); check "merged company ledger moves its pending amounts and is removed" "GTD_REGRESS change_owner PASS" "$L"
L=$(run regress_company_name 2 4242 tests/headless/regress_company_name -g); check "companies are named when founded, with distinct names" "GTD_REGRESS company_name PASS" "$L"
L=$(run regress_init_reset 2 4242 tests/headless/regress_init_reset -g); check "test demand scale and rating divisor reset for a new game" "GTD_REGRESS init_reset PASS" "$L"
L=$(run regress_missing_plants 2 4242 tests/headless/regress_missing_plants -g -t 2015); check "plants recreated for plant objects of saves before grid plants" "GTD_REGRESS missing_plants PASS" "$L"
L=$(run regress_story_titles 300 4242 tests/headless/regress_story_titles -g); check "tutorial story page titles are saved as string ids, not decoded text" "GTD_REGRESS story_titles PASS" "$L"
L=$(run regress_tutorial_news 300 4242 tests/headless/regress_tutorial_news -g); check "tutorial step news shows the goal as a string id, not decoded text" "GTD_REGRESS tutorial_news PASS" "$L"
# Main menu (assessment 2 #5 and quick wins): Tutorials button, no Scenario Editor, tutorial files installed.
L=$(run menu 50 1 tests/headless/menu -v null:ticks=50,endscript=menu.scr); check "main menu: Tutorials button, heightmap, scenario and high scores, no scenario editor" "GTD_MENU window=1 tutorials=1 heightmap=1 scenario=1 highscore=1 scenario_editor=0 tutorial_files=4/4" "$L"
# The Tutorials button's code path (gtd_start_tutorial) loads the first tutorial.
L=$(run start_tutorial 3000 1 tests/headless/start_tutorial -g); check "Tutorials button starts the first tutorial" "GTD_SCENARIO_STATE scenario=1 step=0 steps=7 " "$L"
# The end year opens the end of game window with the score (the company keeps its licence).
export OPENGTD_EXTRA_CFG='[game_creation]\nending_year = 1950'
L=$(run end_year 27500 4242 tests/headless/end_year -g -t 1950); check "end year opens the end of game window" "GTD_GAMEOVER mode=end_year reason=none date=[0-9]* score=[0-9]" "$L"
unset OPENGTD_EXTRA_CFG
# Main menu: the title game (media/baseset/opntitle.dat, tools/make_title_save.sh) is an OpenGTD grid.
L=$(run title 500 1 tests/headless/title -v null:ticks=500,endscript=title.scr); check "main menu title game has a power company with a gas plant" "GTD_PLANTINFO .*type=ccgt .*owner=0" "$L"
check "main menu title game has power lines" "GTD_LINETYPES light=[0-9]* standard=[1-9]" "$L"
# A plant joins a substation that reaches customers rather than a closer isolated one; without any, it is stranded (assessment 1, item 2).
L=$(run regress_stranded 5 4242 tests/headless/regress_stranded -g -t 2015); check "plant prefers a connected substation; an isolated one strands it" "GTD_REGRESS stranded PASS" "$L"
# Forced outages: N-1 with two units, a failed unit is a frequency disturbance (assessment 1, item 4).
L=$(run regress_outages 5 4242 tests/headless/regress_outages -g -t 2015); check "failed unit out for repair, N-1 holds, failure is a swing disturbance" "GTD_REGRESS outages PASS" "$L"
# Line losses: generation = served + I2R losses, counted per company; 400 kV loses far less than 132 kV (assessment 1, items 6 and 7).
L=$(run regress_losses 5 4242 tests/headless/regress_losses -g -t 2015); check "line losses generated, counted, and lower at 400 kV" "GTD_REGRESS losses PASS" "$L"

# Requests, contracts and events (DECISIONS 85). Rules on synthetic contracts, then a played
# connect contract met (reward), one missed (penalty) and one declined (no cost), and a forced cold
# snap with standby crews bought (price paid, demand higher during the spike), all in the ledger.
L=$(run events_play 7000 4242 tests/headless/events_play -g); check "events: reward, penalty, decline, lapse, spike and hedge rules" "GTD_EVENTS_SELFTEST PASS" "$L"
R=$(awk '/GTD_EVENT_RESPOND .* ok/ { n++ } /GTD_EVENT_BUILD PASS/ { built = 1 }
	/GTD_EVENT id=/ { delete e; for (i = 2; i <= NF; i++) { split($i, kv, "="); e[kv[1]] = kv[2] } st[e["id"]] = e["status"]; rew[e["id"]] = e["reward"]; pen[e["id"]] = e["penalty"]; kind[e["id"]] = e["kind"]; cost[e["id"]] = e["cost"] }
	/GTD_EVENTS date=/ { for (i = 2; i <= NF; i++) { split($i, kv, "="); v[kv[1]] = kv[2] } last += v["contracts_last"]; if (v["demand_permille"] >= 1050) spike++ }
	END { met = 0; missed = 0; declined = 0; want = 0; option = 0
		for (id in st) {
			if (kind[id] >= 5) { if (st[id] == 2 && cost[id] > 0) { option++; want += cost[id] } continue }
			if (st[id] == 2) { met++; want -= rew[id] } if (st[id] == 3) { missed++; want += pen[id] } if (st[id] == 4) declined++ }
		ok = n == 4 && built && met == 1 && missed == 1 && declined == 1 && option == 1 && spike >= 1 && last == want && want != 0
		printf "%s met=%d missed=%d declined=%d standby=%d spike_days_seen=%d ledger=%s expected=%d\n", ok ? "OK" : "BAD", met, missed, declined, option, spike, last, want }' "$L")
case "$R" in OK*) echo "PASS events: contract met pays, missed charges, declined costs nothing, option price booked (${R#OK })";; *) echo "FAIL events: contract met pays, missed charges, declined costs nothing, option price booked (${R#BAD })"; FAIL=1;; esac
# Pace over three years of free play with a grid, nothing answered: an offer every 3-6 months, the
# first after 4 months, and unanswered offers cost nothing.
L=$(run events 85000 4242 tests/headless/events -g)
R=$(awk '/GTD_EVENTS date=/ { for (i = 2; i <= NF; i++) { split($i, kv, "="); v[kv[1]] = kv[2] } if (start == "") start = v["date"]; if (v["contracts_month"] != 0 || v["contracts_last"] != 0) paid++ }
	/GTD_EVENT id=/ { for (i = 2; i <= NF; i++) { split($i, kv, "="); e[kv[1]] = kv[2] } if (first == "" || e["offered"] + 0 < first + 0) first = e["offered"] }
	END { days = v["date"] - start; ok = v["offers"] >= 5 && v["offers"] <= 15 && first - start >= 120 && paid == 0 && v["active"] == 0 && days > 1000
		printf "%s offers=%d days=%d first_after=%d paid_months=%d\n", ok ? "OK" : "BAD", v["offers"], days, first - start, paid }' "$L")
case "$R" in OK*) echo "PASS events: offers at the expected pace, unanswered offers cost nothing (${R#OK })";; *) echo "FAIL events: offers at the expected pace, unanswered offers cost nothing (${R#BAD })"; FAIL=1;; esac
grep "GTD_EVENT\|GTD_HASH" "$L" | sed 's/.*GTD_/GTD_/' > run/tests/events1.lines
L=$(run events_again 85000 4242 tests/headless/events -g)
grep "GTD_EVENT\|GTD_HASH" "$L" | sed 's/.*GTD_/GTD_/' > run/tests/events2.lines
if [ "$(wc -l < run/tests/events1.lines)" -ge 30 ] && cmp -s run/tests/events1.lines run/tests/events2.lines; then echo "PASS events: deterministic"; else echo "FAIL events: deterministic"; FAIL=1; fi
# Accepting every offer for three years: contracts, goals, options and world events run; the save round trips.
L=$(run events_accept 85000 4242 tests/headless/events_accept -g)
HE=$(grep GTD_HASH "$L" | tail -1 | sed 's/.*GTD_HASH //' | cut -d' ' -f1)
R=$(awk '/GTD_EVENT_RESPOND .* ok/ { acc++ } /GTD_EVENTS date=/ { for (i = 2; i <= NF; i++) { split($i, kv, "="); v[kv[1]] = kv[2] } }
	END { ok = acc >= 4 && v["fulfilled"] + v["failed"] + v["active"] >= 4; printf "%s accepted=%d active=%d fulfilled=%d failed=%d\n", ok ? "OK" : "BAD", acc, v["active"], v["fulfilled"], v["failed"] }' "$L")
case "$R" in OK*) echo "PASS events: accepted offers run as contracts (${R#OK })";; *) echo "FAIL events: accepted offers run as contracts (${R#BAD })"; FAIL=1;; esac
L=$(run events_rt 1 1 "$S/hash.scr" -g "$ROOT/run/tests/events_accept/save/events_accept.sav"); check "events: save/load round trip" "GTD_HASH ${HE:-missing}" "$L"
# No requests in the tutorials, nor with the setting off.
L=$(run events_tutorial 40000 1 tests/headless/events_tutorial -g "$ROOT/scenario/opengtd_tutorial.sav")
check "events: none in the tutorial" "GTD_EVENTS .*enabled=0 offers=0 " "$L"
check "events: tutorial grid supplies its town" "GTD_TOWN .*supplier=0 .*served=[1-9]" "$L"
L=$(run events_off 40000 4242 tests/headless/events_off -g); check "events: none with the setting off" "GTD_EVENTS .*enabled=0 offers=0 " "$L"

# Balance (docs/opengtd/BALANCE.md): a reasonable player who starts in 1950 (coal) or 2020 (gas, wind
# and solar) with the default loan never has negative money (checked every month), serves its
# towns reliably and has an operating profit (before construction) in its fifth year.
tools/balance.sh bal_1950 1950 4242 5 auto > run/tests/bal_1950.txt 2>&1 &
tools/balance.sh bal_2020 2020 4242 5 auto > run/tests/bal_2020.txt 2>&1 &
wait
for Y in 1950 2020; do
	R=$(awk '/GTD_BALANCE (PASS|FAIL)/ { build = $2 }
	/GTD_BALANCE_YEAR/ && FILENAME ~ /\.log$/ { for (i = 2; i <= NF; i++) { split($i, kv, "="); if (kv[1] == "money" && kv[2] + 0 < 0) neg++ } next }
	/GTD_BALANCE_YEAR/ { for (i = 2; i <= NF; i++) { split($i, kv, "="); v[kv[1]] = kv[2] } n++ }
	END { op = v["total"] + v["construction"]; ok = build == "PASS" && n >= 6 && neg == 0 && op > 0 && v["reliability"] >= 990
		printf "%s build=%s years=%d negative_money_months=%d last_operating_profit=%s last_reliability=%s money=%s loan=%s\n", ok ? "OK" : "BAD", build, n - 1, neg, op, v["reliability"], v["money"], v["loan"] }' "run/tests/bal_$Y.log" "run/tests/bal_$Y.txt")
	case "$R" in OK*) echo "PASS balance: $Y start stays solvent and profitable in year 5 (${R#OK })";; *) echo "FAIL balance: $Y start stays solvent and profitable in year 5 (${R#BAD })"; FAIL=1;; esac
done
# Regulator and reserve (decisions 86 and 87): the N-1 2020 grid has its unit trip shedding excused, is not fined in
# year 5, and gets the capacity payment; there is none in the 1950s.
LY=$(grep "GTD_BALANCE_YEAR .* month=2 " run/tests/bal_2020.txt | tail -1)
REG=$(echo "$LY" | sed -E 's/.* regulator=(-?[0-9]+) .*/\1/'); CAP=$(echo "$LY" | sed -E 's/.* capacity_payment_12m=([0-9]+) .*/\1/')
if [ -n "$REG" ] && [ -n "$CAP" ] && [ "$REG" -le 0 ] && [ "$CAP" -gt 0 ]; then echo "PASS N-1 2020 grid: no regulator fine in year 5, capacity payment $CAP (regulator $REG)"; else echo "FAIL N-1 2020 grid: no regulator fine in year 5, capacity payment (regulator=$REG capacity=$CAP)"; FAIL=1; fi
if grep "GTD_BALANCE_YEAR" run/tests/bal_2020.log | grep -q " excused_events_12m=[1-9]"; then echo "PASS single unit trips on the N-1 2020 grid are excused"; else echo "FAIL single unit trips on the N-1 2020 grid are excused"; FAIL=1; fi
# The reliable company is the N-1 2020 balance player (decision 86): growth_grid, which this check used before, is a single
# map station without reserve at 94 % reliability, whose outages use up the regulator's yearly budget. Its regulator amount
# of year 5 less the capacity payment is the bonus.
if [ -n "$REG" ] && [ -n "$CAP" ] && [ $((REG + CAP)) -lt 0 ]; then echo "PASS regulator rewards a reliable company (bonus $((-REG - CAP)) in year 5)"; else echo "FAIL regulator rewards a reliable company (regulator=$REG capacity=$CAP)"; FAIL=1; fi
if grep "GTD_BALANCE_YEAR" run/tests/bal_1950.txt | grep -q " capacity_payment_12m=[1-9]"; then echo "FAIL no capacity payment before 1990"; FAIL=1; else echo "PASS no capacity payment before 1990"; fi
# Cross-platform determinism: the monthly grid hash, money and loan of both balance games must equal
# the reference in tests/fixtures (produced on macOS), so that a build whose simulation differs
# (compiler, standard library, OS) fails here instead of desyncing multiplayer games.
# An intended change of the simulation regenerates them: GTD_UPDATE_HASHES=1 sh tools/run_headless_tests.sh
for Y in 1950 2020; do
	REF="tests/fixtures/determinism_$Y.hashes"
	awk '/GTD_BALANCE_YEAR/ { for (i = 2; i <= NF; i++) { split($i, kv, "="); v[kv[1]] = kv[2] } }
	/GTD_HASH / { sub(/.*GTD_HASH /, ""); printf "%s hash=%s money=%s loan=%s\n", $NF, $1, v["money"], v["loan"] }' "run/tests/bal_$Y.log" > "run/tests/determinism_$Y.hashes"
	N=$(wc -l < "run/tests/determinism_$Y.hashes" | tr -d ' ')
	if [ "${GTD_UPDATE_HASHES:-0}" = 1 ] && [ "$N" -ge 60 ]; then cp "run/tests/determinism_$Y.hashes" "$REF"; echo "NOTE reference $REF regenerated ($N months)"; fi
	if [ "$N" -ge 60 ] && cmp -s "run/tests/determinism_$Y.hashes" "$REF"; then
		echo "PASS determinism: $Y balance game matches the reference ($N monthly hashes)"
	else
		echo "FAIL determinism: $Y balance game differs from $REF ($N monthly hashes); first difference:"
		diff "$REF" "run/tests/determinism_$Y.hashes" | grep '^[<>]' | head -2 | sed 's/^/  /'
		FAIL=1
	fi
done

# Multiplayer: dedicated server and client, grid built with network commands, no desync.
if tools/mp_test.sh 24 > run/tests/mp.log 2>&1; then sed 's/^PASS /PASS multiplayer: /' run/tests/mp.log | grep "^PASS"; else echo "FAIL multiplayer"; cat run/tests/mp.log; FAIL=1; fi

# Determinism and resume.
if tools/test_determinism.sh 4242 12000 > run/tests/determinism.log 2>&1; then echo "PASS determinism and resume"; else echo "FAIL determinism and resume"; cat run/tests/determinism.log; FAIL=1; fi

exit $FAIL
