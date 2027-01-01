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

# Grid statistics: monthly history recorded and restored by a save/load round trip.
SV=$(grep "GTD_SAVED" "$LG" | tail -1 | sed 's/.*GTD_SAVED //')
HS=$(grep -E "GTD_HASH|GTD_SAVED" "$LG" | tail -2 | head -1 | sed 's/.*GTD_HASH //' | cut -d' ' -f1)
printf 'gtd_hash\ngtd_stats\n' > "$S/stats.scr"
L=$(run stats_rt 1 1 "$S/stats.scr" -g "$ROOT/run/tests/growth_grid/save/$SV.sav")
check "grid statistics round trip" "GTD_HASH $HS" "$L"
check "grid statistics recorded" "GTD_STATS_MONTH company=0 ago=1 demand=[1-9][0-9]* served=[1-9][0-9]* thermal=[1-9]" "$L"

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
if [ -n "$CO2" ] && [ "$CO2" -gt 0 ] && [ "$CO2" = "$TH" ] && [ "$WI" -gt 0 ]; then echo "PASS CO2 equals thermal generation (coal 1 t/MWh), wind adds none ($CO2 t, thermal $TH MWh, wind $WI MWh)"; else echo "FAIL CO2 only from thermal generation: $LASTC"; FAIL=1; fi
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

# Reliability regulator: a reliable grid earns a bonus, a grid with blackouts is fined.
check "regulator rewards a reliable company" "GTD_REGULATOR company=0 last_saidi=0 last_events=0 last_money=-[1-9]" "$LG"
L=$(run reg_bad 12000 4242 tests/headless/reg_bad -g)
check "regulator fines a company with blackouts" "GTD_REGULATOR company=0 last_saidi=[1-9][0-9]* last_events=[0-9]* last_money=[1-9]" "$L"
check "sandbox scores and league tables" "GTD_SCORES company=0 value=[1-9][0-9]* reliability=[0-9]* population=[1-9][0-9]* growth=-*[0-9]* league_tables=3 league_elements=3" "$LG"

# Determinism and resume.
if tools/test_determinism.sh 4242 12000 > run/tests/determinism.log 2>&1; then echo "PASS determinism and resume"; else echo "FAIL determinism and resume"; cat run/tests/determinism.log; FAIL=1; fi

exit $FAIL
