#pragma once

#include "runtime/runtime_settings.h"

#include <atomic>
#include <cstdint>
#include <iostream>
#include <memory>
#include <syncstream>

namespace aoe2::renderer { class MapDrawList; }

namespace aoe2::game_hooks::map_gpu {

// Called on the guest thread during map submission.
bool StrictCaptureInProgress() noexcept;
std::shared_ptr<const renderer::MapDrawList> StrictDrawList(uint32_t source, uint32_t pitch,
                                                           uint32_t height);

inline bool strict_requested() {
#if defined(__linux__) && !defined(__ANDROID__)
    static const bool enabled = RuntimeSettings::Get("AOE2_GPU_STRICT") == "1" &&
                                RuntimeSettings::Get("AOE2_MAP_GPU") == "1";
    return enabled;
#else
    return false;
#endif
}

inline bool strict_enabled() {
#if defined(AOE2_EXPERIMENTAL_NATIVE_GRAPHICS) && defined(AOE2_HAS_GLES)
    return strict_requested();
#else
    return false;
#endif
}

inline void strict_failure(const char* reason) {
    static std::atomic<uint64_t> failures{0};
    const auto count = failures.fetch_add(1, std::memory_order_relaxed) + 1;
    std::osyncstream(std::cerr) << "[gpu-strict] FAIL count=" << count << ' ' << reason << '\n';
}

// A rejected pass invalidates every older map target until a newer pass seals.
inline std::atomic<uint64_t> rejected_pass{0};

}  // namespace aoe2::game_hooks::map_gpu
