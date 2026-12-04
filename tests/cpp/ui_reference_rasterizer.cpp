#include "ui_reference_rasterizer.hpp"

#include <algorithm>

namespace aoe2::renderer::test {
namespace {

int SampleCoordinate(int pixel, int start, int end, int low, int high) {
    return low + ((2 * (int64_t(pixel) - start) + 1) * (high - low)) /
                     (2 * (int64_t(end) - start));
}

UiColor Sample(const UiDrawList& list, const UiPixels& targets, const UiTexture& texture, int x, int y) {
    const auto& source = list.Surfaces().at(texture.source);
    const auto index = y * source.width + x;
    switch (source.format) {
    case UiFormat::Indexed8:
        return list.Palettes().at(*texture.palette)[source.pixels[index]];
    case UiFormat::RenderTarget:
        return targets.at(texture.source)[index];
    case UiFormat::Rgba8: {
        const auto* rgba = source.pixels.data() + index * 4;
        return {rgba[0], rgba[1], rgba[2], rgba[3]};
    }
    case UiFormat::Rgb5551: {
        const auto color = source.pixels[index * 2] | (unsigned(source.pixels[index * 2 + 1]) << 8);
        const auto expand = [](unsigned channel) { return uint8_t((channel << 3) | (channel >> 2)); };
        return {expand(color & 31), expand((color >> 5) & 31), expand((color >> 10) & 31),
                uint8_t(color & 0x8000 ? 255 : 0)};
    }
    }
    return {};
}

} // namespace

std::optional<UiPixels> RasterizeUi(const UiDrawList& list) {
    UiPixels targets;
    for (const auto& [key, surface] : list.Surfaces()) {
        if (surface.format == UiFormat::RenderTarget)
            targets[key].resize(surface.width * surface.height);
    }
    for (const auto& command : list.Commands()) {
        const auto* draw = std::get_if<UiDraw>(&command);
        if (!draw) return std::nullopt;
        const auto& bounds = draw->destination;
        const auto& clip = draw->clip;
        const auto& target = list.Surfaces().at(draw->target);
        auto& pixels = targets.at(draw->target);
        const auto* texture = std::get_if<UiTexture>(&draw->operation);
        // Read overlapping copies from the pre-command surface.
        std::vector<UiColor> previous;
        if (texture && texture->source == draw->target) previous = pixels;
        for (int y = std::max({0, bounds.top, clip.top});
             y < std::min({int(target.height), bounds.bottom, clip.bottom}); ++y) {
            for (int x = std::max({0, bounds.left, clip.left});
                 x < std::min({int(target.width), bounds.right, clip.right}); ++x) {
                UiColor color;
                if (texture) {
                    const auto& crop = texture->crop;
                    const int sx = SampleCoordinate(x, bounds.left, bounds.right, crop.left, crop.right);
                    const int sy = SampleCoordinate(y, bounds.top, bounds.bottom, crop.top, crop.bottom);
                    color = previous.empty() ? Sample(list, targets, *texture, sx, sy)
                                             : previous[sy * target.width + sx];
                    if (texture->colorKey == color) continue;
                    for (size_t channel = 0; channel < color.size(); ++channel)
                        color[channel] = std::min(255, color[channel] * texture->modulation[channel] / 128);
                } else {
                    color = std::get<UiFill>(draw->operation).color;
                }
                pixels[y * target.width + x] = color;
            }
        }
    }
    return targets;
}

} // namespace aoe2::renderer::test
