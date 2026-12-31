# Plan: map on the whole screen (widescreen)

Implements [spec.md](spec.md). Replaces the
[expanded viewport plan](../../plans/expanded-viewport-native-implementation.md).

## Design

Today's frame stays as it is in the centre, and a wide layer goes behind it.

1. The existing hooks (`game_hooks/src/map_view_*.cpp`) enlarge the game's map panel from 640×262 to 912×448. The size
   follows the screen's proportions, not its resolution.
2. The GLES renderer of the fork draws the map pass a second time into a layer that exists only on the host. In the
   game's frame the pass stays clipped to x 0–639, y 41–302, because the panels are redrawn only now and then.
3. The presenter shows the layer on the whole screen and today's frame centred on top.

The map pass is recognised from the GS state inside the command queue, never from a variable the GL thread reads. The
layer is latched together with the copy of the frame to the display.

Recorded matches show the pass in a fixed order: setup quad, indexed 640×262 surface, units and buildings uploaded one
by one, second 640×262 surface, closing quad. The earlier `native` mode captured one surface only, which may be why its
map was black; this is not proven yet.

A 912×448 upload with a buffer width of 1024 takes 56 of the 58 pages of the game's texture upload area. Nothing larger
fits, so `zoom=far` needs another path to the GPU.

## Tasks

1. Proof on PC, in this order. Stop and ask the owner if the first or second fails.
   1. `relocation` at 640×262 with the GLES renderer looks the same as today.
   2. The panel at 912×448: terrain, units and fog are right everywhere, arena canaries intact.
   3. Picking with the panel 136 pixels left of the frame. If the game rejects a negative origin, keep it at 0 and
      translate in the drawing and pointer hooks.

   Found while reading the code (2026-12-30), before any run:
   - `tools/docker_build.py` allows `--experimental-expanded-viewport` on the Switch only. Allow it on the desktop first.
     The switch changes only the sources of `aoe2_game`, not the generated library.
   - `relocation` always uses 640×262 (`Prepare` in `map_view_module.cpp`). Step 1.2 needs a size setting for it.
   - In `relocation` the frame compositor gets no `native` snapshot, so the GS frame is shown unchanged. That is what
     step 1.1 needs.
   - `HandleDrawListAddYHook` maps 448 lines onto the rows meant for 262, so units on neighbouring rows can swap their
     drawing order. Expect this in step 1.2; it is fixed in task 3 and is not a reason to stop.
   - The map width must be a multiple of 16. 912 is.
2. Fork: wide layer and presentation on PC and Switch, tests in `gs_gles_tests.cpp` first.
3. Port: mode `wide`, layout by proportions, draw-order table moved to the arena, pointer routing, cursor over the sides.
4. Console acceptance. If it is too slow, stop drawing what the panels hide first; then ask the owner about terrain on
   the GPU.
5. `zoom=far`, after 4.
