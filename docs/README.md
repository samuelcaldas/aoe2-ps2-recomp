# Documentation Architecture & Reference Index

Welcome to the `aoe2-ps2-recomp` documentation tree. This repository adheres to a strict documentation hierarchy where all documents link into a coherent chain leading directly to [`CLAUDE.md`](../CLAUDE.md) (and its symlinks `AGENTS.md` and `GEMINI.md`).

---

## 1. Top-Level Index & Document Hierarchy

```mermaid
flowchart TD
    ROOT["CLAUDE.md (Primary Operating Instructions & Invariants)"] --> ARCH["docs/architecture.md (System Architecture & Subsystems)"]
    ROOT --> SOT_PRIOR["docs/sot/prior-art-and-reuse.md (Provenance, Reuse & Permissions)"]
    ROOT --> SWITCH["docs/switch-target-architecture.md (Nintendo Switch Homebrew Blueprint)"]
    ROOT --> HD_STRAT["docs/sot/hd-assets-strategy.md (HD Assets, Viewport & Presentation SOT)"]
    ROOT --> WORKFLOW["docs/ghidra-ps2recomp-workflow.md (Ghidra & Recomp Pipeline)"]
    ROOT --> ADR["docs/adr/0001-kcet-boundary-replacement.md (KCET Native Boundary ADR)"]
    ROOT --> PROBE["docs/desktop-runtime-probe.md (Desktop Probe & Overlay Milestones)"]
    ROOT --> DRAW_SEAMS["docs/sot/high-level-draw-seams.md (Verified High-Level Draw Seams)"]
    ROOT --> DRAW_PIPELINE["docs/sot/caminho-real-de-desenho-pipeline.md (Real Game Rendering Pipeline)"]

    ARCH --> SOT_INDEX["docs/sot/ (Source of Truth Directory)"]
    SOT_INDEX --> SOT_SEMANTICS["docs/sot/*-semantics.md (Module Specifications)"]
    SOT_INDEX --> SOT_OVERLAY["docs/sot/overlay-recompilation.md (Overlay Dispatch Architecture)"]
    SOT_INDEX --> SOT_LAN["docs/sot/multiplayer-lan-architecture.md (i.LINK & LAN SOT)"]
    SOT_INDEX --> SOT_PLAY["docs/sot/play-emulator-sot.md (Hardware Reference Emulator SOT)"]

    ARCH --> ACTIVE_PLAN["docs/plans/gs-independent-rendering.md (GS-independent rendering handoff)"]
    ARCH --> SWITCH_PLAN["docs/plans/switch-functional-baseline.md (Switch functional baseline)"]
```

---

## 2. Directory Structure & Key Documents

### Core Architectural Documents (Directly Linked in `CLAUDE.md`)

1. **[`CLAUDE.md`](../CLAUDE.md)**: The root instructions, build commands, layer boundaries, and non-negotiable legal/provenance invariants.
2. **[`docs/architecture.md`](architecture.md)**: Deep architectural overview of the Emotion Engine (R5900, VU0/VU1, GS, IOP), layer isolation, and runtime design.
3. **[`docs/switch-target-architecture.md`](switch-target-architecture.md)**: The definitive blueprint for the Nintendo Switch target (Horizon OS services, `appletHook` 720p/1080p scaling, `audren` audio, Title Takeover memory protection, and touch/Joy-Con input).
4. **[`docs/sot/hd-assets-strategy.md`](sot/hd-assets-strategy.md)**: Canonical Source of Truth for HD Edition 2013 assets, runtime playfield rasterization realities, and the viewport expansion strategy.
5. **[`docs/adr/0001-kcet-boundary-replacement.md`](adr/0001-kcet-boundary-replacement.md)**: Architectural Decision Record governing the runtime replacement of the game's KCET hardware abstraction layer.
   Rendering of the GS on the GPU: [`docs/adr/0002-gs-gles-backend.md`](adr/0002-gs-gles-backend.md), specified in [`docs/specs/`](specs/README.md).
6. **[`docs/sot/prior-art-and-reuse.md`](sot/prior-art-and-reuse.md)**: Provenance, license compatibility, third-party dependency rules, and authorized decompilation reuse permissions.
7. **[`docs/desktop-runtime-probe.md`](desktop-runtime-probe.md)**: Desktop Linux bring-up probe results, runtime initialization, and dynamic overlay milestones.
8. **[`docs/ghidra-ps2recomp-workflow.md`](ghidra-ps2recomp-workflow.md)**: Headless Ghidra export, TOML configuration, and PS2Recomp codegen pipeline.
9. **[`docs/multiplatform-build-isolation.md`](multiplatform-build-isolation.md)**: Multi-platform build artifact isolation and target switching strategy (Desktop, Nintendo Switch, Android).
10. **[`docs/sot/high-level-draw-seams.md`](sot/high-level-draw-seams.md)**: Canonical GS-independent rendering contract, evidence and implementation status.
11. **[`docs/sot/caminho-real-de-desenho-pipeline.md`](sot/caminho-real-de-desenho-pipeline.md)**: End-to-end account of Genie Engine software rasterization, RDRAM playfield output, and the GS/`kt_gpu` presentation path (Portuguese).
12. **[`docs/switch-hardware-performance.md`](switch-hardware-performance.md)**: Physical Switch log analysis, performance baseline, and measurement procedure.

---

### Sources of Truth (`docs/sot/`)

Subsystem-specific behavioral specifications:

- **[`docs/sot/overlay-recompilation.md`](sot/overlay-recompilation.md)**: Multi-menu, lobby, and scenario dynamic overlay recompilation and dispatch.
- **[`docs/sot/multiplayer-lan-architecture.md`](sot/multiplayer-lan-architecture.md)**: i.LINK / UDP network emulation and discovery.
- **[`docs/sot/play-emulator-sot.md`](sot/play-emulator-sot.md)**: Play! emulator hardware reference behavior for SIF/IOP handshakes.
- **[`docs/sot/high-level-draw-seams.md`](sot/high-level-draw-seams.md)**: GS-independent rendering contract and known evidence.
- **[`docs/sot/graphics-binary-intervention-map.md`](sot/graphics-binary-intervention-map.md)**: ELF/decomp-checked intervention candidates, direct-call bypasses, and unresolved coverage.
- **[`docs/sot/caminho-real-de-desenho-pipeline.md`](sot/caminho-real-de-desenho-pipeline.md)**: Detailed rendering pipeline and interception strategy, complementary to the seam analysis above.
- **Subsystem Semantics**:
    - [`sot/gpu-semantics.md`](sot/gpu-semantics.md): GS drawing and texture uploads.
    - [`sot/gpu-ui-coverage.md`](sot/gpu-ui-coverage.md): PC UI trace and measured producer coverage.
    - [`sot/hud-artifacts-clut-swizzle.md`](sot/hud-artifacts-clut-swizzle.md): HUD rendering artifacts, CLUT swizzling, and GLES modernization roadmap.
    - `file-cdvd-semantics.md`: CDVD streaming, sector reads, and file tables.
    - `pad-libpad-semantics.md` & `input-modules-semantics.md`: Controller polling and DualShock 2 registers.
    - `mc-semantics.md`: Memory card storage and save serialization.
    - `hd-semantics.md`: Virtual hard drive and host storage model.

---

### Plans & Work in Progress (`docs/plans/`)

- **[`docs/plans/switch-functional-baseline.md`](plans/switch-functional-baseline.md)**: Active project objective, build-time graphics flags, Joy-Con/pointer requirements, and visually verified Switch acceptance gates.
- **[`docs/plans/gs-independent-rendering.md`](plans/gs-independent-rendering.md)**: Ordered implementation tasks and acceptance gates for every screen without GS visual processing.
- **[`docs/plans/expanded-viewport-native-implementation.md`](plans/expanded-viewport-native-implementation.md)**: Experimental map-specific implementation and validation gates.
- **[`docs/plans/nifty-herding-pudding.md`](plans/nifty-herding-pudding.md)**: Completed RAM-expansion work and its validation record.
- **[`docs/validation-scenarios.md`](validation-scenarios.md)**: Shared Single Player → Random Map → Start Game validation flow, per-platform input approaches, and measured menu points.
- **[`docs/native-map-view-checkpoint.md`](native-map-view-checkpoint.md)**: Partial opt-in native map implementation, baseline replay and unresolved mission acceptance.

---

## 3. Maintenance & Linking Rules

- Every new document created in `docs/` must link back to either [`docs/README.md`](README.md) or [`CLAUDE.md`](../CLAUDE.md).
- Do not create orphaned plans or specifications. When a phase is completed, consolidate its findings into the appropriate `docs/sot/` document and update the index.
