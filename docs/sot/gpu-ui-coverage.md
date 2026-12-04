# PC GPU UI coverage trace

Enable the trace with `AOE2_UI_COVERAGE_TRACE=1`. It is off by default and is available in PC Release builds as well as diagnostic builds. Each `[ui-coverage]` event has a shared sequence number, a guest submission interval, and the caller's return address. Interval zero is the period before the first observed submission. A `submit` event marks entry to the guest submission routine. Its sequence establishes ordering across hooks, including draws that occur after entry. Presentation and display completion have separate boundaries.

| Events | Observed producer and fields |
| --- | --- |
| `viewport`, `memory-blit` | KCET viewport and guest memory blit. Source and target view IDs and backing bases, source format, pitch and palette object, flags and rectangle pointers. |
| `upload`, `palette-pack` | KCET pixel transfer with source, GS base pointer, format, extent and offset. Palette packing records the input pointer and slot argument before swizzle. |
| `indexed-quad`, `quad`, `fill`, `target-state` | Packet builders. The indexed-quad record decodes texture and CLUT base pointers and the texture format. Other builders record the raw arguments for correlation. The indexed-quad builder also accepts direct-color textures. |
| `font-transfer` | Candidate guest font-transfer entry. The caller and subsequent upload can be correlated by sequence. |
| `shape-load`, `shape-draw` | Shape loader and both known guest shape draw entry points. Draw records identify the source object and its data pointer, destination area and observed backing-buffer field, coordinates, SLP frame and flags. The loader correlates object identity with asset name and resource ID. |

The wrappers forward execution to the existing producers. They log metadata only, with no GL calls or pixel dumps. Hook installation records identify unavailable entry points. The trace counts calls at the selected seams. Multiple records can belong to a single visible draw, and producers that submit DMA directly or enter through other paths can bypass these hooks. No shape-specific palette or cursor attribution should be inferred from nearby events alone.

## PC observations

The measurements below use the standard PC Release build and an earlier relinked PC trace build under `build/task-3-pc-recovery/`. Both observational runs used the existing GS-backed presentation. Trace logs are under `build/task-3-release-run/` and `build/desktop-validation/`. Xvfb captures are under `.playwright-mcp/pc/`. The strict run logged `GPU menus unavailable`, and its inspected screenshots were blank. Strict GPU acceptance remains unmet.

| Scenario | Inspected result | Measured guest calls |
| --- | --- | --- |
| Boot through the loading screen | “NOW LOADING…” at the `boot-12` checkpoint of the Random Map attempt | 2 font-transfer calls and 1 upload (format `0x13`, 256×256) through this checkpoint. |
| Memory-card / player selection | “Select Player” was visible at `card-ok`. Setup clicks produced no confirmed transition beyond player selection. | In the interval between `osk-enter` and `card-ok`, 512 submits, 512 viewport calls, 512 quads, 1,050 indexed-quad calls and 2,083 target-state calls. |
| New Player, on-screen keyboard and name confirmation | The standard Release captures show the name field, the on-screen keyboard and “Is the name Anonymous correct?” above player selection. | From the screenshot with the on-screen keyboard through name confirmation, 862 submits, 862 viewport calls, 862 quads, 1,817 indexed-quad calls, 3,448 target-state calls, 60 uploads and 4 shape draws. The player-selection backdrop remained active during this interval. |
| Main menu and Single Player | Attempted. The screenshot checkpoints still show player selection. | No screen-specific count. |
| Random Map, settings dialog, minimap and HUD | Attempted. Even the checkpoint named `map` still shows player selection. | No screen-specific count. The 927 submits between the loading and map checkpoints belong to an interval that ended on player selection. |
| Pause and resume | Gameplay prerequisite was unreached. | No screen-specific count. |
| Cursor | A pointer was visible at different positions on the player-selection captures. | Producer unresolved. The trace has no cursor-specific event. |
| FMV | Playback was unverified. The trace cannot classify uploads as FMV by source format or dimensions alone. | No verified FMV count. |

Full-run totals from the earlier relinked build include repeated draws while a screen remains open. The checkpoint names describe intended driver actions.

| Run | Submit | Viewport | Quad | Indexed quad | Fill | Memory blit | Upload | Palette pack | Target state | Font transfer | Shape load | Shape draw |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Main Menu attempt | 874 | 921 | 911 | 1,933 | 10 | 2 | 68 | 8 | 3,818 | 7 | 7 | 21 |
| Single Player attempt | 1,040 | 1,087 | 1,077 | 2,253 | 10 | 2 | 68 | 8 | 4,460 | 7 | 7 | 21 |
| Random Map attempt | 3,505 | 3,552 | 3,542 | 7,210 | 10 | 2 | 68 | 8 | 14,359 | 7 | 7 | 21 |
| Strict Main Menu attempt | 1,017 | 1,064 | 1,054 | 2,200 | 10 | 2 | 68 | 8 | 4,366 | 7 | 7 | 21 |

In each run, all 21 shape calls came from `0x25E640`. The shape loader identified 16 draws as `dc_memo.shp` (resource 56110) and 5 as `ps2_memo.slp` (56258). The alternate `0x25EB10` hook installed and recorded zero calls. Each run had 52 uploads of 640×448 and 5 of 528×297, all format `0x13`. The remaining 11 uploads covered other sizes. The four raw traces had contiguous sequence numbers and incremented the submission interval only on `submit`.

In the Random Map attempt, 3,532 draws through `0x21C990` used format `0x13`, texture base `0x1E00` and CLUT base `0x1F40`. Another 57 used texture base `0x28C0` and CLUT base `0x1F08`. The remaining 3,621 calls through that builder used direct-color format `0x02`. The dominant viewport path (3,524 calls) recorded a target backing field of zero, source backing field `0x80000` and one recurring source palette object. These are guest observations. The viewport field and the GS texture base use different representations.

## Remaining coverage

The guest submission intervals help correlate producers and state changes. Direct DMA, hardware or virtual cursor composition, and the FMV display route still need independent observation. See the [graphics intervention inventory](graphics-binary-intervention-map.md) and [desktop scenario guide](../validation-scenarios.md).
