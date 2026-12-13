"""Generate a build-only provenance header, preserving mtime when unchanged."""

from __future__ import annotations

import json
import os
import subprocess
import sys
from pathlib import Path

if str(Path(__file__).resolve().parent) not in sys.path:
    sys.path.insert(0, str(Path(__file__).resolve().parent))
from _common import atomic_write_text


def sanitize_revision(raw: str) -> str:
    """Keep printable ASCII characters so the emitted C11 string literal never uses invalid \\u00XX UCNs."""
    cleaned = "".join(ch for ch in raw.strip() if 0x20 <= ord(ch) <= 0x7E)
    return cleaned or "unversioned"


def resolve_revision() -> str:
    revision = os.environ.get("SOURCE_REVISION")
    if not revision:
        result = subprocess.run(
            ["git", "describe", "--always", "--dirty", "--abbrev=12"],
            capture_output=True,
            text=True,
        )
        revision = result.stdout.strip() if result.returncode == 0 else "unversioned"
    return sanitize_revision(revision)


def write_revision_header(path: Path, revision: str | None = None) -> str:
    rev = sanitize_revision(revision) if revision is not None else resolve_revision()
    content = f"#define SOLAR_BUILD_REVISION {json.dumps(rev)}\n"
    if not path.exists() or path.read_text(encoding="utf-8") != content:
        atomic_write_text(path, content)
    return content


def main(argv: list[str] | None = None) -> int:
    args = sys.argv[1:] if argv is None else argv
    if len(args) != 1:
        print("usage: build_revision.py <output-header>", file=sys.stderr)
        return 2
    write_revision_header(Path(args[0]))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
