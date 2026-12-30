"""Targets without the GLES map renderer (Android) still compile the UI renderer's source."""
import shutil
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class RendererWithoutGlesTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which("g++"), "g++ not available")
    def test_ui_renderer_compiles(self):
        includes = [f"-I{ROOT / name / 'include'}" for name in ("renderer", "input", "assets")]
        result = subprocess.run(["g++", "-std=c++20", "-fsyntax-only", *includes,
                                 str(ROOT / "renderer/src/gles_ui_renderer.cpp")], capture_output=True, text=True)
        self.assertEqual(0, result.returncode, result.stderr[:1500])


if __name__ == "__main__":
    unittest.main()
