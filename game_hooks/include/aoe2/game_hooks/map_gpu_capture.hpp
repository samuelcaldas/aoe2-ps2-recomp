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

/// True when ComposeNativeFrame succeeded within the last 3 guest map passes. Lock-free; any thread.
bool GpuFramePresentedRecently() noexcept;

/// Guest map passes started so far (the "frame" clock for GpuFramePresentedRecently). Lock-free.
uint64_t GuestPassCount() noexcept;

/// Presentation thread: records that a GPU frame was just composed for the current pass.
void NoteGpuFramePresented() noexcept;

struct Counters {
    uint64_t passes = 0, sealed = 0, dropped = 0, draws = 0, fills = 0;
    uint64_t decode_failures = 0, unsupported_commands = 0, foreign_surface = 0;
    uint64_t image_cache_hits = 0, image_cache_misses = 0, regions_built = 0, regions_reused = 0;
};
Counters ReadCounters();

}  // namespace aoe2::game_hooks::map_gpu
