#include "map_gpu_present.hpp"
#include "map_gpu_strict.hpp"

#include <aoe2/game_hooks/map_gpu_capture.hpp>
#include <aoe2/renderer/gles_map_composer.hpp>
#include <aoe2/renderer/gles_map_renderer.hpp>

#include <aoe2/game_hooks/generation_freshness.hpp>

#include <chrono>
#include <cstdint>
#include <iostream>
#include <stdexcept>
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
    uint64_t generation = 0;
    uint64_t lifecycle = 0, layout_generation = 0, validated_submission = 0;
    uint32_t source = 0;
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
    std::clog << "[map-gpu] GLES map renderer/composer " << (state.usable ? "ready" : "unavailable") << '\n';
    return state.usable;
}

renderer::MapPalette ToPalette(const map_view::Snapshot& map) {
    renderer::MapPalette palette{};
    for (size_t i = 0; i < 256; ++i)
        for (size_t c = 0; c < 4; ++c) palette[i][c] = map.palette[i * 4 + c];
    return palette;
}

void DiscardTarget(GpuState& state) {
    state.has_target = false;
    state.validated_submission = 0;
    if (state.usable) state.renderer.Teardown();
    state.initialized = false;
}

std::optional<PS2OwnedPresentationFrame> ComposeImpl(const map_view::Snapshot& map,
                                                     std::optional<renderer::RgbaFrameView> ui) {
    GpuState& state = State();
    if (!Enabled()) return std::nullopt;
    const bool strict = strict_enabled();
    const auto rejected = rejected_pass.load(std::memory_order_acquire);
    if (strict && state.has_target &&
        (state.generation <= rejected || state.lifecycle != map.lifecycle ||
         state.layout_generation != map.generation || state.source != map.source)) {
        DiscardTarget(state);
    }
    if (strict && (!map.strict_draws || !map.strict_reference ||
                   map.strict_draws->Generation() <= rejected ||
                   map.strict_draws->Generation() < state.generation ||
                   (!state.has_target && map.strict_draws->Generation() == state.generation))) {
        strict_failure("missing, stale or unpaired map generation");
        DiscardTarget(state);
        return std::nullopt;
    }
    if (!EnsureInitialized(state)) return std::nullopt;
    const auto generation = strict ? map.strict_draws : TakeLatestGeneration();
    if (generation && (!strict || generation->Generation() != state.generation)) {
        if (!state.renderer.Render(*generation, strict)) {
            if (strict) {
                strict_failure("GPU map draw failed");
                DiscardTarget(state);
            }
            LogOnce("render failed");
            return std::nullopt;
        }
        state.has_target = true;
        state.generation = generation->Generation();
        state.lifecycle = map.lifecycle;
        state.layout_generation = map.generation;
        state.source = map.source;
        state.freshness.NoteRendered(strict ? state.generation : GuestPassCount(), NowNs());
    }
    if (strict && state.validated_submission != map.submission) {
        if (!state.renderer.MatchesIndices(*map.strict_reference, map.width, map.pitch)) {
            strict_failure("GPU map indices differ from the submitted guest surface");
            DiscardTarget(state);
            return std::nullopt;
        }
        state.validated_submission = map.submission;
    }
    if (state.has_target &&
        (state.freshness.Stale(GuestPassCount(), NowNs()) ||
         (strict && state.generation <= rejected_pass.load(std::memory_order_acquire)))) {
        if (strict) {
            strict_failure("stale or rejected map target");
            DiscardTarget(state);
        } else {
            state.has_target = false;
        }
        LogOnce("GPU map target dropped");
    }
    if (!state.has_target) return std::nullopt;

    const auto width = uint32_t(map.layout.output.width), height = uint32_t(map.layout.output.height);
    std::vector<renderer::RowRange> rows;
    if (ui) {
        if (state.hud_width != width || state.hud_height != height) {
            state.hud.assign(size_t(width) * height * 4, 0);
            state.hud_width = width;
            state.hud_height = height;
        }
        rows = renderer::PaintHudOverlay(state.hud, *ui, map.layout);
        if (rows.empty()) return std::nullopt;
    }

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
    if (ui) input.hud_rgba = state.hud;
    input.hud_rows = rows;
    if (!state.composer.Compose(input)) { LogOnce("compose failed"); return std::nullopt; }
    if (strict && state.generation <= rejected_pass.load(std::memory_order_acquire)) {
        strict_failure("map pass rejected during GPU composition");
        DiscardTarget(state);
        return std::nullopt;
    }
    static const auto first_frame = [] {
        std::clog << "[map-gpu] composed first native GPU frame\n";
        return true;
    }();
    (void)first_frame;
    return PS2OwnedPresentationFrame{nullptr, width, height, width * 4, state.composer.OutputTexture()};
}

}  // namespace

std::optional<PS2OwnedPresentationFrame> ComposeNativeFrame(const map_view::Snapshot& map,
                                                            std::optional<renderer::RgbaFrameView> ui) {
    auto frame = ComposeImpl(map, ui);
    if (frame) NoteGpuFramePresented();
    else NoteGpuFrameMissed();  // any failed compose drops the "presented recently" signal
    return frame;
}

void RetireStrictMapTarget() {
    NoteGpuFrameMissed();
    GpuState& state = State();
    state.generation = GuestPassCount();
    DiscardTarget(state);
}

PS2OwnedPresentationFrame ClearStrictFrame() {
    auto& composer = State().composer;
    if (!composer.Initialize() || !composer.Clear(640, 448)) {
        strict_failure("cannot clear the GPU presentation target");
        throw std::runtime_error("strict GPU presentation unavailable");
    }
    return {nullptr, 640, 448, 0, composer.OutputTexture()};
}

}  // namespace aoe2::game_hooks::map_gpu
