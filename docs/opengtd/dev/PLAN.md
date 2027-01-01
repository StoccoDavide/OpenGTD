# OpenGTD plan: power grid tycoon on top of OpenTTD 16.0

OpenGTD is an unofficial fork of OpenTTD 16.0 (GPLv2). It is not an official
OpenTTD project. This file maps every feature to the existing OpenTTD code it
reuses, and lists the new code that must be written.

All new game logic lives in `src/grid/` (one module, isolated); changes to
existing files are small hooks.

## Feature to code map

| Feature | Reused OpenTTD code | New code |
|---|---|---|
| Map, terrain, viewport, windows | `landscape.cpp`, `genworld.cpp`, `viewport.cpp`, `window.cpp`, widgets | none |
| Pylons, substations, wind turbines, solar farms, batteries (tile structures) | **Objects**: `object_cmd.cpp` (`CmdBuildObject`, `ClearTile_Object`, ownership, costs, demolition, saveload of the object pool, picker cursor) and `table/object_land.h` sprite sequences | 5 new original `ObjectType`s (`OBJECT_PYLON`, `OBJECT_SUBSTATION`, `OBJECT_WIND_TURBINE`, `OBJECT_SOLAR_FARM`, `OBJECT_BATTERY`); `NEW_OBJECT_OFFSET` moves from 5 to 10 with a load-time conversion for old saves |
| Power lines (spans between pylons) | `Pool` (`core/pool_type.hpp`), commands (`command_type.h`, `DEF_CMD_TRAIT`), viewport overlay hook used by `LinkGraphOverlay` (`linkgraph_gui.cpp`) for drawing | `GridSpan` pool, `CmdBuildPowerLine`, `CmdRemovePowerLine`, overlay drawing of wires |
| Save/load | `saveload/` chunk handlers, `SaveLoadVersion` | `saveload/grid_sl.cpp`, chunks `GSPN` (spans), `GPLT` (plants), `GRDS` (global grid state, per town, per company); new version `SaveLoadVersion::GridBase` |
| Commands / multiplayer determinism | command system | grid commands in `grid/grid_cmd.{h,cpp}` |
| Generation (thermal) | **Industries**: power stations (`IT_POWER_STATION`) are thermal plants; coal mines/oil wells supply fuel; delivery path `DeliverGoodsToIndustry` (`economy.cpp`) | `GridPlant` pool (one per generator), fuel stock hook on delivery |
| Fuel transport | existing trains, trucks, ships | none |
| Town demand | `Town` population, `TownCache` | per-town grid state, demand from population x daily curve |
| DC power flow `B theta = P` | none (new) | `grid/grid_flow.{h,cpp}`: fixed-point (Q20 in `int64_t`) Gaussian elimination per island, factor cached per topology |
| Heating, trips, cascades | news (`news_func.h`) | span temperature model, trip/auto-reclose, cascade loop |
| Economy | `CommandCost`, `SubtractMoneyFromCompany`, finances window, loans, inflation (`Price`) | grid income/expenses booked as `ExpensesType::Other` plus a per-company grid ledger shown in the grid window (see DECISIONS.md) |
| Society | town ratings (`ChangeTownRating`), town growth (`UpdateTownGrowth`), town authority checks, town window (`town_gui.cpp`) | reliability statistics, opposition score with causes, hooks into growth and rating, extra lines in the town window |
| Industry growth | `ChangeIndustryProduction` | bias production changes for powered industries |
| Wind, solar, batteries | Objects (see above) | plant kinds, availability profiles |
| Weather and storms | game RNG (`_random`), news | weather state machine, storm faults on spans |
| Frequency / swing dynamics | none | `grid/grid_dynamics.{h,cpp}`: multi-machine swing, semi-implicit Euler, governors with gain, lag and delay |
| Phase-shifting transformers | none | per-span `phase_shift`, injected as equivalent power injections, command to install/adjust |
| Stability overlay | `LinkGraphOverlay` / smallmap overlay ideas | grid overlay mode (loading / stability) in main viewport |
| Route planner | **A\* pathfinding**: AyStar's successor YAPF core, used the same way as `pathfinder/yapf/yapf_river_builder.cpp` | `grid/grid_planner.cpp`: three cost profiles (cheap / balanced / accepted), `CmdBuildPowerRoute` |
| Tutorial | goals (`goal_base.h`, `CmdCreateGoal`), story book, news | tutorial state machine driven from the grid tick |
| Scenarios | savegame/scenario files, console | console command `gtd_scenario` that builds the scenario setup on a generated map; resulting saves shipped in `scenario/` |
| Graphics | OpenGFX base set: `SPR_TRANSMITTER` (pylon), `SPR_IT_POWER_PLANT_TRANSFORMERS` (substation), concrete/grass grounds | wind turbines, solar panels, batteries and wires drawn procedurally (lines/polygons) in the viewport overlay |
| Sound | `SndPlayTileFx` | reuse existing effects only |
| GUI entry point | main toolbar (`toolbar_gui.cpp`), picker/place-object helpers | grid construction toolbar, substation/plant window, grid overview window |

## Simulation model (summary)

* A *grid step* runs once per in-game hour: 24 steps per economy day
  (hour = `date_fract * 24 / DAY_TICKS`).
* Buses: substations and junction pylons (degree != 2). Pylon chains of degree
  2 are collapsed into one branch with the series reactance.
* Islands: connected components over in-service branches.
* Dispatch per island: renewables (weather limited) -> batteries -> thermal
  plants (proportional to capacity, limited by fuel). Shortfall is shed load
  (blackout), surplus is curtailed.
* DC flow per island: `B theta = P`, slack = largest generator bus. Flows
  `f = b (theta_i - theta_j - phi)` with phase shift `phi`.
* Heating: `T += a * loading^2 - c * T`; trip above limit; immediate trip above
  200 % loading; cascade loop re-solves until no new trips; auto-reclose after
  cool-down.
* Dynamics on disturbances: aggregated machine per generator bus, load buses
  eliminated with the cached factor. `M dw/dt = Pm - Pe - D w`,
  `d delta/dt = w`, semi-implicit Euler with fixed step. Governors:
  `T_g dPm/dt = Pref - K w(t - tau) - Pm`. Under-frequency load shedding and
  over-frequency/instability trips.
* All game-state numbers are fixed-point integers (`int64_t`, 20 fractional
  bits); helpers in `grid/grid_fixed.h` are exact and platform independent.

## Build order (from the task)

1. Baseline build and run (done in commit `edb6fd4`).
2. Pylons, lines, substations: build, demolish, save, load.
3. Generation, demand with daily curve, DC flow, limits, heating, trips, cascades.
4. Economy.
5. Society.
6. Wind, solar, batteries, weather, storms.
7. Frequency dynamics, governors, phase shifters, stability overlay.
8. Route planner.
9. Tutorial and weak-region scenario.

## Testing

* Unit tests in `src/tests/grid_*.cpp` (Catch2, existing harness):
  fixed-point math, node balance, hand-computed 3-bus case, cascades, swing
  frequency against `sqrt(K/M)`, governor instability.
* Headless games with the null video driver (`tools/headless_test.sh`):
  long runs, save/load round trip and same-seed determinism (hash of grid
  state printed via the `gtd_hash` console command).
* Existing `ctest` suite (unit + regression) after every step.
