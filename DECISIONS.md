# Decisions

Decisions taken without being able to ask; the simplest reasonable option
was chosen each time.

1. **Base version**: OpenTTD tag `16.0` (latest stable tag on 2026-12-31).
   Repository kept on branch `main`, upstream remote renamed `upstream` with
   push disabled.
2. **Graphics**: OpenGFX 7.1 is downloaded by `tools/fetch_opengfx.sh`, not
   committed (binary, separately licensed GPLv2 package).
3. **Grid structures are Objects**: pylons, substations, wind turbines, solar
   farms and batteries are new original object types. This reuses building,
   demolition, ownership, costs and saveload of objects. `NEW_OBJECT_OFFSET`
   moves from 5 to 10; old saves with NewGRF objects are converted on load
   (object types and the NewGRF id mapping are shifted). That conversion
   could not be tested: no save with NewGRF objects is available offline.
4. **Power lines are not tiles**: a line span is a pool item connecting two
   grid structures. Wires are drawn as a viewport overlay, like the link
   graph overlay. Spans do not block other construction (overhead lines).
5. **Route planner pathfinder**: AyStar was removed upstream in 15.0. Its
   successor in 16.0 is the YAPF A* core; `yapf_river_builder.cpp` uses it as
   a plain tile A*. The route planner clones that pattern (YAPF base + node
   list) instead of porting dead 14.1 code.
6. **Fixed point**: Q20 in `int64_t` for all simulation numbers. Multiplication
   and division are split so that they are exact and need no 128-bit types.
7. **Expenses**: the company finance table has a fixed number of expense
   rows in the savegame (`3 * 13`). Instead of changing that layout, grid
   money is booked as `ExpensesType::Other` and a separate per-company grid
   ledger (sales, fuel, maintenance, penalties) is kept and shown in the grid
   window.
8. **Time**: one grid step per in-game hour, 24 per economy day.
9. **Game-state determinism**: grid simulation runs inside the game loop and
   only uses the game RNG (`_random`); GUI code never changes grid state.
10. **Run directory**: local test runs use `run/` with `-c run/openttd.cfg` so
    the personal directory stays inside the project.
11. **Climates**: thermal generation uses the power station industry, which
    exists in temperate and sub-arctic. Power stations accept coal and also
    oil (added acceptance) so oil wells can supply fuel. Sub-tropic and toyland
    games only have wind, solar and batteries.
12. **Headless automation**: console scripts (`scripts/game_start.scr` in the
    personal dir) drive headless tests; grid console commands print through
    the `grid` debug category.
