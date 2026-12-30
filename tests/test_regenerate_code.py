"""Tests for tools/regenerate_code.py that need no game files."""
import os
import tempfile
import unittest
from pathlib import Path

from tools import regenerate_code as regenerate


class TestSyncChanged(unittest.TestCase):
    def setUp(self):
        self._directory = tempfile.TemporaryDirectory()
        self.addCleanup(self._directory.cleanup)
        self.fresh = Path(self._directory.name) / "fresh"
        self.current = Path(self._directory.name) / "current"
        for directory in (self.fresh, self.current):
            directory.mkdir()

    def test_unchanged_files_keep_their_timestamp(self):
        for directory in (self.fresh, self.current):
            (directory / "same.cpp").write_text("same")
        os.utime(self.current / "same.cpp", (1, 1))
        self.assertEqual(regenerate.sync_changed(self.fresh, self.current), [])
        self.assertEqual((self.current / "same.cpp").stat().st_mtime, 1)

    def test_changed_new_and_stale_files_are_synchronized(self):
        (self.fresh / "table.cpp").write_text("new")
        (self.current / "table.cpp").write_text("old")
        (self.fresh / "added.cpp").write_text("added")
        (self.current / "stale.cpp").write_text("stale")
        changed = regenerate.sync_changed(self.fresh, self.current, keep=set())
        self.assertEqual(changed, ["added.cpp", "stale.cpp", "table.cpp"])
        self.assertEqual((self.current / "table.cpp").read_text(), "new")
        self.assertFalse((self.current / "stale.cpp").exists())

    def test_kept_files_survive_when_the_generator_does_not_write_them(self):
        (self.current / "overlay_registration.cpp").write_text("ours")
        self.assertEqual(regenerate.sync_changed(self.fresh, self.current, keep={"overlay_registration.cpp"}), [])
        self.assertTrue((self.current / "overlay_registration.cpp").exists())


if __name__ == "__main__":
    unittest.main()
