#pragma once
// Production capture of the guest map pass for GPU rasterization (AOE2_MAP_GPU=1).
// The guest thread records the pass as a MapDrawList; the presentation thread takes the
// newest sealed generation (latest wins) and renders it. Guest hooks never call GL.

#include <aoe2/renderer/map_draw_list.hpp>

#include <cstdint>
#include <memory>

namespace aoe2::game_hooks::map_gpu {

/// True once the capture hooks are installed (AOE2_MAP_GPU=1).
bool Enabled() noexcept;

/// Newest sealed generation not yet taken, or null. Thread-safe.
std::shared_ptr<const renderer::MapDrawList> TakeLatestGeneration();

/// True when ComposeNativeFrame succeeded within the last 100 ms of wall-clock time and no
/// compose has failed since. Expires on its own when presentation continues without map passes.
/// Lock-free; any thread.
bool GpuFramePresentedRecently() noexcept;

/// Guest map passes started so far. Lock-free.
uint64_t GuestPassCount() noexcept;

/// Presentation thread: a GPU frame was just composed.
void NoteGpuFramePresented() noexcept;

/// Presentation thread: a compose failed or the GPU path was not used; drops the signal.
void NoteGpuFrameMissed() noexcept;

struct Counters {
    uint64_t passes = 0, sealed = 0, dropped = 0, draws = 0, fills = 0;
    uint64_t decode_failures = 0, unsupported_commands = 0, foreign_surface = 0;
    uint64_t skipped_draws = 0, skip_fallback_passes = 0, skip_yielded_passes = 0;
    uint64_t image_cache_hits = 0, image_cache_misses = 0, regions_built = 0, regions_reused = 0;
    uint64_t dropped_incomplete = 0, images_evicted = 0, regions_evicted = 0;
    // Coverage of the newest sealed generation: bounding box of the union of its draw clips and
    // the surface rows any clip touches (partial guest passes show up as a small box or few rows).
    uint64_t cover_left = 0, cover_top = 0, cover_right = 0, cover_bottom = 0;
    uint64_t cover_rows = 0, surface_width = 0, surface_rows = 0;
};
/// Thread-safe snapshot (the live counters are relaxed atomics written by the guest thread).
Counters ReadCounters();

}  // namespace aoe2::game_hooks::map_gpu
