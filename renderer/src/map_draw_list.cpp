#include <aoe2/renderer/map_draw_list.hpp>

#include <algorithm>
#include <stdexcept>

namespace aoe2::renderer {
namespace {

// Largest guest map surface the expanded viewport allows (1920x917 rows of row table).
constexpr uint32_t kMaxExtent = 4096;

void RequireExtent(uint32_t width, uint32_t height) {
    if (width == 0 || height == 0 || width > kMaxExtent || height > kMaxExtent)
        throw std::invalid_argument("map draw: invalid extent");
}

ClipRect Intersect(const ClipRect& clip, uint32_t width, uint32_t height) noexcept {
    return {std::max(clip.left, 0), std::max(clip.top, 0),
            std::min(clip.right, int32_t(width)), std::min(clip.bottom, int32_t(height))};
}

void PaintFill(const MapDrawCommand& command, const ClipRect& area, std::span<uint8_t> target,
               uint32_t pitch) {
    for (int32_t y = area.top; y < area.bottom; ++y)
        std::fill_n(target.begin() + y * pitch + area.left, area.right - area.left, command.fill_index);
}

// Adds the shadow and outline texels skipped inside the clip to uncovered.
void PaintShape(const MapDrawCommand& command, const IndexedImage& image, const ClipRect& area,
                std::span<uint8_t> target, uint32_t pitch, UncoveredDraws& uncovered) {
    const int32_t top = std::max(area.top, command.y);
    const int32_t bottom = std::min(area.bottom, command.y + int32_t(image.Height()));
    const int32_t left = std::max(area.left, command.x);
    const int32_t right = std::min(area.right, command.x + int32_t(image.Width()));
    for (int32_t y = top; y < bottom; ++y) {
        for (int32_t x = left; x < right; ++x) {
            const uint32_t column = uint32_t(x - command.x);
            const uint32_t sx = command.mirror ? image.Width() - 1 - column : column;
            const uint32_t sy = uint32_t(y - command.y);
            const TexelClass texel = image.ClassAt(sx, sy);
            uint8_t& out = target[y * pitch + x];
            if (texel == TexelClass::Opaque) out = image.IndexAt(sx, sy);
            if (texel == TexelClass::PlayerColor) out = uint8_t(image.IndexAt(sx, sy) + command.player_base);
            if (texel == TexelClass::Shadow) ++uncovered.shadow_texels;
            if (texel == TexelClass::Outline) ++uncovered.outline_texels;
        }
    }
}

}  // namespace

IndexedImage::IndexedImage(uint32_t width, uint32_t height, std::vector<uint8_t> indices,
                           std::vector<TexelClass> classes)
    : width_(width), height_(height), indices_(std::move(indices)), classes_(std::move(classes)) {
    RequireExtent(width, height);
    const size_t texels = size_t(width) * height;
    if (indices_.size() != texels || classes_.size() != texels)
        throw std::invalid_argument("map draw: image span mismatch");
}

bool IndexedImage::HasClass(TexelClass texel_class) const noexcept {
    return std::find(classes_.begin(), classes_.end(), texel_class) != classes_.end();
}

MapDrawList::MapDrawList(uint64_t generation, uint32_t width, uint32_t height)
    : generation_(generation), width_(width), height_(height) {
    RequireExtent(width, height);
}

void MapDrawList::AddImage(uint64_t key, std::shared_ptr<const IndexedImage> image) {
    if (!image) throw std::invalid_argument("map draw: null image");
    const auto [it, inserted] = images_.emplace(key, image);
    if (!inserted && it->second != image) throw std::invalid_argument("map draw: image key reused");
}

void MapDrawList::Append(const MapDrawCommand& command) {
    if (sealed_) throw std::logic_error("map draw: append after seal");
    commands_.push_back(command);
}

const IndexedImage* MapDrawList::FindImage(uint64_t key) const noexcept {
    const auto it = images_.find(key);
    return it == images_.end() ? nullptr : it->second.get();
}

std::shared_ptr<const IndexedImage> MapDrawList::ShareImage(uint64_t key) const noexcept {
    const auto it = images_.find(key);
    return it == images_.end() ? nullptr : it->second;
}

UncoveredDraws RasterizeReference(const MapDrawList& list, std::span<uint8_t> target) {
    if (!list.Sealed()) throw std::invalid_argument("map draw: list not sealed");
    if (target.size() < size_t(list.Width()) * list.Height())
        throw std::invalid_argument("map draw: target too small");
    UncoveredDraws uncovered;
    for (const MapDrawCommand& command : list.Commands()) {
        const ClipRect area = Intersect(command.clip, list.Width(), list.Height());
        if (area.Empty()) { ++uncovered.empty_clips; continue; }
        if (command.kind == DrawKind::Fill) { PaintFill(command, area, target, list.Width()); continue; }
        const IndexedImage* image = list.FindImage(command.image);
        if (!image) { ++uncovered.missing_images; continue; }
        PaintShape(command, *image, area, target, list.Width(), uncovered);
    }
    return uncovered;
}

}  // namespace aoe2::renderer
