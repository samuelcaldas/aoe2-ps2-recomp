#pragma once
// Per-pass decision for skipping the guest span loop (AOE2_MAP_GPU_SKIP_CPU=1). The decision
// is fixed when the pass starts, so a pass never mixes captured-and-skipped draws with
// unskipped ones by choice. A draw that cannot be captured in a skipping pass still runs
// the original and marks the pass invalid: its generation is dropped, never sealed.

namespace aoe2::game_hooks::map_gpu {

class SkipPassPolicy {
public:
    /// Guest thread, at map pass entry. `allowed` = setting on and GPU frames presented recently.
    /// `previous_clean` = the pass before sealed with no new foreign surface, decode failure or
    /// stray 0x17DDE0 call; skipping starts only after a clean capture.
    void BeginPass(bool allowed, bool previous_clean = true) noexcept {
        skipping_ = allowed && previous_clean;
        invalid_ = false;
        yielded_ = false;
        skipped_any_ = false;
    }

    /// Guest thread, per span-loop call inside the pass. True: skip the original.
    bool ShouldSkipDraw(bool captured) noexcept {
        if (!skipping_ || yielded_) return false;  // after a yield the rest of the pass runs the original
        if (captured) {
            skipped_any_ = true;
            return true;
        }
        invalid_ = true;
        return false;
    }

    /// Guest thread: the pass yielded to the scheduler before returning. Returns true when
    /// draws were already skipped, i.e. the guest surface of this pass is incomplete.
    bool NotePassYielded() noexcept {
        yielded_ = true;
        return skipping_ && skipped_any_;
    }

    /// True when a skipping pass had a draw it could not capture (generation must be dropped).
    bool MustDropGeneration() const noexcept { return skipping_ && invalid_; }

    bool Skipping() const noexcept { return skipping_; }

private:
    bool skipping_ = false;
    bool invalid_ = false, yielded_ = false, skipped_any_ = false;
};

}  // namespace aoe2::game_hooks::map_gpu
