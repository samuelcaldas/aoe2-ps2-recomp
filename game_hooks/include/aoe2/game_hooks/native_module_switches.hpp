#pragma once

#include <array>
#include <istream>
#include <string_view>

namespace aoe2::game_hooks {

inline constexpr std::array<std::string_view, 12> kNativeModuleNames{
    "kernel", "pad_device", "pad", "mouse", "keyboard", "file_cd", "file", "cdvd", "memory_card", "hd", "gpu", "net"};

class NativeModuleSwitches {
public:
    static NativeModuleSwitches Parse(std::istream& input);
    static NativeModuleSwitches AllOff();
    // Modules that are on without a configuration: memory_card, because saving only works through it.
    static NativeModuleSwitches Defaults();
    bool Enabled(std::string_view module) const;

private:
    explicit NativeModuleSwitches(std::array<bool, kNativeModuleNames.size()> enabled);
    std::array<bool, kNativeModuleNames.size()> enabled_{};
};

}
