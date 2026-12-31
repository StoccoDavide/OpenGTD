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
