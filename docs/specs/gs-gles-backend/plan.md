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

Measured on PC with the software GL driver, 2026-12-30, at the start of a Random Map match (Dark Age, few units):

| Run | New guest frames per second | Longest stretch at 25 or more |
| --- | --- | --- |
| 71 s, selecting a building and scrolling, before the memory FIFO fix | 30.6 on average, 26.9 at worst | 71 s |
| 79 s, training a villager, selecting and scrolling, final code | 32.4 on average, 22.6 at worst | 56 s |

The slow second in the final run is one 200 ms GPU step; the software driver is the suspect, not confirmed. There were
no readbacks and no CPU primitives. The game thread runs 420 million instructions per second when idle, 550-580 million
with a building selected: 8-12% of one PC core. Late-game armies were not measured.

## Results (Switch build in Ryujinx, 2026-12-30)

Menus hold 50 new guest frames per second. A Random Map match loads and renders correctly with no copies and no CPU
primitives, at 19 new frames per second on average over 60 s with nothing
selected and 14 with a building selected, with the guest at its full 50 vblanks. That figure is not a prediction for the console: the emulator runs the GPU
in software and translates the game thread, which was its bottleneck. **No version of this has run on a Switch.**

At 580 million instructions per second the game thread needs roughly 60% of a Cortex-A57 core at 1020 MHz if it
sustains one instruction per cycle. Cache misses can change that, so the game also asks for 1785 MHz
(`AOE2_SWITCH_CPU_MHZ`).

## Not done

- The terrain is still composed by the game's own code on the CPU and uploaded as one indexed texture per frame.
  Units, buildings, trees, HUD and text are GPU draws. The span blitter takes under 1% of the game thread.
  Only its display is GPU work, so the rule that the map be rasterized on the GPU is not met.
- `composePresentationFrame` is not called on this path.

## Measuring

- `tools/play_desktop.sh` runs the PC game on a private display and drives it by command.
- `PS2X_GS_RECORD=<file>` with `PS2X_GS_RECORD_SKIP` / `PS2X_GS_RECORD_COUNT` (vblanks) records the GS stream. Recordings
  hold game images: never commit them.
- `third_party/PS2Recomp/ps2xRuntime/tools/gs_replay`: `gs_gles_tests [seed]`, and
  `gs_replay <recording> --backend cpu|gles|both|states`.
- `AOE2_LOG_FPS=1` prints a `[gs-gles]` line each second. `flips` is guest frames; `host` is not game speed.
