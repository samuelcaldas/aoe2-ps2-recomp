#include "gpu_runtime_adapter.hpp"
#include "gpu_snapshot.hpp"
#include "game_overrides.h"
#include "native_input_module_support.hpp"
#include "ui_coverage_trace.hpp"
#include "ui_gpu_capture.hpp"
#include <iostream>
#include <utility>
#ifdef __SWITCH__
#include <aoe2/renderer/map_view_compositor.hpp>
#include "runtime/runtime_settings.h"
#include <cstdio>
#include <cstring>
#endif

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

// These are guest entry observations. Direct GIF/DMA callers can bypass them.
namespace coverage = aoe2::game_hooks::ui_coverage;
namespace ui_gpu = aoe2::game_hooks::ui_gpu;
using UiEntry = ui_gpu::Entry;
struct UiHook {
    uint32_t address;
    const char* event;
};
constexpr std::array uiHooks{
    UiHook{0x21df50, "upload"}, UiHook{0x21cfb0, "quad"}, UiHook{0x388010, "submit"},
    UiHook{0x21a960, "viewport"}, UiHook{0x21b560, "palette-pack"},
    UiHook{0x21c990, "indexed-quad"}, UiHook{0x21d2c0, "fill"},
    UiHook{0x21b130, "memory-blit"}, UiHook{0x21e370, "target-state"},
    UiHook{0x224b90, "font-transfer"},
};
std::array<PS2Runtime::RecompiledFunction, uiHooks.size()> uiOriginals{};

template<UiEntry Entry>
void ObserveUi(uint8_t* ram, R5900Context* ctx, PS2Runtime* runtime) {
    constexpr auto slot = static_cast<size_t>(Entry);
    constexpr auto event = uiHooks[slot].event;
    // The runtime can reenter a generated function at an internal resume PC.
    if (ctx->pc == uiHooks[slot].address && ui_gpu::Enabled()) {
        if constexpr (Entry == UiEntry::Submit) {
            const auto& gs = runtime->memory().gs();
            ui_gpu::Submit(gs.pmode, gs.dispfb1, gs.dispfb2);
        } else {
            ui_gpu::Observe(Entry, ram, *ctx);
        }
    }
    if (coverage::Enabled() && ctx->pc == uiHooks[slot].address) {
        const auto reg = [&](int index) { return getRegU32(ctx, index); };
        if constexpr (Entry == UiEntry::Upload) {
            const auto extent = coverage::ReadUploadExtent(ram, ctx);
            coverage::Record(event, ctx, "target_bp=%04x source=%08x format=%x xy=%u,%u size=%ux%s",
                             reg(5), reg(8), reg(6) & 0xffff, reg(9) & 0xffff, reg(10) & 0xffff,
                             extent.width, coverage::Field(extent.height, "%u").c_str());
        } else if constexpr (Entry == UiEntry::Palette) {
            const auto slot = coverage::Read<uint16_t>(ram, reg(4), 2);
            coverage::Record(event, ctx, "palette_object=%08x logical_rgba=%08x slot=%s",
                             reg(4), reg(5), coverage::Field(slot ? std::optional<unsigned>{unsigned(*slot) >> 4u}
                                                                 : std::nullopt, "%u").c_str());
        } else if constexpr (Entry == UiEntry::Viewport || Entry == UiEntry::MemoryBlit) {
            const auto target = reg(4);
            const auto source = reg(6);
            const auto field = [&](uint32_t base, uint32_t offset, const char* format = "%08x") {
                return coverage::Field(coverage::Read(ram, base, offset), format);
            };
            unsigned descriptor = 0;
            std::string descriptorValue = "?";
            if constexpr (Entry == UiEntry::MemoryBlit) {
                descriptor = reg(9);
                descriptorValue = descriptor ? field(descriptor, 0x5c) : field(target, 0x70);
            }
            coverage::Record(event, ctx,
                             "target_view=%08x target_base=%s source_view=%08x source_base=%s "
                             "palette_object=%s format=%s pitch=%s flags=%x target_rect=%08x source_rect=%08x "
                             "key_descriptor=%08x key_or_fill=%s",
                             target, field(target, 0x54).c_str(), source, field(source, 0x54).c_str(),
                             field(source, 0x14).c_str(), field(source, 0x1c, "%x").c_str(),
                             field(source, 0x40, "%u").c_str(), reg(8), reg(5), reg(7),
                             descriptor, descriptorValue.c_str());
        } else if constexpr (Entry == UiEntry::IndexedQuad) {
            const auto tex = coverage::ReadIndexedTexture(ctx);
            coverage::Record(event, ctx, "texture_bp=%04x clut_bp=%04x format=%x packet=%08x uv=%08x xy=%08x",
                             tex.textureBase, tex.paletteBase, tex.format, reg(4), reg(8), reg(9));
        } else {
            coverage::Record(event, ctx, "a0=%08x a1=%08x a2=%08x a3=%08x t0=%08x t1=%08x t2=%08x t3=%08x",
                             reg(4), reg(5), reg(6), reg(7), reg(8), reg(9), reg(10), reg(11));
        }
    }
    uiOriginals[slot](ram, ctx, runtime);
}

template<size_t... Slots>
void InstallUiCoverage(PS2Runtime& runtime, std::index_sequence<Slots...>) {
    if (!coverage::Enabled() && !ui_gpu::Enabled()) return;
#if !defined(__SWITCH__) && !defined(__ANDROID__)
    // The pre-swap event and guest submission records share a mutex to order their writes.
    // The guest can advance the submission counter after the presenter samples its source frame,
    // so these events only correlate time intervals. Pixel attribution requires carrying the
    // source frame's identity through presentation.
    if (coverage::Enabled()) runtime.setPresentationCallback([](PS2Runtime& presenter, void*) {
        uint32_t width, height;
        presenter.presentedFrameExtent(width, height);
        coverage::Record("present", nullptr, "size=%ux%u", width, height);
    }, nullptr);
#endif
    constexpr std::array wrappers{ObserveUi<static_cast<UiEntry>(Slots)>...};
    for (size_t slot = 0; slot < uiHooks.size(); ++slot) {
        const auto& hook = uiHooks[slot];
        uiOriginals[slot] = runtime.hasFunction(hook.address) ? runtime.lookupFunction(hook.address) : nullptr;
        const bool installed = uiOriginals[slot] && runtime.replaceFunction(hook.address, wrappers[slot]);
        if (!installed) ui_gpu::MissingHook(hook.address);
        if (coverage::Enabled())
            std::fprintf(stderr, "[ui-coverage] hook=%s installed=%d\n", hook.event, installed);
    }
}

#ifdef __SWITCH__
// ABI verified against the owner decompilation (samuelcaldas/age-of-empires-2-decomp,
// commit 84f354ff0, render_helper_21df50.cpp). This observes pixels before DMA packing or GS access.
constexpr std::array<uint32_t, 6> surfaceEntries{0x0021df50, 0x0021cfb0, 0x00388010, 0x0021a960, 0x0021b560, 0x0021c990};
constexpr std::array<const char*, 6> surfaceNames{"upload", "quad", "submit", "viewport", "logical-palette", "indexed-quad"};
std::array<PS2Runtime::RecompiledFunction, surfaceEntries.size()> surfaceOriginals{};
std::array<uint64_t, surfaceEntries.size()> surfaceCalls{};
uint32_t surfaceDumps = 0;
uint32_t paletteDumps = 0;

// The owner palette uploader (render_palette_helper_21b440.cpp at 84f354ff0)
// maps one 256-color palette to a 16x16 tile and swaps index bits 3 and 4.
constexpr uint32_t paletteBase = 0x1f00;
constexpr uint32_t scratchTexture = 0x28c0;
constexpr uint32_t menuWidth = 640, menuHeight = 448;
constexpr uint32_t panelWidth = 528, panelHeight = 297;
constexpr uint32_t dialogWidth = 352, dialogHeight = 256;
using aoe2::renderer::MapPalette;
std::array<std::optional<MapPalette>, 32> menuPalettes;
std::vector<uint8_t> menuIndices;
std::vector<uint8_t> menuBackdrop;
std::vector<uint8_t> menuPanel;
uint32_t menuIndexWidth = 0;
uint32_t menuIndexHeight = 0;
uint64_t menuUploadCall = 0;
bool menuLayerWritten = false;
bool menuBackdropDimmed = false;
bool menuDialogWritten = false;
constexpr uint64_t menuQuadTraceLimit = 64;
uint64_t menuFirstQuad = 0;

uint64_t QuadTexture(const R5900Context* ctx) {
    const auto upper = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[5], 1));
    return getRegU32(ctx, 5) | (uint64_t{upper} << 32);
}

void ObserveMenuUpload(const uint8_t* ram, const R5900Context* ctx, uint64_t call,
                       uint32_t width, uint32_t height, uint32_t format) {
    if (menuDialogWritten) return;
    const auto destination = getRegU32(ctx, 5);
    const auto source = getRegU32(ctx, 8);
    const auto x = static_cast<uint16_t>(getRegU32(ctx, 9));
    const auto y = static_cast<uint16_t>(getRegU32(ctx, 10));
    if (destination == scratchTexture) {
        const bool backdrop = width == menuWidth && height == menuHeight;
        const bool panel = width == panelWidth && height == panelHeight;
        const bool dialog = width == dialogWidth && height == dialogHeight;
        if (format != 0x13 || (!backdrop && !panel && !dialog) || x || y ||
            !source || source > PS2_RAM_SIZE - width * height) {
            menuIndices.clear();
            return;
        }
        menuIndices.assign(ram + source, ram + source + width * height);
        menuIndexWidth = width;
        menuIndexHeight = height;
        menuUploadCall = call;
    } else if (destination == paletteBase && format == 0 && width == 16 && height == 16 &&
               (x % 16) == 0 && (y == 0 || y == 16) && source && source <= PS2_RAM_SIZE - 1024) {
        const uint32_t slot = (x / 32) * 4 + ((x / 16) & 1u) + ((y / 16) * 2u);
        if (slot >= menuPalettes.size()) return;
        auto& palette = menuPalettes[slot].emplace();
        for (uint32_t i = 0; i < palette.size(); ++i) {
            const uint32_t swizzled = (i & ~0x18u) | ((i & 8u) << 1) | ((i & 16u) >> 1);
            std::memcpy(palette[i].data(), ram + source + swizzled * 4, 4);
        }
    }
}

bool WriteMenuPreview(const char* name, std::span<const uint8_t> pixels) {
    const auto path = PS2Runtime::getIoPaths().elfDirectory / "logs" / name;
    auto* file = std::fopen(path.string().c_str(), "wb");
    if (!file) return false;
    const auto written = std::fwrite(pixels.data(), 1, pixels.size(), file);
    const int closeResult = std::fclose(file);
    return written == pixels.size() && closeResult == 0;
}

// The owner packet builder (render_packet_builder_21c990.cpp at 84f354ff0)
// reads four UV bounds and four XY points, with an eight-byte point stride.
struct MenuQuadGeometry {
    std::array<int16_t, 4> uv;
    std::array<std::array<int16_t, 2>, 4> xy;
};

std::optional<MenuQuadGeometry> ReadMenuQuad(const uint8_t* ram, const R5900Context* ctx) {
    const auto uvAddress = getRegU32(ctx, 8);
    const auto xyAddress = getRegU32(ctx, 9);
    if (!uvAddress || uvAddress > PS2_RAM_SIZE - 8 ||
        !xyAddress || xyAddress > PS2_RAM_SIZE - 28)
        return std::nullopt;
    MenuQuadGeometry geometry;
    auto& [uv, xy] = geometry;
    std::memcpy(uv.data(), ram + uvAddress, sizeof(uv));
    for (size_t i = 0; i < xy.size(); ++i)
        std::memcpy(xy[i].data(), ram + xyAddress + i * 8, sizeof(xy[i]));
    return geometry;
}

void ComposeObservedMenuLayer(const uint8_t* ram, const R5900Context* ctx, uint64_t call) {
    if (menuDialogWritten || menuIndices.empty() || getRegU32(ctx, 31) != 0x0025f108) return;
    const uint64_t tex = QuadTexture(ctx);
    const auto texture = static_cast<uint32_t>(tex & 0x3fffu);
    const auto format = static_cast<uint32_t>((tex >> 20) & 0x3fu);
    const auto clut = static_cast<uint32_t>((tex >> 37) & 0x3fffu);
    if (texture != scratchTexture || format != 0x13 || ((tex >> 51) & 0x3ffu) != 0 ||
        clut < paletteBase || (clut - paletteBase) % 4 != 0)
        return;
    const auto slot = (clut - paletteBase) / 4;
    if (slot >= menuPalettes.size() || !menuPalettes[slot]) return;

    const auto geometry = ReadMenuQuad(ram, ctx);
    if (!geometry) return;
    const auto& [uv, xy] = *geometry;
    const auto [left, top] = xy[0];
    const auto right = left + static_cast<int32_t>(menuIndexWidth);
    const auto bottom = top + static_cast<int32_t>(menuIndexHeight);
    if (uv[0] != 0 || uv[1] != 0 || uv[2] != static_cast<int32_t>(menuIndexWidth) || uv[3] != static_cast<int32_t>(menuIndexHeight) ||
        xy[1][0] != right || xy[1][1] != top || xy[2][0] != left || xy[2][1] != bottom ||
        xy[3][0] != right || xy[3][1] != bottom)
        return;
    const auto rgba = getRegU32(ctx, 7);
    const aoe2::renderer::IndexedLayerView layer{menuIndices, menuIndexWidth, menuIndexHeight, menuIndexWidth};
    if (!left && !top && menuIndexWidth == menuWidth && (rgba == 0x80808080 || rgba == 0x80404040)) {
        const bool dimmed = rgba == 0x80404040;
        if (menuLayerWritten && !dimmed && !menuBackdropDimmed) return;
        auto palette = *menuPalettes[slot];
        if (dimmed) {
            for (auto& color : palette)
                for (size_t i = 0; i < 3; ++i)
                    color[i] /= 2;
        }
        menuBackdrop.assign(menuWidth * menuHeight * 4, 0);
        if (!aoe2::renderer::PaintIndexedLayer(menuBackdrop, menuWidth, menuHeight, layer, palette, 0, 0))
            return;
        menuBackdropDimmed = dimmed;
        if (menuLayerWritten || dimmed ||
            !WriteMenuPreview("native-menu-layer-640x448.rgba", menuBackdrop))
            return;
        menuLayerWritten = true;
        menuFirstQuad = call;
        std::clog << "[surface-trace] native layer composed upload=" << menuUploadCall
                  << " quad=" << call << " palette_slot=" << slot << '\n';
    } else if (menuLayerWritten && menuBackdropDimmed && menuIndexWidth == panelWidth && rgba == 0x80808080) {
        const bool firstPanel = menuPanel.empty();
        menuPanel = menuBackdrop;
        if (aoe2::renderer::PaintIndexedLayer(menuPanel, menuWidth, menuHeight, layer, *menuPalettes[slot], left, top) &&
            firstPanel && WriteMenuPreview("native-menu-panel-640x448.rgba", menuPanel)) {
            std::clog << "[surface-trace] native panel composed upload=" << menuUploadCall
                      << " quad=" << call << " palette_slot=" << slot << " xy=" << left << ',' << top << '\n';
        }
    } else if (!menuPanel.empty() && menuIndexWidth == dialogWidth && rgba == 0x80808080 &&
               left >= 0 && top >= 0 && right <= static_cast<int32_t>(menuWidth) &&
               bottom <= static_cast<int32_t>(menuHeight)) {
        auto pixels = menuPanel;
        if (aoe2::renderer::PaintIndexedLayer(pixels, menuWidth, menuHeight, layer, *menuPalettes[slot], left, top) &&
            WriteMenuPreview("native-menu-dialog-640x448.rgba", pixels)) {
            menuDialogWritten = true;
            std::clog << "[surface-trace] native dialog composed upload=" << menuUploadCall
                      << " quad=" << call << " palette_slot=" << slot << " xy=" << left << ',' << top << '\n';
        }
    }
}

void TraceMenuQuad(const uint8_t* ram, const R5900Context* ctx, uint64_t call) {
    if (!menuFirstQuad || call - menuFirstQuad >= menuQuadTraceLimit) return;
    const auto geometry = ReadMenuQuad(ram, ctx);
    if (!geometry) return;
    const auto& [uv, xy] = *geometry;
    char line[240];
    const auto length = std::snprintf(line, sizeof(line),
        "[surface-trace] menu-quad call=%llu ra=%08x tex=%016llx rgba=%08x "
        "uv=(%d,%d,%d,%d) xy=(%d,%d)(%d,%d)(%d,%d)(%d,%d)\n",
        static_cast<unsigned long long>(call), getRegU32(ctx, 31),
        static_cast<unsigned long long>(QuadTexture(ctx)), getRegU32(ctx, 7),
        uv[0], uv[1], uv[2], uv[3],
        xy[0][0], xy[0][1], xy[1][0], xy[1][1], xy[2][0], xy[2][1], xy[3][0], xy[3][1]);
    if (length > 0)
        LogSink::DebugOut(line, std::min(static_cast<size_t>(length), sizeof(line) - 1));
}

void CaptureSurfaceUpload(const uint8_t* ram, const R5900Context* ctx, uint64_t call, bool sampled) {
    const auto sp = getRegU32(ctx, 29);
    if (sp > PS2_RAM_SIZE - 8u) return;
    uint16_t height = 0;
    std::memcpy(&height, ram + sp, sizeof(height));
    const auto width = static_cast<uint16_t>(getRegU32(ctx, 11));
    const auto format = static_cast<uint16_t>(getRegU32(ctx, 6));
    const auto source = getRegU32(ctx, 8);
    ObserveMenuUpload(ram, ctx, call, width, height, format);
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
    if constexpr (Slot == 5) {
        ComposeObservedMenuLayer(ram, ctx, call);
        TraceMenuQuad(ram, ctx, call);
    }
    surfaceOriginals[Slot](ram, ctx, runtime);
}

void InstallSurfaceTrace(PS2Runtime& runtime) {
    if (!RuntimeSettings::Get("AOE2_SURFACE_TRACE")) return;
    constexpr std::array<PS2Runtime::RecompiledFunction, surfaceEntries.size()> wrappers{
        ObserveSurface<0>, ObserveSurface<1>, ObserveSurface<2>, ObserveSurface<3>, ObserveSurface<4>, ObserveSurface<5>};
    size_t installed = 0;
    for (size_t i = 0; i < surfaceEntries.size(); ++i) {
        surfaceOriginals[i] = runtime.lookupFunction(surfaceEntries[i]);
        if (surfaceOriginals[i] && runtime.replaceFunction(surfaceEntries[i], wrappers[i]))
            ++installed;
    }
    std::clog << "[surface-trace] installed " << installed << '/' << surfaceEntries.size() << '\n';
}
#endif

void InstallNativeGpu(PS2Runtime& runtime) {
    using namespace aoe2::game_hooks;
#ifdef __SWITCH__
    InstallSurfaceTrace(runtime);
#endif
    InstallUiCoverage(runtime, std::make_index_sequence<uiHooks.size()>{});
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
