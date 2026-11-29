"""Tests for tools/extract_nro_icon.py that need no game files."""
from __future__ import annotations

import os
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from tools import extract_nro_icon as icon

LISTING = """\
--icon --index=1 --width=16 --height=16 --bit-depth=4 --palette-size=16
--icon --index=2 --width=16 --height=16 --bit-depth=8 --palette-size=256
--icon --index=3 --width=32 --height=32 --bit-depth=4 --palette-size=16
--icon --index=5 --width=64 --height=64 --bit-depth=4 --palette-size=16
--icon --index=6 --width=64 --height=64 --bit-depth=8 --palette-size=256
"""


class PickLargestFrameTests(unittest.TestCase):
    def test_selects_largest_size_then_deepest_colour(self):
        self.assertEqual(icon.pick_largest_frame(LISTING), 6)

    def test_single_frame(self):
        self.assertEqual(icon.pick_largest_frame("--icon --index=1 --width=48 --height=48 --bit-depth=8 --palette-size=256"), 1)

    def test_empty_listing_fails_with_message(self):
        with self.assertRaises(icon.IconError) as caught:
            icon.pick_largest_frame("")
        self.assertIn("no icon frames", str(caught.exception))


class ExtractIconFailureTests(unittest.TestCase):
    def test_missing_tool_is_reported_by_name(self):
        with tempfile.TemporaryDirectory() as scratch:
            source = Path(scratch) / "game.exe"
            source.write_bytes(b"MZ")
            with mock.patch.object(icon.shutil, "which", return_value=None):
                with self.assertRaises(icon.IconError) as caught:
                    icon.extract_icon(source, Path(scratch) / "icon.jpg", force=False)
            self.assertIn("wrestool", str(caught.exception))

    def test_missing_source_is_reported(self):
        with tempfile.TemporaryDirectory() as scratch:
            with mock.patch.object(icon.shutil, "which", return_value="/usr/bin/x"):
                with self.assertRaises(icon.IconError) as caught:
                    icon.extract_icon(Path(scratch) / "absent.exe", Path(scratch) / "icon.jpg", force=False)
            self.assertIn("source executable not found", str(caught.exception))

    def test_main_without_any_source_returns_nonzero(self):
        with tempfile.TemporaryDirectory() as scratch:
            code = icon.main(["--source", str(Path(scratch) / "absent.exe"), "--output", str(Path(scratch) / "o.jpg")])
        self.assertEqual(code, 1)


class IdempotenceTests(unittest.TestCase):
    def test_current_output_is_reused_without_running_tools(self):
        with tempfile.TemporaryDirectory() as scratch:
            source = Path(scratch) / "game.exe"
            output = Path(scratch) / "icon.jpg"
            source.write_bytes(b"MZ")
            output.write_bytes(b"\xff\xd8")
            os.utime(source, (1_000_000, 1_000_000))
            os.utime(output, (2_000_000, 2_000_000))
            with mock.patch.object(icon, "run_bytes") as run_bytes:
                result = icon.extract_icon(source, output, force=False)
            self.assertEqual(result, output)
            run_bytes.assert_not_called()


if __name__ == "__main__":
    unittest.main()
