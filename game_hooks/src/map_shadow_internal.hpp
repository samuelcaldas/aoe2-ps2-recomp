#pragma once
// Shared between the per-call shadow (map_draw_capture.cpp) and the per-generation
// shadow (map_shadow_generation.cpp). Validation only (AOE2_MAP_GPU_SHADOW=1).

#include <aoe2/renderer/map_draw_list.hpp>

#include <cstdint>
#include <memory>
#include <vector>

namespace aoe2::game_hooks::map_shadow {

/// One 0x17E350 call on an 8 bpp surface, in screen coordinates of that surface.
struct CapturedDraw {
    uint32_t surface_base = 0;  // guest address of row 0 (D_004E3074[0])
    uint32_t pitch = 0;
    std::shared_ptr<const renderer::IndexedImage> image;
    renderer::MapDrawCommand command;
    renderer::ClipRect rect;      // pixels this call could touch
    std::vector<uint8_t> before;  // guest pixels of rect before the call, row-major
};

/// Called by the span-loop wrapper for every decoded draw, in guest emission order.
void RecordDraw(CapturedDraw draw);

}  // namespace aoe2::game_hooks::map_shadow
