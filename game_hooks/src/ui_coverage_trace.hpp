#pragma once

#include "ps2_runtime.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string_view>

namespace aoe2::game_hooks::ui_coverage {

inline bool Enabled() {
    static const bool enabled = [] {
        const char* value = std::getenv("AOE2_UI_COVERAGE_TRACE");
        return value && std::string_view(value) == "1";
    }();
    return enabled;
}

template<class T = uint32_t>
T Read(const uint8_t* ram, uint32_t base, uint32_t offset = 0) {
    T value{};
    if (base && offset <= PS2_RAM_SIZE - sizeof(T) &&
        base <= PS2_RAM_SIZE - sizeof(T) - offset)
        std::memcpy(&value, ram + base + offset, sizeof(T));
    return value;
}

// One sequence across both modules. A submit starts a new observation interval,
// even when it does not result in a displayed frame.
inline std::mutex outputMutex;
inline unsigned long long sequence = 0;
inline unsigned long long submit = 0;

template<class... Args>
void Record(const char* event, const R5900Context* ctx, const char* fields, Args... args) {
    char details[512];
    std::snprintf(details, sizeof(details), fields, args...);
    std::lock_guard lock(outputMutex);
    if (std::string_view(event) == "submit") ++submit;
    std::fprintf(stderr, "[ui-coverage] seq=%llu submit=%llu event=%s ra=%08x %s\n",
                 ++sequence, submit, event, getRegU32(ctx, 31), details);
}

} // namespace aoe2::game_hooks::ui_coverage
