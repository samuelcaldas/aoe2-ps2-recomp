# PC GPU UI coverage trace

Enable the trace with `AOE2_UI_COVERAGE_TRACE=1`. It is off by default and is available in PC Release builds as well as diagnostic builds. Each `[ui-coverage]` event has a shared sequence number, a guest submission interval, and the caller's return address. Interval zero is the period before the first observed submission. A `submit` event marks entry to the guest submission routine. Its sequence establishes ordering across hooks, including draws that occur after entry. On PC, a `present` event records the host frame number and extent after the frame draw is queued and immediately before the window completes its draw and swap. Its `submit` value identifies the most recent observed guest submission at that boundary. Host frames can repeat an interval or skip intervening intervals, and the value does not identify which guest submission produced the pixels. A `?` marks unavailable metadata or a host event with no guest return address.

| Events | Observed producer and fields |
| --- | --- |
| `viewport`, `memory-blit` | KCET viewport (`0x21A960`) and guest memory blit (`0x21B130`). Source and target view IDs and backing bases, source format, pitch and palette object, flags and rectangle pointers. The memory blit also reports the color-key descriptor and key or fill value. |
| `upload`, `palette-pack` | KCET pixel transfer (`0x21DF50`) records source, GS base pointer, format, extent and offset. Palette packing (`0x21B560`) records the input pointer, palette object, and slot before swizzle. Earlier logs label the palette object pointer `slot_arg`. |
| `indexed-quad`, `quad`, `fill`, `target-state` | Packet builders at `0x21C990`, `0x21CFB0`, `0x21D2C0` and `0x21E370`, respectively. The indexed-quad record decodes texture and CLUT base pointers and the texture format. Other builders record the raw arguments for correlation. The indexed-quad builder also accepts direct-color textures. |
| `font-transfer` | Candidate guest font-transfer entry at `0x224B90`. The caller and subsequent upload can be correlated by sequence. |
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

## Additional PC checkpoints

The standard Release run in `build/task-3-gameplay-run/` reached the main menu, the Single Player submenu and Random Map setup. The screenshot montage is `.playwright-mcp/pc/task-3-round1-prior.png`. The matching `driver.log` gives byte offsets into `run.log`. Counts are for complete trace records in each half-open byte interval. Each interval includes the transition from the preceding checkpoint.

| Checkpoint | Log byte interval | Submits | Viewport | Quad | Indexed quad | Fill | Memory blit | Non-CLUT upload | CLUT upload | Palette pack | Shape draw |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Early boot | 0–147046 | 41 | 88 | 78 | 151 | 10 | 2 | 60 | 8 | 8 | 21 |
| Select Player | 606272–909798 | 204 | 204 | 204 | 408 | 0 | 0 | 0 | 0 | 0 | 0 |
| On-screen keyboard | 909798–2205660 | 806 | 807 | 807 | 2,167 | 0 | 0 | 79 | 0 | 0 | 4 |
| Main menu | 2205660–3545174 | 763 | 802 | 798 | 2,273 | 4 | 0 | 204 | 5 | 5 | 82 |
| Single Player | 3545174–4118887 | 364 | 364 | 364 | 795 | 0 | 0 | 67 | 0 | 0 | 39 |
| Random Map setup | 4118887–4972321 | 405 | 442 | 439 | 1,337 | 3 | 0 | 496 | 5 | 5 | 292 |

CLUT uploads in this run are the format-`0x00`, 16×16 transfers to GS base `0x1F00` from the palette packer. Both early boot memory blits have a null source and the fill flag `0x400`. The observed intervals contain zero copy calls at this seam. Packet counts describe submissions and intermediate work. They do not isolate which calls contributed individual pixels.

The ordered trace gives these producer correlations for the same intervals.

| Checkpoint | Texture and CLUT references | Identified guest shapes |
| --- | --- | --- |
| Select Player | 204 format-`0x13` quads reference texture `0x1E00` and CLUT `0x1F40`. Another 204 calls to the same builder use direct-color format `0x02`. | No shape calls in this interval. |
| On-screen keyboard | 474 format-`0x14` quads reference texture `0x2D80` and CLUT `0x1F78`. One format-`0x14` upload (512×256) targets that texture during the interval. Another 78 format-`0x13` quads reference texture `0x28C0` and CLUT `0x1F08`. That texture receives 74 uploads at 352×256 and four at 640×448. | Four draws of `dlg_tim.shp` (resource 56100). |
| Main menu | 116 format-`0x13` quads reference texture `0x28C0` and CLUT `0x1F0C`. The same texture receives 136 format-`0x13` uploads at 640×448 during the transition. | 56 draws of `main1.shp` (56281) and 12 of `main2.slp` (56282). The other 14 shape calls include player and dialog assets. |
| Single Player | 67 format-`0x13` quads reference texture `0x28C0` and CLUT `0x1F0C`, with 67 uploads targeting that texture, 60 at 640×448. | 32 draws of `main1.shp` and seven of `main2.slp`. |
| Random Map setup | 434 format-`0x13` quads reference texture `0x28C0` and CLUT `0x1F08`. Another 62 use that same texture with CLUT `0x1F0C`. The texture receives 466 format-`0x13` uploads at 640×448 in the interval. | 234 draws of `scr3_1.shp` (56013) and 18 of `d_icon.shp.shp` (56015), plus 40 other shape calls. |

The later checkpoints labeled settings, map, pause and resume in that run still showed Random Map setup. No gameplay, minimap, HUD or pause coverage is attributed to those intervals.

## Settled dialog and lobby observations

A separate PC Release run captured the Options dialog and the Game Settings dialog, then returned to the Random Map lobby. The lobby stayed visible after Start Game. The inspected captures are `.playwright-mcp/pc/task-3-round1-present-review.png` and `.playwright-mcp/pc/task-3-round1-start-review.png`. Counts below use complete trace records between captures of the same screen, from the end of the first screenshot to the start of the second. The offsets refer to `build/task-3-round1-present/run.log` and are recorded in its sibling `checkpoints` file.

| Visible screen | Log byte interval | Host presents | Guest submits | Viewports | Quads | Indexed-quad builder | Texture uploads | CLUT uploads | Fills | Memory blits |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Options | 2500839–2589011 | 60 | 50 | 50 | 50 | 124 | 24 | 0 | 0 | 0 |
| Game Settings | 5384118–5547640 | 120 | 100 | 100 | 100 | 200 | 0 | 0 | 0 | 0 |
| Random Map lobby after Start Game | 8691138–9402116 | 720 | 0 | 0 | 0 | 1,803 | 0 | 0 | 0 | 0 |

- **Options.** All 24 uploads were format `0x13` at 640×448 to `0x28C0` from return address `0x25EFEC`. The corresponding 24 indexed-quad calls from `0x25F108` referenced that base and CLUT `0x1F08`. Another 50 calls referenced `0x1E00` and CLUT `0x1F40`. The remaining 50 used direct color.
- **Game Settings.** The indexed-quad builder recorded 100 format-`0x13` references to `0x1E00` and CLUT `0x1F40`, plus 100 direct-color calls split evenly between bases `0x0000` and `0x0A00`. The interval had no shape draws or uploads. The initial population of that dialog's surfaces lies outside the sampled interval.
- **Lobby after Start Game.** The builder recorded 601 calls for each of three references. One was indexed at `0x1E00` with CLUT `0x1F40`. The other two were direct-color at `0x1E80` and `0x0A00`. These calls continued with the submission counter unchanged. The screenshots still showed the lobby with Start Game highlighted.

The repeated texture references establish which packet builders ran while each dialog was visible. The trace leaves pixel-level attribution, copies outside `0x21B130`, and the source of the direct-color surfaces open.

## Remaining coverage

GPU-only acceptance is open until inspected PC frames show GPU-rasterized menus, map and HUD without CPU or GS visual fallback. The guest submission intervals help correlate producers and state changes. Direct DMA, hardware or virtual cursor composition, and the FMV display route still need independent observation. See the [graphics intervention inventory](graphics-binary-intervention-map.md) and [desktop scenario guide](../validation-scenarios.md).
