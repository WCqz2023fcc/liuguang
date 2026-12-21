#!/usr/bin/env python3
"""Copy the non-system shared-library closure for the Linux ft-gui package.

The helper walks the ELF files given on the command line (the GUI executable
and the deployed Qt plugin/QML directories), runs ldd, and copies every
dependency whose requested SONAME is not in the exclude list. Libraries are
stored flat in --dest using the SONAME names reported by ldd, so the launcher
can put that directory on LD_LIBRARY_PATH.
"""

from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

ELF_MAGIC = b"\x7fELF"


def read_excludes(path: Path) -> set[str]:
    excludes: set[str] = set()
    with path.open(encoding="utf-8") as handle:
        for line in handle:
            name = line.split("#", 1)[0].strip()
            if name:
                excludes.add(name)
    return excludes


def is_elf(path: Path) -> bool:
    try:
        with path.open("rb") as handle:
            return handle.read(4) == ELF_MAGIC
    except OSError:
        return False


def collect_inputs(paths: list[Path]) -> list[Path]:
    inputs: list[Path] = []
    for path in paths:
        if path.is_dir():
            for directory, _, filenames in os.walk(path, followlinks=False):
                for name in filenames:
                    candidate = Path(directory) / name
                    if candidate.is_file() and is_elf(candidate):
                        inputs.append(candidate)
        elif path.is_file() and is_elf(path):
            inputs.append(path)
    return inputs


def ldd_dependencies(path: Path) -> tuple[list[str], list[str]]:
    try:
        process = subprocess.run(
            ["ldd", str(path)], capture_output=True, text=True, timeout=30, check=False
        )
    except (OSError, subprocess.TimeoutExpired) as error:
        raise RuntimeError(f"cannot inspect {path}: {error}") from error

    dependencies: list[str] = []
    missing: list[str] = []
    for raw_line in process.stdout.splitlines():
        line = raw_line.strip()
        if not line or line.startswith("linux-vdso"):
            continue
        if "=>" in line:
            left, right = line.split("=>", 1)
            right = right.strip()
            if right.startswith("not found"):
                missing.append(left.strip())
                continue
            match = re.match(r"(\S+)", right)
            if match and match.group(1).startswith("/"):
                dependencies.append(match.group(1))
        elif line.startswith("/"):
            dependencies.append(line.split()[0])
    return dependencies, missing


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dest", required=True, type=Path, help="directory for copied libraries")
    parser.add_argument(
        "--exclude-file", required=True, type=Path, help="one host-library filename per line"
    )
    parser.add_argument("inputs", nargs="+", type=Path, help="ELF files or directories to inspect")
    args = parser.parse_args()

    excludes = read_excludes(args.exclude_file)
    destination: Path = args.dest
    destination.mkdir(parents=True, exist_ok=True)

    queue = collect_inputs(args.inputs)
    processed: set[str] = set()
    copied: dict[str, str] = {}
    missing: set[str] = set()

    while queue:
        current = queue.pop()
        real = os.path.realpath(current)
        if real in processed:
            continue
        processed.add(real)
        try:
            dependencies, missing_here = ldd_dependencies(Path(real))
        except RuntimeError as error:
            print(f"collect-linux-qt-deps: {error}", file=sys.stderr)
            return 1
        missing.update(missing_here)
        for dependency in dependencies:
            name = os.path.basename(os.path.normpath(dependency))
            if name in excludes:
                continue
            real_dependency = os.path.realpath(dependency)
            if not os.path.isfile(real_dependency):
                missing.add(name)
                continue
            previous = copied.get(name)
            if previous is not None:
                if previous != real_dependency:
                    print(
                        f"collect-linux-qt-deps: conflicting {name}: {previous} vs "
                        f"{real_dependency}",
                        file=sys.stderr,
                    )
                    return 1
                continue
            shutil.copy2(real_dependency, destination / name)
            copied[name] = real_dependency
            queue.append(Path(real_dependency))

    if missing:
        print("collect-linux-qt-deps: missing dependencies:", file=sys.stderr)
        for name in sorted(missing):
            print(f"  {name}", file=sys.stderr)
        return 1

    total_bytes = sum((destination / name).stat().st_size for name in copied)
    print(
        f"collect-linux-qt-deps: copied {len(copied)} libraries "
        f"({total_bytes / (1024 * 1024):.1f} MiB) to {destination}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
