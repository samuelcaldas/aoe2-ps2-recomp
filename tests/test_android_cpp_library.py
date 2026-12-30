"""The Android NDK's C++ library has no <syncstream>; shared headers must build without it."""
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

HARNESS = r'''
#include "map_gpu_strict.hpp"
#include <thread>
#include <vector>
int main() {
    std::vector<std::thread> threads;
    for (int i = 0; i < 8; ++i)
        threads.emplace_back([] { for (int j = 0; j < 200; ++j) aoe2::game_hooks::map_gpu::strict_failure("reason"); });
    for (auto& thread : threads) thread.join();
}
'''


class TestAndroidCppLibrary(unittest.TestCase):
    def test_strict_failures_print_whole_lines_without_syncstream(self):
        with tempfile.TemporaryDirectory(dir=ROOT) as directory:
            staging = Path(directory)
            (staging / "syncstream").write_text('#error "the NDK has no usable <syncstream>"\n')
            (staging / "runtime").mkdir()
            (staging / "runtime/runtime_settings.h").write_text(
                "#pragma once\n#include <optional>\n#include <string>\n"
                "namespace RuntimeSettings { inline std::optional<std::string> Get(const char*) { return {}; } }\n")
            (staging / "harness.cpp").write_text(HARNESS)
            executable = staging / "strict"
            build = subprocess.run(["g++", "-std=c++20", "-pthread", f"-I{staging}",
                                    f"-I{ROOT / 'game_hooks/src'}", str(staging / "harness.cpp"),
                                    "-o", str(executable)], capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            lines = subprocess.run([str(executable)], capture_output=True, text=True).stderr.splitlines()
            expected = {f"[gpu-strict] FAIL count={count} reason" for count in range(1, 1601)}
            self.assertEqual(len(lines), 1600)
            self.assertEqual(set(lines), expected)


if __name__ == "__main__":
    unittest.main()
