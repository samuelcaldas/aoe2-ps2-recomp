#pragma once

#include <filesystem>
#include <string>

namespace aoe2::platform {

// Says in plain words why the game cannot start from the folder of `elf`, or returns an empty string.
// Checks the boot file, the disc image and that saves can be written. Creates the save folder mc0.
std::string FindStartupProblem(const std::filesystem::path& elf);

} // namespace aoe2::platform
