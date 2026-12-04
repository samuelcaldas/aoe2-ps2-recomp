#include "ui_gpu_capture.hpp"

#include "runtime/runtime_settings.h"
#include "ui_coverage_trace.hpp"

#include <algorithm>
#include <utility>

namespace aoe2::game_hooks::ui_gpu {
namespace {

using namespace renderer;
using ui_coverage::Read;

constexpr size_t maxBytes = 32 * 1024 * 1024;
constexpr size_t maxCommands = 16384;

struct TextureVersion {
    UiKey key;
    uint32_t format;
    UiSurface surface;
};

std::mutex publishedMutex;
std::shared_ptr<const Frame> published;

// Only the guest thread mutates capture state after hook installation.
UiDrawList pending;
std::unordered_map<uint32_t, TextureVersion> textures;
std::unordered_map<uint32_t, std::pair<UiKey, UiPalette>> palettes;
std::vector<uint32_t> missingHooks;
UiKey nextKey = 1;
uint64_t generation = 0;
size_t cachedBytes = 0, frameBytes = 0;
bool overflow = false;
uint32_t targetBase = 0;
ClipRect targetClip{0, 0, 640, 448};

template<class T>
std::optional<ClipRect> ReadRect(const uint8_t* ram, uint32_t address) {
    const auto words = Read<std::array<T, 4>>(ram, address);
    if (!words) return std::nullopt;
    return ClipRect{(*words)[0], (*words)[1], (*words)[2], (*words)[3]};
}

UiColor Color(uint32_t word) {
    return {uint8_t(word), uint8_t(word >> 8), uint8_t(word >> 16), uint8_t(word >> 24)};
}

UiKey Target(uint32_t base) {
    // GS FRAME base units are 8 KiB and texture base units are 256 bytes.
    return (uint64_t{1} << 63) | base;
}

bool Draw(ClipRect destination, std::variant<UiFill, UiTexture> operation) {
    if (!pending.Surfaces().contains(Target(targetBase)))
        pending.RegisterSurface(Target(targetBase), {uint32_t(targetClip.right), uint32_t(targetClip.bottom),
                                          UiFormat::RenderTarget, {}});
    return pending.Add({Target(targetBase), destination, targetClip, operation});
}

bool Upload(const uint8_t* ram, const R5900Context& ctx) {
    const auto extent = ui_coverage::ReadUploadExtent(ram, &ctx);
    const auto base = getRegU32(&ctx, 5) & 0x3fff;
    const auto format = getRegU32(&ctx, 6) & 0xffff;
    const auto x = getRegU32(&ctx, 9) & 0xffff;
    const auto y = getRegU32(&ctx, 10) & 0xffff;
    const auto source = getRegU32(&ctx, 8);
    const auto width = extent.width;
    const auto height = extent.height.value_or(0);

    // The traced KCET palette uploader writes 16x16 swizzled CLUT tiles.
    if (base == 0x1f00 && format == 0 && width == 16 && height == 16 &&
        x < 256 && x % 16 == 0 && (y == 0 || y == 16)) {
        const auto key = base + ((x / 32) * 4 + ((x / 16) & 1) + (y / 16) * 2) * 4;
        const auto bytes = ui_coverage::ReadBytes(ram, source, 0, 1024);
        palettes.erase(key);
        if (bytes.empty()) return false;
        UiPalette palette;
        for (size_t index = 0; index < palette.size(); ++index) {
            const auto offset = ((index & ~0x18u) | ((index & 8) << 1) | ((index & 16) >> 1)) * 4;
            std::copy_n(bytes.data() + offset, 4, palette[index].begin());
        }
        palettes.emplace(key, std::pair{nextKey++, palette});
        return true;
    }

    if (const auto old = textures.find(base); old != textures.end()) {
        cachedBytes -= old->second.surface.pixels.size();
        textures.erase(old);
    }
    // Partial writes and packed 4-bit data require GS layout handling.
    const size_t stride = format == 0x13 ? 1 : format == 2 ? 2 : format == 0 ? 4 : 0;
    if (!stride || x || y || !width || !height || width > 2048 || height > 2048) return false;
    const auto size = width * height * stride;
    if (size > maxBytes - cachedBytes) return false;
    const auto bytes = ui_coverage::ReadBytes(ram, source, 0, size);
    if (bytes.empty()) return false;
    const auto type = format == 0x13 ? UiFormat::Indexed8 : format == 2 ? UiFormat::Rgb5551 : UiFormat::Rgba8;
    textures.emplace(base, TextureVersion{nextKey++, format, {width, height, type, {bytes.begin(), bytes.end()}}});
    cachedBytes += size;
    return true;
}

std::optional<ClipRect> ReadQuadPoints(const uint8_t* ram, uint32_t address) {
    const auto a = Read<std::array<int16_t, 2>>(ram, address, 0);
    const auto b = Read<std::array<int16_t, 2>>(ram, address, 8);
    const auto c = Read<std::array<int16_t, 2>>(ram, address, 16);
    const auto d = Read<std::array<int16_t, 2>>(ram, address, 24);
    if (!a || !b || !c || !d || (*a)[1] != (*b)[1] || (*a)[0] != (*c)[0] ||
        (*b)[0] != (*d)[0] || (*c)[1] != (*d)[1]) return std::nullopt;
    return ClipRect{(*a)[0], (*a)[1], (*d)[0], (*d)[1]};
}

bool Quad(const uint8_t* ram, const R5900Context& ctx, bool points) {
    const auto tex = ui_coverage::ReadIndexedTexture(&ctx);
    const auto texture = textures.find(tex.textureBase);
    if (texture == textures.end() || texture->second.format != tex.format) return false;
    const auto crop = points ? ReadRect<int16_t>(ram, getRegU32(&ctx, 8))
                             : ReadRect<int32_t>(ram, getRegU32(&ctx, 9));
    const auto destination = points ? ReadQuadPoints(ram, getRegU32(&ctx, 9))
                                    : ReadRect<int32_t>(ram, getRegU32(&ctx, 8));
    if (!crop || !destination) return false;
    const auto& version = texture->second;
    std::optional<UiKey> palette;
    if (tex.format == 0x13) {
        // Only the observed 32-bit CLUT mode with a zero palette offset is decoded.
        if (((GPR_U64((&ctx), 5) >> 51) & 0x3ff) != 0) return false;
        const auto clut = palettes.find(tex.paletteBase);
        if (clut == palettes.end()) return false;
        palette = clut->second.first;
        pending.RegisterPalette(*palette, clut->second.second);
    }
    if (!pending.Surfaces().contains(version.key)) {
        if (version.surface.pixels.size() > maxBytes - frameBytes) return false;
        pending.RegisterSurface(version.key, version.surface);
        frameBytes += version.surface.pixels.size();
    }
    return Draw(*destination, UiTexture{version.key, *crop, palette, std::nullopt, Color(getRegU32(&ctx, 7))});
}

} // namespace

void Submit(uint64_t pmode, uint64_t dispfb1, uint64_t dispfb2) {
    if (!Enabled()) return;
    std::optional<UiKey> displayTarget;
    const auto circuits = pmode & 3;
    if (circuits == 1 || circuits == 2) {
        const auto dispfb = circuits == 1 ? dispfb1 : dispfb2;
        // Cropped output and dual-circuit composition need their own GPU passes.
        if (((dispfb >> 9) & 0x3f) && ((dispfb >> 32) & 0x3fffff) == 0)
            displayTarget = Target(dispfb & 0x1ff);
    }
    if (std::exchange(overflow, false)) pending.Add(UiUnsupported{UiIssue::Capacity, 0});
    for (const auto producer : missingHooks)
        pending.Add(UiUnsupported{UiIssue::MissingHook, producer});
    auto next = std::make_shared<const Frame>(Frame{++generation, std::exchange(pending, {}), displayTarget});
    frameBytes = 0;
    std::lock_guard lock(publishedMutex);
    published.swap(next);
}

bool Enabled() {
    static const bool enabled = RuntimeSettings::Get("AOE2_GPU_UI") == "1";
    return enabled;
}

void MissingHook(uint32_t producer) {
    if (Enabled()) missingHooks.push_back(producer);
}

std::shared_ptr<const Frame> LatestFrame() {
    std::lock_guard lock(publishedMutex);
    return published;
}

void Observe(Entry entry, const uint8_t* ram, const R5900Context& ctx) {
    if (!Enabled()) return;
    const bool room = pending.Commands().size() < maxCommands;
    if (!room && entry != Entry::Upload && entry != Entry::TargetState) {
        overflow = true;
        return;
    }
    const auto reg = [&](unsigned index) { return getRegU32(&ctx, index); };
    UiIssue issue;
    switch (entry) {
    case Entry::Upload:
        if (Upload(ram, ctx)) return;
        issue = UiIssue::Upload;
        break;
    case Entry::TargetState: {
        const auto width = reg(7) & 0xffff;
        const auto height = reg(8) & 0xffff;
        targetBase = (reg(5) >> 11) & 0x1ff;
        targetClip = {0, 0, int32_t(width), int32_t(height)};
        if (width && height && width <= 2048 && height <= 2048) return;
        issue = UiIssue::Target;
        break;
    }
    case Entry::Fill:
        if (const auto rect = ReadRect<int32_t>(ram, reg(7)); rect && Draw(*rect, UiFill{Color(reg(6))}))
            return;
        issue = UiIssue::Fill;
        break;
    case Entry::Quad:
    case Entry::IndexedQuad:
        if (Quad(ram, ctx, entry == Entry::IndexedQuad)) return;
        issue = UiIssue::Quad;
        break;
    case Entry::Shape:
        // CT16 shape spans require their own source and target decoding. Retain the
        // call in order so a consumer cannot mistake this frame for complete.
        issue = UiIssue::Shape;
        break;
    case Entry::MemoryBlit:
        issue = UiIssue::Copy;
        break;
    case Entry::Submit:
    case Entry::Viewport:
    case Entry::Palette:
    case Entry::FontTransfer:
        return;
    }
    if (room)
        pending.Add(UiUnsupported{issue, ctx.pc, {reg(4), reg(5), reg(6), reg(7), reg(8), reg(9), reg(10), reg(11)}});
    else
        overflow = true;
}

} // namespace aoe2::game_hooks::ui_gpu
