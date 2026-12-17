# Plan: replace the CPU GS path with a direct GS→deko3d backend (Switch)

## Context
Today every Switch frame goes: guest → `kt_gpu` GS register/blit dispatch → PS2Recomp CPU GS (`third_party/PS2Recomp/ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp`) → RGBA frame → `SwitchGlesPresenter` (GLES, not deko3d). The map/sprites are already software-rasterized into RDRAM; the GS only does UI quads, blits, CLUT/texture uploads, fonts and FMV. The CPU GS is slow on Switch's A57 cores and blocks HD presentation.

Chosen direction (user decision): **generic GS→GPU backend in the celosia-nx style, on deko3d directly**. celosia-nx (built on PS2Recomp) intercepts at GIF-packet level (`GS::processGIFPacketNow` → `vertexKick` → `GSRasterBackend::Submit`), keeps GS memory page/dirty tracking so render targets live on the GPU, does alpha-test/blend in shaders, and still scans GIF data for SIGNAL/FINISH/LABEL when skipping raster so game sync points fire. We adopt those techniques; the existing AoE2 seams (`0x25E640`, `0x21A960`, map view) stay as an optional later optimization, not the foundation.

## Coordination with Codex (do not interfere)
Codex is actively editing `game_hooks/src/kcet_gpu_module.cpp` (menu composer), `tools/drive_switch_scenario.py`, `docs/*`, `third_party_provenance.lock.json`. Rules for this work:
- Do all work in a worktree `.worktrees/gs-deko3d` (`git worktree add .worktrees/gs-deko3d -b gs-deko3d`); never edit the files above.
- New code lives in new files/dirs (`gs/` backend files in the PS2Recomp fork, `platform/switch/src/deko3d/`), selected by a build flag + env var, default OFF → existing GS/GLES path unchanged.
- Sync (`git fetch && rebase`) before each merge; merge `--no-ff` only after Codex's tree is clean for overlapping files.

## Phases
1. **Recon / interface (no behavior change)**
   - Read the fork's `gs_frontend.cpp`, `gs_cpu_backend.cpp`, `include/runtime/gs/*`; diff against upstream PS2Recomp (celosia's `gs_hw_backend.cpp`, `gs_async_backend.cpp`) to see whether a `GSRasterBackend` interface (`Submit`, `SubmitVuBatch`, `Sync`, `Present`) already exists; port it if not.
   - Instrument which GS features AoE2 actually uses (PRIM types, TEX0 PSM incl. PSMT8/PSMT4 + CLUT PSMCT16/32, ALPHA modes, TEST, SCISSOR, FBP/ZBP, TRXDIR local↔host/local↔local) via a counted trace run in Ryujinx/desktop. This bounds the shader/state matrix (expect sprites + indexed textures + simple alpha; no Z, no VU1 for most draws).
2. **Backend abstraction + headless test backend**
   - `GSRasterBackend` with CPU (existing), `Deko3dBackend`, and a recording backend for unit tests (`tests/cpp/gs_backend_tests.cpp`, registered in top-level `CMakeLists.txt`).
3. **deko3d presenter/device layer** (`platform/switch/src/deko3d/`): device, queue, swapchain 1280×720/1920×1080 with `appletHook` resize, command-buffer ring, memblock pools, descriptor sets, uam-compiled GLSL shaders (build step in Docker toolchain; no new ad-hoc deps — libnx/deko3d already pinned).
4. **Texture/CLUT path**: keep GS-memory shadow (page dirty/epoch flags like celosia `RenderTarget`); decode PSMT8/PSMT4 via CLUT in shader (palette texture) instead of CPU RGBA conversion; texture cache keyed by TBP/TBW/PSM/CLUT hash+epoch.
5. **Render targets + draw translation**: sprites/triangles → vertex queue batched by `DrawKey`; ALPHA→deko3d blend state with shader exact-blend fallback; ATEST in fragment shader; scissor; FBP target as GPU image with write-back only when the guest reads VRAM (TRXDIR host←local) — otherwise zero readbacks.
6. **Display + sync**: DISPFB/PMODE → present with integer/aspect scaling (640×448 internal, optional higher internal res with `docs/sot/hd-assets-strategy.md` viewport rules); GIF scanner for SIGNAL/FINISH/LABEL; EE/GS thread split with core affinity from existing `ThreadAffinity.h`.
7. **Acceptance**: pixel-diff vs CPU GS on captured scenarios (boot, menus, new-player dialog, random map, in-game HUD); then FPS comparison on Ryujinx and hardware (`docs/switch-hardware-performance.md`). Remove nothing until parity; CPU GS stays as fallback flag.

## Critical files
- Fork: `third_party/PS2Recomp/ps2xRuntime/src/lib/gs/*`, `.../ps2_runtime.cpp` (presenter hookup ~L2880/3121, `setNativeFrameProvider` L655) — commit in `samuelcaldas/PS2Recomp`, then `bootstrap_dependencies.py --record-current PS2Recomp`.
- `platform/switch/src/` (new `deko3d/`), `cmake/Aoe2Runtime.cmake`, `CMakeLists.txt` (new option `AOE2_SWITCH_DEKO3D_GS`, default OFF), `tools/docker_build.py` flag.
- Reuse: `renderer/src/map_view_compositor.cpp` (indexed-layer logic as reference), `gpu/src/kt_gpu_model.cpp` (GS packet model for tests), `docs/sot/gpu-semantics.md`.
- Docs: new `docs/plans/gs-deko3d-backend.md` (after merge), update `docs/plans/gs-independent-rendering.md` linking it.

## Risks / open items
- Upstream GS HW backend is OpenGL; deko3d backend must be written (celosia's `platform/switch/hybrid/` source was not readable — design from the API listed: `uploadMesh/uploadTexture/draw/endFrame`).
- FMV (IPU/MPEG) path unknown; may need separate YUV→RGB upload.
- Hardware validation limited (Ryujinx deko3d fidelity ≠ console).
- GPL: fork changes stay GPL.

## Verification
- `cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug && cmake --build build -v && ctest --test-dir build --output-on-failure -V` (new backend tests + existing `gpu_*`, `gles_renderer_tests`).
- `python3 -m unittest discover -s tests`.
- `python3 tools/docker_build.py --platform switch --build-type Debug --experimental-...` (new flag) then `python3 tools/validate_switch.py --mode native --scenario campaign-auto`; inspect actual frames/screenshots (no log-marker-only claims).
- A/B: same scenario with flag OFF vs ON, pixel diff + FPS (`AOE2_LOG_FPS`).
