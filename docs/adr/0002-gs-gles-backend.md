# ADR 0002: Render the Graphics Synthesizer with OpenGL ES at the raster backend seam

- Status: Accepted
- Date: 2026-12-30

## Context

The software GS rasterizer limits the Switch build to a few frames per second. Options considered:

1. **Hook each producer** (menus, HUD, map) and draw it natively. Tried so far; each producer needs its own hook and
   anything missed stays black or falls back to the CPU.
2. **deko3d GS backend.** Lowest driver overhead, but Switch-only, so it cannot be compared with the CPU rasterizer on
   a PC, and the existing attempt never produced a readable render target.
3. **OpenGL ES 3 GS backend** behind `GSRasterBackend`. One implementation for PC and Switch, covers every producer,
   and can be tested pixel by pixel against the CPU rasterizer.
4. **Optimize the CPU rasterizer.** Earlier attempts gave no gain and the required factor is over ten.

## Decision

Option 3. Commands are recorded by the guest thread and executed by the thread that owns the GL context. The runtime
keeps the CPU backend for comparison and as fallback for contexts without ES 3.

## Consequences

- Rasterization leaves the CPU; what remains is command recording, texture uploads and driver overhead.
- Guest readbacks of drawn pixels cost a round trip to the GL thread. They are counted in the rate report.
- deko3d remains possible later behind the same interface if driver overhead proves too high on hardware.
