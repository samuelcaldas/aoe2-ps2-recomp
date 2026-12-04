# GPU rasterization PC-first tasks

Spec: `docs/plans/gpu-map-rasterization-implementation.md` and `.superpowers/sdd/gpu-map-completion-tasks/hud-menu-gpu-recon.md` (inventory with file:line evidence).

Requirement (user, 2026-12-04): menus, map and HUD must be rasterized on the GPU. Sending CPU-rasterized pixels to the GPU, or any CPU/GS visual fallback, fails validation. Validate first on the real Linux PC build, then Ryujinx, then Switch hardware (25 new visible frames/s in gameplay measured on hardware).

## Global Constraints

- Commit only on branch `map-gpu-raster`, Conventional Commit subjects, one commit per task, ending with `Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>`. No merge, push or PR.
- Never edit `third_party_provenance.lock.json`, `.agent-bus/**`, `tools/drive_switch_scenario.py`, `tools/validate_switch.py`, `tests/test_drive_switch_scenario.py`. Stage only your own files by explicit path.
- Never delete or move files you did not create. Workers never delegate.
- New behavior behind default-OFF runtime settings or build options; with them off behavior equals main. Guest hooks never call GL; GL runs on the presentation thread only.
- Binary wins over the decomp. Generated C++ is read-only here; PS2Recomp fork edits stay uncommitted in the fork unless a task says otherwise.
- Host verification: `cmake --build build-t2 -j8 && ctest --test-dir build-t2 --output-on-failure` stays green.
- Do not claim rendering from a log marker alone: inspect real frames (screenshots under `.playwright-mcp/`).

## Task 1: Desktop GPU presentation

Make the real Linux PC build (`python3 tools/docker_build.py --platform pc`) present a GPU texture produced by `map_gpu::ComposeNativeFrame`: allow the native-graphics options on PC in `tools/docker_build.py`, make `AOE2_HAS_GLES`/EGL available in `docker/desktop/Dockerfile` and `CMakeLists.txt`, remove the Switch-only guards in `game_hooks/src/map_view_session.cpp` and the native-frame/texture handoff in the fork's `ps2_runtime.cpp` (raylib window context must be the GL context used by the renderer, or share it). Evidence: a PC build that starts, plus a log line showing the GPU path composed a frame.

## Task 2: Strict map on PC

With `AOE2_MAP_GPU=1` on the PC build, run a map scenario and prove the map is composed on the GPU with no GS UI capture feeding it; fail loudly on stale or unsupported generations; screenshot the frame.

## Task 3: UI coverage trace on PC

Extend `kcet_gpu_module.cpp` and the shape trace with ordered observations (target, source, palette, frame boundaries) over boot, menus, dialogs, minimap, pause, cursor, FMV; write the coverage table to `docs/sot/`.

## Task 4: GPU UI/HUD renderer

Add UI capture alongside `map_gpu_capture.cpp` and a UI renderer alongside `gles_map_renderer.cpp`; replace CPU HUD composition and menu/dialog GS draws with ordered GPU fills, copies and quads.

## Task 5: Text, cursor, video

GPU glyph quads, cursor asset and hotspot, video-frame submission independent of GS.

## Task 6: Strict acceptance

Detect unmatched visual calls and any CPU/GS visual presentation; extend the desktop scenario driver; inspect frames over all scenarios.

## Task 7: Ryujinx then Switch hardware

Repeat the scenarios via `tools/validate_switch.py`; measure frames/s on hardware.
