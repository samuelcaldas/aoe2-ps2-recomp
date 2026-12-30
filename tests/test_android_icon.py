"""The Android package gets its launcher icon at build time from the owner's icon, which stays out of Git."""
import argparse
import subprocess
import sys
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
APP = ROOT / "platform/android/app"
sys.path.insert(0, str(ROOT / "tools"))

import docker_build  # noqa: E402


class AndroidIconTests(unittest.TestCase):
    def test_manifest_declares_the_icon_chosen_by_the_build(self):
        manifest = (APP / "src/main/AndroidManifest.xml").read_text(encoding="utf-8")
        self.assertIn('android:icon="${appIcon}"', manifest)

    def test_build_uses_the_same_icon_as_the_switch(self):
        script = (APP / "build.gradle").read_text(encoding="utf-8")
        self.assertIn("game/switch/icon.jpg", script)
        self.assertIn("manifestPlaceholders", script)
        self.assertIn("@android:drawable/sym_def_app_icon", script, "a build without the icon file must still work")

    def test_icon_is_generated_by_a_task_so_clean_cannot_delete_it(self):
        script = (APP / "build.gradle").read_text(encoding="utf-8")
        self.assertIn("addGeneratedSourceDirectory", script)
        self.assertNotIn("res.srcDir", script)

    def test_build_tool_derives_the_icon_for_android(self):
        done = subprocess.CompletedProcess([], 0, stdout="ok", stderr="")
        with mock.patch.object(docker_build.subprocess, "run", return_value=done) as run:
            docker_build.ensure_app_icon(argparse.Namespace(platform="android"))
        run.assert_called_once()

    def test_no_icon_image_is_tracked(self):
        tracked = subprocess.run(["git", "ls-files", "platform/android", "game"], cwd=ROOT, check=True,
                                 capture_output=True, text=True).stdout.splitlines()
        self.assertEqual([], [name for name in tracked if name.endswith((".png", ".jpg", ".webp"))])


if __name__ == "__main__":
    unittest.main()
