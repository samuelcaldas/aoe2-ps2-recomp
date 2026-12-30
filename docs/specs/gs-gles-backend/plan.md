# Plan: GPU renderer for the Graphics Synthesizer

Implements [spec.md](spec.md). Code lives in the runtime fork, `third_party/PS2Recomp/ps2xRuntime`.

## Design

| Part | Files | Role |
| :--- | :--- | :--- |
| Command stream | `src/lib/gs/gs_gles_backend.cpp` | Guest side of `GSRasterBackend`: appends commands and marks vblanks. The GL thread takes everything up to the newest vblank, executes it and composes the display. |
| Renderer | `src/lib/gs/gs_gles_renderer.*`, `gs_gles_shaders.h` | Batches primitives with equal state; integer shaders with programmable blending. The destination is read in place where the driver has `EXT_shader_framebuffer_fetch_non_coherent` (Switch Mesa ships the entry points), otherwise from a copy; `PS2X_GS_GLES_FETCH=0` forces the copy. |
| Surface cache | `src/lib/gs/gs_gles_surfaces.*` | Textures over the 4 MiB VRAM image, versioned per 256-byte block. The newest contents of a block are in the image or in one texture; the rest is refreshed on demand. |
| Memory layout | `src/lib/gs/gs_vram_layout.*` | Block addressing and conversion of the GS pixel formats. |
| Host glue | `src/lib/gs_gles_host.h`, `ps2_runtime.cpp` | Backend selection, one step per host frame, rate report (`AOE2_LOG_FPS`). |
| Measuring | `gs_null_backend.h`, `gs_stream.*`, `tools/gs_replay` | EE-only ceiling, recording, replay and comparison tests. |

`GSCpuBackend` holds the VRAM image for transfers and CLUTs and draws what the shaders do not cover.

## Tasks

1. [x] Baseline PC build from `main` (it did not compile: a Switch-only helper was used on PC).
2. [x] Surface cache, renderer, stream and comparison tests against the CPU rasterizer.
3. [x] Null backend, recorder and replayer.
4. [x] PC runs: `null`, `cpu` and `gles` in menus and gameplay; replay comparison of recordings.
5. [x] Remove the costs task 4 found (see Results).
6. [ ] Switch build, emulator check, staged NRO with `runtime.ini` switches.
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
  They are gone; the original driver answers from the emulated IOP and the match loads in under 25 s.

With rendering disabled the game thread uses about 15% of one PC core in a quiet match. Nothing here was measured on a
Switch yet.

## Measuring

- `tools/play_desktop.sh` runs the PC game on a private display and drives it by command.
- `PS2X_GS_RECORD=<file>` with `PS2X_GS_RECORD_SKIP` / `PS2X_GS_RECORD_COUNT` (vblanks) records the GS stream. Recordings
  hold game images: never commit them.
- `third_party/PS2Recomp/ps2xRuntime/tools/gs_replay`: `gs_gles_tests [seed]`, and
  `gs_replay <recording> --backend cpu|gles|both|states`.
- `AOE2_LOG_FPS=1` prints a `[gs-gles]` line each second. `flips` is guest frames; `host` is not game speed.
