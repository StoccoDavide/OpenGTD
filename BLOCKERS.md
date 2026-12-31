# Blockers

No open blockers.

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
