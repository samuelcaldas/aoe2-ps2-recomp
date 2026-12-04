# GPU rasterization for menus and gameplay

## Rendering requirement

GPU rasterization is required for menus, the gameplay map, and the HUD.
CPU rasterization and visual GS fallback fail acceptance for those flows.
A GPU upload or presentation of pixels already rasterized by the CPU does
not satisfy this requirement. Keep the CPU renderer as a separate reference
for comparison. Validate the GPU path on Linux PC before running Ryujinx.

## Acceptance order

1. **Linux PC first.** Wire GPU rasterization into the normal game build for
   menus and gameplay, including the map and HUD. Exercise boot, player
   selection and creation, the main menu, and a random-map match. Inspect
   rendered frames, verify transitions, and check logs for GPU draws and any
   CPU raster or visual GS fallback in the covered flows. Synthetic tests
   support this work, but the real game flows must pass on PC.
2. **Ryujinx second.** Start Switch emulator validation after the PC flows
   pass. Repeat the same navigation and gameplay checks on the Switch build.
3. **Physical Switch.** Measure whether gameplay sustains at least 25 new
   visible guest frames per second over 60 seconds. Check menu responsiveness
   on the console as well.

The stages below describe the map implementation. Menu GPU rasterization is
also required for acceptance. Automated navigation should wait for visible
state transitions with a bounded deadline and report transition latency.

## 0. Contradictions resolved

- **Post-draw procs at 0x38FF30.** Report 1 cites the decomp's "114 procs" and leaves span mutation open. Reports 2 and 3 read the binary: the table is 8x256 `sb`-only blitters, and draws never store to span nodes. Binary wins. Span lists are immutable during a pass. They change only in 0x25FA10/0x25FB10/0x25FBD0/0x25FD50/0x260440.
- **t3 bit0.** Report 3 says outline-only; report 2 says masked pass B, `(src&M[y&3])|O[y&3]`, with M/O written by 0x17DBD0 to 0x38FB10/20. I take report 2 (detailed disassembly), but S2 must confirm it with a runtime diff.
- **Outline.** Report 4 proposes stencil. Report 2 shows outline is a 1-or-n pixel fill using D_4E30F0/F4, gated by D_4E30F8 and span-clipped. No stencil is needed. Shadow is a destination-LUT read-modify-write.
- **Player colour.** The guest ORs (`src|P`, `v|P`); the host adds (map_draw_list.cpp:43). Switch to OR. Capture P from the low byte of gp-0x76EC; `player_base` is never set today.
- **Clipping.** Use CPU rect clipping of quads (report 4) plus an R8 per-region coverage mask for span lists (reports 2 and 3). Per-command scissor is dropped.
- **GL thread.** Report 4 says GL runs on the guest thread. Report 1 shows the context lives on the present thread. Guest hooks never call GL.
- **Capture limits.** The 32 MiB guest-RAM bound in capture/generation must become 64 MiB.
- **Overlays.** The GS-drawn overlay loss in TryCompose is pre-existing. It is fixed in S9, not treated as a regression.

## 1. Final architecture

1. **Guest thread, per map pass.**
   - Hook 0x31B6C0 and open a generation only if `a1&0xFF==0xA`.
   - Wrap 0x17E350 and keep a draw only if D_4E3074 row[0] equals the arena surface. HUD and minimap calls pass through.
   - Append a 48-byte `MapDrawCommand` to a preallocated array with no lock.
   - Command fields: a0 base, x, y, w, h, cmd/outline offsets, t3, stream bias (D_4E3084), entry size (D_4E3088), P (gp-0x76EC), region id, clip, and the shadow LUT pointer (*D_4E3098).
   - Snapshot each vspan region lazily, keyed by head pointer, with a version counter bumped by the five vspan mutators.
   - Then set `ctx->pc=ra`.
   - At 0x31B6C0 return, publish the generation to a latest-wins mailbox.
2. **Present thread.**
   - Take the mailbox, then decode SLP frames through a cache and pack them into the atlas.
   - Draw into the indexed FBO, run the palette resolve to an RGBA texture, and blend the UI texture over it.
   - Present before `eglSwapBuffers` via a new `PresentTexture`.
3. **Consistency.**
   - The guest arena surface goes stale in GPU mode.
   - Scratch globals are write-before-read, and nothing outside the 0x155E60-0x181E38 cluster reads D_4E3074/78/30C0.
   - RecordMapPanelSubmission/PublishSnapshot (the CPU copy) are bypassed.
   - The guest's GS upload of the map surface is suppressed and its rect kept at alpha 0.
   - Writers classified (binary audit): 0x17E350 is the only map-pixel writer. 0x17DDE0 (via 0x1ACC00, called only from the start-menu overlay) and 0x1ACA60 (minimap/tile UI on its own surface struct) never touch the arena; 0x1DB7F0, 0x2261C0, 0x1D1150, 0x184B60 and 0x261040 store no pixels. No whole-pass fallback is needed for them; `map_gpu_capture.cpp` logs a warning if 0x17DDE0 runs inside a map pass.

## 2. Stages

**S1. Instrumentation and capture fixes** (map_draw_capture.cpp, map_shadow_generation.cpp)
- Mode==0xA filter, RAM bound 64 MiB, capture every pass, remove per-draw locks and allocations, and add counters.
- Counters: commands, distinct images, clips, shadow/outline texels, and the 17DDE0 hit count.
- Test: a CPU unit test for the filter.
- Accept: real per-pass counts in the log.
- Verify first: the 0x31B6C0 call sites.

**S2. Reference semantic fixes** (map_draw_list.hpp/.cpp, slp_frame_decoder.cpp, tests/cpp)
- OR player colour and 1E skip, 0E no-op, 2E/3E reload.
- Outline colours and enable mask, plus the Shadow LUT in `RasterizeReference`.
- Edge-margin table t2 and mirror order.
- Test: golden vectors; compare with the shadow harness on a real capture.
- Verify against the binary: opcodes 8E/9E+, `src&P` overlap, t3 bit0 semantics. Correct caminho-real-de-desenho-pipeline.md:68-75.

**S3. Span-region mirror** (new renderer/.../span_region.hpp/.cpp, capture)
- Snapshot heads/nodes into per-region rows, with a version counter.
- `RasterizeReference` applies the mask. Mask pass B uses M/O words.
- Test: random region lists, 0/1/many runs.
- Verify first: how a region's base content is created (0x25FA10 zeroes it; find the full-span add), the roles of regions A/B/0x1B8, and a runtime dump of D_4E3078.

**S4. GLES batcher** (gles_map_renderer.cpp, gles_shape_atlas.cpp, gles_functions.*)
- Atlas pages (4096 max, LRU), a 6-vertex quad ring VBO, and CPU clipping.
- A mask texture, with mode and P as attributes.
- A split optional/mandatory function table, and shader info logs.
- Test: parity against `RasterizeReference` over at least 100 random lists, plus a 5000-command stress list. Cap `glDrawArrays` at 32.
- Accept: byte-exact for the Opaque/Player/Fill classes.

**S5. Shadow and outline on GPU** (gles_map_renderer.cpp)
- Copy the target to scratch before a shadow run, then a LUT remap shader. Outline is a fill.
- Test: golden vectors.
- Verify first: the 0x17DDD0 LUT source chain, and the decomp against the generated code.

**S6. Palette resolve and PresentTexture** (new gles_palette_resolve.cpp, ps2_switch_presenter.h)
- 256x1 palette texture, alpha `min(255,a*2)`, rounding checked against map_view_compositor.cpp.
- Test: CPU `ApplyPalette` comparison.

**S7. Image cache** (new slp_image_cache.cpp, guest hooks)
- Key (base, cmd, outline, w, h, bias, entry size).
- Invalidate on 0x25D6D0 loader, overlay load, and checksum sampling.
- Test: cache hit and miss, invalidation.

**S8. Handoff and pre-swap hook** (map_shadow_generation.cpp to a new map_gpu_pass.cpp, ps2_runtime.cpp)
- Latest-wins mailbox, render before swap, GLES ES3 request with ES2 fallback.
- Accept: no GL calls from guest threads.

**S9. UI composite and GS suppression** (map_view_compositor, kcet_gpu_module, map_view_session)
- UI texture alpha-blended over the GPU map, HUD bands as quads.
- Suppress the CPU compose, the snapshot copy, `captureHostUiFrame` Flush+Sync, and the native-branch re-upload loop. Add vsync pacing.
- Accept: overlays visible in real frames.

**S10. Enable skip** (map_draw_capture.cpp)
- `ctx->pc=ra` skip, plus the fallback logic.
- Run the shadow diff with the skip on, then check for stale-surface artifacts and measure fps (at least 25).
- Final stage; all prior stages stay behind flags.
- Implemented (`AOE2_MAP_GPU_SKIP_CPU=1`, requires `AOE2_MAP_GPU=1`; default OFF, with it off the original 0x17E350 always runs).
  - Skipped: only 0x17E350 calls made inside a mode-0xA pass (0x31B6C0 entry, `a1 == 0xA`) whose draw was captured (arena surface, decoded OK). The wrapper sets `ctx->pc = ra`. 0x17E350 saves/restores `$s0-$s2`, `$ra` and `$sp` itself and its `$v0` is a scratch leftover, so returning straight to `ra` leaves the caller's registers intact. UI calls (0x25E640, 0x25EB10) are outside a map pass and always run.
  - Per-pass decision (`SkipPassPolicy`): fixed at pass entry from the setting and `GpuFramePresentedRecently()`. The first passes, before any GPU frame was presented, run the CPU path normally. A draw that cannot be captured (foreign surface, decode failure, no layout) runs the original and invalidates the pass: its generation is dropped, never sealed, and `skip_fallback_passes` counts it.
  - Why safe: the readers of D_004E3074/78/30C0 and the scratch globals the loop writes are all inside the 0x155E60-0x181E38 cluster (see section 1, Consistency), so skipping the loop leaves nothing outside that depends on its side effects. The guest arena surface goes stale by design.
  - Counters in the periodic log: `skipped_draws`, `skip_fallback_passes`.
  - Open: the base content of the arena surface is not produced on the GPU side; only captured draws are composed.
  - **SKIP_CPU is UNSAFE/EXPERIMENTAL until an on-device frame check proves the base content is reproduced.** Only 0x17E350 draws reach the GPU target. Anything the guest paints outside that loop (terrain base, partial dirty-rect passes at 0x31B72C-0x31B8C4) is absent from the GPU frame once the span loop is skipped, and an unconditional per-pass clear would also erase areas a partial pass did not redraw. Do not treat the log markers as proof; inspect real frames.
  - Safety added with the final review: a freshly allocated or resized GPU target is cleared to index 0 (never uninitialised memory). `AOE2_MAP_GPU_CLEAR=1` (default OFF) additionally clears the target at the start of every Render; use it only to expose uncovered areas. The periodic `[map-gpu]` line reports `cover_box=l,t-r,b of WxH cover_rows=n/H` for the newest generation (union of draw clips vs surface, rows touched) so partial passes are visible on a device.
  - Skipping starts only after a clean previous capture (no new `foreign`, `decode_fail` or `stray_hline`). A pass with any new `foreign` or `decode_fail` is never sealed, skipping or not (`dropped_incomplete`).
  - Stale frames: if map passes keep running but no generation is sealed (30 passes, or any passes plus 500 ms), the presenter drops its GPU frame and the CPU path takes over.
  - Memory: the decoded-image cache is evicted after 600 unused map passes and capped at 8192 entries (`img_evicted`); region masks are built into a reused scratch buffer and compared by hash then memcmp.

## 3. Verify before coding, per stage

| Stage | Source to check |
|---|---|
| S1 | Generated MIPS call sites |
| S2 | Binary opcode handlers and t3 |
| S3 | The vspan builders and base content |
| S5 | The LUT chain |
| S9 | Which object draws overlays |
| S10 | Unclassified writers and dirty-rect semantics (0x31B72C-0x31B8C4) |

The decomp is used only for names. Where it disagrees with the binary, the binary wins.

## 4. Rollout flags (default OFF)

- `AOE2_MAP_GPU=1`, runtime.ini `[map_gpu] enabled`: GPU render (S4-S9) without skip.
- `AOE2_MAP_GPU_SKIP_CPU=1`: S10 skip (experimental, see the S10 safety notes).
- `AOE2_MAP_GPU_CLEAR=1`: clear the GPU target at the start of every render (diagnostic).
- `AOE2_MAP_GPU_SHADOW`: existing validation, kept as the oracle.
- `AOE2_MAP_GPU_COUNTERS`: S1 logging.

Fallback to the CPU path happens when any of these occurs:
- Initialization or a mandatory GL function fails.
- A pass hits an unclassified writer.
- An unsupported opcode appears.

The CPU path then runs the whole pass.

## 5. Files owned by other agents (Codex)

| File | Edit needed? | Minimal edit |
|---|---|---|
| game_hooks/src/kcet_gpu_module.cpp | Yes (S9) | Suppress the map upload and quad in native GPU mode |
| platform/switch | Possibly | ES3 EGL attributes |
| third_party/PS2Recomp runtime/presenter | Yes (S6, S8, S9) | Pre-swap hook and `PresentTexture`; drop the Flush+Sync per present |
| map_view_session / compositor | Yes (S9) | Bypass the CPU compose and snapshot when GPU is active |
| tools/drive_switch_scenario.py | No | None |
| tools/validate_switch.py | Optional | Env flag passthrough |
| docs/* | Yes | Fix caminho-real-de-desenho-pipeline.md:68-75; add the plan |

I will not touch these without coordination. Edits to them can land in separate commits.
