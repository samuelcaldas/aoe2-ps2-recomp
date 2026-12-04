# Task 2 · Strict GPU map on PC

## Changes

- A native-graphics PC build with `AOE2_MAP_GPU=1 AOE2_GPU_STRICT=1` attempts indexed GLES composition before any GS UI capture. It publishes only a valid GPU map texture or a black diagnostic frame for a map miss.
- Strict capture rejects unsupported decoded spans, missing shadow tables, horizontal lines and failed span capture. It invalidates the bad pass and older targets. The presenter rejects stale generations and retires the target when the panel closes.
- Counted `[gpu-strict] FAIL` lines record legacy frames, rejected draws, stale targets and map presentation misses. Legacy menu frames remain available for navigation and count against the run. GPU HUD and menu rasterization are still open.
- The PC scenario driver waits for the strict GPU map marker and fails the run for counted violations. The GLES test reads the output texture after switching from map plus HUD to map only.

## Files changed

- `game_hooks/src/map_gpu_capture.cpp`, `map_gpu_present.cpp`, `map_gpu_present.hpp`, `map_gpu_strict.hpp`
- `game_hooks/src/map_view_module.cpp`, `map_view_observation.cpp`, `map_view_observation_private.hpp`, `map_view_session.cpp`
- `renderer/src/gles_map_composer.cpp`
- `tests/cpp/gles_map_composer_tests.cpp`, `tests/test_drive_desktop_scenario.py`, `tools/drive_desktop_scenario.py`
- `docs/validation-scenarios.md`

## Commands and results

- `cmake -B build-t2 -G Ninja -DCMAKE_BUILD_TYPE=Debug && cmake --build build-t2 -v && ctest --test-dir build-t2 --output-on-failure -V` passed 62 of 62.
- `python3 -m unittest discover -s tests` ran 502 tests with six skips and one failure. The existing `test_native_mc_installer` harness cannot find `runtime/runtime_settings.h`. See `build/task2-strict-python.log`.
- `python3 -m unittest tests.test_drive_desktop_scenario -v` passed all eight tests.
- Desktop native-graphics `c++ -fsyntax-only` checks passed for capture, presentation, session, view module and observation using the PC Docker build flags with host paths.
- `git diff --check` passed.
- `python3 build/task2-strict-xwayland.py --smoke` used the previous task's synthetic texture test to verify the isolated Xwayland display uses AMD Radeon RX 570 (radeonsi) with GLES 3.2. This establishes the display backend only.

## Fix round 1

- **Critical, empty review range.** Task 2 is in commit `a4037b3a6f7f8a1eae2a9ca9745a0df55a7c31d1`, on top of `ba8c049`. The single commit includes the strict capture and presentation code, scenario checks, and tests. Switch's strict setting resolves to false.
- **Critical, GS UI and CPU fallback.** Strict map composition supplies only indexed GPU draws, the palette, and layout. Unsupported menu frames and invalid map frames use an opaque black texture cleared on the presentation thread. The strict provider cannot fall through to legacy presentation. An unexpected legacy compositor call records a failure and throws before the runtime can upload the frame. Menu and HUD rendering remain unavailable and count as strict failures, so full GPU acceptance remains open.
- **Critical, stale and unsupported draws.** Strict capture rejects incomplete span capture, unsupported SLP commands, missing shadow LUTs, uncaptured horizontal lines, and yielded passes. The rejected pass invalidates older generations. The presenter rejects stale or failed targets and clears its readiness signal when a map is retired. Counted failures reach the scenario result even if it stops before the map checkpoint.
- **Important, revision-matched verification.** The host GPU readback test checks cached HUD, map-only output, and the GPU-cleared frame. Desktop and Switch toolchain syntax checks passed for the changed C++ translation units. A game screenshot and end-to-end GPU acceptance are pending.

### Commands and results

- `cmake -B build-t2 -G Ninja -DCMAKE_BUILD_TYPE=Debug && cmake --build build-t2 -v && ctest --test-dir build-t2 --output-on-failure -V` passed 62/62, including GLES map composition. Log at `build/task-2-host-build.log`.
- `python3 -m unittest discover -s tests` ran 502 tests with 6 skips and 1 existing failure. The standalone MC installer harness lacks a stub for `runtime/runtime_settings.h`. `python3 -m unittest tests.test_drive_desktop_scenario -v` passed all 8. Full log at `build/task-2-python-build.log`.
- `python3 build/task-2-syntax.py desktop` and `python3 build/task-2-syntax.py switch` passed. The helper uses the corresponding Docker toolchain and cached CMake flags with `-fsyntax-only` and a read-only worktree mount. Logs at `build/task-2-pc-syntax.log` and `build/task-2-switch-syntax.log`.
- `python3 tools/docker_build.py --platform pc --build-type Debug --jobs 8 --experimental-native-graphics` exited 2 because `aoe2-build-desktop` was already linking. Its two linker processes were waiting on I/O during checks. `AOE2_MAP_GPU=1 AOE2_GPU_STRICT=1 python3 tools/drive_desktop_scenario.py random-map-start --label task-2-fix-round-1 --binary build/docker-desktop/aoe2_game --game-root build/task2-strict-game --card-root build/task-2-fix-round-1-card --keep-card` exited 1 with permission denied on the zero-byte, non-executable game output. Logs at `build/task-2-pc-build.log` and `build/task-2-pc-scenario.log`.
- `flock /tmp/aoe2-build.lock python3 tools/docker_build.py --platform switch --build-type Debug --jobs 8 --experimental-native-graphics > build/task-2-switch-build.log 2>&1` waited over two minutes for the lock held by the existing PC build. Only this round's waiting process was terminated. No Switch build result was produced.
- `git diff HEAD^ HEAD --check` passed. The three pre-existing protected-file edits are outside the commit. This report is gitignored.

The existing PC link job and build lock must clear before the requested Docker builds can finish. A successful PC build supplies the executable for the in-game screenshot. No additional ISO or generated sources were missing from the attempted build preflight.

## Fix round 2

### Findings addressed

- **Incremental completeness and generation pairing.** Strict mode publishes palette, layout, surface address, sealed draw list, and an immutable guest reference together. The draw list must come from the latest completed pass for that surface, pitch, and height. Capture uses the guest viewport height before the first composed frame. The outer playfield hook can publish the initial submission at legacy PC dimensions after capture seals.
- **Capture coverage and target retirement.** The presentation thread compares GLES readback with the visible guest indices at each new submission. This detects visible differences left by a skipped generation, an incomplete redraw into a cleared target, or a writer outside span capture. A mismatch invalidates the target. The GPU renderer retains incremental state only across the same source and map lifecycle. A later complete redraw can recover. The guest blitters run to supply the validation reference in strict mode. Their pixels never enter the displayed texture.
- **Missing resources, stale targets, and threading.** The existing strict resource checks and rejection watermark remain in force. Guest hooks do no GL work. The readback and target retirement run on the presentation thread. Strict validation requires the existing opt-in PC flags. The new path is gated off on Switch and the ordinary PC build.
- **Critical findings still open.** GPU producers for menus and HUD are absent. Strict mode still counts these failures and prevents CPU or GS pixels from reaching presentation. The baseline PC executable ran the scenario, but the player-setup and loading screenshots inspected under `.playwright-mcp/pc/` were black. They do not establish in-game map rendering. A revision-matched strict PC executable, GPU menu and HUD producers, and a successful map checkpoint with a visibly rendered frame are still needed.

### Files changed

- `game_hooks/src/map_gpu_capture.cpp`, `map_gpu_present.cpp`, `map_gpu_strict.hpp`, `map_view_module.cpp`, `map_view_module_private.hpp`, and `map_view_observation.cpp`
- `renderer/include/aoe2/renderer/gles_map_renderer.hpp`, `renderer/src/gles_map_renderer.cpp`, and `tests/cpp/gles_map_renderer_tests.cpp`
- This report

### Commands and results

- `cmake -B build-t2 -G Ninja -DCMAKE_BUILD_TYPE=Debug && cmake --build build-t2 -v && ctest --test-dir build-t2 --output-on-failure -V` passed 62/62. The GLES regression checks visible equality, mismatched pixels, row padding, truncated data, and invalid dimensions. See `build/task-2-fix2-host.log`.
- Read-only Docker `-fsyntax-only` checks used the cached desktop native-graphics and Switch Debug toolchains for the changed game hooks and renderer. See `build/task-2-fix2-desktop-final-syntax.log` and `build/task-2-fix2-switch-final-syntax.log`.
- `flock /tmp/aoe2-build.lock python3 tools/docker_build.py --platform switch --build-type Debug --jobs 8 --experimental-native-graphics` and `flock /tmp/aoe2-build.lock python3 tools/docker_build.py --platform pc --jobs 8` queued behind a pre-existing PC Debug link and three other lock waiters. Both commands exited 143 while still waiting, with empty logs at `build/task-2-fix2-switch-build.log` and `build/task-2-fix2-pc-build.log`. A nonblocking lock check returned 75. Both Docker dry runs passed. The lock holder and earlier queued builds must finish before rerunning these checks.
- `AOE2_MAP_GPU=1 AOE2_GPU_STRICT=1 python3 tools/drive_desktop_scenario.py random-map-start --label task-2-fix2-baseline --binary build/docker-desktop/aoe2_game --game-root build/task-2-review-game --card-root build/task-2-fix2-card` exercised the earlier executable. The guest log reports legacy presentation attempts rejected by strict mode. The inspected screenshots were `pc-random-map-player-setup-20261204-022211.png` and `pc-random-map-loading-20261204-022419.png`. See `build/task-2-fix2-baseline.log` and `build/desktop-validation/scenario-random-map-start-task-2-fix2-baseline.log`. The PC Debug linker was still writing a zero-byte, non-executable output at the final check. Reproducing strict presentation requires a finished build with `--experimental-native-graphics`.
- `git diff --check` passed. No tracked Python files changed.
