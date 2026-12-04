#pragma once
// Lock-free "a GPU frame was presented very recently" signal. It is wall-clock based, so it
// expires when map passes stop (menu, loading) or when composes fail: any doubt means the
// guest path is used. Time is injected so expiry can be unit-tested.

#include <atomic>
#include <cstdint>

namespace aoe2::game_hooks::map_gpu {

class PresentedSignal {
public:
    explicit PresentedSignal(int64_t window_ns) noexcept : window_ns_(window_ns) {}

    /// Presentation thread: a GPU frame was composed at `now_ns` (must be > 0).
    void Mark(int64_t now_ns) noexcept { marked_ns_.store(now_ns, std::memory_order_relaxed); }

    /// Presentation thread: a compose failed or the GPU path was not used.
    void Clear() noexcept { marked_ns_.store(0, std::memory_order_relaxed); }

    /// Any thread.
    bool Recent(int64_t now_ns) const noexcept {
        const int64_t marked = marked_ns_.load(std::memory_order_relaxed);
        return marked > 0 && now_ns >= marked && now_ns - marked < window_ns_;
    }

private:
    int64_t window_ns_;
    std::atomic<int64_t> marked_ns_{0};
};

}  // namespace aoe2::game_hooks::map_gpu
