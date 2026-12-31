#include "startup_check.hpp"

#include <cstdlib>
#include <fstream>
#include <iostream>

namespace {
namespace fs = std::filesystem;
using aoe2::platform::FindStartupProblem;

void Check(bool condition, const char* message) {
    if (!condition) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); }
}

bool Mentions(const std::string& text, const char* word) { return text.find(word) != std::string::npos; }
}

int main() {
    const fs::path root = fs::temp_directory_path() / "aoe2-startup-check";
    fs::remove_all(root);
    const fs::path elf = root / "AOK.ELF";
    Check(Mentions(FindStartupProblem(elf), "AOK.ELF"), "a missing folder names the boot file");

    fs::create_directories(root);
    std::ofstream(elf).flush();
    std::ofstream(root / "aoe2.iso") << "disc";
    Check(Mentions(FindStartupProblem(elf), "AOK.ELF"), "an empty boot file is a problem");

    std::ofstream(elf) << "elf";
    fs::remove(root / "aoe2.iso");
    Check(Mentions(FindStartupProblem(elf), "aoe2.iso"), "a missing disc image is named");

    std::ofstream(root / "aoe2.iso") << "disc";
    Check(FindStartupProblem(elf).empty(), "a complete folder has no problem");
    Check(fs::is_directory(root / "mc0") && fs::is_empty(root / "mc0"), "the save folder exists and stays clean");

    fs::permissions(root / "mc0", fs::perms::owner_read | fs::perms::owner_exec);
    Check(Mentions(FindStartupProblem(elf), "mc0"), "a read-only save folder is named");
    fs::permissions(root / "mc0", fs::perms::owner_all);
    fs::remove_all(root);
    std::cout << "startup_check_tests passed\n";
}
