# Plan: GPU renderer for the Graphics Synthesizer

Implements [spec.md](spec.md). Code lives in the runtime fork, `third_party/PS2Recomp/ps2xRuntime`.

## Design

| Part | Files | Role |
| :--- | :--- | :--- |
| Command stream | `src/lib/gs/gs_gles_backend.cpp` | Guest side of `GSRasterBackend`: appends commands and marks vblanks. The GL thread takes everything up to the newest vblank, executes it and composes the display. |
| Renderer | `src/lib/gs/gs_gles_renderer.*`, `gs_gles_shaders.h` | Batches primitives with equal state; integer shaders with programmable blending from a copy of the destination. |
| Surface cache | `src/lib/gs/gs_gles_surfaces.*` | Textures over the 4 MiB VRAM image, versioned per 256-byte block. The newest contents of a block are in the image or in one texture; the rest is refreshed on demand. |
| Memory layout | `src/lib/gs/gs_vram_layout.*` | Block addressing and conversion of the GS pixel formats. |
| Host glue | `src/lib/gs_gles_host.h`, `ps2_runtime.cpp` | Backend selection, one step per host frame, rate report (`AOE2_LOG_FPS`). |
| Measuring | `gs_null_backend.h`, `gs_stream.*`, `tools/gs_replay` | EE-only ceiling, recording, replay and comparison tests. |

`GSCpuBackend` holds the VRAM image for transfers and CLUTs and draws what the shaders do not cover.

## Tasks

1. [x] Baseline PC build from `main` (it did not compile: a Switch-only helper was used on PC).
2. [x] Surface cache, renderer, stream and comparison tests against the CPU rasterizer.
3. [x] Null backend, recorder and replayer.
4. [ ] PC runs: `null`, `cpu` and `gles` in menus and gameplay; replay comparison of recordings.
5. [ ] Map picture: remove remaining CPU cost found by task 4.
6. [ ] Switch build, emulator check, staged NRO with `runtime.ini` switches.
7. [ ] Owner's hardware measurement.
