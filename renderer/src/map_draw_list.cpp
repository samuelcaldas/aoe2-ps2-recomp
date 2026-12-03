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

struct Paint {
    const MapDrawCommand& command;
    const ClipRect& area;
    const std::vector<uint8_t>* coverage;       // null: whole clip visible
    const std::array<uint8_t, 256>* lut;        // null: shadow texels skipped
    std::span<uint8_t> target;
    uint32_t pitch;
    UncoveredDraws& uncovered;

    bool Visible(int32_t x, int32_t y) const {
        return !coverage || (*coverage)[size_t(y) * pitch + size_t(x)] != 0;
    }
    // Guest pass B: byte (x&3) of word (y&3) selects the AND and OR constants.
    uint8_t Mask(uint8_t value, int32_t x, int32_t y) const {
        if (!command.masked) return value;
        const unsigned shift = 8u * unsigned(x & 3);
        const uint8_t keep = uint8_t(command.mask_word[y & 3] >> shift);
        const uint8_t force = uint8_t(command.or_word[y & 3] >> shift);
        return uint8_t((value & keep) | force);
    }
    void Write(int32_t x, int32_t y, uint8_t value) const {
        target[size_t(y) * pitch + size_t(x)] = Mask(value, x, y);
    }
};

void PaintFill(const Paint& paint) {
    for (int32_t y = paint.area.top; y < paint.area.bottom; ++y)
        for (int32_t x = paint.area.left; x < paint.area.right; ++x)
            if (paint.Visible(x, y)) paint.Write(x, y, paint.command.fill_index);
}

void PaintTexel(const Paint& paint, TexelClass texel, uint8_t index, int32_t x, int32_t y) {
    const MapDrawCommand& command = paint.command;
    switch (texel) {
    case TexelClass::Opaque: paint.Write(x, y, index); return;
    case TexelClass::PlayerColor: paint.Write(x, y, uint8_t(index | command.player_base)); return;
    case TexelClass::Outline0:
        if (command.outline_mask & 1) paint.Write(x, y, command.outline_color[0]);
        return;
    case TexelClass::Outline1:
        if (command.outline_mask & 2) paint.Write(x, y, command.outline_color[1]);
        return;
    case TexelClass::Shadow: {
        if (!paint.lut) { ++paint.uncovered.shadow_texels; return; }
        uint8_t& out = paint.target[size_t(y) * paint.pitch + size_t(x)];
        out = (*paint.lut)[out];
        return;
    }
    case TexelClass::Transparent: return;
    }
}

void PaintShape(const Paint& paint, const IndexedImage& image) {
    const MapDrawCommand& command = paint.command;
    const int32_t top = std::max(paint.area.top, command.y);
    const int32_t bottom = std::min(paint.area.bottom, command.y + int32_t(image.Height()));
    const int32_t left = std::max(paint.area.left, command.x);
    const int32_t right = std::min(paint.area.right, command.x + int32_t(image.Width()));
    for (int32_t y = top; y < bottom; ++y) {
        for (int32_t x = left; x < right; ++x) {
            if (!paint.Visible(x, y)) continue;
            const uint32_t column = uint32_t(x - command.x);
            const uint32_t sx = command.mirror ? image.Width() - 1 - column : column;
            const uint32_t sy = uint32_t(y - command.y);
            PaintTexel(paint, image.ClassAt(sx, sy), image.IndexAt(sx, sy), x, y);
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

void MapDrawList::AddRegion(RegionId id, std::shared_ptr<const std::vector<uint8_t>> coverage) {
    if (id == 0 || !coverage || coverage->size() != size_t(width_) * height_)
        throw std::invalid_argument("map draw: invalid region");
    if (!regions_.emplace(id, std::move(coverage)).second)
        throw std::invalid_argument("map draw: region id reused");
}

void MapDrawList::AddLut(LutId id, const std::array<uint8_t, 256>& table) {
    if (id == 0 || !luts_.emplace(id, table).second) throw std::invalid_argument("map draw: invalid lut id");
}

const std::vector<uint8_t>* MapDrawList::FindRegion(RegionId id) const noexcept {
    const auto it = regions_.find(id);
    return it == regions_.end() ? nullptr : it->second.get();
}

const std::array<uint8_t, 256>* MapDrawList::FindLut(LutId id) const noexcept {
    const auto it = luts_.find(id);
    return it == luts_.end() ? nullptr : &it->second;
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
        const std::vector<uint8_t>* coverage = command.region ? list.FindRegion(command.region) : nullptr;
        if (command.region && !coverage) { ++uncovered.missing_regions; continue; }
        const Paint paint{command, area, coverage, command.shadow_lut ? list.FindLut(command.shadow_lut) : nullptr,
                          target, list.Width(), uncovered};
        if (command.kind == DrawKind::Fill) { PaintFill(paint); continue; }
        const IndexedImage* image = list.FindImage(command.image);
        if (!image) { ++uncovered.missing_images; continue; }
        PaintShape(paint, *image);
    }
    return uncovered;
}

}  // namespace aoe2::renderer
