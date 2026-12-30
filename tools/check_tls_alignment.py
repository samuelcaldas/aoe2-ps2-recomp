#!/usr/bin/env python3
"""Reject a Switch executable whose thread-local storage needs more than 16-byte alignment.

libnx reserves a 16-byte header before the thread-local block. With a larger alignment the linker and libnx place the
block at different addresses, so every thread-local variable (Mesa's GL dispatch table among them) overlaps other
data and the program fails far from the cause. Typical culprit: a thread_local object with alignas(64) members; keep
it behind a pointer.

Args: path of a little-endian ELF64 file. Runs after every Switch link (cmake/Aoe2Recompiled.cmake).
Output: a message on stderr when rejected. Exit codes: 0 accepted, 1 rejected.
Example: python3 tools/check_tls_alignment.py build/docker-switch-release/aoe2_game.elf
"""

import argparse
import struct
import sys
from pathlib import Path

MAX_ALIGNMENT = 16
PT_TLS = 7
ELF64_LITTLE_ENDIAN = b"\x7fELF\x02\x01"
HEADER_SIZE = 64


def tls_alignment(path: Path) -> int:
    """Alignment of the PT_TLS segment, 0 without one. Raises ValueError for other file types."""
    with path.open("rb") as file:
        header = file.read(HEADER_SIZE)
        if len(header) < HEADER_SIZE or not header.startswith(ELF64_LITTLE_ENDIAN):
            raise ValueError(f"{path} is not a little-endian ELF64 file")
        (table_offset,) = struct.unpack_from("<Q", header, 32)
        entry_size, count = struct.unpack_from("<HH", header, 54)
        file.seek(table_offset)
        table = file.read(entry_size * count)
    for index in range(count):
        (kind,) = struct.unpack_from("<I", table, index * entry_size)
        if kind == PT_TLS:
            return struct.unpack_from("<Q", table, index * entry_size + 48)[0]
    return 0


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("elf", type=Path)
    args = parser.parse_args(argv)
    try:
        alignment = tls_alignment(args.elf)
    except (OSError, ValueError, struct.error) as error:
        print(f"Error: {error}", file=sys.stderr)
        return 1
    if alignment > MAX_ALIGNMENT:
        print(f"Error: {args.elf} needs {alignment}-byte TLS alignment; the Switch supports {MAX_ALIGNMENT}. "
              "Move over-aligned thread_local objects to the heap.", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
