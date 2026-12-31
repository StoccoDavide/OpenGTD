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
