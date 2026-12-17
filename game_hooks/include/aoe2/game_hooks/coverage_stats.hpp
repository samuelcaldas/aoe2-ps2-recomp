#pragma once
// Coverage of a sealed generation: bounding box of the union of its draw clips (clamped to
// the surface) and how many surface rows any clip touches. Used to make partial guest passes
// (dirty rects) visible in the periodic [map-gpu] log. Cost is O(draws + surface rows).

#include <algorithm>
#include <cstdint>
#include <vector>

namespace aoe2::game_hooks::map_gpu {

struct CoverageStats {
    int32_t left = 0, top = 0, right = 0, bottom = 0;  // empty when right <= left
    uint32_t rows_touched = 0, surface_rows = 0, surface_width = 0;
};

/// `clip_of(item)` returns an object with int32 left/top/right/bottom (exclusive right/bottom).
/// `scratch` is reused between calls so steady state allocates nothing.
template <class Range, class ClipOf>
CoverageStats ComputeCoverage(const Range& items, ClipOf clip_of, uint32_t width, uint32_t height,
                              std::vector<int32_t>& scratch) {
    CoverageStats stats;
    stats.surface_rows = height;
    stats.surface_width = width;
    scratch.assign(size_t(height) + 1, 0);
    bool any = false;
    for (const auto& item : items) {
        const auto clip = clip_of(item);
        const int32_t left = std::max<int32_t>(clip.left, 0), top = std::max<int32_t>(clip.top, 0);
        const int32_t right = std::min<int32_t>(clip.right, int32_t(width));
        const int32_t bottom = std::min<int32_t>(clip.bottom, int32_t(height));
        if (right <= left || bottom <= top) continue;
        if (!any) stats.left = left, stats.top = top, stats.right = right, stats.bottom = bottom;
        any = true;
        stats.left = std::min(stats.left, left);
        stats.top = std::min(stats.top, top);
        stats.right = std::max(stats.right, right);
        stats.bottom = std::max(stats.bottom, bottom);
        ++scratch[size_t(top)];
        --scratch[size_t(bottom)];
    }
    int32_t depth = 0;
    for (uint32_t row = 0; row < height; ++row) {
        depth += scratch[row];
        if (depth > 0) ++stats.rows_touched;
    }
    return stats;
}

}  // namespace aoe2::game_hooks::map_gpu
