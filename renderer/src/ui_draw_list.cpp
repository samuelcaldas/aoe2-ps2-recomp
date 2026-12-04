#include <aoe2/renderer/ui_draw_list.hpp>

namespace aoe2::renderer {

bool UiDrawList::RegisterSurface(UiKey key, UiSurface surface) {
    if (!surface.width || !surface.height || surface.width > 2048 || surface.height > 2048)
        return false;
    size_t stride = 0;
    switch (surface.format) {
    case UiFormat::Indexed8: stride = 1; break;
    case UiFormat::Rgb5551: stride = 2; break;
    case UiFormat::Rgba8: stride = 4; break;
    case UiFormat::RenderTarget: break;
    }
    if (surface.pixels.size() != surface.width * surface.height * stride) return false;
    return surfaces_.try_emplace(key, std::move(surface)).second;
}

bool UiDrawList::RegisterPalette(UiKey key, UiPalette palette) {
    return palettes_.try_emplace(key, std::move(palette)).second;
}

bool UiDrawList::Add(UiDraw draw) {
    const auto target = surfaces_.find(draw.target);
    if (target == surfaces_.end() || target->second.format != UiFormat::RenderTarget ||
        draw.destination.Empty()) return false;
    if (const auto* texture = std::get_if<UiTexture>(&draw.operation)) {
        const auto source = surfaces_.find(texture->source);
        const auto& crop = texture->crop;
        if (source == surfaces_.end() || crop.Empty() || crop.left < 0 || crop.top < 0 ||
            crop.right > int32_t(source->second.width) || crop.bottom > int32_t(source->second.height))
            return false;
        if (source->second.format == UiFormat::Indexed8 &&
            (!texture->palette || !palettes_.contains(*texture->palette))) return false;
    }
    commands_.emplace_back(std::move(draw));
    return true;
}

} // namespace aoe2::renderer
