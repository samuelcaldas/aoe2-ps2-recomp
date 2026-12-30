# Nintendo Switch Target Porting Blueprint: Post-Recompilation Architecture

## 1. Overview & Context

This document is the architectural blueprint for completing a functional, release-quality native Nintendo Switch homebrew port (`.nro`) once the original game code is statically recompiled.

While the primary recompilation pipeline (`Ghidra` + `PS2Recomp` / `ps2_recomp`) translates MIPS R5900 machine instructions and VU0 macro code into C++ functions running on ARM64 (`aarch64`), **a statically recompiled binary alone is not an executable game**. Translating instructions is only the first stage; console homebrew requires bridging Horizon OS system services, display pipelines, memory modes, and peripherals without the full desktop OS runtime environment.

This blueprint synthesizes lessons learned from prior art across major console recompilation projects on Switch:
- **`Zelda64Recomp` / `N64ModernRuntime`** (`ultramodern` & `librecomp`): Storage abstraction, multi-threading on Horizon OS, audio streaming.
- **`DK64Recomp-NX`**: Porting recompiled code via devkitPro's `switch-mesa` OpenGL ES pipeline, controller hot-plugging.
- **`SwitchWakerHD`**: Native Switch platform layer, touchscreen-to-pointer translation, title-mode memory management.
- **`RampageRE`**: PS2-to-Switch static recompilation runner, GLES presentation, and SDMC asset root resolution.

---

## 2. Gap Analysis: Current Codebase vs. Functional Switch Build

```mermaid
flowchart TD
    subgraph S1["1. Graphics & Presentation"]
        G1["Mesa GLES3 configured in Docker"] --> G2["Docked (1080p) vs Handheld (720p) dynamic scale"]
        G2 --> G3["60Hz nwindowSetSwapInterval / VSync"]
    end

    subgraph S2["2. Input & Peripherals"]
        I1["TouchGestureTranslator & SurfaceMapping"] --> I2["libnx hidScanInput & hidTouchScreenRead"]
        I2 --> I3["Joy-Con hotplug & controller support applet"]
        I3 --> I4["Docked USB Mouse & Keyboard (hidGetMouseState)"]
    end

    subgraph S3["3. Audio Subsystem"]
        A1["switch_compat.c stubs (muted)"] --> A2["SPU2 ADPCM streaming"]
        A2 --> A3["Native libnx audren or SDL_AudioStream"]
    end

    subgraph S4["4. Storage & Saves"]
        F1["Hardcoded game/ paths"] --> F2["fsdevMountSdmc() to sdmc:/switch/aoe2/"]
        F2 --> F3["Save memory card routing (mc0, mc1 to SD/save)"]
    end

    subgraph S5["5. Horizon OS Runtime"]
        O1["Default Applet Mode (~400MB)"] --> O2["Title Takeover Guard (>3GB full memory)"]
        O2 --> O3["Applet hook handler (sleep, home button, dock)"]
    end
```

---

## 3. Subsystem Breakdown & Implementation Requirements

### 3.1 Graphics & Display Pipeline

The target is GS-independent presentation for all screens. The current Switch provider is partial and can still obtain UI through GS; see the [canonical contract](sot/high-level-draw-seams.md#7-gs-independent-presentation-contract), [implementation gates](plans/gs-independent-rendering.md), and [current checkpoint](switch-manual-navigation-checkpoint.md). The platform guidance below describes intended integration and does not by itself establish a working renderer.
* **API & Backend**: OpenGL ES 3 via `switch-mesa` (nouveau nvc0 driver) initialized over devkitPro's `switch-sdl2` or EGL (`gladProcessSwitch`).
* **Docked vs. Handheld Mode**:
  - The Switch physical screen is 1280x720; docked mode outputs up to 1920x1080.
  - The platform layer must register an `appletHook` listener. When `AppletHookType_OnOperationMode` fires:
    - Query `appletGetOperationMode()` (`AppletOperationMode_Handheld` vs `AppletOperationMode_Console`).
    - Adjust display buffer dimensions, update `glViewport`, and recalculate the presentation matrix in `aoe2::input::PresentationTransform`.
* **Progressive field presentation**:
  - The GS CPU backend's bob presentation duplicates one interlaced field and alternates its source scanline by VSync. That makes the full image jump vertically on progressive displays. The game-compatible backend presents the complete framebuffer on Switch, desktop, and Android rather than alternating fields. This avoids whole-frame vertical oscillation, though it does not reconstruct missing PS2 field detail.
* **VSync & Triple Buffering**:
  - Call `eglSwapInterval(display, 1)` or `nwindowSetSwapInterval(win, 1)`. Uncapped or unthrottled swap leads to tearing and erratic delta-time calculations in AoE2's internal render loops.

### 3.2 Input & Controls
* **Touchscreen Handheld Mode**:
  - `libnx` provides `hidTouchScreenRead(&state, 1)`.
  - In handheld mode, `SampleHostMouse` sends libnx touch samples through `TouchGestureTranslator`; generated transitions enter `UsbMouseRpcModel` and the existing `kt_mouse` guest poll. Tap is left click, drag is left-button selection, and a 500 ms hold is right-button input. ZL does not change touch semantics.
  - For Ryujinx viewed from Chrome mobile, use `/mobile/` instead of `/vnc.html`. It supplies the same pointer gestures and a soft-keyboard text field with special-key controls.
* **Joy-Cons & Pro Controller**:
  - Map physical buttons to PS2 DualShock 2 buttons (`kt_libpad`):
    - Right stick: relative mouse motion, integrated over the poll interval with an 18% radial deadzone and a 50 ms maximum step. The guest cursor therefore stays where it was when the stick returns to center. Its centered DS2 axis report must remain zero so the game cannot snap the cursor back.
    - Touchscreen and docked mouse: absolute pointer positioning through the guest mouse hook. Idle samples release mouse buttons but must not repeatedly steer to a stale pointer coordinate, so stick motion can coexist with absolute input.
    - Left stick / D-Pad: preserve the existing PS2 pad mapping for game navigation and actions; D-Pad remains button input and is not converted to pointer motion.
    - A / B: Select / Cancel (Circle / Cross according to regional swap).
    - Plus / Minus: Start / Select.
    - L / R / ZL / ZR: Camera pan, unit cycle, or hotkey actions.
* **Docked USB Peripherals**:
  - When docked, the Nintendo Switch dock exposes standard USB 2.0/3.0 ports.
  - Enable `hidInitializeMouse()` and `hidInitializeKeyboard()`. The recompiled game can directly drive `kt_mouse` and `kt_keybd` via physical USB mice and keyboards without controller emulation.
* **Controller Applet**:
  - If controller disconnection occurs during gameplay, handle the event gracefully rather than hanging the main loop, querying `hidGetHandheldMode()` and invoking `hidShowControllerSupport()`.

### 3.3 Audio Architecture (Overcoming the `switch_compat.c` Stubs)
* **The Current Gap**: `platform/switch/src/switch_compat.c` stubs `InitAudioDevice()` and `IsAudioDeviceReady() -> false` because raylib's audio backend has no out-of-the-box Horizon driver.
* **The Required Solution**:
  - PS2 SPU2 ADPCM decoded streams need an audio sink.
  - Re-route audio samples through:
    1. **Option A (`libnx` native `audren`)**: High-performance audio renderer service built into Horizon OS, allocating an audio buffer pool and submitting wave packets via `audrenUpdateCommandList`.
    2. **Option B (`SDL2` Audio Driver)**: Compile `switch-sdl2` with audio support enabled, using `SDL_OpenAudioDevice` and `SDL_QueueAudio`.

### 3.4 Storage, Paths, and Save Data
* **Asset Location**:
  - On the Switch, applications cannot assume current working directory is the repository root.
  - Call `fsdevMountSdmc()` at initialization.
  - Resolve game files relative to `sdmc:/switch/aoe2/`. See the [SD inventory and install instructions](../README.md#build-and-install-on-a-nintendo-switch).
* **Memory Card & Persistent Saves**:
  - Emulate PS2 `mc0:` and `mc1:` as persistent directories on the SD card: `sdmc:/switch/aoe2/mc0/` and `sdmc:/switch/aoe2/mc1/`. The runtime creates both directories during startup and reports creation failures. The memory-card backend writes there directly; Switch user SaveData is not used.

### 3.5 Memory Mode: Title Takeover vs. Applet Mode (OOM Prevention)
* **The Problem**: Launching homebrew through the Album applet (*Applet Mode*) imposes an OS memory cap of approximately **400 MB**. Attempting to load 32 MB of EE RAM, guest code segments, dynamic overlays, GLES texture surfaces, and audio buffers under Applet Mode can trigger an immediate out-of-memory kernel panic (Error `2168-0002`).
* **The Requirement**:
  - The runtime must check `appletGetAppletType()` during startup:
    ```c
    AppletType at = appletGetAppletType();
    if (at != AppletType_Application && at != AppletType_SystemApplication) {
        // Warn user: Title Takeover required (hold R while launching a retail game)
    }
    ```
  - Running under *Title Takeover* grants access to the full ~3.5 GB of user RAM, ensuring stability.

### 3.6 Dynamic Overlay Recompilation (AoE2 PAL Specific)
* The PAL binary `SLES-50282` dynamically loads 8 code overlays (`.BIN`/`.IRX`) from the disc at run time with `filesz = 0` in the main ELF headers.
* Following the milestone established in `docs/desktop-runtime-probe.md` §7, each overlay must be recompiled through the same guarded pipeline and linked or dispatched dynamically in guest memory. The Switch runtime must dispatch these without assuming x86-64 function pointer widths or relying on game-specific stubs.

---

### 3.x Thread/core layout

Applications own cores 0-2 (core 3 is the system's). The runtime pins its threads (`ThreadAffinity.h` in the PS2Recomp fork) and logs `[aoe2-switch] <thread> core=N rc=0x..`:

| Thread | Default core | Override |
|---|---|---|
| Presentation / applet loop | 0 | `AOE2_PRESENT_CORE` |
| EE game thread | 1 (exclusive) | `AOE2_GAME_CORE` |
| GS queue (raster participant 0) | 2 | `AOE2_GS_CORE` |
| GS raster workers (`GSRaster<N>`) | 0 | `AOE2_RASTER_CORE` |

On Switch the raster participant count defaults to 2 (`PS2X_GS_THREADS` overrides). The EE itself cannot be split across cores.

### 3.y Runtime settings (`runtime.ini`)

The guest cannot read host environment variables (the NRO runs inside Ryujinx or on hardware), so runtime knobs on Switch come from `runtime.ini` on the SD card, next to the ELF, with the `map_view.ini` format (`KEY=VALUE`, `#` comments). The environment still wins when set, so desktop runs are unchanged. The file is loaded once at ELF setup; malformed or repeated lines abort startup and name the line in the log. Each knob logs `[aoe2-switch] setting KEY source=env|file|unset value=…` the first time it is read.

| Key | Effect | Default |
|---|---|---|
| `AOE2_LOG_FPS` | once-per-second `FPS host=… guest_vblank=… guest_flips=…` line (any value enables) | off |
| `AOE2_OVERLAY` | paint host presents/s, guest vblank/s, DISPFB flips/s in the upper-right corner (any value enables) | off |
| `AOE2_OVERLAY_LINES` | log lines shown under the FPS header, 0–24 | 0 |
| `PS2X_PERF_LOG` | periodic audio/perf report (any value enables) | off |
| `PS2X_GS_ASYNC` | `0` draws on the game thread instead of the GS thread | on |
| `PS2X_GS_STATS` | GS time breakdown every 5 s (any value enables) | off |
| `PS2X_GS_THREADS` | rasterizer participants, 1–16 | 2 on Switch |
| `PS2X_GS_QUEUE_CAPACITY` | diagnostic bound on pending asynchronous GS commands, 32–2048 | 2048 |
| `AOE2_GAME_CORE` / `AOE2_PRESENT_CORE` / `AOE2_GS_CORE` / `AOE2_RASTER_CORE` | core for the EE, presentation, GS queue and raster workers (0–2) | 1 / 0 / 2 / 0 |
| `AOE2_SWITCH_CPU_MHZ` | CPU clock held while the game runs, 1020–1785; 0 leaves the system's clock. Use 0 in emulators with a firmware installed: they abort on the clock service | 1785 |
| `PS2X_SWITCH_GLES` | 1 asks for OpenGL ES instead of desktop GL 4.3 | 0 |
| `PS2X_GS_GLES_STREAM` | 0 sends texture updates through `glTexSubImage2D`, which is slow on the Switch driver | 1 |
| `PS2X_GS_GLES_BARRIER` / `PS2X_GS_GLES_FETCH` | 0 stops blending from reading the target in place | 1 / 1 |

With `AOE2_LOG_FPS` enabled, `[present-timing]` reports average and peak milliseconds per presentation cycle for vblank wait, GS readback and frame preparation, overlay painting, GLES upload and swap, and applet processing. For a stall investigation, `PS2X_GS_STATS=1` adds raster-worker timing and `AOE2_THREAD_DUMP=1` records guest thread state.

Example `runtime.ini`:

```
# A/B the GS queue placement and log FPS
AOE2_LOG_FPS=1
AOE2_GS_CORE=2
```

`tools/validate_switch.py --runtime-setting KEY=VALUE` (repeatable) writes this file for a run; `tools/setup_game.py --platform switch --runtime-setting KEY=VALUE` stages it in `dist/switch/switch/aoe2/runtime.ini` (a stale file is removed when no setting is given).

#### On-screen overlay and log file

All runtime messages go through `LogSink` (`ps2xRuntime/include/runtime/log_sink.h`): it forwards to `svcOutputDebugString` (read only by emulators and debuggers), keeps the last 64 lines in a ring for the overlay and writes each launch to a new `sdmc:/switch/aoe2/logs/aoe2-<unix-time>-<suffix>.log` automatically. Each file has an 8 MiB data cap and is flushed on opening and periodically during presentation. Lines logged before the file opens are held (up to 256 KB) and written when it does. `Push` never blocks (it drops a line on contention), so the abort, terminate and signal handlers can flush the file without risking a deadlock. `OverlayPainter` composes an opaque box and 6×13 bitmap text (X11 misc-fixed, public domain, generated by `tools/gen_overlay_font.py`) into the RGBA frame before upload, at integer scale `max(1, width/960)`; the text refreshes once per second. With the overlay off the presentation path is unchanged.

## 4. Architectural Roadmap to Switch Release

1. **Phase 1: Headless Validation in CI (Complete)**
   - `docker/switch-emulator/Dockerfile` and `tools/validate_switch.py` with Ryujinx headless automated tests.
2. **Phase 2: Platform Layer Integration (`platform/switch`)**
   - Implement `fsdevMountSdmc()`, path resolver, and Title Takeover check.
   - Wire `libnx` `hidScanInput` and `hidTouchScreenRead` into `aoe2::input::InputSink`.
3. **Phase 3: Video Presentation & VSync**
   - Connect GLES3 context to Switch `nwindow` surface.
   - Listen for operation mode hooks (720p handheld $\leftrightarrow$ 1080p docked).
4. **Phase 4: Native Audio Driver**
   - Replace `switch_compat.c` audio stubs with `audren` or SDL audio queue.
5. **Phase 5: Overlay Dynamic Dispatch & Save Data**
   - Dispatch recompiled overlays in guest RAM.
   - Verify save/load cycles on SD storage.
