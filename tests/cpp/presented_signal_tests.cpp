#include <aoe2/game_hooks/presented_signal.hpp>

#include <cstdlib>
#include <iostream>

namespace {
void Check(bool cond, const char* msg) {
    if (!cond) { std::cerr << "FAIL: " << msg << '\n'; std::exit(1); }
}
}  // namespace

int main() {
    using aoe2::game_hooks::map_gpu::PresentedSignal;
    PresentedSignal signal(100);
    Check(!signal.Recent(1000), "never marked is not recent");
    signal.Mark(1000);
    Check(signal.Recent(1000), "recent at mark time");
    Check(signal.Recent(1099), "recent inside the window");
    Check(!signal.Recent(1100), "expired at the window edge");
    Check(!signal.Recent(900), "clock going backwards is not recent");
    signal.Mark(2000);
    signal.Clear();
    Check(!signal.Recent(2001), "cleared after a failed compose");
    std::cout << "presented_signal tests passed\n";
    return 0;
}
