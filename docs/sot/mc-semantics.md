# Memory Card Subsystem Semantics and Observed Parity

This document records the current scaffolding and validation limits for KCET's memory card subsystem (`kt_mc_2`). Saves are ordinary files in the host folders `mc0/` and `mc1/`: `memory_card=on` is the default, also without a `native_modules.ini`. `memory_card=off` sends the guest libmc calls to the emulated IOP SIO2 service and its raw image `mc0.ps2`; the game does not save that way today.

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
  - `memory_card=on` (the default) installs 17 host-backed libmc overrides over the `mc0/` and `mc1/` directories and ignores the raw image. `memory_card=off` leaves libmc calls on the IOP path; PS2Recomp attaches the raw image at `<MemoryCardRoot>.ps2`, here `mc0.ps2` beside the `mc0/` directory. All other switches default to off.
  - Overrides register via `PS2_REGISTER_GAME_OVERRIDE` in `kcet_mc_module.cpp`; changing the configuration requires restarting the game.

## Saving a player

A player is saved from Player > Save; creating one does not write anything. Five things are needed, and each one
stopped saving before 2026-12-30:

1. "Save > OK" loads an extra module from the disc by name through Sony's file library, which talks to the IOP
   FILEIO service. The runtime does not serve it and the library retries forever. `kcet_fileio_module.cpp` routes the
   five calls the game makes (open, close, read, write, seek) to the runtime's virtual file system
   (`tests/test_native_fileio.py`).
2. The save carries a date. The runtime's CDVD server reports the clock in Japan time and BCD, as the console's clock
   chip does; an all-zero date stops the game on an assertion in `libscf.c` (fork test "cdvdfsv reports the console
   clock in Japan time").
3. `sceMcGetDir` with a plain name returns that entry itself, not the folder's contents. Otherwise the game lists a
   good save as "Damaged file".
4. `sceMcOpen` with the create flag starts an empty file. Appending instead damages the save the second time
   (3 and 4: `tests/cpp/native_host_mc_tests.cpp`).
5. The memory card menu of a match is an overlay that writes over its own file header after loading. The runtime
   remembers the last overlay seen in a region instead of trusting the header on every call (fork test "an overlay stays
   callable after it overwrites its own header").

Verified on the PC on 2026-12-30: save a player, close the game, open it, load the player, save over it; the same with
a match in progress (Menu > memory card, and Single Player > Saved Game); a second player beside the first. File sizes
stay the same after saving over. A player is a folder `BESLES-50282age2_sNN`, a match `BESLES-50282age2_gNN`, with three
files each. Copying the `mc0/` folder is a backup. Not yet verified: the Switch and Android.
`AOE2_MC_TRACE=1` logs every call with its path.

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
