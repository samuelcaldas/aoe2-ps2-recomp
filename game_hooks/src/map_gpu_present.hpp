#pragma once
// Presentation-thread side of GPU map rasterization (AOE2_MAP_GPU=1): renders the newest
// captured generation, resolves it through the palette and blends the HUD bands over it.

#include "map_view_module_private.hpp"

#include <aoe2/renderer/map_view_compositor.hpp>
#include "runtime/presentation_frame.h"

#include <optional>

namespace aoe2::game_hooks::map_gpu {

/// GL thread only. Returns a GPU-resident native frame, or nullopt when the GPU path is
/// unavailable (init failure, no generation yet, invalid layout): callers fall back to CPU composition.
std::optional<PS2OwnedPresentationFrame> ComposeNativeFrame(const map_view::Snapshot& map,
                                                            std::optional<renderer::RgbaFrameView> ui);

/// GL thread only. Retires the target and queued draws from the previous map.
void RetireStrictMapTarget();

/// GL thread only. Clears a GPU output texture for an unsupported strict frame.
PS2OwnedPresentationFrame ClearStrictFrame();

}  // namespace aoe2::game_hooks::map_gpu
