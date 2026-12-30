# Memory Card Subsystem Semantics and Observed Parity

This document records the current scaffolding and validation limits for KCET's memory card subsystem (`kt_mc_2`). The console has `memory_card=on` (read on 2026-12-30); the PC folder and the Switch package still have `memory_card=off`, with which the guest libmc calls reach the emulated IOP SIO2 service and its raw image at `mc0.ps2`. The alternative `memory_card=on` installs the project's native host-backed libmc overrides and stores files under `mc0/` and `mc1/`; it does not read or import a raw PS2 memory-card image. End-to-end save and load parity is not established. Preserve card data when changing backends.

## Unverified Model and Storage Scaffolding

- **Memory Models:**
  - `KtMcModel` (`mc/include/aoe2/mc/kt_mc_model.hpp`) operates purely over `aoe2::runtime::GuestAccess`.
  - Global `KtMcCard` descriptors (20 bytes each: `port`, `slot`, `type`, `free_clusters`, `flags`).
  - Global `KtMcFileInfo` (48 bytes: `name[32]`, `size`, `attr`, `date[8]`).
  - Tuple table lookup (`func_0012DEB8` / `TableLookup`) searches 2-word tuple tables `(key, value)` up to `count` elements.
  - Card limit validation (`func_0012E068` / `Init2`) validates `n_card <= KT_MC_CARD_MAX` (2); larger values invoke assertion.
  - Descriptor accessors (`func_0012E330`, `0x12E348`, `0x12E360`) return descriptor fields or defaults (1 for port, 0 for slot/type) when given NULL.
  - File entry field setters write attribute at `+0x18` and cluster count at `+0x1C`.

- **Host Storage Model:**
  - `McStorageModel` (`mc/include/aoe2/mc/mc_storage_model.hpp`) handles filesystem operations across host directories `game/SLES-50282/mc0/` and `mc1/` without IOP/SIF RPC calls.
  - Directory listing (`GetDir`), file reads (`ReadFile`), writes (`WriteFile`), and deletions (`DeleteFile`).

- **Switches and Game Overrides:**
  - `memory_card=off` in the PC game folder and Switch package `native_modules.ini` leaves libmc calls on the IOP path. PS2Recomp attaches the raw image at `<MemoryCardRoot>.ps2`; for this game the expected path is `mc0.ps2` beside the `mc0/` directory. `memory_card=on` instead installs 17 host-backed libmc overrides over the `mc0/` and `mc1/` directories, and ignores the raw image. Missing switches default to off. Neither backend's installation alone establishes in-game save/load correctness.
  - Overrides register via `PS2_REGISTER_GAME_OVERRIDE` in `kcet_mc_module.cpp`; changing the configuration requires restarting the game.

## The save module needs the file service

"Save > OK" loads an extra module from the disc by name through Sony's file library, which talks to the IOP
FILEIO service. The runtime does not serve it, and the library retries the connection forever, so the game
froze with both memory card settings available. `kcet_fileio_module.cpp` routes the five calls the game makes
(open, close, read, write, seek) to the runtime's virtual file system. `tests/test_native_fileio.py` checks the
routing. Saving in the running game still has to be verified with a build that contains this module.

With `memory_card=off` and a blank `mc0.ps2`, the game reports no memory card. A player also has to be saved
from Player > Save; creating one does not write anything.

## Observed Parity (2026-10-25)

A historical 30-second differential capture under `AOE2_INPUT_SYNTHETIC=1 AOE2_STATE_SNAPSHOT=1` compared runs configured with `memory_card=off` and `memory_card=on`. That capture predates the current libmc implementation and does not validate it.

The recorded 34 matching snapshots are mouse/keyboard observations. They establish
only input-state agreement during those runs; they do not establish storage or
module parity. No nonempty subsystem-specific packet/state comparison is recorded
here. The unchanged `stalled_in_loop` result does not identify or exclude the cause
of the boot stall. Historical host test counts describe unit coverage only.

## Installation coverage

`python3 -m unittest tests.test_native_mc_installer` compiles the installer with
runtime boundary doubles and checks that disabling it leaves functions untouched
and enabling it installs the expected entries. This does not verify save/load
behavior or parity with PS2Recomp.

## Switch path routing and emulator profile attempt — 2026-12-03

When `memory_card=on`, `NativeHostMemoryCard` previously kept its constructor's
relative `mc0`/`mc1` paths. The Switch runtime instead configures `IoPaths.mcRoot`
as `sdmc:/switch/aoe2/mc0`; the native hook now assigns port 0 to that path and
port 1 to its sibling `mc1`. This prevents the directory backend from silently
using a process-working-directory card.

An instrumented Ryujinx run confirmed `sceMcGetInfo` writes type 2, 8192 free
clusters, and formatted=1 through the translated call seam's `$t0` output pointer;
the stack slot at `$sp+16` contained unrelated data. `sceMcSync` reported GetInfo
result 1 and GetDir result 0. Despite those values, the visible Select Player
screen still showed `---KB`, no profile data was created under the configured
`mc0/`, and the scenario did not reach gameplay. Thus path routing is corrected,
but the guest's card-space display and profile-save flow remain unresolved.
Those initial instrumented runs predated the contract fix below and are archived
under `build/switch-validation/artifacts/`
(`native-mc-stack-abi-probe-20261203/` and
`native-mc-t0-click-ok-20261203/`).

## `sceMcGetInfo` result contract correction — 2026-12-03

The native backend's formatted-card `sceMcSync(GetInfo)` result was incorrectly
set to `1`, reusing the `formatted` output value. The matching PS2Recomp IOP stub
uses two separate values: `formatted_ptr=1` and operation result `0` for a
formatted card; an unformatted card reports `formatted_ptr=0`, zero free
clusters, and `kMcResultNoFormat` (`-2`). This mismatch left the guest's Select
Player display at `---KB` even though the output pointers looked valid.

The native backend and its C++ test now follow that contract. The focused
`aoe2_native_host_mc_tests` target passes checks for both card states. A new
Release Ryujinx run visibly changed the display to `8190KB`, opened the New
Player dialog, and reached the profile-name OSK. It entered `aa` before the
360-second validation window ended during slow OSK navigation; profile submit,
map start, and gameplay remain unverified. Artifacts are in
`build/switch-validation/artifacts/native-mc-getinfo-contract-fix-20261203/`.
