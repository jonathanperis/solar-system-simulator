"""Normalize downloaded/local runtime assets into Astro's public directory."""

from __future__ import annotations

import shutil
import sys
from pathlib import Path

if str(Path(__file__).resolve().parent) not in sys.path:
    sys.path.insert(0, str(Path(__file__).resolve().parent))
from _common import WASM_BUNDLE_FILES
from check_wasm_artifacts import main as check_artifacts


def prepare(source: Path, target: Path) -> None:
    target.mkdir(parents=True, exist_ok=True)
    for name in WASM_BUNDLE_FILES:
        matches = [p for p in source.rglob(name) if p.is_file()]
        if len(matches) != 1:
            raise SystemExit(f"expected one {name} in {source}, found {len(matches)}")
        destination = target / name
        if matches[0].resolve() != destination.resolve():
            shutil.copyfile(matches[0], destination)


def main(argv: list[str] | None = None) -> int:
    args = sys.argv[1:] if argv is None else argv
    if len(args) != 2:
        raise SystemExit("usage: prepare_wasm.py <source-dir> <target-dir>")
    source, target = Path(args[0]), Path(args[1])
    prepare(source, target)
    saved = sys.argv
    try:
        sys.argv = ["check_wasm_artifacts.py", str(target)]
        return check_artifacts()
    finally:
        sys.argv = saved


if __name__ == "__main__":
    raise SystemExit(main())
