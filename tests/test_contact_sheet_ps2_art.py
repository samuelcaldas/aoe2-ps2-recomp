"""Decoding of the picture kinds in the PS2 archives, with hand-made pictures."""

import struct
import unittest

try:
    from tools.contact_sheet_ps2_art import TRANSPARENT, frames
except ModuleNotFoundError as error:
    raise unittest.SkipTest(f"Pillow is not installed: {error}")


def flat(kind, width, height, body):
    return struct.pack("<IHH", 0, 1, kind) + struct.pack("<IIHHhh", 24, 0, width, height, 0, 0) + body


class PictureDecodingTests(unittest.TestCase):
    def test_byte_pictures_skip_the_padding_of_each_row(self):
        body = bytes([1, 2, 3, 0, 0, 0, 0, 0, 4, 5, 6, 0, 0, 0, 0, 0])
        self.assertEqual(list(frames(flat(1, 3, 2, body))), [(0, 3, 2, bytes([1, 2, 3, 4, 5, 6]))])

    def test_nibble_pictures_use_the_table_after_the_pixels(self):
        table = bytes(range(100, 116))
        _, _, _, pixels = next(iter(frames(flat(3, 2, 2, bytes([0x10, 0x32]) + table))))
        self.assertEqual(bytes(pixels), bytes([100, 101, 102, 103]))

    def test_packed_rows_keep_the_left_margin_and_skips(self):
        row = bytes([0x08, 7, 8, 0x05, 0x37, 9, 0x0F])
        blob = b"4.2k" + struct.pack("<I", 1) + struct.pack("<IHHHHhh", 26, 24, 0, 7, 1, 0, 0)
        blob += bytes([1, 0]) + struct.pack("<H", 2) + row
        _, _, _, pixels = next(iter(frames(blob)))
        self.assertEqual(bytes(pixels), bytes([TRANSPARENT, 7, 8, TRANSPARENT, 9, 9, 9]))

    def test_unknown_data_gives_no_picture(self):
        self.assertEqual(list(frames(b"RIFF" + bytes(20))), [])


if __name__ == "__main__":
    unittest.main()
