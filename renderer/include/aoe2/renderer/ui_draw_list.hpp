#pragma once

#include <aoe2/renderer/map_draw_list.hpp>

#include <optional>
#include <variant>

namespace aoe2::renderer {

using UiKey = uint64_t;
using UiColor = std::array<uint8_t, 4>;
using UiPalette = std::array<UiColor, 256>;

enum class UiFormat { Indexed8, Rgb5551, Rgba8, RenderTarget };

struct UiSurface {
    uint32_t width, height;
    UiFormat format;
    std::vector<uint8_t> pixels;
};

struct UiFill {
    UiColor color;
};

// Rectangles use half-open pixel coordinates. Sampling is nearest at pixel centers.
struct UiTexture {
    UiKey source;
    ClipRect crop;
    std::optional<UiKey> palette;
    std::optional<UiColor> colorKey;
    UiColor modulation{128, 128, 128, 128}; // 128 is unity
};

struct UiDraw {
    UiKey target;
    ClipRect destination;
    ClipRect clip;
    std::variant<UiFill, UiTexture> operation;
};

enum class UiIssue { Upload, Quad, Fill, Shape, Copy, Target, MissingHook, Capacity };

struct UiUnsupported {
    UiIssue issue;
    uint32_t producer;
    std::array<uint32_t, 8> arguments{};
};

class UiDrawList {
public:
    bool RegisterSurface(UiKey key, UiSurface surface);
    bool RegisterPalette(UiKey key, UiPalette palette);
    bool Add(UiDraw draw);
    void Add(UiUnsupported draw) { commands_.emplace_back(draw); }

    const auto& Surfaces() const { return surfaces_; }
    const auto& Palettes() const { return palettes_; }
    const auto& Commands() const { return commands_; }

private:
    std::unordered_map<UiKey, UiSurface> surfaces_;
    std::unordered_map<UiKey, UiPalette> palettes_;
    std::vector<std::variant<UiDraw, UiUnsupported>> commands_;
};

} // namespace aoe2::renderer
