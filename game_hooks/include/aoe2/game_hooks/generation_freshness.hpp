#pragma once
// Presentation-thread guard against composing a stale map. The newest rendered generation is
// stale when map passes keep starting but none has been sealed: either too many passes, or
// passes advanced and too much wall-clock time went by. Time and pass counts are injected.

#include <cstdint>

namespace aoe2::game_hooks::map_gpu {

class GenerationFreshness {
public:
    GenerationFreshness(uint64_t max_passes, int64_t max_age_ns) noexcept
        : max_passes_(max_passes), max_age_ns_(max_age_ns) {}

    /// A generation was just rendered.
    void NoteRendered(uint64_t guest_passes, int64_t now_ns) noexcept {
        passes_ = guest_passes;
        rendered_ns_ = now_ns;
    }

    /// True when no generation arrived although map passes keep running.
    bool Stale(uint64_t guest_passes, int64_t now_ns) const noexcept {
        const uint64_t since = guest_passes >= passes_ ? guest_passes - passes_ : 0;
        if (since == 0) return false;  // no passes counted (menu/loading): nothing to compare
        return since >= max_passes_ || now_ns - rendered_ns_ > max_age_ns_;
    }

private:
    uint64_t max_passes_;
    int64_t max_age_ns_;
    uint64_t passes_ = 0;
    int64_t rendered_ns_ = 0;
};

}  // namespace aoe2::game_hooks::map_gpu
