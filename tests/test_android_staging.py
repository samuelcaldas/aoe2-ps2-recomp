"""`build/` may be a link to another disk. CMake writes paths relative to the staging directory it is given, and Ninja
reads them from the real one, so the build must hand over the real path or it reconfigures forever."""
import unittest
from pathlib import Path

SCRIPT = Path(__file__).resolve().parents[1] / "platform/android/app/build.gradle"


class AndroidStagingTests(unittest.TestCase):
    def test_staging_directory_is_resolved_before_cmake_sees_it(self):
        self.assertIn("buildStagingDirectory file(cxxStagingDir).canonicalFile", SCRIPT.read_text(encoding="utf-8"))


if __name__ == "__main__":
    unittest.main()
