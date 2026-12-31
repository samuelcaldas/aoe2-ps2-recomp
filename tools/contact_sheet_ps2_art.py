#!/usr/bin/env python3
"""Draw contact sheets of the pictures in the PS2 ALL_DATA.BIN archives, to find a picture by eye.

Kind 2 pictures (row tables with 32-bit offsets) are not decoded and do not appear.

Args:    --data FILE (default game/SLES-50282/ALL_DATA.BIN), --palette JASC file, --max-width/--max-height,
         --ids FIRST-LAST, --out DIR
Output:  outputs/contact_sheet_ps2_art/<timestamp>/sheet_NN.png and index.csv (game art: keep out of Git)
Example: python3 tools/contact_sheet_ps2_art.py --max-width 40 --max-height 40
Needs:   Pillow
"""
import argparse
import csv
import struct
from datetime import datetime
from pathlib import Path

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parent.parent
GAME = ROOT / "game" / "SLES-50282"
ARCHIVE_MARK = b"1.00trib"
TRANSPARENT = 255
CELL_LABEL = 10


def read_palette(path):
    rows = path.read_text(encoding="ascii").split("\n")[3:259]
    return [tuple(int(value) for value in row.split()[:3]) for row in rows]


def read_entries(data):
    """Yield (archive index, picture id, bytes) for every picture of every archive in the file."""
    position = data.find(ARCHIVE_MARK)
    archive = 0
    while position >= 0:
        base = position - 0x28
        tables = struct.unpack_from("<I", data, base + 0x38)[0]
        for table in range(tables):
            kind, offset, count = struct.unpack_from("<4sII", data, base + 0x40 + 12 * table)
            if kind != b" pls":
                continue
            for item in range(count):
                number, start, size = struct.unpack_from("<III", data, base + offset + 12 * item)
                yield archive, number, data[base + start:base + start + size]
        position = data.find(ARCHIVE_MARK, position + 1)
        archive += 1


def byte_frames(blob):
    """Kind 1: one byte per pixel, each row padded to 8 pixels."""
    for index in range(struct.unpack_from("<H", blob, 4)[0]):
        offset, _, width, height = struct.unpack_from("<IIHH", blob, 8 + 16 * index)
        stride = width + 7 & ~7
        rows = (blob[offset + stride * line:offset + stride * line + width] for line in range(height))
        yield index, width, height, b"".join(rows)


def nibble_frames(blob):
    """Kinds 3 and 4: 4 bits per pixel, then a 16-byte table into the 256-color palette."""
    for index in range(struct.unpack_from("<H", blob, 4)[0]):
        offset, _, width, height = struct.unpack_from("<IIHH", blob, 8 + 16 * index)
        half = width * height // 2
        table = blob[offset + half:offset + half + 16]
        if len(table) < 16:
            continue
        pixels = bytearray()
        for byte in blob[offset:offset + half]:
            pixels += bytes((table[byte & 15], table[byte >> 4]))
        yield index, width, height, pixels


def row_pixels(blob, position):
    """Decode the commands of one SLP row."""
    row = bytearray()
    while blob[position] & 15 != 15:
        command = blob[position]
        position += 1
        low, high = command & 15, command >> 4
        if low & 3 == 0:
            length = command >> 2
            row += blob[position:position + length]
            position += length
        elif low & 3 == 1:
            length = command >> 2
            row += bytes([TRANSPARENT]) * length
        elif low in (2, 3):
            length = high * 256 + blob[position]
            position += 1
            row += blob[position:position + length] if low == 2 else bytes([TRANSPARENT]) * length
            position += length if low == 2 else 0
        elif low in (6, 7, 10, 11):
            length = high
            if not length:
                length = blob[position]
                position += 1
            if low == 6:
                row += bytes(16 + value & 255 for value in blob[position:position + length])
                position += length
            elif low == 11:
                row += bytes(length)
            else:
                row += bytes([blob[position] + (16 if low == 10 else 0) & 255]) * length
                position += 1
        else:
            row += bytes([TRANSPARENT])
    return row


def packed_frames(blob):
    """Frames stored as rows of SLP commands."""
    for index in range(struct.unpack_from("<I", blob, 4)[0]):
        commands, outline, _, width, height = struct.unpack_from("<IHHHH", blob, 8 + 16 * index)
        pixels = bytearray()
        for line in range(height):
            left = blob[outline + 2 * line]
            start = commands + struct.unpack_from("<H", blob, commands + 2 * line)[0]
            row = bytes([TRANSPARENT]) * left + row_pixels(blob, start)
            pixels += row[:width].ljust(width, bytes([TRANSPARENT]))
        yield index, width, height, pixels


def frames(blob):
    if blob[:4] == b"4.2k":
        return packed_frames(blob)
    if blob[:4] != bytes(4):
        return ()
    kind = struct.unpack_from("<H", blob, 6)[0]
    if kind == 1:
        return byte_frames(blob)
    if kind in (3, 4):
        return nibble_frames(blob)
    return ()


def collect(data, options):
    first, last = (int(value) for value in options.ids.split("-"))
    found = []
    for archive, number, blob in read_entries(data):
        if not first <= number <= last:
            continue
        try:
            for index, width, height, pixels in frames(blob):
                if 0 < width <= options.max_width and 0 < height <= options.max_height:
                    found.append((archive, number, index, width, height, bytes(pixels)))
        except (IndexError, struct.error):
            print(f"skipped the rest of picture {number}: rows do not decode")
    return found


def draw(found, palette, options, out):
    scale = 2
    cell = (max(options.max_width * scale, 60) + 4, options.max_height * scale + CELL_LABEL + 4)
    columns, rows = 1500 // cell[0], 1000 // cell[1]
    for page in range(0, len(found), columns * rows):
        sheet = Image.new("RGB", (columns * cell[0], rows * cell[1]), (70, 70, 110))
        pen = ImageDraw.Draw(sheet)
        for slot, (_, number, index, width, height, pixels) in enumerate(found[page:page + columns * rows]):
            picture = Image.new("RGB", (width, height), (70, 70, 110))
            picture.putdata([palette[p] if p != TRANSPARENT else (70, 70, 110) for p in pixels[:width * height]]
                            + [(255, 0, 255)] * (width * height - len(pixels)))
            left, top = slot % columns * cell[0], slot // columns * cell[1]
            sheet.paste(picture.resize((width * scale, height * scale), 0), (left, top + CELL_LABEL))
            pen.text((left, top - 1), f"{number}.{index}", fill=(255, 255, 0))
        sheet.save(out / f"sheet_{page // (columns * rows):02d}.png")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--data", type=Path, default=GAME / "ALL_DATA.BIN")
    parser.add_argument("--palette", type=Path, default=GAME / "assets" / "interface" / "50500.bina")
    parser.add_argument("--max-width", type=int, default=40)
    parser.add_argument("--max-height", type=int, default=40)
    parser.add_argument("--ids", default="0-99999")
    parser.add_argument("--out", type=Path)
    options = parser.parse_args()
    for path in (options.data, options.palette):
        if not path.is_file():
            parser.error(f"missing file: {path}")
    out = options.out or ROOT / "outputs" / "contact_sheet_ps2_art" / datetime.now().strftime("%Y-%m-%d_%H%M%S")
    out.mkdir(parents=True, exist_ok=True)
    found = collect(options.data.read_bytes(), options)
    with (out / "index.csv").open("w", newline="", encoding="ascii") as handle:
        writer = csv.writer(handle)
        writer.writerow(("archive", "id", "frame", "width", "height"))
        writer.writerows(item[:5] for item in found)
    draw(found, read_palette(options.palette), options, out)
    print(f"{len(found)} pictures: {out}")


if __name__ == "__main__":
    main()
