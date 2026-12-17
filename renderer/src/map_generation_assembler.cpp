#include <aoe2/renderer/map_generation_assembler.hpp>

#include <algorithm>

namespace aoe2::renderer {
namespace {

constexpr int32_t kMaxExtent = 2048;

ClipRect Union(const std::vector<ScreenDraw>& draws) {
    ClipRect bounds = draws.front().rect;
    for (const ScreenDraw& draw : draws) {
        bounds.left = std::min(bounds.left, draw.rect.left);
        bounds.top = std::min(bounds.top, draw.rect.top);
        bounds.right = std::max(bounds.right, draw.rect.right);
        bounds.bottom = std::max(bounds.bottom, draw.rect.bottom);
    }
    return bounds;
}

// The first pixel value each draw found becomes the generation's initial state.
void FirstSeen(const std::vector<ScreenDraw>& draws, const ClipRect& bounds, std::vector<uint8_t>& initial,
               std::vector<uint8_t>& known) {
    const int32_t width = bounds.right - bounds.left;
    for (const ScreenDraw& draw : draws) {
        const int32_t rect_width = draw.rect.right - draw.rect.left;
        for (int32_t y = draw.rect.top; y < draw.rect.bottom; ++y) {
            for (int32_t x = draw.rect.left; x < draw.rect.right; ++x) {
                const size_t at = size_t(y - bounds.top) * width + size_t(x - bounds.left);
                if (known[at]) continue;
                known[at] = 1;
                initial[at] = draw.before[size_t(y - draw.rect.top) * rect_width + size_t(x - draw.rect.left)];
            }
        }
    }
}

MapDrawCommand Shifted(MapDrawCommand command, const ClipRect& bounds, uint64_t key) {
    command.image = key;
    command.x -= bounds.left;
    command.y -= bounds.top;
    command.clip = {command.clip.left - bounds.left, command.clip.top - bounds.top,
                    command.clip.right - bounds.left, command.clip.bottom - bounds.top};
    return command;
}

}  // namespace

void MapGenerationAssembler::Begin(uint64_t generation) {
    generation_ = generation;
    draws_.clear();
}

bool MapGenerationAssembler::Add(ScreenDraw draw) {
    const ClipRect& r = draw.rect;
    const bool valid = !r.Empty() && r.left >= 0 && r.top >= 0 && r.right <= kMaxExtent && r.bottom <= kMaxExtent &&
                       draw.image && draw.before.size() == size_t(r.right - r.left) * size_t(r.bottom - r.top);
    if (valid) draws_.push_back(std::move(draw));
    return valid;
}

std::optional<SealedGeneration> MapGenerationAssembler::Seal(const std::function<uint8_t(int32_t, int32_t)>& read_pixel) {
    if (draws_.empty()) return std::nullopt;
    const ClipRect bounds = Union(draws_);
    const uint32_t width = uint32_t(bounds.right - bounds.left), height = uint32_t(bounds.bottom - bounds.top);
    std::vector<uint8_t> initial(size_t(width) * height, 0), known(size_t(width) * height, 0);
    FirstSeen(draws_, bounds, initial, known);
    std::vector<TexelClass> classes(known.size());
    std::vector<uint8_t> guest(known.size(), 0);
    for (size_t i = 0; i < known.size(); ++i) {
        classes[i] = known[i] ? TexelClass::Opaque : TexelClass::Transparent;
        if (known[i]) guest[i] = read_pixel(bounds.left + int32_t(i % width), bounds.top + int32_t(i / width));
    }
    SealedGeneration sealed{generation_, bounds, MapDrawList(generation_, width, height), std::move(guest),
                            std::move(known), draws_.size()};
    sealed.list.AddImage(0, std::make_shared<IndexedImage>(width, height, std::move(initial), std::move(classes)));
    MapDrawCommand restore;
    restore.clip = {0, 0, int32_t(width), int32_t(height)};
    sealed.list.Append(restore);
    for (size_t i = 0; i < draws_.size(); ++i) {
        sealed.list.AddImage(i + 1, draws_[i].image);
        sealed.list.Append(Shifted(draws_[i].command, bounds, i + 1));
    }
    sealed.list.Seal();
    draws_.clear();
    return sealed;
}

GenerationDiff CompareWithGuest(const SealedGeneration& generation, const std::vector<uint8_t>& replay) {
    GenerationDiff diff;
    for (size_t i = 0; i < generation.known.size() && i < replay.size(); ++i) {
        if (!generation.known[i]) continue;
        ++diff.compared;
        diff.mismatched += replay[i] != generation.guest[i];
    }
    return diff;
}

}  // namespace aoe2::renderer
