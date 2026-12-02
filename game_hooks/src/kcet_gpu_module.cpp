#include "gpu_runtime_adapter.hpp"
#include "gpu_snapshot.hpp"
#include "game_overrides.h"
#include "native_input_module_support.hpp"
#include "runtime/runtime_settings.h"
#include <cstdio>
#include <cstring>
#include <iostream>

namespace {
std::array<PS2Runtime::RecompiledFunction, 7> originals{};

// Observe entry boundaries identically in original/native mode. Never log a
// dispatcher return from a C++ call: it may only be a scheduler yield.
template<int Slot>
void Observed(uint8_t* ram, R5900Context* ctx, PS2Runtime* runtime) {
    aoe2::game_hooks::diagnostics::ObserveGpuState(ram, getRegU32(ctx, 4),
        aoe2::game_hooks::gpu::entries[Slot]);
    originals[Slot](ram, ctx, runtime);
}
constexpr std::array<PS2Runtime::RecompiledFunction, 7> observers{
    Observed<0>, Observed<1>, Observed<2>, Observed<3>, Observed<4>, Observed<5>, Observed<6>};

// ABI verified against the owner decompilation (samuelcaldas/age-of-empires-2-decomp,
// commit 84f354ff0, render_helper_21df50.cpp). This observes pixels before DMA packing or GS access.
constexpr std::array<uint32_t, 5> surfaceEntries{0x0021df50, 0x0021cfb0, 0x00388010, 0x0021a960, 0x0021b560};
constexpr std::array<const char*, 5> surfaceNames{"upload", "quad", "submit", "viewport", "logical-palette"};
std::array<PS2Runtime::RecompiledFunction, surfaceEntries.size()> surfaceOriginals{};
std::array<uint64_t, surfaceEntries.size()> surfaceCalls{};
uint32_t surfaceDumps = 0;
uint32_t paletteDumps = 0;

void CaptureSurfaceUpload(const uint8_t* ram, const R5900Context* ctx, uint64_t call, bool sampled) {
    const auto sp = getRegU32(ctx, 29);
    if (sp > PS2_RAM_SIZE - 8u) return;
    uint16_t height = 0;
    std::memcpy(&height, ram + sp, sizeof(height));
    const auto width = static_cast<uint16_t>(getRegU32(ctx, 11));
    const auto format = static_cast<uint16_t>(getRegU32(ctx, 6));
    const auto source = getRegU32(ctx, 8);
    if (sampled) {
        char line[100];
        const auto length = std::snprintf(line, sizeof(line),
            "[surface-trace] upload extent call=%llu width=%u height=%u format=0x%x\n",
            static_cast<unsigned long long>(call), unsigned(width), unsigned(height), unsigned(format));
        if (length > 0)
            LogSink::DebugOut(line, std::min(static_cast<size_t>(length), sizeof(line) - 1));
    }
    // Capture packed 16-bit color or 8-bit indices from large uploads.
    // An indexed surface needs its matching palette before it can be drawn.
    const bool palette = format == 0 && width == 16 && height == 16 && getRegU32(ctx, 5) == 0x1f00;
    const bool surface = (format == 2 || format == 0x13) && width >= 512 && width <= 1024 &&
                         height >= 180 && height <= 512;
    if (!palette && !surface) return;
    const auto bytes = static_cast<size_t>(width) * height * (palette ? 4u : format == 2 ? 2u : 1u);
    if (!source || source > PS2_RAM_SIZE - bytes) return;

    auto& dumps = palette ? paletteDumps : surfaceDumps;
    if (dumps >= (palette ? 12u : 4u)) return;
    const auto directory = PS2Runtime::getIoPaths().elfDirectory / "logs";
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    if (error) return;
    const auto fileName = (palette ? std::string("palette-") : std::string("surface-")) + std::to_string(width) + "x" + std::to_string(height) +
                          "-" + std::to_string(call) + (palette ? ".rgba" : format == 2 ? ".rgb5551" : ".indices");
    const auto path = directory / fileName;
    auto* file = std::fopen(path.string().c_str(), "wbx");
    if (!file) return;
    ++dumps;
    const auto written = std::fwrite(ram + source, 1, bytes, file);
    const int closeResult = std::fclose(file);
    if (written == bytes && closeResult == 0)
        std::clog << "[surface-trace] captured " << fileName << '\n';
}

// Viewport and palette fields verified in the owner decompilation at 84f354ff0,
// render_viewport_21a960.cpp, render_viewport_21a680.cpp and render_palette_helper_21b440.cpp.
void ObserveViewportSource(const uint8_t* ram, const R5900Context* ctx, uint64_t call) {
    const auto source = getRegU32(ctx, 6);
    if (!source || source > PS2_RAM_SIZE - 0x9cu) return;
    const auto word = [&](uint32_t offset) {
        uint32_t value;
        std::memcpy(&value, ram + source + offset, sizeof(value));
        return value;
    };
    char line[256];
    const auto length = std::snprintf(line, sizeof(line),
        "[surface-trace] viewport source call=%llu view=%08x format=%x size=%ux%u pitch=%u "
        "pixels=%08x palette=%08x flags=%x\n",
        static_cast<unsigned long long>(call), source, word(0x1c), word(0x3c), word(0x38),
        word(0x40), word(0x54), word(0x14), word(0x98));
    if (length > 0)
        LogSink::DebugOut(line, std::min(static_cast<size_t>(length), sizeof(line) - 1));
}

template<size_t Slot>
void ObserveSurface(uint8_t* ram, R5900Context* ctx, PS2Runtime* runtime) {
    const auto call = ++surfaceCalls[Slot];
    const bool sampled = call <= 8 || (call & (call - 1)) == 0;
    if (sampled) {
        char line[272];
        const int length = std::snprintf(line, sizeof(line),
            "[surface-trace] %s call=%llu ra=%08x a0=%08x a1=%08x a2=%08x a3=%08x t0=%08x t1=%08x t2=%08x t3=%08x\n",
            surfaceNames[Slot], static_cast<unsigned long long>(call), getRegU32(ctx, 31),
            getRegU32(ctx, 4), getRegU32(ctx, 5), getRegU32(ctx, 6), getRegU32(ctx, 7),
            getRegU32(ctx, 8), getRegU32(ctx, 9), getRegU32(ctx, 10), getRegU32(ctx, 11));
        if (length > 0)
            LogSink::DebugOut(line, std::min(static_cast<size_t>(length), sizeof(line) - 1));
    }
    if constexpr (Slot == 0)
        CaptureSurfaceUpload(ram, ctx, call, sampled);
    if constexpr (Slot == 3)
        if (sampled) ObserveViewportSource(ram, ctx, call);
    surfaceOriginals[Slot](ram, ctx, runtime);
}

void InstallSurfaceTrace(PS2Runtime& runtime) {
    if (!RuntimeSettings::Get("AOE2_SURFACE_TRACE")) return;
    constexpr std::array<PS2Runtime::RecompiledFunction, surfaceEntries.size()> wrappers{
        ObserveSurface<0>, ObserveSurface<1>, ObserveSurface<2>, ObserveSurface<3>, ObserveSurface<4>};
    size_t installed = 0;
    for (size_t i = 0; i < surfaceEntries.size(); ++i) {
        surfaceOriginals[i] = runtime.lookupFunction(surfaceEntries[i]);
        if (surfaceOriginals[i] && runtime.replaceFunction(surfaceEntries[i], wrappers[i]))
            ++installed;
    }
    std::clog << "[surface-trace] installed " << installed << '/' << surfaceEntries.size() << '\n';
}

void InstallNativeGpu(PS2Runtime& runtime) {
    using namespace aoe2::game_hooks;
    InstallSurfaceTrace(runtime);
    const bool native = native_input::ReadSwitches().Enabled("gpu");
    if (native) {
        gpu::Install(runtime);
        std::cout << "[aoe2] kt_gpu dispatcher: installed 7/7; command handlers still forward to original game; native draw interceptor="
                  << (gpu::HasNativeDrawInterceptor() ? "connected" : "not connected") << '\n';
    }
    if (diagnostics::Enabled()) {
        diagnostics::gpu_snapshot_count = 0;
        for (std::size_t i = 0; i < gpu::entries.size(); ++i) {
            originals[i] = runtime.lookupFunction(gpu::entries[i]);
            if (!originals[i] || !runtime.replaceFunction(gpu::entries[i], observers[i]))
                throw std::runtime_error("GPU observer: incomplete installation");
        }
    }
    std::cout << "[aoe2] kt_gpu module: " << (native ? "dispatcher installed; no native command handlers" : "off") << '\n';
}
}
PS2_REGISTER_GAME_OVERRIDE("aoe2 native gpu module", "AOK.ELF", 0, 0, InstallNativeGpu)
