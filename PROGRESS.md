# Progress

Resume notes for another session. Newest entries at the bottom.

## Status
- [x] 1. Baseline OpenTTD 16.0 builds and runs (commit edb6fd4). ctest: 98/98 pass.
- [ ] 2. Pylons, lines, substations
- [ ] 3. Generation, demand, DC flow, heating, trips, cascades
- [ ] 4. Economy
- [ ] 5. Society
- [ ] 6. Wind, solar, batteries, weather, storms
- [ ] 7. Dynamics, governors, phase shifters, stability overlay
- [ ] 8. Route planner
- [ ] 9. Scenarios

## How to build / test
    tools/fetch_opengfx.sh build
    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo && ninja -C build
    (cd build && ctest)
    Headless: cd run && ../build/openttd -c openttd.cfg -v null:ticks=N -s null -m null -g -G SEED

## Step 2 (done)
- Grid structures are objects (types 5-9), spans in `GridSpan` pool, chunk `GSPN`, version `GridBase` (369).
- Toolbar: Landscaping dropdown -> "Power grid construction". Line tool chains pylons.
- Console: `gtd_company` (create company in headless runs), `gtd_selftest`, `gtd_hash`.
- Test: `tools/headless_run.sh NAME TICKS SEED script.scr -g [save]`; selftest PASS, hash identical after save/load.
- Headless screenshots are not possible (null driver forces null blitter; an attempt hung) -> visual check not done.

## Steps 3-6 (done, one combined commit; developed in parallel)
- `grid_flow.*` (DC flow, islands, cascade; worker branch), `grid_dynamics.*` (swing; worker branch), both with Catch2 tests `[grid]`.
- `grid_sim.cpp`: hourly step (24/day): topology rebuild every hour (determinism after load), demand curve, merit-order dispatch, DC flow per island, instant trips >150%, heating trips, auto-reclose 6 h, cascade loop.
- `grid_economy.cpp`: tariff (command SetGridTariff), sales, fuel purchase when stock empty (deliveries to power stations fill stock), maintenance, blackout penalties; booked as "Other" daily; ledger in overview.
- `grid_society.cpp`: opposition with causes (pylons, pollution, blackouts, price), refuses construction >= 60%, cost surcharge; growth factor; ratings; industry production drift; town window lines.
- `grid_weather.cpp`: wind/cloud random walk, seasons, storms faulting spans. Grid uses its own saved Randomizer (keeps upstream regression test unchanged).
- Tests: ctest 118/118; tools/test_determinism.sh PASS (same seed identical, resume from save identical).

## Step 7 (done)
- Hourly: if an island had a fault (protection/heating/storm trip) or a load ramp >8%, `GridSimulateDynamics` runs (h=0.02 s, 15 s) with one machine per thermal plant (H=4 s), governors (gain MW/Hz, delay 0.1 s units, lag 0.5 s), renewables/batteries as constant injections.
- Unstable -> island collapse (served 0 this hour); nadir < -0.8 Hz -> UFLS 20%.
- Commands: SetGovernor (per substation), SetPhaseShift (installs PST, +-300 mrad). Structure window buttons. Stability overlay mode.
- Headless: tests/headless/dyn_good (0 collapses) vs dyn_bad (gtd_governor 400 20 -> collapses, reliability 73.5%).

## Step 8 (done)
- YAPF-based planner (`grid_planner.cpp`, cloned from the river builder pattern), command BuildPowerRoute, console `gtd_plantest`.
- Opposition includes a "in sight of the town" buffer (2x town radius), so Accepted keeps away from towns: e.g. seed 4242 cheap 39k/opp 25, balanced 39k/opp 2, accepted 45k/opp 0. Test asserts accepted < cheap opposition (strict) and cheap <= accepted cost. PASS on 6 seeds.
- GUI: toolbar Planner tool -> click 2 substations -> window with three options, coloured previews in the viewport, build buttons.

## Step 9 (done)
- `grid_scenario.cpp`: tutorial (5 goal steps via the Goal pool + news), weak region (one ~70 tile line, wind+battery, governors 300 MW/Hz / 1.2 s).
- Created with `gtd_scenario tutorial|weak` (tests/headless/mk_*), shipped in `scenario/*.sav`, copied to build/save by CMake.
- Tests: tests/headless/tutorial (autoplay completes 5/5 steps), weak (collapses continue) vs weak_fixed (gtd_governor 30 2 -> no further collapses, reliability 100%).

## Final (all steps done)
- Branding, README, CREDITS; oil accepted by power stations; headless suite in ctest; stress test; soak.
- See REPORT.md for status, tests and open points; BLOCKERS.md for the GUI visual check.

## Round 2 (2027-01-01): polish, installers, docs
- 5e843aa: shipped identity renamed to opengtd (binary/package/bundle). ctest 119/119.
- Parallel worktree agents: (A) installers + release CI, (B) manual, in-game help, tutorials, (C) end-to-end tests for unverified gaps (vehicle fuel, solar/battery, wind/storms, NewGRF old save, multiplayer), (D) depth-sorted wires, sprite polish, grid statistics window.
- After each merge: full ctest on main.

### Checkpoint (round 2 paused by user request)
main (this branch) is unchanged by round-2 agents: builds, ctest 119/119 at 5e843aa.
Agent work is saved on branches (worktrees in .claude/worktrees/ still hold the files and their build dirs):
- `wip/installers` — 06f6a7e, committed by the agent as a finished step: OpenGFX/scenarios/docs in packages, DMG ad-hoc signing, NSIS/deb/rpm identity, .github/workflows/opengtd-release.yml, tools/package.sh, INSTALL.md. Agent was doing a final check of the DMG. Next: merge, run ctest, run tools/package.sh, test the installed .app from outside the tree.
- `wip/docs-tutorials` — WIP, unverified: docs/opengtd/MANUAL.md, help_gui "OpenGTD manual" button, new tutorial scenario work (grid_scenario.cpp, grid_sl.cpp/saveload.h new version), headless checks. Next: build, fix, run suite, finish tutorials 2 ("Stability and governors") and 3 ("Economy and public opinion"), README section.
- `wip/e2e-tests` — WIP, unverified: grid_test_console.cpp, tests/headless/fuel and renew (vehicle fuel delivery, solar/battery), object_sl_grid.h + src/tests/grid_object_convert.cpp (NewGRF old-save conversion unit test). Next: build, finish tests, multiplayer dedicated-server+client desync test.
- `wip/render-stats` — WIP, unverified: depth-sorted wires (viewport.cpp), grid statistics graph window (graph_gui), new saved history (grid_sl.cpp/saveload.h), gtd_centre console cmd. Next: build, fix, screenshots before/after, save/load round trip.
Conflicts expected on merge: src/lang/english.txt (separate marked blocks), src/saveload/saveload.h (docs-tutorials and render-stats both add a SaveLoadVersion after GridScenarios=374: give them consecutive numbers), grid_sl.cpp, grid_console.cpp, grid_sim.cpp.
Resume: for each branch `git merge wip/<name>` (installers first), build, `cd build && ctest -j8`, fix, commit; then update REPORT.md.

- `wip/grid-toolbar` — main-toolbar Power grid button, grid toolbar auto-opens at game start, fix for headless blit crash with 32bpp-anim blitter. Builds and verified by screenshot; ctest not yet run. Merge first next time.

### Round 2 resumed (grid-only design)
- 7be775b on main: grid-only gameplay (DECISIONS 28), Power grid toolbar button, towns grow from reliable power (test: 76 vs 59 houses). ctest 119/119, headless suite all PASS.
- Five parallel worktree agents: installers, docs/tutorials, e2e tests (incl. multiplayer), rendering + statistics window, NEW: phase-angle probe tool/overlay + realistic economics (docs/opengtd/ECONOMICS.md).
- Integrator merges each branch into main, renumbers SaveLoadVersions (GridStatistics, GridPhaseEconomy, tutorials), runs full suite after each merge, then updates REPORT.md.
- 1c77f91 logo/icons; 377ccb8 installers merged (packaging prepared, not tested per user request). ctest 119/119.
