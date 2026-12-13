#!/usr/bin/env python3
"""Export up to 16 pinned SPK identities for native --experiment input."""

from __future__ import annotations

import argparse
import gzip
import json
import math
import sys
from pathlib import Path

if str(Path(__file__).resolve().parent) not in sys.path:
    sys.path.insert(0, str(Path(__file__).resolve().parent))
from _common import atomic_write_text

ROOT = Path(__file__).resolve().parents[1]
CATALOG_DIR = ROOT / "docs/public/catalog"
SUPPLEMENT_PATH = ROOT / "data/small_body_physical.json"

# SPEC V40 / src/sim/experiment.h bounds.
MAX_EXPERIMENT_BODIES = 16
MAX_MASS_KG = 1e23
MAX_RADIUS_M = 2_400_000.0
MAX_Q_AU = 1000.0
MAX_NAME_BYTES = 96
MAX_EXPERIMENT_TEXT_BYTES = 16384
GRAVITATIONAL_CONSTANT = 6.67430e-11


def _finite_number(value: object, label: str) -> float:
    if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value):
        raise ValueError(f"non-finite {label}")
    return float(value)


def _format_num(value: float) -> str:
    return f"{float(value):.17g}"


def _clean_name(name: str, spkid: int) -> str:
    cleaned = name.strip()
    if not cleaned:
        raise ValueError(f"empty body name for {spkid}")
    if any(ord(ch) < 0x20 or ord(ch) == 0x7F for ch in cleaned):
        raise ValueError(f"control character in name for {spkid}")
    if len(cleaned.encode("utf-8")) >= MAX_NAME_BYTES:
        raise ValueError(f"name exceeds {MAX_NAME_BYTES - 1} UTF-8 bytes for {spkid}")
    return cleaned


def export(ids: list[int], directory: Path | None = None, supplement_path: Path | None = None) -> str:
    if not 1 <= len(ids) <= MAX_EXPERIMENT_BODIES or len(set(ids)) != len(ids):
        raise ValueError(f"choose 1–{MAX_EXPERIMENT_BODIES} distinct SPK identities")
    cat_dir = (directory or CATALOG_DIR).resolve()
    supp_path = supplement_path or SUPPLEMENT_PATH
    manifest = json.loads((cat_dir / "manifest.json").read_text(encoding="utf-8"))
    supplement = json.loads(supp_path.read_text(encoding="utf-8"))["bodies"]
    wanted = set(ids)
    found: dict[int, list] = {}
    for shard in manifest["shards"]:
        if not any(shard["minId"] <= spkid <= shard["maxId"] for spkid in wanted):
            continue
        shard_path = (cat_dir / shard["data"]["file"]).resolve()
        if not shard_path.is_relative_to(cat_dir):
            raise ValueError(f"shard path escapes catalog directory: {shard['data']['file']}")
        with gzip.open(shard_path, "rt", encoding="utf-8") as handle:
            for row in json.load(handle):
                if row[0] in wanted:
                    found[row[0]] = row
                    wanted.remove(row[0])
        if not wanted:
            break
    if wanted:
        raise ValueError(f"unknown identities: {sorted(wanted)}")

    epoch = _finite_number(manifest["epoch"], "manifest epoch")
    lines = [f"SOLAR_EXPERIMENT_V1 {_format_num(epoch)}"]
    for spkid in ids:
        r = found[spkid]
        if any(v is None for v in r[4:11]):
            raise ValueError(f"orbit unavailable: {spkid}")
        name = _clean_name(str(r[1]), spkid)
        q = _finite_number(r[5], f"{spkid} q")
        e = _finite_number(r[6], f"{spkid} e")
        inc = _finite_number(r[7], f"{spkid} i")
        om = _finite_number(r[8], f"{spkid} node")
        w = _finite_number(r[9], f"{spkid} periapsis")
        tp = _finite_number(r[10], f"{spkid} tp")
        if not (0.0 < q <= MAX_Q_AU):
            raise ValueError(f"perihelion distance q out of V40 bounds for {spkid}: {q}")
        if e < 0.0:
            raise ValueError(f"negative eccentricity for {spkid}: {e}")
        if not (0.0 <= inc <= 180.0):
            raise ValueError(f"inclination out of bounds for {spkid}: {inc}")
        p = supplement.get(str(spkid))
        if p:
            mass = _finite_number(p["massKg"], f"{spkid} massKg")
            radius = _finite_number(p["radiusM"], f"{spkid} radiusM")
            mass_q = int(p["massQuality"])
            radius_q = int(p["radiusQuality"])
        else:
            mass = _finite_number(r[11], f"{spkid} gm") * 1e9 / GRAVITATIONAL_CONSTANT if r[11] is not None else 0.0
            radius = _finite_number(r[12], f"{spkid} diameter") * 500.0 if r[12] is not None else 0.0
            mass_q = 3 if r[11] is not None else 2
            radius_q = 3 if r[12] is not None else 2
        if not (0.0 <= mass <= MAX_MASS_KG):
            raise ValueError(f"mass out of V40 bounds for {spkid}: {mass}")
        if not (0.0 <= radius <= MAX_RADIUS_M):
            raise ValueError(f"radius out of V40 bounds for {spkid}: {radius}")
        lines.append("\t".join([
            str(spkid), name,
            _format_num(q), _format_num(e), _format_num(inc), _format_num(om), _format_num(w), _format_num(tp),
            _format_num(mass), _format_num(radius), str(mass_q), str(radius_q),
        ]))
    text = "\n".join(lines) + "\n"
    if len(text.encode("utf-8")) >= MAX_EXPERIMENT_TEXT_BYTES:
        raise ValueError(f"experiment text exceeds {MAX_EXPERIMENT_TEXT_BYTES - 1} UTF-8 bytes")
    return text


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ids", nargs="+", type=int)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args(argv)
    atomic_write_text(args.output, export(args.ids))
    print(f"Exported {len(args.ids)} bodies to {args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
