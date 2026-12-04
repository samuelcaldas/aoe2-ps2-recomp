# GPU map rasterization: remaining stages (S9, S10, S10b)

**Spec:** `docs/plans/gpu-map-rasterization-implementation.md` (stages, binary-verified facts, flags). Branch `map-gpu-raster`, worktree `.worktrees/map-gpu-raster`.

**Already done (do not redo):** capture hook `game_hooks/src/map_gpu_capture.cpp` (wraps 0x31B6C0 mode 0xA and 0x17E350, records MapDrawList, latest-wins mailbox, `map_gpu::Enabled()`), GPU renderer/composer (`renderer/src/gles_map_renderer.cpp`, `gles_map_composer.cpp`), presenter `gpuTexture` path, `game_hooks/src/map_gpu_present.cpp`, provider in `map_view_session.cpp`.

## Global Constraints

- Commit only on branch `map-gpu-raster`, Conventional Commit subjects, one commit per task. No merge, no push, no PR. Never edit `third_party_provenance.lock.json`, `.agent-bus/**`, `tools/drive_switch_scenario.py`, `tools/validate_switch.py`.
- Never delete or move files you did not create.
- Every new behavior is behind a default-OFF runtime setting read with `RuntimeSettings::Get("NAME")` (value `"1"` enables). With the setting off, behavior must be byte-identical to today.
- Guest hooks never call GL. GL runs only on the presentation thread (`map_gpu_present.cpp`).
- Fallback is mandatory: any failure or doubt returns to the original guest path. A guest pass cannot switch mid-way.
- Binary wins over the decomp: verify guest addresses/semantics in `generated/SLES-50282/*.cpp` before relying on them. 0x17E350 is the only map-pixel writer (audited); 0x17DDE0 is UI only.
- Host verification: `cmake --build build-t2 -j8 && ctest --test-dir build-t2 --output-on-failure` must stay 58/58. Switch-only code cannot be compiled on the host: use `flock /tmp/aoe2-build.lock python3 tools/docker_build.py --platform switch --build-type Debug --jobs 8 --experimental-native-graphics` (several minutes; run it in the background and read `build/*.log`), only if the task says so.
- Files owned by Codex (claims granted to claude for exactly these scopes): `game_hooks/src/kcet_gpu_module.cpp` (only: disable the guest's map-surface upload to the GS), `game_hooks/src/map_view_session.cpp`, `third_party/PS2Recomp/.../ps2_runtime.cpp`, `ps2_switch_presenter.h`, `presentation_frame.h`. Keep diffs minimal and additive there.

### Task 1: S9 - suppress the guest's GS upload of the map surface

**Setting:** `AOE2_MAP_GPU_SKIP_GS=1` (requires `AOE2_MAP_GPU=1`; ignored otherwise).

**Goal:** when the GPU path has presented a GPU frame recently, the guest must not upload the 8 bpp arena surface (and its CLUT) to the GS, so the async CPU GS stops rasterizing the map blit (the 640x512 PSMCT16 textured quads that dominate GS time in `build/console-logs/`). HUD/menu GS work and the per-present GS Flush+Sync used for the HUD (`CaptureUi`) stay.

**Do:**
1. Find the guest upload seam for the arena surface in `generated/SLES-50282/` (the summary names 0x21DF50 and 0x21B440; confirm callers, arguments, and that the surface address equals `D_004E3074[0]`). Record the evidence in the commit body (addresses only, no disassembly).
2. Add to `map_gpu_present.cpp`/`map_gpu_capture.cpp` a thread-safe `map_gpu::GpuFramePresentedRecently()` (true if `ComposeNativeFrame` succeeded within the last 3 frames; uses an atomic counter, no locks on the guest thread).
3. Wrap the upload function(s) in `game_hooks/src/kcet_gpu_module.cpp` (or a new `game_hooks/src/map_gpu_skip_gs.cpp` registered with `PS2_REGISTER_GAME_OVERRIDE` if cleaner) so that, when enabled and `GpuFramePresentedRecently()`, an upload whose source is the arena surface returns as the original would after a successful call (`ctx->pc = ra`, correct `v0`), and otherwise calls the original. Verify the return convention from the generated code.
4. Log a counter line `[map-gpu] skipped_gs_uploads=N` every 300 passes.

**Acceptance:** host ctest 58/58; Switch Debug build compiles (report log path); setting off = no behavior change (state how you verified: wrapper is only installed when enabled).

### Task 2: S10 - skip the CPU span loop for the map layer

**Setting:** `AOE2_MAP_GPU_SKIP_CPU=1` (requires `AOE2_MAP_GPU=1`).

**Goal:** inside a mode-0xA pass, once capture has succeeded for the call, do not run the original 0x17E350 (`ctx->pc = ra` after recording), so the CPU does not rasterize the map. Spec stage S10 and its fallback apply.

**Do:**
1. In `map_gpu_capture.cpp::SpanLoop`, when `AOE2_MAP_GPU_SKIP_CPU` is on, the pass is recording, `Record` returned true (change `Record` to return whether the draw was captured on the arena surface and decoded OK), and `GpuFramePresentedRecently()` (Task 1 provides it; if Task 1 is not merged yet, use the same atomic added here), skip the original. Every other case (foreign surface, decode failure, not recording, GPU unavailable) calls the original.
2. Deciding to skip is per pass: decide at 0x31B6C0 entry from `GpuFramePresentedRecently()` and a per-pass flag, so one pass never mixes skipped and unskipped draws; if a draw in a skipping pass fails to capture, mark the generation invalid (drop it, do not seal) and count `skip_fallback_passes`.
3. Counters in the periodic log: `skipped_draws`, `skip_fallback_passes`.
4. Document in `docs/plans/gpu-map-rasterization-implementation.md` (S10 section) what is skipped and why it is safe (the audited readers of D_004E3074/78/30C0 are all inside the 0x155E60-0x181E38 cluster).

**Acceptance:** host ctest 58/58; Switch Debug build compiles; setting off = original path always called.

### Task 3: S10b - palette-only map snapshot when the GPU frame is used

**Goal:** `ComposeNativeFrame` needs only the palette and layout from `map_view::CaptureNative`; the per-pixel work in `PublishSnapshot` (`game_hooks/src/map_view_observation.cpp`: 1.3 MB index copy, hashing, 256-bin histogram, per-color logging) is wasted. When `AOE2_MAP_GPU=1` and `map_gpu::Enabled()`, skip the index copy/histogram/log and publish a snapshot whose `indices` is empty but whose palette, layout, width, height and pitch are filled; make `map_view_session.cpp` accept an empty `indices` only on the GPU path (the CPU fallback must still get real indices: if `ComposeNativeFrame` returns nullopt, fall back to a full capture).

**Do:** minimal, additive changes; keep the existing code path unchanged when the setting is off. Add a focused host test if the logic can be unit-tested without the guest (e.g. extract the palette-normalisation block into a small function and test it).

**Acceptance:** host ctest 58/58 (plus any new test); Switch Debug build compiles; setting off = identical behavior.
