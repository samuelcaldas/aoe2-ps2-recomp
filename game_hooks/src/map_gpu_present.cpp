#include "map_gpu_present.hpp"

#include <aoe2/game_hooks/map_gpu_capture.hpp>
#include <aoe2/renderer/gles_map_composer.hpp>
#include <aoe2/renderer/gles_map_renderer.hpp>

#include <aoe2/game_hooks/generation_freshness.hpp>

#include <chrono>
#include <cstdint>
#include <iostream>
#include <vector>

#include "runtime/runtime_settings.h"

namespace aoe2::game_hooks::map_gpu {
namespace {

constexpr uint64_t kStalePasses = 30;           // guest passes without a sealed generation
constexpr int64_t kStaleAgeNs = 500'000'000;    // 500 ms while map passes are being counted

int64_t NowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

struct GpuState {
    renderer::GlesMapRenderer renderer;
    renderer::GlesMapComposer composer;
    std::vector<uint8_t> hud;
    uint32_t hud_width = 0, hud_height = 0;
    GenerationFreshness freshness{kStalePasses, kStaleAgeNs};
    bool initialized = false, usable = false, has_target = false;
};

void LogOnce(const char* message) {
    static bool logged = false;
    if (!logged) std::clog << "[map-gpu] " << message << '\n';
    logged = true;
}

// Leaked on purpose: GL objects must not be destroyed at process exit without a context.
GpuState& State() {
    static auto* state = new GpuState();
    return *state;
}

bool EnsureInitialized(GpuState& state) {
    if (state.initialized) return state.usable;
    state.initialized = true;
    state.usable = state.renderer.Initialize() && state.composer.Initialize();
    const auto clear = RuntimeSettings::Get("AOE2_MAP_GPU_CLEAR");
    state.renderer.SetClearEachRender(clear && *clear == "1");
    std::clog << "[map-gpu] GLES map renderer/composer " << (state.usable ? "ready" : "unavailable, CPU path stays") << '\n';
    return state.usable;
}

renderer::MapPalette ToPalette(const map_view::Snapshot& map) {
    renderer::MapPalette palette{};
    for (size_t i = 0; i < 256; ++i)
        for (size_t c = 0; c < 4; ++c) palette[i][c] = map.palette[i * 4 + c];
    return palette;
}

std::optional<PS2OwnedPresentationFrame> ComposeImpl(const map_view::Snapshot& map,
                                                     renderer::RgbaFrameView ui) {
    GpuState& state = State();
    if (!Enabled() || !EnsureInitialized(state)) return std::nullopt;
    if (const auto generation = TakeLatestGeneration()) {
        if (!state.renderer.Render(*generation)) { LogOnce("render failed, CPU path used"); return std::nullopt; }
        state.has_target = true;
        state.freshness.NoteRendered(GuestPassCount(), NowNs());
    } else if (state.has_target && state.freshness.Stale(GuestPassCount(), NowNs())) {
        // Map passes keep running but none sealed: the old frame must not keep passing as
        // current. ComposeNativeFrame then reports a miss, so the CPU path takes over.
        state.has_target = false;
        LogOnce("no sealed generation while map passes run, GPU frame dropped (stale)");
    }
    if (!state.has_target) return std::nullopt;

    const auto width = uint32_t(map.layout.output.width), height = uint32_t(map.layout.output.height);
    if (state.hud_width != width || state.hud_height != height) {
        state.hud.assign(size_t(width) * height * 4, 0);
        state.hud_width = width;
        state.hud_height = height;
    }
    const auto rows = renderer::PaintHudOverlay(state.hud, ui, map.layout);
    if (rows.empty()) return std::nullopt;

    const renderer::MapPalette palette = ToPalette(map);
    renderer::MapComposeInput input;
    input.index_texture = state.renderer.TargetTexture();
    input.index_width = state.renderer.TargetWidth();
    input.index_height = state.renderer.TargetHeight();
    input.palette = &palette;
    input.map_x = int32_t(map.layout.map.x);
    input.map_y = int32_t(map.layout.map.y);
    input.map_width = uint32_t(map.layout.map.width);
    input.map_height = uint32_t(map.layout.map.height);
    input.output_width = width;
    input.output_height = height;
    input.hud_rgba = state.hud;
    input.hud_rows = rows;
    if (!state.composer.Compose(input)) { LogOnce("compose failed, CPU path used"); return std::nullopt; }
    static const auto first_frame = [] {
        std::clog << "[map-gpu] composed first native GPU frame\n";
        return true;
    }();
    (void)first_frame;
    return PS2OwnedPresentationFrame{nullptr, width, height, width * 4, state.composer.OutputTexture()};
}

}  // namespace

std::optional<PS2OwnedPresentationFrame> ComposeNativeFrame(const map_view::Snapshot& map,
                                                            renderer::RgbaFrameView ui) {
    auto frame = ComposeImpl(map, ui);
    if (frame) NoteGpuFramePresented();
    else NoteGpuFrameMissed();  // any failed compose drops the "presented recently" signal
    return frame;
}

}  // namespace aoe2::game_hooks::map_gpu
