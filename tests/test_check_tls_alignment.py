"""Tests for tools/check_tls_alignment.py on synthetic ELF headers."""
import struct
import tempfile
import unittest
from pathlib import Path

from tools import check_tls_alignment as checker

PT_LOAD, PT_TLS = 1, 7


def elf(*segments):
    """Little-endian ELF64 with one program header per (type, alignment)."""
    header = b"\x7fELF\x02\x01\x01" + bytes(9)
    header += struct.pack("<HHIQQQIHHHHHH", 3, 183, 1, 0, 64, 0, 0, 64, 56, len(segments), 0, 0, 0)
    return header + b"".join(struct.pack("<IIQQQQQQ", kind, 4, 0, 0, 0, 0, 0, align) for kind, align in segments)


class TestCheckTlsAlignment(unittest.TestCase):
    def run_on(self, data):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "game.elf"
            path.write_bytes(data)
            return checker.main([str(path)])

    def test_sixteen_bytes_is_accepted(self):
        self.assertEqual(self.run_on(elf((PT_LOAD, 0x10000), (PT_TLS, 16))), 0)

    def test_larger_alignment_is_rejected(self):
        self.assertEqual(self.run_on(elf((PT_LOAD, 0x10000), (PT_TLS, 64))), 1)

    def test_program_without_tls_is_accepted(self):
        self.assertEqual(self.run_on(elf((PT_LOAD, 0x10000))), 0)

    def test_other_files_are_rejected(self):
        self.assertEqual(self.run_on(b"not an elf"), 1)


if __name__ == "__main__":
    unittest.main()
