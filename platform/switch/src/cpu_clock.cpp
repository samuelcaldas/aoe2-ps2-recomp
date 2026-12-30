#include "aoe2/platform/switch/cpu_clock.hpp"

#include <algorithm>
#include <charconv>
#include <iostream>

#if defined(__SWITCH__)
#include <switch.h>
#endif

namespace aoe2::platform::switch_env {

uint32_t CpuClockFromSetting(const std::optional<std::string>& megahertz) {
    if (!megahertz) {
        return kBoostCpuHz;
    }
    uint32_t value = 0;
    const char* end = megahertz->data() + megahertz->size();
    const auto parsed = std::from_chars(megahertz->data(), end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end) {
        return kBoostCpuHz;
    }
    if (value == 0) {
        return 0;
    }
    return std::clamp(value, kStockCpuHz / 1'000'000u, kBoostCpuHz / 1'000'000u) * 1'000'000u;
}

CpuClock& CpuClock::Instance() {
    static CpuClock clock;
    return clock;
}

#if defined(__SWITCH__)
namespace {

AppletHookCookie g_hook;

Result set_cpu_clock(uint32_t hz, uint32_t& actual) {
    Result result = clkrstInitialize();
    if (R_FAILED(result)) {
        return result;
    }
    ClkrstSession session{};
    result = clkrstOpenSession(&session, PcvModuleId_CpuBus, 3);
    if (R_SUCCEEDED(result)) {
        result = clkrstSetClockRate(&session, hz);
        clkrstGetClockRate(&session, &actual);
        clkrstCloseSession(&session);
    }
    clkrstExit();
    return result;
}

void request(uint32_t hz) {
    // clkrst exists since 8.0.0. Older versions, and emulators without firmware, keep the system's clock:
    // emulators abort the game on services they do not implement.
    if (hosversionBefore(8, 0, 0)) {
        const uint32_t version = hosversionGet();
        std::cerr << "[aoe2-switch] CPU clock left to the system: no clkrst service, system version "
                  << HOSVER_MAJOR(version) << '.' << HOSVER_MINOR(version) << '.' << HOSVER_MICRO(version) << std::endl;
        return;
    }
    uint32_t actual = 0;
    const Result result = set_cpu_clock(hz, actual);
    std::cerr << "[aoe2-switch] CPU clock request=" << hz / 1'000'000u << " MHz actual=" << actual / 1'000'000u
              << " MHz rc=0x" << std::hex << result << std::dec << std::endl;
}

void on_applet_event(AppletHookType hook, void*) {
    if (hook == AppletHookType_OnOperationMode || hook == AppletHookType_OnPerformanceMode || hook == AppletHookType_OnResume) {
        CpuClock::Instance().Apply();
    }
}

} // namespace

void CpuClock::Hold(uint32_t hz) {
    if (hz == 0) {
        return;
    }
    if (hz_ == 0) {
        appletHook(&g_hook, on_applet_event, nullptr);
    }
    hz_ = hz;
    Apply();
}

void CpuClock::Apply() const {
    if (hz_ != 0) {
        request(hz_);
    }
}

void CpuClock::Release() {
    if (hz_ == 0) {
        return;
    }
    appletUnhook(&g_hook);
    hz_ = 0;
    request(kStockCpuHz);
}
#else
void CpuClock::Hold(uint32_t) {}
void CpuClock::Apply() const {}
void CpuClock::Release() {}
#endif

} // namespace aoe2::platform::switch_env
