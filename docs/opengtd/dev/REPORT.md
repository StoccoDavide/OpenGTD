# OpenGTD - final report

OpenGTD is an unofficial power grid tycoon built as a fork of OpenTTD 16.0 (GPLv2). All
nine steps of the task were implemented and tested headlessly, including headless
screenshots of the map rendering (`docs/opengtd/weak_region_headless.png`).

## Build and play

    git clone <this repository> opengtd && cd opengtd
    tools/fetch_opengfx.sh build                      # OpenGFX 7.1 graphics (needs curl, unzip)
    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
    ninja -C build
    build/openttd                                     # start the game (binary keeps its upstream name)
    build/openttd -g scenario/opengtd_tutorial.sav    # tutorial
    build/openttd -g scenario/opengtd_weak_region.sav # weak, unstable region

In game: Landscaping menu (toolbar) > **Power grid construction** (or the "Power grid
overview"). Toolbar: Pylon, Substation, Line (click a substation, then click land/pylons;
empty land gets a pylon automatically), Cut, Wind, Solar, Battery, Planner (click two
substations), dynamite, overlay mode (hidden / wires / loading / stability), Overview.
Click any substation or pylon for its details, governor tuning and phase shifter.
Substations connect power stations, wind, solar and batteries within 6 tiles and supply
towns within 12 tiles of the centre (industries within 6 tiles are customers too).

## Tests

    (cd build && ninja openttd_test && ctest)   # 129 tests: upstream unit + regression,
                                                # 20 new [grid] unit test cases, headless suite
    tools/run_headless_tests.sh                 # 96 headless game checks (also run by ctest)
    tools/test_determinism.sh 4242 12000        # same seed twice + resume from a mid-game save
    tools/soak.sh 200000 1 4242 31337 777 2024  # 5 long games (~7.3 game years each)

Results of the last run (all on macOS, Apple clang 21):
- ctest: 129/129 pass (98 upstream, unchanged, including the AI regression test; the grid unit
  tests incl. demand/carbon and both object type conversions; the headless suite as one test with
  96 PASS / 0 FAIL, including the multiplayer hash comparison). Integration branch, 2027-01-01.
- Unit tests `[grid]` (`src/tests/grid_flow.cpp`, `src/tests/grid_dynamics.cpp`), 102230 assertions:
  - fixed point helpers vs double (20000 random cases);
  - node balance on 20 random networks and against a double reference solver;
  - hand computed 3-bus case: flows 81.82 / 18.18 / -18.18 MW within 0.01 MW;
  - phase shifter on parallel lines and on two paths;
  - cascades: ordered trips over several rounds, islanding with load shedding;
  - 200-bus mesh / chain at 1e5 MW/rad without overflow;
  - one machine against an infinite bus: period 1.98684 s vs analytic 1.98682 s;
    two machines 1.62226 s vs 1.62231 s; damping ratio 0.04996 vs 0.05; droop steady state;
  - governor instability emerges with high gain + delay, not with low gain or no delay;
  - bitwise determinism of repeated runs.
- Headless game checks (`tools/run_headless_tests.sh`): build/demolish selftest, save/load
  hash round trip, a power station supplying a town, sales booked, well tuned governors stable
  vs badly tuned collapsing, route planner (3 profiles, cheap < accepted cost, accepted <
  cheap opposition), tutorial completes 5/5 steps when auto-played, weak region recovers after
  retuning, both scenarios load, meshed stress grid with overload trips and cascades,
  same-seed determinism and resume-from-save determinism; the phase shifter, tariff and
  governor commands (`gtd_cmdtest`: a shift against the flow moved a meshed span from
  5 to -24 MW, sales per MWh doubled exactly with a doubled tariff, governor values landed);
  a savegame written by unmodified OpenTTD 16.0 (`tests/fixtures/`) loads, accepts a grid and
  round trips.
- Soak: 5 seeds x 200000 ticks (~7.3 game years) with a small grid, and 3 seeds x 200000
  ticks on a meshed planner-built grid with reduced ratings (up to 85551 trips, 10707
  cascade rounds, 237 storm faults, collapses): no crash, 88 monthly reports each.

## What works
- Pylons, substations, wind turbines, solar farms, batteries as company objects; power line
  spans (max 10 tiles) with build, remove, demolition cascade, bankruptcy/merger handling;
  all saved (savegame versions 369-375, chunks GSPN, GPLT, GTWN, GRDS, GCMP, GIND).
- Hourly simulation (24 steps per day): daily demand curve, merit order dispatch
  (renewables, thermal, batteries for the evening peak / deficits, night charging), DC power
  flow per island in fixed point, instantaneous protection (>150 %), conductor heating trips,
  cascades, auto reclose after 6 hours, news on trips.
- Economy: tariff per company (50-300 %), sales, fuel from deliveries (coal and oil to power
  stations) or bought on the market, maintenance, blackout penalties; booked daily as "Other";
  ledger in the overview window.
- Society: reliable/cheap power speeds up town growth, blackouts slow it and lower the
  supplier's rating; opposition from pylons, pollution, blackouts and price, with causes in
  the town window; high opposition makes construction near the town expensive and, from 60 %,
  refused; powered industries tend to increase production.
- Weather (wind, clouds, seasons) and storms that fault lines.
- Swing dynamics after faults and ramps with per-plant governors (gain, delay), under-frequency
  load shedding, island collapse; phase-shifting transformers; stability overlay.
- Route planner (YAPF A*) with cheap / balanced / accepted options, previews and a build command.
- Tutorial (goals + news) and weak region scenarios.
- Line types (DECISIONS 41-42, savegame version `GridLineTypes`): light, standard, heavy double
  circuit and underground cable on one network, selected in a dropdown of the grid toolbar for
  the line tool and the route planner; "Rebuild" tool / `CmdUpgradePowerLine` changes the type
  of a span paying the difference. Per-type thermal limit, reactance, cost, maintenance,
  opposition, storm exposure and span length (table in `grid_line_types.cpp`); cables are
  limited to 40 tiles per run and drawn as a dashed ground trace, heavy lines as two blue
  circuits. Old saves load with every span standard.
- Interconnectors (DECISIONS 43-45): built onto a substation within 6 tiles of the map edge
  ("Interconnector" tool, `CmdSetInterconnector`, 100/250/500 MW), chunk `GICN`. Market price
  by hour, season, year and day (pure function of the date); imports before thermal when the
  market is cheaper than fuel and for any shortage, exports renewable surplus and, when the
  market pays more than fuel, spare thermal capacity; imports booked as Fuel, exports as Sales;
  strong frequency reference in the swing dynamics. Measured (seed 4242, gtd_ictest): the
  town island without local generation is served 20 of 20 MW through the link; a power station
  exports 40 MW at the evening peak; lowest frequency after the morning load ramp (the
  disturbance used; a line trip only moves the DC-model frequency when it islands generation)
  -210 mHz without, -1 mHz with a 500 MW interconnector.
- Not exercised: the line type dropdown, the Rebuild and Interconnector tool clicks (Ctrl+click
  lowers) were only seen rendered in headless screenshots (toolbar, per-type wires, cable ground
  trace, tie line to the map edge, structure window with type and interconnector line), never
  clicked; the commands behind them are tested through the console tests.

- Player-built power stations (DECISIONS 52-56): coal, oil, open cycle and combined cycle gas,
  hydro, nuclear and pumped hydro as single-tile grid objects with year unlocks, water/height
  siting, nuclear opposition near towns and merit order dispatch (ramps, must-run, hydro water per
  day, pumped storage). Toolbar "Plant" picker, structure window details, `gtd_buildplant`.
  Headless tests: siting over the whole map, unlocks in 1950/1965/2020, dispatch and pumped hydro
  on a map without industries, save/load, determinism. Drawing checked on a headless screenshot
  (`tests/headless/shots/plants`: plants, nuclear and pumped hydro structure windows, the Plant
  picker with locked entries in 1965, opened by console); not clicked by hand in a GUI session.
- One price scale (DECISIONS 57): structures, lines and wind/solar/battery from the price table
  (grid_prices.h), power stations from the plant table on the same scale (2020s / 40 per MW:
  coal 50,000, oil 40,000, OCGT 20,000, CCGT 25,000, hydro 75,000, nuclear 150,000, pumped hydro
  50,000). Every fuel burning plant buys fuel on the fuel market by year (coal, oil, gas, nuclear
  fuel), with the local discount near mines and wells; that cost is its merit order cost.
- Interconnectors are a merit order source at the market price (DECISIONS 58); the market price
  follows the coal cost of the year. gtd_ictest and the plants dispatch test both pass.
- Default maximum initial loan 2,000,000 (DECISIONS 59): a 1950 coal plant grid (about 1.25M at
  default construction costs) is affordable (`plants_starter`); the first connection of a map power
  station with the full loan is still profitable in year 3 (`econ`).
- Demand by era, industry demand and power factor, CO2 per plant technology (plant table), carbon
  price from 2005 on the historic tariff, CO2 targets as goals, reliability regulator, sandbox
  scores as league tables (DECISIONS 60-66, savegame version `GridDemandCarbon` = 379). Carbon
  price and regulator settle into the finance window as "Carbon Price" and "Regulator".

## What does not work / not verified
- **Windows never clicked by a human**: map rendering was checked on headless screenshots,
  but the toolbar, overview, structure and planner windows were only exercised through the
  same code paths from console tests. Wires and procedural structures are depth sorted with
  the other sprites (`docs/opengtd/wires_depth_sorting.png`); the grid statistics graph was
  checked on headless screenshots (`docs/opengtd/grid_statistics.png`).
- Fuel delivery by vehicles is not tested end to end: with grid-only gameplay the player
  builds no transport (the `DeliverGoodsToIndustry` hook stays); the headless suite checks
  that power stations run on market fuel that is booked in the ledger.
- Solar, battery and wind are tested end to end on a renewable island over half a year
  (`tests/headless/renew`): solar follows time of day, season and clouds exactly, the
  battery charges midday and discharges in the evening peak, wind follows the power curve
  with storm cut-out, a forced storm faults lines that reclose.
- Old OpenTTD saves with NewGRF objects: no such save can be produced here (no object GRF,
  no NewGRF compiler); the conversion code is unit tested with a synthetic 16.0 mapping
  (`src/tests/grid_object_convert.cpp`, see BLOCKERS.md).
- Multiplayer is tested on localhost only (`tools/mp_test.sh`: dedicated server and a
  null-driver client building a grid with network commands, grid hashes compared every 2
  days, no desync); never over a real network or with several clients. Test console
  commands that bypass the command system are refused in network games.
- Balance across eras is measured with a scripted reasonable player (`gtd_balance`,
  `tools/balance_matrix.sh`, docs/opengtd/BALANCE.md, decision 69): 10-year games from 1950,
  1975, 2000 and 2020 stay solvent and reliable and pay back in 2-10 years; the script never
  reinforces lines, so grids beyond about 240 MW per substation trip lines. No game from 1950
  into the carbon era was played in one run.
- The dispatch test grid had to pick a smaller town in 2020 (demand by era makes the largest
  town 1.6x its 1950 demand); plants sized for 1950 towns are small for late-era towns.
- Translations: only English strings exist for the new features.
- The binary is still called `openttd`; window titles and texts say OpenGTD.

## Key decisions
See DECISIONS.md (26 entries). Most important: grid structures are OpenTTD objects; lines are
a span pool whose wires are depth sorted procedural sprites; Q20 fixed point everywhere in the simulation; the grid
has its own saved random generator; money is booked as "Other" with a separate ledger; the
route planner reuses the YAPF core (AyStar no longer exists in 16.0).

## Layout
- `src/grid/` - all new game code (`grid_sim.cpp` hourly step, `grid_flow.*` DC flow,
  `grid_dynamics.*` swing, `grid_economy.cpp`, `grid_society.cpp`, `grid_weather.cpp`,
  `grid_planner*`, `grid_scenario.cpp`, `grid_gui.cpp`, `grid_cmd.*`, `grid_console.cpp`).
- `src/saveload/grid_sl.cpp` - savegame chunks.
- Hooks in upstream files: object_cmd.cpp, economy.cpp, town_cmd.cpp, town_gui.cpp,
  viewport.cpp, toolbar_gui.cpp, misc.cpp, command/network tables, afterload.cpp, object_sl.cpp.
- `tests/headless/`, `tools/` - headless test scripts. `scenario/` - shipped scenarios.
