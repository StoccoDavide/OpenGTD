# OpenGTD progress and resume guide

This file is the entry point for the next session (human or Claude). Read it first.
Older history is kept below under "Log".

## Where things are

| Path | What |
|---|---|
| `src/grid/` | all OpenGTD game code (simulation, economy, society, weather, dynamics, planner, GUI, console) |
| `src/saveload/grid_sl.cpp` | grid savegame chunks; versions `Grid*` in `src/saveload/saveload.h` |
| `src/tests/grid_*.cpp` | unit tests (ctest, `[grid]`) |
| `tests/headless/`, `tools/run_headless_tests.sh` | headless game tests (ctest `opengtd_headless`) |
| `tools/` | `headless_run.sh`, `fetch_opengfx.sh`, `package.sh`, `make_manual_screenshots.sh`, soak/determinism |
| `scenario/` | shipped tutorials and the weak-region scenario (`.sav`, installed as `.scn`) |
| `docs/opengtd/MANUAL.md`, `docs/opengtd/img/` | player manual (also opened in game) |
| `docs/opengtd/dev/` | `PLAN.md`, `DECISIONS.md` (36 entries), `REPORT.md`, `BLOCKERS.md` |
| `media/opengtd/` | logo and icon sources |
| `INSTALL.md`, `cmake/InstallAndPackage.cmake`, `.github/workflows/opengtd-release.yml` | installers (prepared, not tested) |

Build and test:

    tools/fetch_opengfx.sh build          # once
    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo && ninja -C build
    cd build && ctest -j8                 # 119 tests incl. 29 headless game checks
    build/opengtd                         # play; Load Game > opengtd_tutorial.sav

## State on main (2027-01-02)

`main` = `1bdb811` on GitHub (git@github.com:StoccoDavide/OpenGTD.git, pushed; tag `v0.1.0` = `dbb78ff`).
Verified: ctest 131/131, `tools/run_headless_tests.sh` 111/111 PASS (incl. multiplayer hash check,
determinism, resume, 4 soak seeds x 200k ticks on dbb78ff).
In the game: grid-only gameplay; player-built plants (coal, oil, OCGT, CCGT, hydro, nuclear, pumped
hydro, wind, solar, battery) with unlock years and siting; line types (light, standard, heavy, cable);
interconnectors; Probe tool and phase-angle overlay; statistics window; 1950-based prices and fuel
market; demand by era and industry demand; CO2, carbon price, targets; reliability regulator; scores;
three tutorials + weak region; manual; logo; installer code (macOS DMG tested locally on macOS 26).
Pushing: this repo's `core.sshCommand` uses GitHub SSH on port 443 (port 22 is blocked here), so
`git push origin main` just works; Claude may push `main` after the full suite passes.

## Decisions from the user (2027-01-01) - design for the next rounds

1. **Generation is player-built**: coal, gas, oil, hydro, nuclear, wind, solar as grid
   structures with capex, fuel and O&M, unlocked by year. Map power-station industries optional.
2. **Economy is historic, start 1950**: real costs scaled back with OpenTTD inflation;
   technologies unlock by year (nuclear ~1960s, modern wind ~1980s+, utility solar ~2000s,
   batteries ~2010s).
3. **Claude may push `main`** after the full suite passes (user removes the
   `Bash(git push *)` deny rule in `.claude/settings.local.json`; until then the user pushes).
4. **Installers for macOS, Windows, Linux are built by CI** (`opengtd-release.yml`); after the
   first push run it and fix failures.
5. **Single player first**; no AI rivals for now (human multiplayer must still work).
6. **Several line types** on one network (e.g. light, standard, heavy, underground cable) with
   different capacity, reactance, cost and public acceptance.
7. **Goals**: sandbox scores (company value, reliability, town growth) + **decarbonisation**
   (CO2 tracked, targets and carbon prices over the years) + **reliability regulator** (fines
   and bonuses for blackout hours and frequency quality).
8. **English only** for now.
9. **Fuel**: bought on a market with prices over time; plants near a coal mine or oil/gas well
   get cheaper fuel automatically (no transport to build).
10. **Demand from towns and industries**: supplied industries produce more, unsupplied decline.
11. **Order**: finish the wip branches, push, run CI installers; then the new design features.
12. **Realistic siting**: hydro only on rivers/slopes with a reservoir; nuclear and thermal need
    cooling water and face strong opposition near towns.
13. **Interconnectors at map edges**: import/export at a varying market price with capacity limit.
14. **Demand per person grows by era** (appliances, electric heating, later EVs and heat pumps;
    daily curve shape changes with the year).
15. **Storage**: pumped hydro (height difference + water, early) and batteries (late).

## TODO (in this order)

1. ~~**Distinct pylons and wires per line type**~~ done on branch `worktree-agent-a20974a4f6c925c23`
   (decision 71, `src/grid/grid_line_draw.cpp`, `gtd_linescene`, manual section 6 images).
2. **GitHub release build** `v0.1.0` (run 53190808050): fix failing platforms, rerun until the
   macOS DMG, Windows x86/x64/arm64 and Linux deb/rpm/tar.xz all build; then document downloads.
3. **Small clean-ups: done** (town window without Passengers/Mail lines; companies named when
   founded, "<largest town> Power" else "<President> & Co."; unused-strings check passes; no
   Dependabot/CodeQL/rebase checker/Emscripten/MinGW, CI build on `main`; tutorial news saved as a
   string id). Open: town growth in sub-arctic/sub-tropical towns still needs delivered food/water,
   which an OpenGTD player cannot deliver (the town window keeps those lines since they explain why
   growth stopped).
4. **Balance follow-ups** (docs/opengtd/BALANCE.md): 2020 start pays back slowly (~10 years);
   nuclear and batteries do not fit the default loan as a first build; interconnector inertia maybe
   too strong (a 500 MW link almost removes frequency dips).
5. (done) OpenGFX 8.0 replaces 7.1; the missing-sprites warning is gone.
5b. **Not verified yet:** GUI clicked by a human (toolbar dropdowns, picker, probe tooltip); Windows
   and Linux packages; Gatekeeper on a downloaded DMG; a real NewGRF-object save (no tools here).
6. **Rebrand fully to OpenGTD** (user, 2027-01-02): OpenGTD title logo in the main menu, a grid title game instead of OpenTTD's train demo, all UI strings say OpenGTD (credits to OpenTTD kept).
7. **Self-assessment loop** — round 1 done (ASSESSMENT_1.md, all merged), round 2 assessed (ASSESSMENT_2.md); round-2 agents running: (a) opposition decay/community fund, regulator by MWh not supplied, tariff preview + lower early cap, capacity payment, balance rerun; (b) OpenGTD game-over window, tutorials without random outages + outage step + Tutorials button, UI leftovers; (c) plant picker window with LCOE, overview layout; (d) town load split over substations, transformer ratings; (e) contracts and events. Then assessment 3.
   Original item: (user): write docs/opengtd/dev/ASSESSMENT_<n>.md (scorecard + ranked improvements), implement the top items, repeat the assessment, several rounds.
8. **Later design ideas** (from user decisions): AI rivals (after single player), translations.

Rules kept throughout: player actions via commands, deterministic fixed-point game state,
versioned saves, never weaken tests, GPLv2 and credits kept, not presented as official OpenTTD.

## Log

### Progress

Resume notes for another session. Newest entries at the bottom.

#### Status
- [x] 1. Baseline OpenTTD 16.0 builds and runs (commit edb6fd4). ctest: 98/98 pass.
- [ ] 2. Pylons, lines, substations
- [ ] 3. Generation, demand, DC flow, heating, trips, cascades
- [ ] 4. Economy
- [ ] 5. Society
- [ ] 6. Wind, solar, batteries, weather, storms
- [ ] 7. Dynamics, governors, phase shifters, stability overlay
- [ ] 8. Route planner
- [ ] 9. Scenarios

#### How to build / test
    tools/fetch_opengfx.sh build
    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo && ninja -C build
    (cd build && ctest)
    Headless: cd run && ../build/openttd -c openttd.cfg -v null:ticks=N -s null -m null -g -G SEED

#### Step 2 (done)
- Grid structures are objects (types 5-9), spans in `GridSpan` pool, chunk `GSPN`, version `GridBase` (369).
- Toolbar: Landscaping dropdown -> "Power grid construction". Line tool chains pylons.
- Console: `gtd_company` (create company in headless runs), `gtd_selftest`, `gtd_hash`.
- Test: `tools/headless_run.sh NAME TICKS SEED script.scr -g [save]`; selftest PASS, hash identical after save/load.
- Headless screenshots are not possible (null driver forces null blitter; an attempt hung) -> visual check not done.

#### Steps 3-6 (done, one combined commit; developed in parallel)
- `grid_flow.*` (DC flow, islands, cascade; worker branch), `grid_dynamics.*` (swing; worker branch), both with Catch2 tests `[grid]`.
- `grid_sim.cpp`: hourly step (24/day): topology rebuild every hour (determinism after load), demand curve, merit-order dispatch, DC flow per island, instant trips >150%, heating trips, auto-reclose 6 h, cascade loop.
- `grid_economy.cpp`: tariff (command SetGridTariff), sales, fuel purchase when stock empty (deliveries to power stations fill stock), maintenance, blackout penalties; booked as "Other" daily; ledger in overview.
- `grid_society.cpp`: opposition with causes (pylons, pollution, blackouts, price), refuses construction >= 60%, cost surcharge; growth factor; ratings; industry production drift; town window lines.
- `grid_weather.cpp`: wind/cloud random walk, seasons, storms faulting spans. Grid uses its own saved Randomizer (keeps upstream regression test unchanged).
- Tests: ctest 118/118; tools/test_determinism.sh PASS (same seed identical, resume from save identical).

#### Step 7 (done)
- Hourly: if an island had a fault (protection/heating/storm trip) or a load ramp >8%, `GridSimulateDynamics` runs (h=0.02 s, 15 s) with one machine per thermal plant (H=4 s), governors (gain MW/Hz, delay 0.1 s units, lag 0.5 s), renewables/batteries as constant injections.
- Unstable -> island collapse (served 0 this hour); nadir < -0.8 Hz -> UFLS 20%.
- Commands: SetGovernor (per substation), SetPhaseShift (installs PST, +-300 mrad). Structure window buttons. Stability overlay mode.
- Headless: tests/headless/dyn_good (0 collapses) vs dyn_bad (gtd_governor 400 20 -> collapses, reliability 73.5%).

#### Step 8 (done)
- YAPF-based planner (`grid_planner.cpp`, cloned from the river builder pattern), command BuildPowerRoute, console `gtd_plantest`.
- Opposition includes a "in sight of the town" buffer (2x town radius), so Accepted keeps away from towns: e.g. seed 4242 cheap 39k/opp 25, balanced 39k/opp 2, accepted 45k/opp 0. Test asserts accepted < cheap opposition (strict) and cheap <= accepted cost. PASS on 6 seeds.
- GUI: toolbar Planner tool -> click 2 substations -> window with three options, coloured previews in the viewport, build buttons.

#### Step 9 (done)
- `grid_scenario.cpp`: tutorial (5 goal steps via the Goal pool + news), weak region (one ~70 tile line, wind+battery, governors 300 MW/Hz / 1.2 s).
- Created with `gtd_scenario tutorial|weak` (tests/headless/mk_*), shipped in `scenario/*.sav`, copied to build/save by CMake.
- Tests: tests/headless/tutorial (autoplay completes 5/5 steps), weak (collapses continue) vs weak_fixed (gtd_governor 30 2 -> no further collapses, reliability 100%).

#### Final (all steps done)
- Branding, README, CREDITS; oil accepted by power stations; headless suite in ctest; stress test; soak.
- See REPORT.md for status, tests and open points; BLOCKERS.md for the GUI visual check.

#### Round 2 (2027-01-01): polish, installers, docs
- 5e843aa: shipped identity renamed to opengtd (binary/package/bundle). ctest 119/119.
- Parallel worktree agents: (A) installers + release CI, (B) manual, in-game help, tutorials, (C) end-to-end tests for unverified gaps (vehicle fuel, solar/battery, wind/storms, NewGRF old save, multiplayer), (D) depth-sorted wires, sprite polish, grid statistics window.
- After each merge: full ctest on main.

##### Checkpoint (round 2 paused by user request)
main (this branch) is unchanged by round-2 agents: builds, ctest 119/119 at 5e843aa.
Agent work is saved on branches (worktrees in .claude/worktrees/ still hold the files and their build dirs):
- `wip/installers` — 06f6a7e, committed by the agent as a finished step: OpenGFX/scenarios/docs in packages, DMG ad-hoc signing, NSIS/deb/rpm identity, .github/workflows/opengtd-release.yml, tools/package.sh, INSTALL.md. Agent was doing a final check of the DMG. Next: merge, run ctest, run tools/package.sh, test the installed .app from outside the tree.
- `wip/docs-tutorials` — WIP, unverified: docs/opengtd/MANUAL.md, help_gui "OpenGTD manual" button, new tutorial scenario work (grid_scenario.cpp, grid_sl.cpp/saveload.h new version), headless checks. Next: build, fix, run suite, finish tutorials 2 ("Stability and governors") and 3 ("Economy and public opinion"), README section.
- `wip/e2e-tests` — WIP, unverified: grid_test_console.cpp, tests/headless/fuel and renew (vehicle fuel delivery, solar/battery), object_sl_grid.h + src/tests/grid_object_convert.cpp (NewGRF old-save conversion unit test). Next: build, finish tests, multiplayer dedicated-server+client desync test.
- `wip/render-stats` — WIP, unverified: depth-sorted wires (viewport.cpp), grid statistics graph window (graph_gui), new saved history (grid_sl.cpp/saveload.h), gtd_centre console cmd. Next: build, fix, screenshots before/after, save/load round trip.
Conflicts expected on merge: src/lang/english.txt (separate marked blocks), src/saveload/saveload.h (docs-tutorials and render-stats both add a SaveLoadVersion after GridScenarios=374: give them consecutive numbers), grid_sl.cpp, grid_console.cpp, grid_sim.cpp.
Resume: for each branch `git merge wip/<name>` (installers first), build, `cd build && ctest -j8`, fix, commit; then update REPORT.md.

- `wip/grid-toolbar` — main-toolbar Power grid button, grid toolbar auto-opens at game start, fix for headless blit crash with 32bpp-anim blitter. Builds and verified by screenshot; ctest not yet run. Merge first next time.

##### Round 2 resumed (grid-only design)
- 7be775b on main: grid-only gameplay (DECISIONS 28), Power grid toolbar button, towns grow from reliable power (test: 76 vs 59 houses). ctest 119/119, headless suite all PASS.
- Five parallel worktree agents: installers, docs/tutorials, e2e tests (incl. multiplayer), rendering + statistics window, NEW: phase-angle probe tool/overlay + realistic economics (docs/opengtd/ECONOMICS.md).
- Integrator merges each branch into main, renumbers SaveLoadVersions (GridStatistics, GridPhaseEconomy, tutorials), runs full suite after each merge, then updates REPORT.md.
- 1c77f91 logo/icons; 377ccb8 installers merged (packaging prepared, not tested per user request). ctest 119/119.

### Round 3 (running in parallel)
- main fd59277: render-stats merged (GridStatistics = 376), ctest 119/119, headless 31/31.
- Agents (worktrees in .claude/worktrees): phase-economics (resumed), e2e-tests (resumed), NEW player-built plants (GridPlayerPlants), NEW line types + interconnectors (GridLineTypes), NEW demand by era + industry demand + CO2 + regulator (GridDemandCarbon).
- Integrator merges in this order: e2e-tests, phase-economics (price table), plants, line types, demand/carbon; renumbers SaveLoadVersions after 376 in merge order; unifies price tables; full suite after each merge.
- main cf0dcbe: line types + interconnectors and e2e tests (solar/battery/wind/storm, multiplayer hash check, old-save conversion unit test) merged; 121/121, 63 headless checks (agent run).
- Integration branch `integrate` (worktree .claude/worktrees/integrate): + Probe/phase + 1950 prices (done, 119/119, 43/43), plants and demand/carbon merges in progress by the integration agent, then merges main. When it reports: fast-forward main to integrate, full suite, push.
- Integration agent on `integrate`: merged player-built plants (GridPlayerPlants = 378; one price scale, fuel market for all plants, interconnector in the merit order, default max loan 2M), demand/carbon (GridDemandCarbon = 379; CO2 per plant technology, historic reference price) and main cf0dcbe (e2e tests; object type conversion for both shifts, renew and multiplayer tests start in 2015). Decisions 57-59, 66, e2e = 67. Full ctest and headless suite pass; ready to fast-forward main.
