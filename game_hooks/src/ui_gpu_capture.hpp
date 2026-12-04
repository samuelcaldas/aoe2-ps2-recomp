#pragma once

#include <aoe2/renderer/ui_draw_list.hpp>

struct R5900Context;

namespace aoe2::game_hooks::ui_gpu {

enum class Entry { Upload, Quad, Submit, Viewport, Palette, IndexedQuad,
                   Fill, MemoryBlit, TargetState, FontTransfer, Shape };

struct Frame {
    uint64_t generation;
    renderer::UiDrawList draws;
};

bool Enabled();
void Observe(Entry entry, const uint8_t* ram, const R5900Context& ctx);
void MissingHook(uint32_t producer);

// Presentation-thread consumers can retain this snapshot across subsequent submissions.
std::shared_ptr<const Frame> LatestFrame();

} // namespace aoe2::game_hooks::ui_gpu
