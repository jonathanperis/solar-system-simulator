#!/usr/bin/env python3
"""Curated comets and interstellar visitors snapshot at JD 2461200.5 TDB.

Normal builds and checks run completely offline against data/comets_snapshot.json,
which stays separate from the 141 MB small-body shards.

  --refresh     fetch JPL SBDB metadata/physical parameters and JPL Horizons
                JD 2461200.5 TDB heliocentric osculating elements, then rewrite
                data/comets_snapshot.json
  --check       verify data/comets_snapshot.json offline (schema, V40 bounds,
                eccentricity regimes, physical-quality contract, experiment TSV)
  --export-tsv  print SOLAR_EXPERIMENT_V1 2461200.5 TSV rows for solar-lab
"""
import argparse
from datetime import datetime, timezone
import json
import math
from pathlib import Path
import sys
import time
from urllib.parse import urlencode
from urllib.request import urlopen

if str(Path(__file__).resolve().parent) not in sys.path:
    sys.path.insert(0, str(Path(__file__).resolve().parent))
from _common import atomic_write_text

ROOT = Path(__file__).resolve().parents[1]
DATA = ROOT / "data/comets_snapshot.json"
EPOCH = 2461200.5
FRAME = "J2000 ecliptic"
EXPERIMENT_HEADER = "SOLAR_EXPERIMENT_V1 2461200.5"
SBDB = "https://ssd-api.jpl.nasa.gov/sbdb.api"
HORIZONS = "https://ssd.jpl.nasa.gov/api/horizons.api"
SOLAR_G = 6.67430e-11  # CODATA 2018 (m^3 kg^-1 s^-2), matching src/sim/constants.h

# V40 and src/sim/experiment.c physical/input bounds.
EXPERIMENT_CAPACITY = 16
EXPERIMENT_NAME_BYTES = 96
EXPERIMENT_TEXT_BYTES = 16384
EXPERIMENT_MAX_MASS_KG = 1e23
EXPERIMENT_MAX_RADIUS_M = 2.4e6
EXPERIMENT_MAX_PERIHELION_AU = 1000.0
SPKID_MIN = 1_000_000
SPKID_MAX = 2_147_483_647

# (expected spkid, SBDB sstr, Horizons command, display name, regime kind)
# Periodic comets (1P, 67P) have multiple historical apparitions in Horizons, so
# "CAP" selects the latest apparition record matching SBDB's current orbit fit.
TARGETS = [
    (1000036, "1P", "DES=1P; CAP", "1P/Halley", "comet"),
    (1000012, "67P", "DES=67P; CAP", "67P/Churyumov-Gerasimenko", "comet"),
    (1000132, "C/1995 O1", "DES=C/1995 O1;", "C/1995 O1 (Hale-Bopp)", "comet"),
    (50788063, "1I", "DES=1I;", "1I/'Oumuamua", "interstellar"),
    (1003639, "2I", "DES=2I;", "2I/Borisov", "interstellar"),
    (1004083, "C/2025 N1", "DES=C/2025 N1;", "3I/ATLAS (C/2025 N1)", "interstellar"),
]

EXPERIMENT_FIELDS = [
    "spkid", "name", "q_au", "e", "i_deg", "om_deg", "w_deg", "tp_jd",
    "mass_kg", "radius_m", "mass_quality", "radius_quality",
]


def require(condition, message):
    if not condition:
        raise ValueError(message)


def is_finite_number(value):
    return isinstance(value, (int, float)) and not isinstance(value, bool) and math.isfinite(value)


def fetch_json(url):
    for attempt in range(3):
        try:
            with urlopen(url, timeout=60) as response:
                return json.load(response)
        except OSError:
            if attempt == 2:
                raise
            time.sleep(2)


def fetch_sbdb(sstr):
    url = f"{SBDB}?{urlencode({'sstr': sstr, 'full-prec': 'true', 'phys-par': '1'})}"
    return fetch_json(url)


def fetch_horizons_elements(command):
    params = {
        "format": "json",
        "COMMAND": f"'{command}'",
        "CENTER": "'500@10'",
        "EPHEM_TYPE": "ELEMENTS",
        "TLIST": f"'{EPOCH}'",
        "OUT_UNITS": "AU-D",
        "REF_PLANE": "ECLIPTIC",
        "REF_SYSTEM": "ICRF",
        "CSV_FORMAT": "YES",
        "OBJ_DATA": "NO",
        "MAKE_EPHEM": "YES",
    }
    url = f"{HORIZONS}?{urlencode(params)}"
    result = fetch_json(url)["result"]
    if "$$SOE" not in result or "Ecliptic of J2000.0" not in result:
        raise ValueError(f"{command}: unexpected Horizons elements response")
    target_line = result.split("Target body name:")[1].splitlines()[0]
    target = target_line.split("{")[0].strip()
    source_tag = target_line.split("{")[1].split("}")[0].strip() if "{" in target_line else ""
    before_soe, after_soe = result.split("$$SOE", 1)
    header_line = next(line for line in reversed(before_soe.splitlines()) if "JDTDB" in line and "EC" in line)
    headers = [h.strip() for h in header_line.split(",") if h.strip()]
    row_line = after_soe.split("$$EOE", 1)[0].strip().splitlines()[0]
    values = [v.strip() for v in row_line.split(",")]
    cols = dict(zip(headers, values))
    if float(cols["JDTDB"]) != EPOCH:
        raise ValueError(f"{command}: Horizons epoch mismatch ({cols['JDTDB']})")
    return target, source_tag, {
        "epoch_jd": float(cols["JDTDB"]),
        "e": float(cols["EC"]),
        "q_au": float(cols["QR"]),
        "i_deg": float(cols["IN"]),
        "om_deg": float(cols["OM"]),
        "w_deg": float(cols["W"]),
        "tp_jd": float(cols["Tp"]),
        "ma_deg": float(cols["MA"]),
    }


def physical_from_sbdb(phys_list, key, scale_si):
    entry = next((item for item in phys_list if item.get("name") == key and item.get("value") is not None), None)
    if entry is None:
        return None, 2
    value = float(entry["value"]) * scale_si
    sigma_raw = entry.get("sigma")
    if sigma_raw is not None:
        try:
            sigma = float(sigma_raw) * scale_si
            if math.isfinite(sigma) and sigma >= 0.0:
                return value, (0 if sigma <= 0.10 * value else 1)
        except ValueError:
            pass
    return value, 1


def quality_summary(mass_kg, mass_quality, radius_m, radius_quality):
    if mass_kg is None and radius_m is None:
        return "unknown"
    if (mass_kg is None or mass_quality == 0) and (radius_m is None or radius_quality == 0):
        return "measured"
    return "estimated"


def build_note(orbit_id, orbit_class, nongrav):
    if nongrav:
        pars = ", ".join(nongrav.keys())
        model_note = f"non-gravitational outgassing model ({pars}) in JPL fit"
    else:
        model_note = "gravity-only JPL fit"
    return (
        f"Horizons JD {EPOCH} TDB osculating elements from JPL#{orbit_id} "
        f"(SBDB {orbit_class}, {model_note}). Non-gravitational outgassing caveat: "
        "this simulator integrates pure Newtonian point-mass gravity without "
        "cometary outgassing thrust (A1/A2/A3), so runs near perihelion diverge "
        "from JPL ephemerides."
    )


def refresh():
    bodies = []
    for expected_spkid, sstr, horizons_cmd, name, kind in TARGETS:
        sbdb = fetch_sbdb(sstr)
        obj = sbdb["object"]
        orb = sbdb["orbit"]
        spkid = int(obj["spkid"])
        require(spkid == expected_spkid, f"{name}: SBDB spkid {spkid} != expected {expected_spkid}")
        require(orb.get("equinox") == "J2000", f"{name}: unsupported SBDB equinox {orb.get('equinox')}")
        orbit_id = str(obj["orbit_id"])
        orbit_class = obj["orbit_class"]["code"]
        nongrav = {}
        for p in orb.get("model_pars", []):
            if p.get("name") in ("A1", "A2", "A3", "DT") and p.get("value") is not None:
                nongrav[p["name"]] = float(p["value"])

        target, source_tag, elements = fetch_horizons_elements(horizons_cmd)
        require(f"JPL#{orbit_id}" in source_tag,
                f"{name}: Horizons solution {source_tag!r} != SBDB JPL#{orbit_id}")

        phys_list = sbdb.get("phys_par", [])
        gm_km3_s2, mass_quality = physical_from_sbdb(phys_list, "GM", 1.0)
        mass_kg = gm_km3_s2 * 1e9 / SOLAR_G if gm_km3_s2 is not None else None
        radius_m, radius_quality = physical_from_sbdb(phys_list, "diameter", 500.0)
        quality = quality_summary(mass_kg, mass_quality, radius_m, radius_quality)

        bodies.append({
            "spkid": spkid,
            "name": name,
            "sbdb_fullname": obj["fullname"],
            "horizons_target": target,
            "kind": kind,
            "sbdb_kind": obj["kind"],
            "orbit_class": orbit_class,
            "orbit_id": orbit_id,
            "soln_date": orb["soln_date"],
            **elements,
            "mass_kg": mass_kg,
            "radius_m": radius_m,
            "quality": quality,
            "mass_quality": mass_quality,
            "radius_quality": radius_quality,
            "nongrav": nongrav,
            "note": build_note(orbit_id, orbit_class, nongrav),
        })
        time.sleep(0.2)

    snapshot = {
        "schema": 1,
        "epoch_jd": EPOCH,
        "frame": FRAME,
        "center": "Sun (500@10)",
        "sources": {"sbdb": SBDB, "horizons": HORIZONS},
        "experiment_header": EXPERIMENT_HEADER,
        "experiment_fields": EXPERIMENT_FIELDS,
        "checked": datetime.now(timezone.utc).isoformat(),
        "bodies": bodies,
    }
    validate(snapshot)
    atomic_write_text(DATA, json.dumps(snapshot, indent=2, ensure_ascii=False, allow_nan=False) + "\n")
    return snapshot


def experiment_row(body):
    mass = "0" if body["mass_kg"] is None else format(body["mass_kg"], ".17g")
    radius = "0" if body["radius_m"] is None else format(body["radius_m"], ".17g")
    fields = [
        str(body["spkid"]),
        body["name"],
        format(body["q_au"], ".17g"),
        format(body["e"], ".17g"),
        format(body["i_deg"], ".17g"),
        format(body["om_deg"], ".17g"),
        format(body["w_deg"], ".17g"),
        format(body["tp_jd"], ".17g"),
        mass,
        radius,
        str(body["mass_quality"]),
        str(body["radius_quality"]),
    ]
    return "\t".join(fields)


def experiment_tsv(snapshot, spkids=None):
    bodies = snapshot["bodies"]
    if spkids is not None:
        by_id = {b["spkid"]: b for b in bodies}
        bodies = [by_id[s] for s in spkids]
    require(1 <= len(bodies) <= EXPERIMENT_CAPACITY, "experiment selection must hold 1..16 bodies")
    lines = [EXPERIMENT_HEADER, *(experiment_row(b) for b in bodies)]
    text = "\n".join(lines) + "\n"
    require(len(text.encode("utf-8")) < EXPERIMENT_TEXT_BYTES, "experiment TSV exceeds SOLAR_EXPERIMENT_TEXT_BYTES")
    return text


def validate(snapshot):
    require(isinstance(snapshot, dict), "snapshot must be a JSON object")
    require(snapshot.get("schema") == 1, "unsupported comets snapshot schema")
    require(snapshot.get("epoch_jd") == EPOCH, f"epoch_jd must be {EPOCH}")
    require(snapshot.get("frame") == FRAME, f"frame must be {FRAME!r}")
    require(snapshot.get("experiment_header") == EXPERIMENT_HEADER, "unexpected experiment_header")
    require(snapshot.get("experiment_fields") == EXPERIMENT_FIELDS, "unexpected experiment_fields")
    bodies = snapshot.get("bodies")
    require(isinstance(bodies, list), "bodies must be a list")

    spkids = [b.get("spkid") for b in bodies]
    require(len(spkids) == len(set(spkids)), "duplicate spkid in comets snapshot")
    expected_spkids = {t[0] for t in TARGETS}
    require(set(spkids) == expected_spkids, "comets snapshot must cover all curated bodies exactly once")

    required_keys = {
        "spkid", "name", "kind", "epoch_jd", "q_au", "e", "i_deg",
        "om_deg", "w_deg", "ma_deg", "tp_jd", "mass_kg", "radius_m",
        "quality", "mass_quality", "radius_quality", "note",
    }
    kinds_by_id = {t[0]: t[4] for t in TARGETS}
    elliptic_count = 0
    hyperbolic_count = 0

    for b in bodies:
        require(isinstance(b, dict) and required_keys.issubset(b), f"missing required keys on {b!r}")
        spkid = b["spkid"]
        require(isinstance(spkid, int) and not isinstance(spkid, bool) and SPKID_MIN <= spkid <= SPKID_MAX,
                f"invalid spkid: {spkid!r}")
        name = b["name"]
        require(isinstance(name, str) and 0 < len(name.encode("utf-8")) < EXPERIMENT_NAME_BYTES,
                f"invalid name length for {spkid}")
        require(not any(ord(c) < 0x20 or ord(c) == 0x7F for c in name), f"control character in name: {name!r}")

        kind = b["kind"]
        require(kind in ("comet", "interstellar") and kind == kinds_by_id[spkid], f"{name}: unexpected kind {kind!r}")
        require(b["epoch_jd"] == EPOCH, f"{name}: epoch_jd must equal {EPOCH}")

        for key in ("q_au", "e", "i_deg", "om_deg", "w_deg", "ma_deg", "tp_jd"):
            require(is_finite_number(b[key]), f"{name}: non-finite {key}")

        require(0.0 < b["q_au"] <= EXPERIMENT_MAX_PERIHELION_AU, f"{name}: q_au {b['q_au']} out of V40 bounds")
        require(0.0 <= b["i_deg"] <= 180.0, f"{name}: i_deg {b['i_deg']} out of [0, 180]")
        if kind == "comet":
            require(0.0 <= b["e"] < 1.0, f"{name}: comet eccentricity {b['e']} must be elliptic (< 1)")
            elliptic_count += 1
        else:
            require(b["e"] > 1.0, f"{name}: interstellar eccentricity {b['e']} must be hyperbolic (> 1)")
            hyperbolic_count += 1

        mass_kg = b["mass_kg"]
        radius_m = b["radius_m"]
        if mass_kg is not None:
            require(is_finite_number(mass_kg) and 0.0 < mass_kg <= EXPERIMENT_MAX_MASS_KG,
                    f"{name}: mass_kg {mass_kg} out of V40 bounds")
        if radius_m is not None:
            require(is_finite_number(radius_m) and 0.0 < radius_m <= EXPERIMENT_MAX_RADIUS_M,
                    f"{name}: radius_m {radius_m} out of V40 bounds")

        mq, rq = b["mass_quality"], b["radius_quality"]
        require(isinstance(mq, int) and not isinstance(mq, bool) and mq in (0, 1, 2, 3),
                f"{name}: invalid mass_quality {mq!r}")
        require(isinstance(rq, int) and not isinstance(rq, bool) and rq in (0, 1, 2, 3),
                f"{name}: invalid radius_quality {rq!r}")
        require((mass_kg is not None) == (mq != 2), f"{name}: mass_kg and mass_quality disagree")
        require((radius_m is not None) == (rq != 2), f"{name}: radius_m and radius_quality disagree")
        require(b["quality"] in ("measured", "estimated", "unknown"), f"{name}: invalid quality {b['quality']!r}")

        note = b["note"]
        require(isinstance(note, str) and "non-gravitational" in note.lower() and "outgassing" in note.lower(),
                f"{name}: note must carry explicit non-gravitational outgassing caveat")

    require(elliptic_count >= 1 and hyperbolic_count >= 1,
            "comets snapshot must include both elliptic and hyperbolic regimes")
    experiment_tsv(snapshot)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--refresh", action="store_true")
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--export-tsv", action="store_true")
    args = parser.parse_args(argv)
    if args.refresh:
        snapshot = refresh()
    else:
        try:
            snapshot = json.loads(DATA.read_text(encoding="utf-8"))
            validate(snapshot)
        except (OSError, ValueError, json.JSONDecodeError) as exc:
            raise SystemExit(f"comets snapshot check failed: {exc}") from exc
    if args.export_tsv:
        print(experiment_tsv(snapshot), end="")
        return 0
    print(f"Comets snapshot OK: {len(snapshot['bodies'])} curated bodies at JD {EPOCH}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
