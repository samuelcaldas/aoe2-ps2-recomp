#pragma once
#include <aoe2/renderer/map_view_layout.hpp>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace aoe2::renderer {
using MapPalette = std::array<std::array<uint8_t, 4>, 256>;
struct RgbaFrameView {
    std::span<const uint8_t> pixels;
    uint32_t width, height, strideBytes;
};
struct IndexedLayerView {
    std::span<const uint8_t> indices;
    uint32_t width, height, pitch;
};

// Blit a KCET indexed layer using the palette's 0..128 alpha into a clipped RGBA target.
bool PaintIndexedLayer(std::span<uint8_t> output, uint32_t outputWidth, uint32_t outputHeight,
                       IndexedLayerView layer, const MapPalette& palette, int32_t left, int32_t top) noexcept;

/// Rows of an output frame that PaintHudOverlay wrote (full-width, contiguous).
struct RowRange {
    uint32_t first, count;
};

/// Writes only the legacy HUD bands into output (output_width*output_height RGBA, row-major,
/// caller-owned and zero-initialised once: everything outside the bands stays transparent so a
/// GPU map layer shows through). Returns the bands' row ranges; empty on validation failure.
std::vector<RowRange> PaintHudOverlay(std::span<uint8_t> output, RgbaFrameView legacy, const MapViewLayout& layout) noexcept;

struct MapFrameSnapshot {
    uint32_t width, height, pitch;
    std::vector<uint8_t> indices;
    MapPalette palette;
    MapViewLayout layout;
};
struct ComposedMapFrame {
    std::shared_ptr<const std::vector<uint8_t>> pixels;
    uint32_t width, height, strideBytes;
};
class MapViewCompositor {
public:
    /// Compose immutable effective-RGBA palette pixels and complete legacy HUD bands; throws for invalid bounds.
    static ComposedMapFrame Compose(RgbaFrameView legacy, const MapFrameSnapshot& snapshot);

    /// Compose immutable effective-RGBA palette pixels and complete legacy HUD bands; returns nullopt on validation failure without throwing.
    static std::optional<ComposedMapFrame> TryCompose(RgbaFrameView legacy, const MapFrameSnapshot& snapshot) noexcept;

    /// Map-only native frame. Unimplemented HUD and menu regions remain black.
    static std::optional<ComposedMapFrame> TryComposeNativeMap(const MapFrameSnapshot& snapshot) noexcept;

    /// Compose UI-only native frame for menus/boot/dialogs, fitting/centering into the output extent without touching GS.
    static std::optional<ComposedMapFrame> TryComposeUi(RgbaFrameView ui, uint32_t output_width, uint32_t output_height) noexcept;
};
}
