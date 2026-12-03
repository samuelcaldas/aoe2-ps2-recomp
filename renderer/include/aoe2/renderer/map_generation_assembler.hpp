#pragma once
// Assembles one guest map generation (the draws between entry and return of the map
// pass 0x31B6C0) into a self-contained MapDrawList whose first command restores the
// pixels each draw found ("initial"), so the reference and the GPU can both replay the
// generation and be compared with the guest's final pixels.

#include <aoe2/renderer/map_draw_list.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace aoe2::renderer {

/// One draw in surface coordinates with the pixels its rect held before it ran.
struct ScreenDraw {
    std::shared_ptr<const IndexedImage> image;
    MapDrawCommand command;       // x, y and clip in surface coordinates
    ClipRect rect;                // pixels the draw could touch
    std::vector<uint8_t> before;  // rect pixels before the draw, row-major
};

/// A sealed generation in local coordinates (origin = bounds.left/top).
struct SealedGeneration {
    uint64_t generation = 0;
    ClipRect bounds;               // surface coordinates covered by the draws
    MapDrawList list{0, 1, 1};     // initial restore + every draw, in emission order
    std::vector<uint8_t> guest;    // guest pixels at seal; meaningful where known
    std::vector<uint8_t> known;    // 1 where some draw could touch the pixel
    size_t draws = 0;
};

class MapGenerationAssembler {
public:
    /// Starts a generation; previous unsealed draws are dropped.
    void Begin(uint64_t generation);
    /// Adds a draw; returns false (and drops it) if its rect is empty or exceeds limits.
    bool Add(ScreenDraw draw);
    /// Builds the sealed generation reading final guest pixels through read_pixel(x, y).
    /// Returns nullopt when no draw was recorded.
    std::optional<SealedGeneration> Seal(const std::function<uint8_t(int32_t, int32_t)>& read_pixel);
    size_t PendingDraws() const noexcept { return draws_.size(); }

private:
    uint64_t generation_ = 0;
    std::vector<ScreenDraw> draws_;
};

/// Pixels where replay differs from the guest, counted only where known.
struct GenerationDiff {
    uint64_t compared = 0;
    uint64_t mismatched = 0;
};
GenerationDiff CompareWithGuest(const SealedGeneration& generation, const std::vector<uint8_t>& replay);

}  // namespace aoe2::renderer
