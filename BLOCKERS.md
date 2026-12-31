# Blockers

## Visual verification of the GUI and the procedural drawing
The grid toolbar, the windows, the wire overlay, the procedural wind turbines / solar
farms / batteries and the planner preview compile and are exercised by code paths that
do not draw, but they were never seen on screen:
- Running the normal (Cocoa/SDL) video driver would open a window on the user's desktop,
  which an unattended session should not do.
- Headless screenshots: the null video driver forces the `null` blitter. Two attempts to
  keep a real blitter (first without, then with an off-screen buffer) made the game hang
  before executing any console script (no output, 0% CPU). The change was reverted.
Next step for a session with a display: `build/openttd -g scenario/opengtd_weak_region.sav`,
open Landscaping > Power grid construction, toggle the overlay, and check wire attach
heights (`GRID_WIRE_HEIGHT` in `src/grid/grid_gui.cpp`) against the pylon sprite.
