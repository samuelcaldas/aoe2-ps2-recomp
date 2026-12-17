// Generation-level GPU shadow (AOE2_MAP_GPU_SHADOW=1, validation only). Wraps the map
// pass 0x31B6C0: draws recorded by the span-loop wrapper between its entry and return
// form one generation, sampled every kSampleEvery passes. The sealed generation is
// replayed by RasterizeReference and, on Switch, by GlesMapRenderer on the presentation
// thread (runtime presentation callback, GL context current), then compared with the
// guest's pixels at the end of the pass. Guest hooks never call GL.
#include "game_overrides.h"
#include "map_shadow_internal.hpp"
#include "ps2_runtime.h"
#include "runtime/runtime_settings.h"

#include <aoe2/renderer/gles_map_renderer.hpp>
#include <aoe2/renderer/map_generation_assembler.hpp>

#include <chrono>
#include <cstring>
#include <iostream>
#include <mutex>
#include <optional>
#include <stdexcept>

namespace aoe2::game_hooks::map_shadow {
namespace {

using renderer::GenerationDiff;
using renderer::MapGenerationAssembler;
using renderer::SealedGeneration;

constexpr uint32_t kMapPass = 0x0031B6C0;
constexpr uint32_t kGuestRam = 32u * 1024u * 1024u;
constexpr uint64_t kSampleEvery = 30;

struct GenerationStats {
    uint64_t passes = 0, sampled = 0, sealed = 0, unfinished = 0, foreign_surface = 0, dropped = 0;
};

std::mutex g_mutex;  // guest thread vs presentation thread
MapGenerationAssembler g_assembler;
GenerationStats g_stats;
bool g_recording = false;
uint32_t g_surface_base = 0, g_surface_pitch = 0;
std::optional<SealedGeneration> g_mailbox;  // newest sealed generation for the GPU
PS2Runtime::RecompiledFunction g_previous = nullptr;

void ReportReplay(const SealedGeneration& generation, const char* path, const GenerationDiff& diff, double ms) {
    std::clog << "[map-gpu-shadow-gen] gen=" << generation.generation << " path=" << path
              << " draws=" << generation.draws << " bounds=" << generation.bounds.right - generation.bounds.left
              << 'x' << generation.bounds.bottom - generation.bounds.top << " px=" << diff.compared
              << " px_mismatch=" << diff.mismatched << " ms=" << ms << '\n';
}

void ReplayOnReference(const SealedGeneration& generation) {
    std::vector<uint8_t> replay(size_t(generation.list.Width()) * generation.list.Height(), 0);
    const auto start = std::chrono::steady_clock::now();
    renderer::RasterizeReference(generation.list, replay);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    ReportReplay(generation, "cpu-ref", renderer::CompareWithGuest(generation, replay), ms);
}

void Seal(const uint8_t* ram) {
    const uint32_t base = g_surface_base, pitch = g_surface_pitch;
    auto sealed = g_assembler.Seal([&](int32_t x, int32_t y) {
        const uint64_t at = uint64_t(base) + uint64_t(y) * pitch + uint64_t(x);
        return at < kGuestRam ? ram[at] : uint8_t(0);
    });
    if (!sealed) return;
    ++g_stats.sealed;
    ReplayOnReference(*sealed);
    if (g_mailbox) ++g_stats.dropped;
    g_mailbox = std::move(sealed);
}

void ShadowMapPass(uint8_t* ram, R5900Context* ctx, PS2Runtime* runtime) {
    const uint32_t return_address = getRegU32(ctx, 31);
    {
        std::lock_guard lock(g_mutex);
        if (g_recording) ++g_stats.unfinished;  // previous pass yielded and never returned here
        g_recording = (++g_stats.passes % kSampleEvery) == 0;
        g_surface_base = g_surface_pitch = 0;
        if (g_recording) { ++g_stats.sampled; g_assembler.Begin(g_stats.passes); }
    }
    g_previous(ram, ctx, runtime);
    std::lock_guard lock(g_mutex);
    if (g_recording && ctx->pc == return_address) Seal(ram);
    if (ctx->pc == return_address) g_recording = false;
    if (g_stats.passes % (kSampleEvery * 10) == 0)
        std::clog << "[map-gpu-shadow-gen] passes=" << g_stats.passes << " sampled=" << g_stats.sampled
                  << " sealed=" << g_stats.sealed << " unfinished=" << g_stats.unfinished
                  << " foreign_surface=" << g_stats.foreign_surface << " dropped=" << g_stats.dropped << '\n';
}

#if defined(__SWITCH__)
// Presentation thread, right after Present: the presenter's GLES context is current.
void ReplayOnGpu(PS2Runtime&, void*) {
    std::optional<SealedGeneration> generation;
    {
        std::lock_guard lock(g_mutex);
        generation.swap(g_mailbox);
    }
    if (!generation) return;
    // Leaked on purpose: destroying GL objects at process exit would run without a context.
    static auto* gpu = new renderer::GlesMapRenderer();
    static const bool ready = gpu->Initialize();
    if (!ready) { std::clog << "[map-gpu-shadow-gen] GLES map renderer unavailable\n"; return; }
    std::vector<uint8_t> replay(size_t(generation->list.Width()) * generation->list.Height(), 0);
    const auto start = std::chrono::steady_clock::now();
    const bool rendered = gpu->Render(generation->list) && gpu->ReadIndices(replay);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    if (!rendered) { std::clog << "[map-gpu-shadow-gen] gen=" << generation->generation << " path=gpu failed\n"; return; }
    ReportReplay(*generation, "gpu", renderer::CompareWithGuest(*generation, replay), ms);
}
#endif

void InstallGenerationShadow(PS2Runtime& runtime) {
    const auto enabled = RuntimeSettings::Get("AOE2_MAP_GPU_SHADOW");
    if (!enabled || *enabled != "1") return;
    g_previous = runtime.lookupFunction(kMapPass);  // original or the map-view wrapper
    if (!g_previous || g_previous == ShadowMapPass || !runtime.replaceFunction(kMapPass, ShadowMapPass))
        throw std::runtime_error("map gpu shadow: cannot wrap 0x31B6C0");
#if defined(__SWITCH__)
    runtime.setPresentationCallback(ReplayOnGpu, nullptr);
#endif
    std::clog << "[map-gpu-shadow-gen] installed on 0x31B6C0, sampling every " << kSampleEvery << " passes\n";
}

}  // namespace

void RecordDraw(CapturedDraw draw) {
    std::lock_guard lock(g_mutex);
    if (!g_recording) return;
    if (!g_surface_base) { g_surface_base = draw.surface_base; g_surface_pitch = draw.pitch; }
    if (draw.surface_base != g_surface_base || draw.pitch != g_surface_pitch) { ++g_stats.foreign_surface; return; }
    renderer::ScreenDraw screen{std::move(draw.image), draw.command, draw.rect, std::move(draw.before)};
    g_assembler.Add(std::move(screen));
}

}  // namespace aoe2::game_hooks::map_shadow

PS2_REGISTER_GAME_OVERRIDE("aoe2 map gpu shadow generation", "AOK.ELF", 0, 0,
                           aoe2::game_hooks::map_shadow::InstallGenerationShadow)
