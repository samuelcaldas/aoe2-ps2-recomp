import re
import tempfile
import unittest
from pathlib import Path

from tools.runtime_settings_file import RUNTIME_SETTING_PATTERN, validate_runtime_settings, write_runtime_ini

REPO_ROOT = Path(__file__).resolve().parent.parent
FONT_HEADER = REPO_ROOT / "third_party" / "PS2Recomp" / "ps2xRuntime" / "include" / "runtime" / "overlay_font_6x13.h"


class TestRuntimeSettingsFile(unittest.TestCase):
    def test_pattern_accepts_key_value(self):
        for setting in ("AOE2_OVERLAY=1", "AOE2_LOG_FILE=", "KEY_2=a.b:c-d"):
            self.assertTrue(RUNTIME_SETTING_PATTERN.match(setting), setting)

    def test_pattern_rejects_malformed(self):
        for setting in ("aoe2=1", "NOVALUE", "=1", "KEY=has space", "KEY=a;b", "1KEY=1"):
            self.assertFalse(RUNTIME_SETTING_PATTERN.match(setting), setting)

    def test_validate_names_the_bad_entry(self):
        with self.assertRaisesRegex(ValueError, "bad value"):
            validate_runtime_settings(["AOE2_OVERLAY=1", "bad value"])

    def test_write_runtime_ini_output(self):
        with tempfile.TemporaryDirectory() as directory:
            path = write_runtime_ini(Path(directory), ["AOE2_OVERLAY=1", "AOE2_LOG_FILE=1"])
            self.assertEqual(path.read_text(), "AOE2_OVERLAY=1\nAOE2_LOG_FILE=1\n")

    def test_write_runtime_ini_removes_stale_file_when_empty(self):
        with tempfile.TemporaryDirectory() as directory:
            (Path(directory) / "runtime.ini").write_text("OLD=1\n")
            self.assertIsNone(write_runtime_ini(Path(directory), []))
            self.assertFalse((Path(directory) / "runtime.ini").exists())

    def test_write_runtime_ini_rejects_invalid_before_writing(self):
        with tempfile.TemporaryDirectory() as directory:
            with self.assertRaises(ValueError):
                write_runtime_ini(Path(directory), ["nope"])
            self.assertFalse((Path(directory) / "runtime.ini").exists())


class TestOverlayFontHeader(unittest.TestCase):
    def test_has_glyphs_32_to_126_with_13_rows(self):
        text = FONT_HEADER.read_text()
        rows = re.findall(r"\{((?:0x[0-9A-F]{2},? ?){13})\}, // (\d+)", text)
        self.assertEqual([int(code) for _, code in rows], list(range(32, 127)))
        self.assertTrue(all(int(value, 16) < 64 for row, _ in rows for value in re.findall(r"0x[0-9A-F]{2}", row)))

    def test_space_is_blank_and_letter_is_not(self):
        text = FONT_HEADER.read_text()
        space = re.search(r"\{([^}]*)\}, // 32\b", text).group(1)
        letter = re.search(r"\{([^}]*)\}, // 65\b", text).group(1)
        self.assertEqual(set(re.findall(r"0x[0-9A-F]{2}", space)), {"0x00"})
        self.assertNotEqual(set(re.findall(r"0x[0-9A-F]{2}", letter)), {"0x00"})


if __name__ == "__main__":
    unittest.main()
