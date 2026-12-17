# PC GPU UI coverage trace

Enable the trace with `AOE2_UI_COVERAGE_TRACE=1`. It is off by default and is available in PC Release builds as well as diagnostic builds. Each `[ui-coverage]` event has a shared sequence number, a guest submission interval, and the caller's return address. Interval zero is the period before the first observed submission. A `submit` event marks entry to the guest submission routine. Its sequence establishes ordering across hooks, including draws that occur after entry. On PC, a `present` event records the host frame number and extent after the frame draw is queued and immediately before the window completes its draw and swap. Its `submit` value identifies the most recent observed guest submission at that boundary. The trace mutex orders records and counter updates. The presenter reads the extent before taking that lock, so guest submissions can advance between frame selection, the extent read, and the trace write. Host frames can repeat an interval or skip intervening intervals. The counters describe an observation interval and the frame extent describes the presentation sampled by the callback. A `?` marks unavailable metadata or a host event with no guest return address.

| Events | Observed producer and fields |
| --- | --- |
| `viewport`, `memory-blit` | KCET viewport and guest memory blit. Source and target view IDs and backing bases, source format, pitch and palette object, flags and rectangle pointers. The memory blit also reports the color-key descriptor and key or fill value. |
| `upload`, `palette-pack` | KCET pixel transfer records source, GS base pointer, format, extent and offset. Palette packing records the input pointer, palette object, and slot before swizzle. Earlier logs label the palette object pointer `slot_arg`. |
| `indexed-quad`, `quad`, `fill`, `target-state` | Packet builders. The indexed-quad record decodes texture and CLUT base pointers and the texture format. Other builders record the raw arguments for correlation. The indexed-quad builder also accepts direct-color textures. |
| `font-transfer` | Candidate guest font-transfer entry. The caller and subsequent upload can be correlated by sequence. |
| `shape-load`, `shape-draw` | Shape loader and both known guest shape draw entry points. Draw records identify the source object and its data pointer, destination area and observed backing-buffer field, coordinates, SLP frame and flags. The loader correlates object identity with asset name and resource ID. |

The wrappers forward execution to the existing producers. They log metadata only, with no GL calls or pixel dumps. Hook installation records identify unavailable entry points. The trace counts calls at the selected seams. Multiple records can belong to a single visible draw. Direct DMA and unhooked producers can bypass these hooks entirely. The GS-backed screenshots support screen-level correlation only. Pixel attribution requires a link between producer records and the presented frame. No shape-specific palette or cursor attribution should be inferred from nearby events alone.

## Standard PC checkpoints

The standard Release run in `build/task-3-gameplay-run/` reached the main menu, the Single Player submenu and Random Map setup. The screenshot montage is `.playwright-mcp/pc/task-3-round1-prior.png`. The matching `driver.log` gives byte offsets into `run.log`. Counts are for complete trace records in each half-open byte interval. Each interval includes the transition from the preceding checkpoint.

| Checkpoint | Log byte interval | Submits | Viewport | Quad | Indexed quad | Fill | Memory blit | Non-CLUT upload | CLUT upload | Palette pack | Shape draw |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Early boot | 0–147046 | 41 | 88 | 78 | 151 | 10 | 2 | 60 | 8 | 8 | 21 |
| Select Player | 606272–909798 | 204 | 204 | 204 | 408 | 0 | 0 | 0 | 0 | 0 | 0 |
| On-screen keyboard | 909798–2205660 | 806 | 807 | 807 | 2,167 | 0 | 0 | 79 | 0 | 0 | 4 |
| Main menu | 2205660–3545174 | 763 | 802 | 798 | 2,273 | 4 | 0 | 204 | 5 | 5 | 82 |
| Single Player | 3545174–4118887 | 364 | 364 | 364 | 795 | 0 | 0 | 67 | 0 | 0 | 39 |
| Random Map setup | 4118887–4972321 | 405 | 442 | 439 | 1,337 | 3 | 0 | 496 | 5 | 5 | 292 |

The eight early boot CLUT uploads and the five uploads in each of the Main Menu and Random Map setup intervals were classified by matching the transfer destination and extent to the palette packer. Both early boot memory blits were fills and the selected blit hook recorded zero copies in these intervals. Settled Select Player frames repeatedly referenced one indexed texture and one direct-color surface. The keyboard interval contains 474 references to its indexed texture and one upload to it. The Main Menu transition contains 116 references to an indexed menu surface and 136 uploads to that surface. Single Player contains 67 references and 67 uploads to the same surface. These correlations identify recurring producer activity while the screens were visible. The packet trace cannot attribute individual pixels.

## Settled dialog and lobby observations

A separate PC Release run captured the Options dialog and the Game Settings dialog, then returned to the Random Map lobby. The lobby stayed visible after Start Game. The inspected captures are `.playwright-mcp/pc/task-3-round1-present-review.png` and `.playwright-mcp/pc/task-3-round1-start-review.png`. Counts below use complete trace records between captures of the same screen, from the end of the first screenshot to the start of the second. The offsets refer to `build/task-3-round1-present/run.log` and are recorded in its sibling `checkpoints` file.

| Visible screen | Log byte interval | Host presents | Guest submits | Viewports | Quads | Indexed-quad builder | Texture uploads | CLUT uploads | Fills | Memory blits |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Options | 2500839–2589011 | 60 | 50 | 50 | 50 | 124 | 24 | 0 | 0 | 0 |
| Game Settings | 5384118–5547640 | 120 | 100 | 100 | 100 | 200 | 0 | 0 | 0 | 0 |
| Random Map lobby after Start Game | 8691138–9402116 | 720 | 0 | 0 | 0 | 1,803 | 0 | 0 | 0 | 0 |

Options had 24 indexed texture uploads and 24 corresponding indexed quad calls, plus 50 references each to an indexed background and a direct-color surface. Game Settings had 100 indexed calls and 100 direct-color calls. The uploads that populated those surfaces occurred outside the settled interval. The lobby recorded 601 quad calls for each of three recurring texture references while the guest submission counter stayed fixed.

## Debug boot and profile checkpoints

The standard Debug run displayed Select Player and the New Player confirmation. The planned Single Player checkpoint still showed New Player, so it contributes no submenu count. The log is `build/desktop-validation/scenario-single-player-s3-review-live-observe.log`. The capture offsets and screenshot paths are in `build/s3-review-live-observe-driver.log`.

| Interval ending at the inspected capture | Log byte interval | Host presents | Guest submits | Quads | Indexed-quad builder | Texture uploads | CLUT uploads | Packet fills | Memory fills | Copies at the traced hook |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Select Player | 0–926620 | 179 | 498 | 536 | 1,157 | 82 | 8 | 10 | 2 | 0 |
| Name confirmation | 3129353–3727481 | 80 | 369 | 369 | 747 | 0 | 0 | 0 | 0 | 0 |

An earlier Debug run reached Main Menu. Between its settled profile and Single Player checkpoints, both captures show Main Menu. The interval recorded 42 host presents, 192 submits, 192 quads and 390 indexed-quad builder calls, with zero fills, uploads and copies at the traced seams. The byte range is 3843308–4144524 in `build/desktop-validation/scenario-single-player-s3-verified-observe.log`. Capture paths are in `build/s3-verified-observe-driver.log`.

## Strict PC boot and menu attempt

With strict GPU presentation enabled, the Debug run logged missing GPU menus. All five inspected 640×448 captures, including the final menu checkpoint, had zero RGB intensity. The guest continued to submit draws while the strict path presented blank frames.

| Log byte interval | Host presents | Guest submits | Viewports | Quads | Indexed-quad builder | Texture uploads | CLUT uploads | Packet fills | Memory fills | Copies at the traced hook |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 0–762220 | 1,107 | 356 | 403 | 393 | 842 | 60 | 8 | 10 | 2 | 0 |

The log is `build/desktop-validation/scenario-main-menu-s3-review-strict.log`. The capture offsets are in `build/s3-review-strict-driver.log`. The counts describe guest activity during the attempt. They establish no visible GPU UI coverage.

## Debug review replay

A replay of the PC driver captured Select Player and the New Player confirmation with standard presentation. The replay stopped with the confirmation still visible, so its Main Menu and HUD checkpoints have no counts. With strict presentation, all 18 boot and menu captures had zero RGB intensity and the driver reported `GPU menus unavailable`. The menu timing in that run identifies an attempted checkpoint.

| Presentation and captured screen | Log byte interval | Host presents | Guest submits | Viewports | Quads | Indexed-quad builder | Texture uploads | CLUT uploads | Packet fills | Memory fills | Copies at the traced hook |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Standard boot loading | 28625–126657 | 31 | 3 | 42 | 38 | 132 | 43 | 5 | 4 | 0 | 0 |
| Standard Select Player | 314157–559243 | 28 | 147 | 148 | 148 | 325 | 16 | 0 | 0 | 0 | 0 |
| Standard New Player confirmation | 2827617–3126882 | 40 | 185 | 185 | 185 | 373 | 0 | 0 | 0 | 0 | 0 |
| Strict boot, black capture | 146520–372494 | 181 | 134 | 134 | 134 | 270 | 0 | 0 | 0 | 0 | 0 |
| Strict Main Menu attempt, black capture | 3952723–4365553 | 947 | 212 | 212 | 212 | 424 | 0 | 0 | 0 | 0 | 0 |

These runs used the Debug executable present before the review rebuild. The standard run log is `build/desktop-validation/scenario-random-map-start-s3-review1-observe-retry.log` and the strict log is `build/desktop-validation/scenario-main-menu-s3-review1-strict.log`. See `build-host/s3-observe-retry-counts.log` and `build-host/s3-strict-counts.log` for the screenshot paths and byte offsets. The counts show guest producer activity during the observed transitions.

## Review scenarios

The native-graphics Debug executable produced 18 non-black captures with standard presentation. The attempted Main Menu checkpoint still showed the New Player confirmation. All 18 strict captures had a maximum RGB channel value of zero, including the attempted Main Menu checkpoint. No HUD was visible. The case names below describe the actual captured screen.

| Presentation and screen | Log byte interval | Host presents | Guest submits | Viewports | Quads | Indexed-quad builder | Texture uploads | CLUT uploads | Packet fills | Memory fills | Copies at the traced hook |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Standard loading | 30017–130284 | 32 | 3 | 43 | 39 | 140 | 57 | 5 | 4 | 0 | 0 |
| Standard Select Player | 307265–558168 | 29 | 151 | 152 | 152 | 331 | 14 | 0 | 0 | 0 | 0 |
| Standard New Player confirmation | 3073207–3422850 | 38 | 216 | 216 | 216 | 437 | 0 | 0 | 0 | 0 | 0 |
| Strict boot, black | 137998–340841 | 180 | 114 | 115 | 115 | 252 | 14 | 0 | 0 | 0 | 0 |
| Strict menu attempt, black | 3293274–3852739 | 949 | 293 | 293 | 293 | 635 | 37 | 0 | 0 | 0 | 0 |

The paired `build/s3-worker-observe-driver.log` and `build/s3-worker-strict-driver.log` record capture paths and offsets in the corresponding scenario logs in `build/desktop-validation/`. The parser locates the trace marker anywhere on a line because unrelated diagnostics can write a prefix in the shared log. The measured CLUT writes match the palette packer and its 16×16 transfer destination. These measurements are counts of guest activity during each capture interval. The trace does not establish which producers wrote the visible pixels.

## PC replay with visible menus and dialogs

The standard Release replay reached Main Menu, Options, Single Player and the Random Map lobby. The Start Game attempt left the lobby on screen. The run log, screenshots and byte offsets are in `build/s3-review/live/`. Counts include complete trace records in the indicated half-open intervals. Transition rows end at the named visible screen. The settled Options interval starts after the first capture and ends before the second.

| Visible screen | Log byte interval | Host presents | Guest submits | Viewports | Quads | Indexed-quad builder | Texture uploads | CLUT uploads | Packet fills | Memory fills | Copies at the traced hook |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Select Player after boot | 0–523253 | 449 | 263 | 310 | 300 | 596 | 60 | 8 | 10 | 2 | 0 |
| New Player confirmation | 1061011–1223175 | 116 | 97 | 97 | 97 | 212 | 18 | 0 | 0 | 0 | 0 |
| Main Menu transition | 1223175–1769995 | 372 | 270 | 309 | 305 | 728 | 158 | 5 | 4 | 0 | 0 |
| Settled Options dialog | 2565474–2730536 | 120 | 101 | 101 | 101 | 202 | 0 | 0 | 0 | 0 | 0 |
| Single Player transition | 4634551–5019044 | 242 | 204 | 204 | 204 | 536 | 125 | 0 | 0 | 0 | 0 |
| Random Map lobby transition | 5019044–6242107 | 762 | 593 | 630 | 627 | 1,721 | 496 | 5 | 3 | 0 | 0 |
| Random Map lobby after Start Game | 7507622–7987991 | 487 | 0 | 0 | 0 | 1,218 | 0 | 0 | 0 | 0 | 0 |

The Options interval contained 101 references to an indexed texture and 101 references to a direct-color surface. The palette packer and matching transfer destination and extent distinguish the CLUT uploads from the texture uploads. The boot interval contained two fills at the memory-blit hook. The visible menu and dialog captures establish screen-level correlation with those producer calls. The source of the direct-color surface, unhooked copies and individual pixel ownership remain unresolved.

The retained native-graphics Debug executable reached Main Menu in standard mode. Its strict run produced five black captures with zero maximum RGB values. The latest checkpoint interval, 409144–681239, contained 394 host presents, 153 guest submits, 153 viewports, 153 quads and 308 indexed-quad builder calls. There were zero traced uploads, fills or copies in that interval. The log is `build/desktop-validation/scenario-main-menu-s3-review2-strict.log` and capture offsets are in `build/s3-review2-strict-driver.log`. The Release executable exited before opening a window when launched in strict mode. No GPU-only menu, dialog or HUD pixels were verified.

## Remaining coverage

| Visible content or producer | Measured coverage |
| --- | --- |
| Menu and dialog pixels | Observed in the standard GS-backed PC captures. The counts above cover calls at the selected guest hooks. Per-pixel attribution is unresolved. |
| HUD, minimap and pause | Unmeasured and blocked. Both archived Start Game attempts left the Random Map lobby visible. No gameplay or pause frame was verified. |
| Copies, direct DMA and direct-color surfaces | Zero copies at the selected memory-blit hook in the sampled intervals. Copies and uploads outside the observed entry points, and the source of the recurring direct-color surfaces, remain unresolved. |
| Cursor and FMV | Cursor composition and the FMV presentation route remain unresolved. |

PC startup with `AOE2_MAP_GPU=1` and `AOE2_GPU_STRICT=1` now exits with an explicit missing-menu and missing-HUD error before the presentation loop. With both settings supplied in the environment, the check runs before window initialization. The black captures above predate this startup check. Visible GPU-only UI remains blocked on the menu and HUD producers. The [graphics intervention inventory](graphics-binary-intervention-map.md) and [desktop scenario guide](../validation-scenarios.md) describe the observation points and scenario steps.
