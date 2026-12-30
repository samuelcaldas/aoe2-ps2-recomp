"""Run the native file service module (sceOpen/Close/Read/Write/Lseek) against runtime doubles.

The game waits forever for the IOP file service when it loads the save module, so these five
library calls must reach the runtime's virtual file system and return to the caller.
"""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MODULE = "kcet_fileio_module.cpp"

SUPPORT = r'''
#pragma once
#include <cstdint>
#include <map>
#include <string>
struct R5900Context { uint32_t pc = 0; uint32_t registers[32]{}; };
inline uint32_t getRegU32(R5900Context* context, int index) { return context->registers[index]; }
class PS2Runtime {
public:
    using RecompiledFunction = void (*)(uint8_t*, R5900Context*, PS2Runtime*);
    std::map<uint32_t, RecompiledFunction> replaced;
    bool hasFunction(uint32_t) { return true; }
    bool replaceFunction(uint32_t address, RecompiledFunction function) { replaced[address] = function; return true; }
};
#define PS2_REGISTER_GAME_OVERRIDE(...)
namespace ps2_stubs {
inline std::string last_call;
#define FILE_STUB(name) \
    inline void name(uint8_t*, R5900Context* context, PS2Runtime*) { last_call = #name; context->registers[2] = 77; }
FILE_STUB(sceOpen)
FILE_STUB(sceClose)
FILE_STUB(sceRead)
FILE_STUB(sceWrite)
FILE_STUB(sceLseek)
}
'''

HARNESS = r'''
#include "kcet_fileio_module.cpp"
int main() {
    const std::map<uint32_t, std::string> expected{
        {0x00108D38u, "sceOpen"}, {0x00108FC0u, "sceClose"}, {0x00109140u, "sceLseek"},
        {0x00109378u, "sceRead"}, {0x001095E8u, "sceWrite"}};
    PS2Runtime runtime;
    InstallNativeFileIo(runtime);
    if (runtime.replaced.size() != expected.size()) { std::cerr << "wrong number of replaced functions\n"; return 1; }
    for (const auto& [address, name] : expected) {
        R5900Context context;
        context.pc = address;
        context.registers[31] = 0x1234u;
        const auto entry = runtime.replaced.find(address);
        if (entry == runtime.replaced.end()) { std::cerr << name << " is not replaced\n"; return 1; }
        entry->second(nullptr, &context, &runtime);
        if (ps2_stubs::last_call != name) { std::cerr << name << " reached " << ps2_stubs::last_call << "\n"; return 1; }
        if (context.pc != 0x1234u) { std::cerr << name << " does not return to its caller\n"; return 1; }
        if (context.registers[2] != 77u) { std::cerr << name << " loses the result\n"; return 1; }
    }
}
'''


class TestNativeFileIo(unittest.TestCase):
    def test_each_library_call_reaches_the_virtual_file_system_and_returns(self):
        with tempfile.TemporaryDirectory(dir=ROOT) as directory:
            staging = Path(directory)
            shutil.copyfile(ROOT / "game_hooks/src" / MODULE, staging / MODULE)
            (staging / "support.hpp").write_text(SUPPORT)
            for name in ("game_overrides.h", "ps2_runtime.h", "ps2_stubs.h"):
                (staging / name).write_text('#include "support.hpp"\n')
            (staging / "harness.cpp").write_text(HARNESS)
            executable = staging / "fileio-test"
            build = subprocess.run(["g++", "-std=c++20", f"-I{staging}", str(staging / "harness.cpp"),
                                    "-o", str(executable)], capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(executable)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stderr)

    def test_the_module_is_part_of_the_game(self):
        self.assertIn(f"game_hooks/src/{MODULE}", (ROOT / "cmake/Aoe2Recompiled.cmake").read_text())


if __name__ == "__main__":
    unittest.main()
