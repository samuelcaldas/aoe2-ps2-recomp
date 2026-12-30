# Plan: GPU renderer for the Graphics Synthesizer

Implements [spec.md](spec.md). Code lives in the runtime fork, `third_party/PS2Recomp/ps2xRuntime`.

## Design

| Part | Files | Role |
| :--- | :--- | :--- |
| Command stream | `src/lib/gs/gs_gles_backend.cpp` | Guest side of `GSRasterBackend`: appends commands and marks vblanks. The GL thread takes everything up to the newest vblank, executes it and composes the display. |
| Renderer | `src/lib/gs/gs_gles_renderer.*`, `gs_gles_shaders.h` | Batches primitives with equal state; integer shaders with programmable blending. Blending reads the target through `EXT_shader_framebuffer_fetch_non_coherent`, else by sampling the target's own texture behind `NV_texture_barrier`, else from a copy. `PS2X_GS_GLES_FETCH=0` and `PS2X_GS_GLES_BARRIER=0` skip the first two. |
| Surface cache | `src/lib/gs/gs_gles_surfaces.*` | Textures over the 4 MiB VRAM image, versioned per 256-byte block. The newest contents of a block are in the image or in one texture; the rest is refreshed on demand. |
| Memory layout | `src/lib/gs/gs_vram_layout.*` | Block addressing and conversion of the GS pixel formats. |
| Switch context | `src/lib/ps2_switch_presenter.h` | Asks for desktop GL 4.3, because the console's Mesa 20.1 offers the texture barrier only there; falls back to GLES 3. `PS2X_SWITCH_GLES=1` forces GLES. |
| Host glue | `src/lib/gs_gles_host.h`, `ps2_runtime.cpp` | Backend selection, one step per host frame, rate report (`AOE2_LOG_FPS`). |
| Measuring | `gs_null_backend.h`, `gs_stream.*`, `tools/gs_replay` | EE-only ceiling, recording, replay and comparison tests. |

`GSCpuBackend` holds the VRAM image for transfers and CLUTs and draws what the shaders do not cover.

## Tasks

1. [x] Baseline PC build from `main` (it did not compile: a Switch-only helper was used on PC).
2. [x] Surface cache, renderer, stream and comparison tests against the CPU rasterizer.
3. [x] Null backend, recorder and replayer.
4. [x] PC runs: `null`, `cpu` and `gles` in menus and gameplay; replay comparison of recordings.
5. [x] Remove the costs task 4 found (see Results).
6. [x] Switch build and emulator check up to a running match.
7. [ ] Owner's hardware measurement.

## Results (PC, 2026-12-30)

Random Map match, 401 recorded guest vblanks (about 360 drawn frames), replayed on a Radeon RX 570. All sampled frames
are identical to the CPU rasterizer's, in the match and in the menus.

| Renderer | Time per vblank |
| :--- | ---: |
| CPU rasterizer, multithreaded | 21-26 ms |
| GPU, first working version | 7.8 ms |
| + unaligned uploads by block instead of by pixel | 3.1 ms |
| + no readbacks (scrolling copies, palettes, oversized texture areas) | 1.3 ms |

Costs outside the renderer that the same runs exposed:

- Every iteration of every guest loop advanced the IPU, GIF_STAT and four timers. They now catch up every 512 cycles.
- Every iteration was charged 32 cycles, which paced tight loops about ten times slower than a PS2. It is now 8.
- The `kcet.sound.*` replacements answered status 0 forever, so Start Game sat in a delay loop until it timed out.
  They are gone; the original driver answers from the emulated IOP.
- A loop interrupted by the scheduler resumed in an `entry_*` fragment that ends before the loop does, so every later
  iteration went through the dispatcher. The generator now resumes it in the function that contains it. Boot to the
  first menu fell from 37 s to about 7 s.
- Generated code is compiled at `-O1`, where each load and store called two helpers and tested five address ranges.
  RAM is now one compare and one access. DMA chains also reuse their buffers. The game thread went from 747 to 422
  million instructions per second in a match.

- The DMAC's memory FIFO was missing. The game starts the GIF channel before it fills the ring, so the channel sent
  what an earlier packet had left there and every packet went out one step late. The icon atlas shares its load buffer
  with the next picture, so it was sent after being replaced: panel, minimap and building icons were noise.

- The game builds its DMA packets in the scratchpad, and each of those stores took six calls and a mutex. The IOP
  scheduler followed a `std::map` over 100,000 times a second. Both are direct now.

Measured on PC with the software GL driver, 2026-12-30, Random Map against the computer, final code:

| Run | New guest frames per second | Longest stretch at 25 or more |
| --- | --- | --- |
| 86 s, training, selecting and scrolling without pause | 32.5 on average, 28.2 at worst | 86 s (all of it) |
| 9 min, up to minute 17 of the match, no input | 30.6 on average, 17.9 at worst | 341 s |

The software GPU shares the CPU with everything else, so any compilation on the host shows up as slow frames. There
were no readbacks and no CPU primitives.

| Game thread, million instructions per second | Before | Final |
| --- | ---: | ---: |
| Start of a match, nothing selected | 420 | 330 |
| Building selected | 550 | 465 |
| After 13-18 minutes against the computer | 610-730 | 415 |

The late-match rows come from different random maps. Large battles were not measured.

## Results (Switch build in Ryujinx, 2026-12-30)

Menus hold 50 new guest frames per second. A Random Map match loads and renders correctly, HUD icons included, with no
copies, readbacks or CPU primitives, and the guest keeps its 50 vblanks. New frames per second over 60 s, on average:

| Build | Nothing selected | Building selected |
| --- | ---: | ---: |
| Before the scratchpad and IOP changes | 19 | 14 |
| Final | 15 | 11 |

Each run had its own random map, so the difference between builds is not a trend, but the lighter game thread brought no
gain here either. With a building selected the emulated GL is the limit: 61 ms per presented frame for about 120 draws
and 70 texture uploads, against 10 ms or less on PC. With nothing selected it presents 42 times a second, more than the
game produces, which points to the translated game thread. The emulator runs the GPU in software, so none of this
predicts the console. **On a real Switch, handheld, the target of 25 is met at the start of a match, with and
without a building selected ([numbers](../../switch-hardware-performance.md)); large armies and docked mode are untested.**

At 465 million instructions per second the game thread needs roughly half of a Cortex-A57 core at 1020 MHz if it
sustains one instruction per cycle. That is an estimate from x86 counts; cache misses can change it, so the game also
asks for 1785 MHz (`AOE2_SWITCH_CPU_MHZ`), which the console granted.

## Texture updates on the Switch driver

The first run on a console (2026-12-30, [numbers](../../switch-hardware-performance.md)) held 50 new frames per second
with nothing selected and fell to 17 on average with a building selected. Mesa's nouveau driver allocates, maps and
frees a buffer for every `glTexSubImage2D` from client memory, about 0.25 ms each, and a selection doubles the number of
small images the game changes. A pixel buffer object does not avoid it: the driver only takes that path on GPUs with
memory of their own.

`gs_gles_stream.*` puts the texels into a ring allocated once and draws them into place through a buffer texture. It
needs GL 3.1 or ES 3.2 and falls back to `glTexSubImage2D`. `tex_updates` and `slow_updates` in the `[gs-gles]` line
count the updates and those that took the fallback. On the console, the same kind of scene went from 17 to 50 new
frames per second, with no slow updates.

## Not done

- The terrain is still composed by the game's own code on the CPU and uploaded as one indexed texture per frame.
  Units, buildings, trees, HUD and text are GPU draws. Only the terrain's display is GPU work, so the rule that the map
  be rasterized on the GPU is not met. The span blitter takes about 1% of the game thread when still and 4.5% while
  scrolling (some 2% of a Switch core), which is the most that moving it could save. `AOE2_MAP_GPU` cannot be connected
  as it is: in the `legacy` layout it captures nothing, because it reads the pointer to the row table as the table.
- `composePresentationFrame` is not called on this path.

## Measuring

- `tools/play_desktop.sh` runs the PC game on a private display and drives it by command.
- `PS2X_GS_RECORD=<file>` with `PS2X_GS_RECORD_SKIP` / `PS2X_GS_RECORD_COUNT` (vblanks) records the GS stream. Recordings
  hold game images: never commit them.
- `third_party/PS2Recomp/ps2xRuntime/tools/gs_replay`: `gs_gles_tests [seed]`, and
  `gs_replay <recording> --backend cpu|gles|both|states`.
- `AOE2_LOG_FPS=1` prints a `[gs-gles]` line each second. `flips` is guest frames; `host` is not game speed.
