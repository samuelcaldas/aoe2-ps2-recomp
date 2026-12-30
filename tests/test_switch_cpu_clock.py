"""The CPU clock setting must never leave the range the console supports."""
import subprocess
import tempfile
import unittest
from pathlib import Path

SWITCH = Path(__file__).resolve().parents[1] / "platform" / "switch"
HARNESS = """
#include "aoe2/platform/switch/cpu_clock.hpp"
#include <iostream>
int main(int count, char** arguments) {
    std::optional<std::string> setting;
    if (count > 1) setting = arguments[1];
    std::cout << aoe2::platform::switch_env::CpuClockFromSetting(setting);
}
"""


class TestCpuClockSetting(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        directory = tempfile.TemporaryDirectory()
        cls.addClassCleanup(directory.cleanup)
        source = Path(directory.name) / "harness.cpp"
        source.write_text(HARNESS)
        cls.binary = Path(directory.name) / "harness"
        subprocess.run(["g++", "-std=c++20", f"-I{SWITCH / 'include'}", str(source), str(SWITCH / "src/cpu_clock.cpp"),
                        "-o", str(cls.binary)], check=True)

    def clock(self, *setting):
        return int(subprocess.run([str(self.binary), *setting], check=True, capture_output=True, text=True).stdout)

    def test_defaults_to_the_boost_clock(self):
        self.assertEqual(self.clock(), 1785000000)

    def test_zero_leaves_the_system_clock(self):
        self.assertEqual(self.clock("0"), 0)

    def test_values_are_limited_to_the_supported_range(self):
        self.assertEqual(self.clock("1224"), 1224000000)
        self.assertEqual(self.clock("9999"), 1785000000)
        self.assertEqual(self.clock("5"), 1020000000)

    def test_unusable_text_gives_the_default(self):
        for text in ("", "fast", "12x", "-1"):
            self.assertEqual(self.clock(text), 1785000000, text)

    def test_the_setting_is_read_after_runtime_ini_is_loaded(self):
        source = (SWITCH.parent / "common/src/game_main.cpp").read_text()
        self.assertLess(source.index("runtime.loadELF("), source.index("AOE2_SWITCH_CPU_MHZ"))


if __name__ == "__main__":
    unittest.main()
