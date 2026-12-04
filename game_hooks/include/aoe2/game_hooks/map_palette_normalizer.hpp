#pragma once
// Pure palette normalisation shared by every map snapshot (full or palette-only).
// All-zero palette -> reuse the last good one; palette with no alpha at all -> mark the
// non-black entries half-opaque; otherwise remember it as the last good palette.

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace aoe2::game_hooks::map_view {

inline constexpr size_t kMapPaletteBytes = 1024;
inline constexpr uint8_t kMapPaletteFallbackAlpha = 0x80;

/// Normalises `palette` in place; updates `last_palette`/`has_last_palette` when it is usable.
inline void NormalizeMapPalette(std::array<uint8_t, kMapPaletteBytes>& palette,
                                std::array<uint8_t, kMapPaletteBytes>& last_palette,
                                bool& has_last_palette) noexcept {
    bool all_zero = true;
    for (uint8_t byte : palette) {
        if (byte != 0) { all_zero = false; break; }
    }
    if (all_zero) {
        if (has_last_palette) palette = last_palette;
        return;
    }
    size_t opaque_count = 0;
    for (size_t i = 0; i < 256; ++i) opaque_count += (palette[i * 4 + 3] != 0);
    if (opaque_count == 0) {
        for (size_t i = 0; i < 256; ++i) {
            if (palette[i * 4 + 0] != 0 || palette[i * 4 + 1] != 0 || palette[i * 4 + 2] != 0)
                palette[i * 4 + 3] = kMapPaletteFallbackAlpha;
        }
    }
    last_palette = palette;
    has_last_palette = true;
}

}  // namespace aoe2::game_hooks::map_view
