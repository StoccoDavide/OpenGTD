# Blockers

## Old savegame with NewGRF objects (partly blocked)
A real OpenTTD 16.0 savegame that contains NewGRF objects cannot be produced here: no NewGRF
with objects exists on this machine (only the base sets `openttd.grf`/`orig_extra.grf` and
OpenGFX, none of which define objects), no NewGRF compiler is installed (`nmlc` and
`grfcodec` are not found), and upstream 16.0 has no console command to build an object (it would
need a game script besides a hand-made GRF). The two conversion steps (object types on the map
in afterload.cpp, NewGRF id mappings in the OBID chunk) were moved into
`src/saveload/object_sl_grid.h`, which both load paths call, and are unit tested in
`src/tests/grid_object_convert.cpp` with a synthetic 16.0 mapping table (types 0-4 unchanged,
5 -> 10, mappings moved and resolvable with GetID, new GRF objects get free slots). The plain
OpenTTD 16.0 save fixture still loads in the headless suite.

## Resolved: headless visual check
Earlier headless screenshot attempts appeared to "hang". Sampling the process showed a macOS
user-error dialog: the null driver parameters are comma separated (`null:ticks=60,blit`), not
colon separated. A copied binary outside `build/` also stopped on a dialog (missing language
files). With the `blit` option of the null driver (keeps the real blitter, renders off-screen)
and the null driver now draining its main-thread queue, console screenshots work headlessly:

    tools/headless_run.sh shot 30 1 <dir with game_start.scr: "screenshot giant world"> \
        -b 32bpp-simple -v null:ticks=30,blit -g scenario/opengtd_weak_region.sav

`docs/opengtd/weak_region_headless.png` is a crop of such a screenshot: pylons, wires and the
procedural wind turbines render. Interactive windows (toolbar, overview, structure, planner)
were still never clicked through by a human; their logic is covered by the console tests.
