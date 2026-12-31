#include "startup_check.hpp"

#include <fstream>

namespace aoe2::platform {
namespace {
namespace fs = std::filesystem;

bool HasContent(const fs::path& file) {
    std::ifstream input(file, std::ios::binary);
    return input.is_open() && input.peek() != std::ifstream::traits_type::eof();
}

bool CanWrite(const fs::path& folder) {
    std::error_code error;
    fs::create_directories(folder, error);
    const fs::path probe = folder / ".write-test";
    std::ofstream output(probe);
    output << "aoe2" << std::flush;
    const bool written = output.good();
    output.close();
    fs::remove(probe, error);
    return written;
}
}

std::string FindStartupProblem(const fs::path& elf) {
    const fs::path folder = elf.parent_path();
    if (!HasContent(elf)) return "The game file " + elf.filename().string() + " is missing or not readable in " + folder.string();
    if (!HasContent(folder / "aoe2.iso")) return "The disc image aoe2.iso is missing or not readable in " + folder.string();
    if (!CanWrite(folder / "mc0")) return "Saves cannot be written to " + (folder / "mc0").string() + ". Check the free space.";
    return {};
}

} // namespace aoe2::platform
