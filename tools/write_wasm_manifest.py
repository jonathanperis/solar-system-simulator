"""Attach revision and byte-level provenance to the compiled C artifacts."""

from __future__ import annotations

import json
import sys
from pathlib import Path

if str(Path(__file__).resolve().parent) not in sys.path:
    sys.path.insert(0, str(Path(__file__).resolve().parent))
from _common import WASM_ARTIFACTS, atomic_write_text, sha256_file


def write_manifest(directory: Path, revision_header: Path) -> Path:
    header = revision_header.read_text(encoding="utf-8").strip()
    prefix = "#define SOLAR_BUILD_REVISION "
    if not header.startswith(prefix):
        raise SystemExit(f"unexpected revision header format: {revision_header}")
    revision = json.loads(header.removeprefix(prefix))
    if not isinstance(revision, str) or not revision:
        raise SystemExit(f"empty build revision in {revision_header}")
    manifest = {
        "schema": 1,
        "revision": revision,
        "files": {name: sha256_file(directory / name) for name in WASM_ARTIFACTS},
    }
    out = directory / "build-info.json"
    atomic_write_text(out, json.dumps(manifest, indent=2) + "\n")
    return out


def main(argv: list[str] | None = None) -> int:
    args = sys.argv[1:] if argv is None else argv
    if len(args) != 2:
        raise SystemExit("usage: write_wasm_manifest.py <web-dir> <revision.h>")
    write_manifest(Path(args[0]), Path(args[1]))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
