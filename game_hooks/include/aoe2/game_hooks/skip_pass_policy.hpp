#pragma once
// Per-pass decision for skipping the guest span loop (AOE2_MAP_GPU_SKIP_CPU=1). The decision
// is fixed when the pass starts, so a pass never mixes captured-and-skipped draws with
// unskipped ones by choice. A draw that cannot be captured in a skipping pass still runs
// the original and marks the pass invalid: its generation is dropped, never sealed.

namespace aoe2::game_hooks::map_gpu {

class SkipPassPolicy {
public:
    /// Guest thread, at map pass entry. `allowed` = setting on and GPU frames presented recently.
    void BeginPass(bool allowed) noexcept {
        skipping_ = allowed;
        invalid_ = false;
    }

    /// Guest thread, per span-loop call inside the pass. True: skip the original.
    bool ShouldSkipDraw(bool captured) noexcept {
        if (!skipping_) return false;
        if (captured) return true;
        invalid_ = true;
        return false;
    }

    /// True when a skipping pass had a draw it could not capture (generation must be dropped).
    bool MustDropGeneration() const noexcept { return skipping_ && invalid_; }

    bool Skipping() const noexcept { return skipping_; }

private:
    bool skipping_ = false;
    bool invalid_ = false;
};

}  // namespace aoe2::game_hooks::map_gpu
