#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace aoe2::platform::switch_env {

// 1785 MHz is the clock Horizon itself uses in its boost mode; games get 1020 MHz unless they ask.
inline constexpr uint32_t kStockCpuHz = 1'020'000'000u;
inline constexpr uint32_t kBoostCpuHz = 1'785'000'000u;

// Clock named by the AOE2_SWITCH_CPU_MHZ setting: unset or unusable text gives the boost clock, 0 leaves the
// system's clock alone, anything else is limited to the stock..boost range.
uint32_t CpuClockFromSetting(const std::optional<std::string>& megahertz);

// Holds the CPU at `hz` until it is released. The system resets the clock when the console docks, undocks or wakes,
// so the request is repeated on those events. Does nothing for 0 Hz or outside the Switch.
class CpuClock {
public:
    static CpuClock& Instance();
    void Hold(uint32_t hz);
    void Release();
    void Apply() const;

private:
    uint32_t hz_{0};
};

} // namespace aoe2::platform::switch_env
