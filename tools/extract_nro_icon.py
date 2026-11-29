#!/usr/bin/env python3
"""Derive the Switch NRO icon (256x256 JPEG) from the owned game's application icon.

The icon is written to game/switch/icon.jpg, which is git-ignored: it is game art and must never be
committed or published. Requires wrestool and icotool (icornutils / icoutils) and ImageMagick `convert`.
"""
from __future__ import annotations

import argparse
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO_ROOT))

DEFAULT_SOURCES = (
    REPO_ROOT / "game/hd-edition/install/Age.of.Empires.II.HD.v5.8/Age Of Empires II HD/AoK HD.exe",
    REPO_ROOT / "game/classic-pc/install/Age of Empires II/empires2.exe",
)
DEFAULT_OUTPUT = REPO_ROOT / "game/switch/icon.jpg"
ICON_SIZE = 256
REQUIRED_TOOLS = ("wrestool", "icotool", "convert")
FRAME_PATTERN = re.compile(r"--index=(\d+) --width=(\d+) --height=(\d+) --bit-depth=(\d+)")


class IconError(RuntimeError):
    """Raised when the icon cannot be derived; the message says what to fix."""


def pick_largest_frame(listing: str) -> int:
    """Return the index of the largest frame in `icotool -l` output (size first, then bit depth)."""
    frames = [tuple(int(value) for value in match.groups()) for match in FRAME_PATTERN.finditer(listing)]
    if not frames:
        raise IconError("no icon frames found in the APPICON group")
    index, _width, _height, _depth = max(frames, key=lambda frame: (frame[1], frame[3]))
    return index


def run_bytes(command: list[str]) -> bytes:
    """Run a tool and return its raw stdout (binary-safe)."""
    try:
        result = subprocess.run(command, check=True, capture_output=True)
    except subprocess.CalledProcessError as error:
        raise IconError(f"{command[0]} failed: {error.stderr.decode(errors='replace').strip()}") from error
    return result.stdout


def run(command: list[str]) -> str:
    return run_bytes(command).decode(errors="replace")


def extract_icon(source: Path, output: Path, force: bool) -> Path:
    """Write the 256x256 JPEG for `source` to `output`; skip when the output is already current."""
    missing = [tool for tool in REQUIRED_TOOLS if shutil.which(tool) is None]
    if missing:
        raise IconError(f"missing tool(s): {', '.join(missing)} (install icoutils and imagemagick)")
    if not source.is_file():
        raise IconError(f"source executable not found: {source}")
    if output.is_file() and not force and output.stat().st_mtime >= source.stat().st_mtime:
        return output

    with tempfile.TemporaryDirectory() as scratch:
        group = Path(scratch) / "group.ico"
        frame = Path(scratch) / "frame.png"
        group_bytes = run_bytes(["wrestool", "-x", "--type=14", "--name=APPICON", str(source)])
        if not group_bytes:
            raise IconError(f"no APPICON group in {source.name}")
        # wrestool writes the group to stdout as an .ico file.
        group.write_bytes(group_bytes)
        index = pick_largest_frame(run(["icotool", "-l", str(group)]))
        run(["icotool", "-x", f"--index={index}", "-o", str(frame), str(group)])
        output.parent.mkdir(parents=True, exist_ok=True)
        run([
            "convert", str(frame), "-background", "#101018", "-alpha", "remove", "-alpha", "off",
            "-filter", "Lanczos", "-resize", f"{ICON_SIZE}x{ICON_SIZE}", "-quality", "92", str(output),
        ])
    return output


def main(argv: list | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--source", type=Path, help="executable to read APPICON from (default: owned HD, then classic)")
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT)
    parser.add_argument("--force", action="store_true", help="rebuild even when the output is current")
    args = parser.parse_args(sys.argv[1:] if argv is None else argv)

    sources = [args.source] if args.source else list(DEFAULT_SOURCES)
    existing = [path for path in sources if path.is_file()]
    if not existing:
        sys.stderr.write("Error: no game executable with an icon found; the NRO keeps the default icon.\n")
        return 1
    try:
        output = extract_icon(existing[0], args.output, args.force)
    except IconError as error:
        sys.stderr.write(f"Error: {error}\n")
        return 1
    print(f"NRO icon: {output} (from {existing[0].name})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
