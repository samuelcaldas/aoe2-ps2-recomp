# Repository Guidelines

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

`AGENTS.md` and `GEMINI.md` are symlinks to this file — edits here apply to all agents.

## Contributor Quick Reference

### Project structure

The C++20 host code is organized by subsystem: `core/`, `runtime/`, `input/`,
`renderer/`, device modules such as `pad/` and `gpu/`, and platform code under
`platform/`. Game-specific replacements live in `game_hooks/`. Python tooling
is in `tools/`; Python tests are in `tests/` and C++ tests in `tests/cpp/`.
Documentation is indexed by `docs/README.md`. Owned game files and generated
code are local, ignored artifacts; the provenance rules below govern them.

### Build and test

Run commands from the repository root. Regular game builds default to Release for performance; use Debug for assertion-based tests and diagnostics. Keep build and test output verbose:

```bash
python3 -m unittest discover -s tests
python3 -m unittest tests.test_validate_switch
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build -v
ctest --test-dir build --output-on-failure -V
python3 tools/docker_build.py --platform switch --build-type Debug
python3 tools/validate_switch.py --mode native --scenario campaign-auto
```

The first two commands run Python tests; CMake and CTest build and test the host
scaffolding. The final commands build and inspect Switch in Docker; the validator
uses the Debug NRO, so select `--build-type Debug` for that workflow. Runtime
diagnostics are opt-in; the `--diagnostics` flag is desktop-only.
Use `python3 tools/run_desktop_probe_build.py --jobs N` for the full desktop
recompilation probe. Record build and validation logs as described below.

### Style, tests, and reviews

Follow `.editorconfig`: four spaces by default, two for JSON/YAML, UTF-8 and LF.
No linter is configured. Match existing C++ namespaces and Python naming; name
Python test modules `test_*.py`. Add focused tests for behavior changes and run
the relevant test suite. Recent commits use Conventional Commit subjects, such
as `fix(switch): record navigation diagnostics`. Pull requests should explain
the behavior change, list validation and limitations, link relevant issues, and
include screenshots when evaluating visible output. Do not claim gameplay or
native rendering from a log marker alone; inspect the actual frames.

For the current Switch navigation and rendering limitations, see
[`docs/switch-manual-navigation-checkpoint.md`](docs/switch-manual-navigation-checkpoint.md).

## What this is & Project Philosophy

Bootstrap foundation for a native static-recompilation port of _Age of Empires II: The Age of Kings_, PS2 PAL (`SLES-50282`, `AOK.ELF`, SHA-1 `f478e19f2059d52899b691483ef5c7522e30e17c`). Primary target: Nintendo Switch homebrew. Bring-up proceeds through desktop Linux x86-64 and ARM64 validation. A Random Map match loads and renders on PC; on a handheld Switch the start of a match holds 50 new frames per second; long matches and large armies are not measured. The GS is drawn on the GPU by default (`PS2X_GS_BACKEND`, see `docs/specs/gs-gles-backend/`). The desktop initialization probe loads the ELF and resolves its entry point without calling `run()`; separate game-runtime runs have executed guest code. The ELF also loads code overlays from disc at runtime (see `docs/desktop-runtime-probe.md` §7.1). Preserve the guarded generation pipeline without adding game-specific stubs. Build the full desktop probe only with `python3 tools/run_desktop_probe_build.py --jobs N` (memory-capped systemd scope, C locale).

### 1. Why PS2 Recompilation instead of PC Decompilation?

- **Console-Native Architecture & Binary Structure**: The PS2 port was engineered by KCET (Konami Computer Entertainment Tokyo). The binary is a self-contained, statically-linked MIPS ELF (`AOK.ELF`) with a clean abstraction layer (the `kt_*` hardware libraries for graphics, sound, file I/O, memory card, and peripherals). Unlike the 1999 PC Win32 release—which is tightly bound to legacy DirectDraw, Win32 message loops, legacy GDI, DirectPlay, and x86 inline assembly—the PS2 codebase was already structured for a closed console runtime.
- **Console-Tailored UI & Input Schemes**: The PS2 version is the only classic edition of Age of Empires II with native gamepad navigation (DualShock 2 pad maps, radial/context menus, console shortcuts, and auto-targeting) while also retaining native USB keyboard and mouse support. For handheld devices like the Nintendo Switch, having an interface and gameplay loop already designed and balanced for controllers and fixed-resolution displays is infinitely superior to retrofitting a 1999 mouse-only Win32 desktop UI.

### 2. Recompilation & Decompilation Hand-in-Hand

- **Surgical Replacement of Architectural Bottlenecks**: Recompilation and decompilation are not mutually exclusive; they work together. PS2Recomp automatically translates the vast majority (~17,000 game logic functions) into C++ without human error or years of manual decompilation.
- **Native Host Subsystem Overrides**: Portions of the PS2 code constrained by hardware limitations (the 32 MB EE RAM boundary, KCET GS software rasterization blitters, low-level IOP/RPC calls, and CDVD streaming) are replaced surgically with native host implementations based directly on the matching decompilation (`samuelcaldas/age-of-empires-2-decomp`, local `../aoe`). Host-side C++ interceptors replace verified boundaries. For graphics, `kt_gpu` handles GS register setup and final framebuffer transfer; the high-level shape seam is `func_0025E640`, while map pixels use software rasterization and the native map-view path. See [`docs/sot/high-level-draw-seams.md`](docs/sot/high-level-draw-seams.md).

### 3. HD Assets Strategy & High-Resolution Presentation

- **Asset Provenance & Scaling Realities**: The 2013 "HD Edition" on PC used the exact same 1999 sprite assets (`~85×56` px units, `800×600` UI art, 1:1 SLP tiles). The PS2 version rendered a letterboxed 640×262 software playfield at $y=40$ within a 640×448 logical framebuffer (PAL stretched to 640×512).
- **Engine Viewport Expansion**: Achieving a crisp, native HD/1080p experience on modern displays (desktop and docked Switch) does **not** mean naive upscaling or replacing 1:1 sprites with distorted textures. Following the canonical strategy ([`docs/sot/hd-assets-strategy.md`](docs/sot/hd-assets-strategy.md)), the engine's internal map viewport is expanded (rendering more map area at 1:1 native scale), while HUD elements are anchored cleanly to display borders and UI screens use high-resolution assets or clean aspect-ratio preservation.

## Commands

```bash
# Python tests (stdlib unittest; run from repo root — tests import `core.*` / `tools.*` as packages)
python3 -m unittest discover -s tests
python3 -m unittest tests.test_diagnostic_classifier                       # one module
python3 -m unittest tests.test_diagnostic_classifier.TestDiagnosticClassifier.test_missing_host_dependency  # one test

# C++ host scaffolding (C++20, CMake >= 3.20, Ninja) - Enforce Debug builds with high output
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug && cmake --build build -v
ctest --test-dir build --output-on-failure -V        # tests: smoke_test, input_tests (verbose)
ctest --test-dir build -R input_tests --output-on-failure -V  # single test

# Dependencies / provenance
python3 tools/bootstrap_dependencies.py [--check]  # clone third_party/ at lockfile SHAs
python3 tools/import_owned_game.py --source /path/to/AOK.ELF
python3 tools/verify_owned_game.py
python3 tools/validate_ghidra_env.py               # needs GHIDRA_HOME
python3 tools/run_ps2recomp_pipeline.py            # Ghidra export + PS2Recomp codegen + manifest
python3 tools/verify_generation_manifest.py
python3 tools/verify_function_map.py               # reject map entries that span data (runs inside the pipeline)
python3 tools/install_ghidra_ee_extension.py       # pinned Emotion Engine (R5900) language; the pipeline requires it
python3 tools/extract_disc.py --iso /path/to/aoe2.iso  # stdlib extractor: CD root + disc_layout.json (real LBNs); docker_build.py runs it automatically
python3 tools/setup_game.py --platform pc|switch|android|all [--docker]  # extract + stage dist/<device>/ with aoe2.iso by default; --docker also builds
python3 tools/import_owned_disc.py --iso /path/to/aoe2.iso  # legacy 7z import (no layout manifest)
python3 tools/resolve_kcet_hooks.py                # KCET hook addresses from ../aoe decomp -> ignored game/SLES-50282/kcet_hooks.ini
python3 tools/docker_build.py --platform desktop|android|switch|pc [--jobs N] [--test] [--diagnostics]  # Release by default; Debug/diagnostics opt-in (docker-dev, default -j8)
python3 tools/docker_build.py --platform switch [--experimental-expanded-viewport] [--experimental-native-graphics]  # opt-in graphics variants; both OFF by default
tools/play_desktop.sh start|click X Y|key NAME|shot NAME|stop  # drive the PC game by hand on a private display; output in build/desktop-validation/play-*/
python3 tools/regenerate_code.py [--check]  # rerun PS2Recomp on the existing function maps (no Ghidra) after a generator change; copies only changed files
python3 tools/check_tls_alignment.py <elf>  # Switch link guard: libnx misplaces thread-locals aligned above 16 bytes
python3 tools/classify_diagnostics.py --log build.log [--out report.json]
```

No linter is configured. Style is set by `.editorconfig` (4-space indent, 2 for JSON/YAML, LF).

## Build and Diagnostics Policy

Regular game builds default to **Release** for performance, refinement, and polish. Desktop and Switch use separate build directories for each configuration; Android defaults to its Gradle release variant. Release disables assertions and runtime diagnostics and must not be treated as a substitute for assertion-based tests.

- Use explicit `--build-type Debug` for assertion-based tests or troubleshooting; desktop `--diagnostics` defaults to Debug and enables aggressive runtime traces. Android supports Debug and Release.
- Keep builds and tests verbose with `cmake --build -v` and `ctest --output-on-failure -V`; capture and classify logs when investigating failures.
- Enable trace variables such as `AOE2_CALL_TRACE_FIRST`, `AOE2_CALL_TRACE_MEM`, and `AOE2_SHAPE_TRACE` only when their diagnostic detail is needed; tracing may affect performance.
- The full desktop probe remains a memory-capped diagnostic build using `tools/run_desktop_probe_build.py`.

## Architecture

Pipeline: user-owned `AOK.ELF` → Ghidra headless (`MIPS:LE:64:64-32addr`) + PS2Recomp's `ExportPS2Functions.java` → `analysis/generated/function_map.csv` + `SLES-50282.toml` → `ps2_recomp` → `generated/SLES-50282/*.cpp` (~17k files, one per function) → host runtime/platform layers.

Layers (C++ namespaces `aoe2::<layer>`, headers under `<layer>/include/aoe2/<layer>/`, all compiled into the single static lib `aoe2_interfaces` in `CMakeLists.txt`):

- `core/` — single source of truth for target metadata. `core/target.py` (`SINGLE_TARGET`) is imported by every Python tool; `core/include/aoe2/core/target.hpp` mirrors it for C++. Keep both in sync. No host OS dependencies.
- `runtime/` — `GuestMemory` (64 MiB EE RAM) and the abstract `PlatformServices` (logging, clock).
- `platform/desktop/` — concrete `PlatformServices` + `ActionRecorderInputSink`; `src/main.cpp` is the `aoe2_smoke_test` ctest executable. `platform/switch/` and `platform/android/` contain target integration.
- `input/` — platform-neutral `ActionType`/`ActionEvent`/`InputSink`. The PS2 game supports a USB mouse; on Switch handheld it is replaced by the touchscreen: `TouchGestureTranslator` (+ `SurfaceMapping`, host → 640x448 guest logical pixels) turns touches into pointer actions, and `GuestMouseAdapter` folds them into the per-frame mouse state the recompiled game polls. Docked, a USB mouse and keyboard on the dock mirror the PS2 peripherals: `UsbMouseTranslator` (relative reports → the same pointer actions) and `GuestKeyboardAdapter` (USB HID boot-protocol reports); `SourcesFor(OperationMode)` picks the sources per mode. No USB/IOP/SIF emulation (see `docs/architecture.md` §6). Replacements hook the game's KCET hardware layer (`kt_mouse`, `kt_keybd`, `kt_gpu`, ...) via runtime function replacement, with guest addresses resolved into ignored files — see `docs/adr/0001-kcet-boundary-replacement.md`.
- `renderer/` — `IRenderer` + `NullRenderer` (headless). Design mandate: capture the software map and verified high-level UI draws, then compose through the existing presenter without GS visual processing. `IRenderer` is not currently the Switch presenter.
- `tools/` — Python 3 stdlib-only, fail-fast scripts; each resolves `REPO_ROOT` and inserts it into `sys.path` to import `core.target`.

## Documentation Chain & Canonical References

Every document in the repository links into a coherent chain leading back to this file (see [`docs/README.md`](docs/README.md) for the complete documentation index and visual hierarchy):

- **System Architecture**: [`docs/architecture.md`](docs/architecture.md) (subsystems, EE/VU/GS/IOP notes, and layer boundaries).
- **Verified Draw Seams**: [`docs/sot/high-level-draw-seams.md`](docs/sot/high-level-draw-seams.md) (map software rasterization, shape/UI calls, and the low-level `kt_gpu` presentation role).
- **Graphics Binary Intervention Map**: [`docs/sot/graphics-binary-intervention-map.md`](docs/sot/graphics-binary-intervention-map.md) (comprehensive inventory of guest addresses, viewport/blits, UI quads, fonts, and frame presentation boundary in `AOK.ELF`).
- **Real Rendering Pipeline**: [`docs/sot/caminho-real-de-desenho-pipeline.md`](docs/sot/caminho-real-de-desenho-pipeline.md) (end-to-end Genie Engine, RDRAM, DMA, GS, and interception analysis; Portuguese).
- **GPU Semantics & Host Integration**: [`docs/sot/gpu-semantics.md`](docs/sot/gpu-semantics.md) (contract, packet formats, GS registers, and native presenter integration).
- **Console Measurements & File Transfer**: [`docs/switch-hardware-performance.md`](docs/switch-hardware-performance.md) (results on a real Switch, log fields, and sending a build or reading logs over sphaira's FTP).
- **Nintendo Switch Target**: [`docs/switch-target-architecture.md`](docs/switch-target-architecture.md) (Horizon OS services, `appletHook` 720p/1080p scaling, `audren` audio, Title Takeover memory protection, and touch/Joy-Con input).
- **HD Asset Strategy & Viewport**: [`docs/sot/hd-assets-strategy.md`](docs/sot/hd-assets-strategy.md) (canonical SOT for HD 2013 assets, runtime playfield rasterization, and viewport expansion).
- **KCET Native Boundary**: [`docs/adr/0001-kcet-boundary-replacement.md`](docs/adr/0001-kcet-boundary-replacement.md) (ADR governing the runtime replacement of the game's hardware abstraction layer).
- **Prior Art, Reuse & Permissions**: [`docs/sot/prior-art-and-reuse.md`](docs/sot/prior-art-and-reuse.md) (provenance, clean-room rules, dependency licenses, and authorized decompilation reuse).
- **Recompilation Workflow**: [`docs/ghidra-ps2recomp-workflow.md`](docs/ghidra-ps2recomp-workflow.md) (Ghidra headless export, TOML configuration, and PS2Recomp codegen).
- **Desktop Probe & Overlays**: [`docs/desktop-runtime-probe.md`](docs/desktop-runtime-probe.md) (Linux host probe and dynamic code overlay milestones).
- **Experimental Graphics Plans**: [`docs/plans/gs-independent-rendering.md`](docs/plans/gs-independent-rendering.md) (GS-independent presentation) and [viewport plan](docs/plans/expanded-viewport-native-implementation.md); both are opt-in. See the [active Switch baseline](docs/plans/switch-functional-baseline.md).
- **Active Switch Baseline**: [`docs/plans/switch-functional-baseline.md`](docs/plans/switch-functional-baseline.md) (functional gameplay gates, standard GS path, experimental build flags, and Joy-Con/pointer requirements).

## Legal / provenance rules (enforced by tooling — do not weaken)

- Never commit game binaries, ISOs, Ghidra projects, function maps, or generated C++. `game/`, `analysis/{generated,ghidra,exploratory_fallback}/`, `generated/`, `third_party/`, `*.ELF/*.bin/*.iso` are gitignored; `verify_generation_manifest.py` checks every manifest artifact path with `git check-ignore`.
- Tracked metadata (`generation_manifest.json`, reports from `classify_diagnostics.py`) must contain only hashes/counts/versions — no disassembly, function names, hex addresses, or code snippets.
- The ELF is stripped and loads code and data in one RWX segment. `tools/ghidra/MarkDataRegions.java` runs before the exporter and makes return-free regions (> 64 KiB without `jr $ra`) non-executable; `tools/verify_function_map.py` must report zero violations before generation. Fix oversized or data-spanning entries in the Ghidra step, never by adding TOML skips. Generated C++ may be edited in place for local diagnosis and fixes when the user asks; such edits are local (gitignored) and are overwritten by the next regeneration, so the lasting fix belongs in the generator (`ps2xRecomp`) or the Ghidra step.
- The function map must come from Ghidra (`function_map_source: "ghidra_export"`). The PS2Recomp `ps2_analyzer` fallback is for local bring-up only; the manifest verifier rejects `fallback_analyzer`, and `run_ps2recomp_pipeline.py` stops if Ghidra is missing rather than substituting it.
- Clean-room: no code, headers, or symbols from unofficial disassembly projects. **Owner decompilation authorized:** the owner's matching AoE2 decompilation (`samuelcaldas/age-of-empires-2-decomp`, local `../aoe`) is the owner's own work and **may be copied directly into tracked files of this repository** (source, headers, names, addresses, and sidecar metadata), for any subsystem (KCET, mouse, keyboard, network, graphics, etc.). Its C/C++ may stand in for code that the pipeline generated from the binary (via host-side override hooks), be compiled for the host for debugging, or replace PS2-only code. Mark such files with their origin (decomp repo, commit). **Still never tracked:** game binaries, ISOs, Ghidra projects and exports, function maps, disassembly produced from the binary, and generated C++. Do not modify the decomp repository from here. Generated C++ is gitignored and may be edited locally for diagnosis or fixes; persistent fixes must be made in the generator or the Ghidra export, not only in the generated files. Rules in `docs/sot/prior-art-and-reuse.md` §4.
- Third-party deps are pinned in `third_party_provenance.lock.json` (PS2Recomp is GPL-3.0 — runtime code linking it inherits GPL obligations; libnx ISC; deko3d Zlib). Bump SHAs only via `bootstrap_dependencies.py`.
- **Game-Specific PS2Recomp Modifications & Forking Authorized:** The user explicitly requires a customized PS2Recomp runtime tailored for this game's exact compatibility (IOP handshakes, overlay dispatch, CDVD streaming, GS frame presentation, HUD hooks). Any enhancement, bugfix, or compatibility modification to `third_party/PS2Recomp` is welcome and encouraged. Modify and commit the source directly in the dedicated game-compatible fork (`samuelcaldas/PS2Recomp`); no patch series is used. Record a new fork pin with `python3 tools/bootstrap_dependencies.py --record-current PS2Recomp`, preserving other dependencies and truthful generation provenance. Changes to GPL code remain under the GPL.
- The PS2Recomp TOML stays minimal: no speculative `stubs`, `skip`, or instruction patches.
