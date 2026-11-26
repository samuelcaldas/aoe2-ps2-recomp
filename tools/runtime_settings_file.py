"""Shared helpers for the Switch runtime.ini (KEY=VALUE lines read next to the ELF on the SD card)."""
from __future__ import annotations

import re
from pathlib import Path

RUNTIME_SETTING_PATTERN = re.compile(r"^[A-Z][A-Z0-9_]*=[A-Za-z0-9_.:-]*$")
RUNTIME_INI_NAME = "runtime.ini"


def validate_runtime_settings(settings) -> None:
    """Raises ValueError naming the first entry that is not KEY=VALUE with [A-Za-z0-9_.:-] values."""
    for setting in settings:
        if not RUNTIME_SETTING_PATTERN.match(setting):
            raise ValueError(f"--runtime-setting must be KEY=VALUE with [A-Za-z0-9_.:-] values, got {setting!r}")


def write_runtime_ini(directory: Path, settings) -> Path | None:
    """Writes <directory>/runtime.ini, or removes a stale one when no settings are given.

    Returns the written path, or None when the file was removed or did not exist.
    """
    validate_runtime_settings(settings)
    path = Path(directory) / RUNTIME_INI_NAME
    if not settings:
        path.unlink(missing_ok=True)
        return None
    path.write_text("".join(f"{setting}\n" for setting in settings), encoding="utf-8", newline="\n")
    return path
