#!/usr/bin/env python3
"""Rerun PS2Recomp on the existing function maps, without Ghidra, after a change in the generator.

Generates the main executable and every overlay into a scratch directory and copies only the files that differ, so
unchanged sources keep their timestamps and the next build stays incremental. The manifest then records the generator
commit. Function maps come from tools/run_ps2recomp_pipeline.py and tools/run_overlay_pipeline.py; run those instead
when the maps must change.

Args: --recomp <path> generator binary (default third_party/PS2Recomp/build/ps2xRecomp/ps2_recomp);
      --check only reports the differences.
Env: none. Requires a committed third_party/PS2Recomp/ps2xRecomp unless --check is given.
Output: generated/ and generation_manifest.json; counts and changed file names on stdout; generator logs in
outputs/regenerate_code/<YYYY-MM-DD_HHMMSS>/. Exit codes: 0 done, 1 failed.
Example: python3 tools/regenerate_code.py --check
"""
from __future__ import annotations

import argparse
import datetime
import filecmp
import json
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO_ROOT))

from tools.overlay_registration import build_registration, build_rename_header, parse_register_file  # noqa: E402
from tools.run_overlay_pipeline import (  # noqa: E402
    ANALYSIS as OVERLAY_ANALYSIS, GENERATED as OVERLAY_OUTPUT, RECOMP, PipelineError, overlay_name, rewrite_toml, run,
)

FORK = REPO_ROOT / "third_party" / "PS2Recomp"
MANIFEST = REPO_ROOT / "generation_manifest.json"
MAIN_CONFIG = REPO_ROOT / "analysis" / "generated" / "SLES-50282.toml"
MAIN_OUTPUT = REPO_ROOT / "generated" / "SLES-50282"


def sync_changed(fresh: Path, current: Path, keep: frozenset | set = frozenset()) -> list:
    """Make `current` equal to `fresh`, touching only what differs; returns the changed names."""
    changed = differing_files(fresh, current, keep)
    for name in changed:
        if (fresh / name).exists():
            shutil.copyfile(fresh / name, current / name)
        else:
            (current / name).unlink()
    return changed


def differing_files(fresh: Path, current: Path, keep: frozenset | set = frozenset()) -> list:
    """Names that are new, different or no longer generated."""
    fresh_names = {path.name for path in fresh.iterdir()}
    current_names = {path.name for path in current.iterdir()} if current.is_dir() else set()
    _, mismatch, errors = filecmp.cmpfiles(fresh, current, fresh_names & current_names, shallow=False)
    return sorted((fresh_names ^ current_names) - set(keep) | set(mismatch) | set(errors))


def generate(recomp: Path, config: Path, output: Path, log: Path) -> None:
    """Run the generator on a copy of `config` that writes to `output`."""
    output.mkdir(parents=True)
    text = config.read_text(encoding="utf-8")
    source = re.search(r'(?m)^input = "(.*)"$', text)
    if source is None:
        raise PipelineError(f"{config} has no input line")
    scratch_config = output.parent / f"{output.name}.toml"
    scratch_config.write_text(rewrite_toml(text, source[1], str(output)), encoding="utf-8")
    run([str(recomp), str(scratch_config)], log)


def overlay_ids() -> dict:
    """Overlay directory name -> id from the disc inventory."""
    inventory = json.loads((OVERLAY_ANALYSIS.parent / "overlay_map.json").read_text(encoding="utf-8"))
    return {overlay_name(entry["file"]): entry["segment_index"] for entry in inventory["overlays"]}


def add_overlay_registration(name: str, overlay_id: int, output: Path) -> None:
    """The files run_overlay_pipeline.py derives from the generator's output."""
    prefix = f"ov{overlay_id}_"
    names = (output / "ps2_recompiled_functions.h").read_text()
    (output / "overlay_rename.h").write_text(build_rename_header(names, prefix))
    pairs = parse_register_file((output / "register_functions.cpp").read_text())
    (output / "overlay_registration.cpp").write_text(build_registration(pairs, overlay_id, prefix, name))


def git(*arguments: str) -> str:
    return subprocess.run(["git", "-C", str(FORK), *arguments], check=True, capture_output=True, text=True).stdout.strip()


def record_generator(manifest: Path = MANIFEST) -> None:
    """Store which generator produced the current sources."""
    data = json.loads(manifest.read_text(encoding="utf-8"))
    data["ps2recomp_commit"] = git("rev-parse", "HEAD")
    data["ps2recomp_codegen_tree"] = git("rev-parse", "HEAD:ps2xRecomp")
    data["generated_cpp_file_count"] = len(list(MAIN_OUTPUT.glob("*.cpp")))
    data["timestamp"] = datetime.datetime.now(datetime.timezone.utc).isoformat()
    manifest.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")


def regenerate(recomp: Path, check: bool, logs: Path) -> None:
    apply = differing_files if check else sync_changed
    with tempfile.TemporaryDirectory(dir=(REPO_ROOT / "build").resolve(), prefix="regenerate-") as directory:
        scratch = Path(directory)
        generate(recomp, MAIN_CONFIG, scratch / "main", logs / "main.log")
        report("main", apply(scratch / "main", MAIN_OUTPUT))
        ids = overlay_ids()
        for config in sorted(OVERLAY_ANALYSIS.glob("*/overlay.toml")):
            name = config.parent.name
            generate(recomp, config, scratch / name, logs / f"{name}.log")
            add_overlay_registration(name, ids[name], scratch / name)
            report(name, apply(scratch / name, OVERLAY_OUTPUT / name))


def report(name: str, changed: list) -> None:
    listed = ", ".join(changed[:4]) + (", ..." if len(changed) > 4 else "")
    print(f"{name}: {len(changed)} changed{': ' + listed if changed else ''}")


def main(argv: list | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--recomp", type=Path, default=RECOMP)
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args(sys.argv[1:] if argv is None else argv)
    logs = REPO_ROOT / "outputs" / "regenerate_code" / datetime.datetime.now().strftime("%Y-%m-%d_%H%M%S")
    try:
        for required in (args.recomp, MAIN_CONFIG, MANIFEST):
            if not required.is_file():
                raise PipelineError(f"required file not found: {required}")
        if not args.check and git("status", "--porcelain", "--", "ps2xRecomp"):
            raise PipelineError("commit third_party/PS2Recomp/ps2xRecomp first; the manifest records its commit")
        regenerate(args.recomp, args.check, logs)
        if not args.check:
            record_generator()
    except (OSError, PipelineError, subprocess.CalledProcessError, ValueError) as error:
        print(f"Error: {error}", file=sys.stderr)
        return 1
    print(f"logs: {logs}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
