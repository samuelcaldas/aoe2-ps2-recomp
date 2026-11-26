# Switch threading: spread work across cores 0–2

## Context
On Switch only the EE game thread is pinned (core 1, `ps2_runtime.cpp` ~2830). The GS async thread (`GSCpuBackend::RunQueue`, `gs_cpu_backend.cpp:1549/1610`) and the raster workers (`RasterWorkers`, `gs_cpu_backend.cpp:760`, count = `hardware_concurrency()-2`, override `PS2X_GS_THREADS`) are plain `std::thread`s. Under libnx they probably start on the process default core (0) and compete with presentation. The goal is a fixed layout: core 0 = presentation/applet, core 1 = EE only, core 2 = GS queue and rasterization. The EE stays single-threaded (its semantics require it). No rebuild or tests in this step, per the user.

## Changes (all in `third_party/PS2Recomp/ps2xRuntime`)
1. **New `include/ThreadAffinity.h`** (next to `ThreadNaming.h`, same inline-header style):
   - `ThreadAffinity::PinCurrentThreadToCore(int core, std::string_view label)` — Switch: `svcSetThreadCoreMask(CUR_THREAD_HANDLE, core, 1u << core)` plus `svcOutputDebugString("[aoe2-switch] <label> core=N rc=0x..")`. Other platforms: no-op.
   - `ThreadAffinity::CoreFromEnv(const char *name, int fallback)` — clamps to 0..2 (Switch application cores).
2. **`ps2_runtime.cpp`**: replace the inline game-thread pin block with `PinCurrentThreadToCore(CoreFromEnv("AOE2_GAME_CORE", 1), "gameThread")`. Pin the presentation (main) thread to core 0 before the presentation loop (`AOE2_PRESENT_CORE`, default 0).
3. **`gs_cpu_backend.cpp`**:
   - `RunQueue()`: after `SetCurrentThreadName("GSThread")`, call `PinCurrentThreadToCore(CoreFromEnv("AOE2_GS_CORE", 2), "gsThread")`. GSThread is raster participant 0, so the bulk of rasterization lands on core 2.
   - `defaultRasterParticipants()`: on Switch (`__SWITCH__`), default to **2** participants (GS thread on core 2 plus one worker), still overridable by `PS2X_GS_THREADS`. Desktop logic is unchanged.
   - `RasterWorkers::loop(index)`: on Switch, pin worker `index` to core 0 by default (`AOE2_RASTER_CORE`). Core 0 is the only one with idle time between presents, and core 1 must stay exclusive to the EE. Name the workers `GSRaster<N>` via `ThreadNaming`.
4. Fork commit `perf(switch): pin GS queue and raster workers off the EE core`. Then re-pin in the main repo with `tools/bootstrap_dependencies.py --record-current PS2Recomp` and commit `chore(deps)`. Push only after the credential issue is fixed (the earlier push failed).
5. Docs: add a short "Thread/core layout" note with the env vars to `docs/switch-target-architecture.md`.

## Verification (later, by the user)
- Release Switch build. The log should show `gameThread core=1`, `presentThread core=0`, `gsThread core=2`, `gsRaster1 core=0`, all with `rc=0x0`.
- `AOE2_LOG_FPS`: compare guest_vblank/flips before and after. Also A/B `PS2X_GS_THREADS=1` against `2`, and `AOE2_RASTER_CORE` 0 against 2.
- Desktop: `ctest` for `ps2x_tests` Debug. Affinity is a no-op there, so behavior is unchanged.
