# Spec: GPU renderer for the Graphics Synthesizer

Status: approved (2026-12-30: the owner delegated design and implementation of a definitive performance fix).
Plan: [plan.md](plan.md). Decision record: [ADR 0002](../../adr/0002-gs-gles-backend.md).

## Problem

The port reaches gameplay on Switch but is far too slow. The logs in
[switch-hardware-performance.md](../../switch-hardware-performance.md) show the software Graphics Synthesizer (GS)
rasterizer as the bottleneck: a few megapixels per second on the console's CPU, with command queues that take
seconds to drain. The GPU itself needs under 3 ms per frame.

## Requirements

1. Everything the game sends to the GS (menus, HUD, text, cursor, video, map picture) is rasterized by the GPU
   through one renderer, on PC and Switch.
2. The guest thread never waits for rasterization. It waits only when it is several frames ahead of the display, or
   when it reads GS memory back.
3. A presented frame is always the state at a guest vblank, never a half-drawn one, and the newest complete state is
   shown even when the guest produces faster than the host draws.
4. Output matches the CPU rasterizer: exact for sprites, integer texturing, blending, alpha and destination tests;
   within one filter step for bilinear sampling. Triangle edges follow GL's fill rule, so pixels on an edge shared by
   two triangles are drawn once.
5. Primitives the shaders do not cover are drawn by the CPU rasterizer on the same memory, counted and reported.
6. The renderer is selected at run time (`PS2X_GS_BACKEND` = `gles`, `cpu` or `null`), so one NRO can compare them on
   hardware.
7. A recording of the game's GS commands can be replayed and compared without the game.

## Acceptance criteria

- The comparison tests pass on a real GPU driver.
- Replaying recorded menu and gameplay streams: no frame differs from the CPU rasterizer in more than 1% of pixels.
- PC: menus and gameplay are visually correct with `gles`, no `cpu_prims` in steady state.
- Switch hardware: at least 25 new guest frames per second for 60 s of gameplay. Emulator runs do not count.

## Edge cases

Uploads over rendered areas; one memory area used with two formats; render target sampled as texture; local copies;
CLUTs written by draws; readback of drawn pixels; transfers split across packets; a stopped GL thread (applet
suspension, shutdown); a context without ES 3.

## Out of scope

Depth-tested 3D on the GPU (the game is 2D), upscaling, deko3d, changes to the recompiled EE code.
