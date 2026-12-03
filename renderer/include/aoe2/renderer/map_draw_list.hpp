#pragma once
// Ordered map draw commands captured from the guest's map pass (0x31EEC0) so a GPU
// can rasterize terrain and sprites instead of the software span loop (0x17E350).
// Contract: docs/plans/gs-independent-rendering.md (task 5) and the T1 report.

#include <cstdint>
#include <memory>
#include <span>
#include <unordered_map>
#include <vector>

namespace aoe2::renderer {

/// Per-texel class of a decoded shape frame. Only classes listed here are rasterized.
enum class TexelClass : uint8_t {
    Transparent = 0,  // skipped pixel
    Opaque = 1,       // writes its index
    PlayerColor = 2,  // writes index + player color base
    Shadow = 3,       // remaps the destination: not rasterized yet (counted as unsupported)
    Outline = 4,      // outline drawn behind occluders: not rasterized yet (counted as unsupported)
};

/// A decoded shape frame: one palette index and one class per texel, row-major.
class IndexedImage {
public:
    /// Throws std::invalid_argument for zero/oversized extents or mismatched spans.
    IndexedImage(uint32_t width, uint32_t height, std::vector<uint8_t> indices,
                 std::vector<TexelClass> classes);

    uint32_t Width() const noexcept { return width_; }
    uint32_t Height() const noexcept { return height_; }
    uint8_t IndexAt(uint32_t x, uint32_t y) const noexcept { return indices_[y * width_ + x]; }
    TexelClass ClassAt(uint32_t x, uint32_t y) const noexcept { return classes_[y * width_ + x]; }
    bool HasClass(TexelClass texel_class) const noexcept;

private:
    uint32_t width_;
    uint32_t height_;
    std::vector<uint8_t> indices_;
    std::vector<TexelClass> classes_;
};

struct ClipRect {
    int32_t left = 0, top = 0, right = 0, bottom = 0;  // half-open [left,right) x [top,bottom)
    bool Empty() const noexcept { return right <= left || bottom <= top; }
};

/// Where the guest issued the draw. Both kinds share one emission sequence.
enum class DrawSource : uint8_t { Immediate = 0, Flush = 1 };

enum class DrawKind : uint8_t { Shape = 0, Fill = 1 };

struct MapDrawCommand {
    DrawKind kind = DrawKind::Shape;
    DrawSource source = DrawSource::Immediate;
    uint64_t image = 0;          // key into the generation's image table (shapes only)
    int32_t x = 0, y = 0;        // destination of the image's top-left texel (hotspot applied)
    bool mirror = false;         // horizontal flip
    uint8_t player_base = 0;     // added to PlayerColor texels
    uint8_t fill_index = 0;      // fills only
    ClipRect clip{};
};

/// Draw outcomes the GPU path does not reproduce. Strict mode fails on shadow texels
/// and missing images; empty clips are legitimate off-screen draws and only counted.
struct UncoveredDraws {
    uint32_t shadow_texels = 0;
    uint32_t outline_texels = 0;
    uint32_t missing_images = 0;
    uint32_t empty_clips = 0;
};

/// One sealed generation: target extent, images and commands in guest emission order.
class MapDrawList {
public:
    /// Throws std::invalid_argument for an empty or oversized target.
    MapDrawList(uint64_t generation, uint32_t width, uint32_t height);

    /// Registers a decoded image under key; re-registering a key with a different image throws.
    void AddImage(uint64_t key, std::shared_ptr<const IndexedImage> image);
    /// Appends in emission order; throws std::logic_error once sealed.
    void Append(const MapDrawCommand& command);
    void Seal() noexcept { sealed_ = true; }

    uint64_t Generation() const noexcept { return generation_; }
    uint32_t Width() const noexcept { return width_; }
    uint32_t Height() const noexcept { return height_; }
    bool Sealed() const noexcept { return sealed_; }
    std::span<const MapDrawCommand> Commands() const noexcept { return commands_; }
    const IndexedImage* FindImage(uint64_t key) const noexcept;
    /// Shared ownership for consumers (GPU caches) that outlive this list.
    std::shared_ptr<const IndexedImage> ShareImage(uint64_t key) const noexcept;

private:
    uint64_t generation_;
    uint32_t width_;
    uint32_t height_;
    bool sealed_ = false;
    std::vector<MapDrawCommand> commands_;
    std::unordered_map<uint64_t, std::shared_ptr<const IndexedImage>> images_;
};

/// Reference rasterizer: the exact per-pixel result the GPU renderer must match.
/// Writes palette indices into target (pitch = list width); returns uncovered draws.
/// Throws std::invalid_argument if the list is not sealed or target is too small.
UncoveredDraws RasterizeReference(const MapDrawList& list, std::span<uint8_t> target);

}  // namespace aoe2::renderer
