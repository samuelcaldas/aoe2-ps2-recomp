"""The Android app must explain a failed start and survive screen changes instead of closing silently."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class AndroidStartupTests(unittest.TestCase):
    def test_screen_changes_do_not_restart_the_game(self):
        manifest = (ROOT / "platform/android/app/src/main/AndroidManifest.xml").read_text(encoding="utf-8")
        handled = set(re.search(r'configChanges="([^"]+)"', manifest).group(1).split("|"))
        needed = {"orientation", "screenSize", "smallestScreenSize", "screenLayout", "density", "uiMode",
                  "keyboard", "keyboardHidden", "navigation", "fontScale", "locale", "layoutDirection", "colorMode"}
        self.assertEqual(needed - handled, set())


if __name__ == "__main__":
    unittest.main()
