"""Curated comets and interstellar visitors snapshot: offline validation and V40 bounds."""
import copy
import importlib.util
import json
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
TOOL = ROOT / "tools/comets_snapshot.py"
DATA = ROOT / "data/comets_snapshot.json"


def load_tool():
    spec = importlib.util.spec_from_file_location("comets_snapshot", TOOL)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


PLAIN_DECIMAL_RE = re.compile(r"^[+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?$")


class CometsSnapshotTests(unittest.TestCase):
    def setUp(self):
        self.comets = load_tool()
        self.snapshot = json.loads(DATA.read_text())

    def test_committed_snapshot_is_valid_and_tiny(self):
        self.assertLess(DATA.stat().st_size, 32 * 1024)
        self.comets.validate(self.snapshot)
        self.assertEqual(self.snapshot["epoch_jd"], 2461200.5)
        self.assertEqual(self.snapshot["frame"], "J2000 ecliptic")

    def test_curated_inventory_and_eccentricity_regimes(self):
        bodies = self.snapshot["bodies"]
        by_id = {b["spkid"]: b for b in bodies}
        expected_ids = {1000036, 1000012, 1000132, 50788063, 1003639, 1004083}
        self.assertEqual(set(by_id), expected_ids)

        elliptic = [b for b in bodies if b["kind"] == "comet"]
        hyperbolic = [b for b in bodies if b["kind"] == "interstellar"]
        self.assertEqual({b["spkid"] for b in elliptic}, {1000036, 1000012, 1000132})
        self.assertEqual({b["spkid"] for b in hyperbolic}, {50788063, 1003639, 1004083})
        for b in elliptic:
            self.assertTrue(0.0 <= b["e"] < 1.0, b["name"])
        for b in hyperbolic:
            self.assertGreater(b["e"], 1.0, b["name"])

        required_keys = {
            "spkid", "name", "kind", "epoch_jd", "q_au", "e", "i_deg",
            "om_deg", "w_deg", "ma_deg", "tp_jd", "mass_kg", "radius_m",
            "quality", "mass_quality", "radius_quality", "note",
        }
        for b in bodies:
            self.assertTrue(required_keys.issubset(b), f"{b.get('name')} missing keys")
            self.assertEqual(b["epoch_jd"], 2461200.5)
            self.assertIn("non-gravitational", b["note"].lower())
            self.assertIn("outgassing", b["note"].lower())

        # Physical provenance: 67P is measured, 1P/Hale-Bopp have estimated radii, ISOs unknown.
        self.assertEqual(by_id[1000012]["quality"], "measured")
        self.assertGreater(by_id[1000012]["mass_kg"], 0)
        self.assertGreater(by_id[1000012]["radius_m"], 0)
        for spkid in (1000036, 1000132):
            self.assertIsNone(by_id[spkid]["mass_kg"])
            self.assertGreater(by_id[spkid]["radius_m"], 0)
        for spkid in (50788063, 1003639, 1004083):
            self.assertIsNone(by_id[spkid]["mass_kg"])
            self.assertIsNone(by_id[spkid]["radius_m"])
            self.assertEqual(by_id[spkid]["quality"], "unknown")

    def test_v40_bounds_and_experiment_tsv_format(self):
        tsv = self.comets.experiment_tsv(self.snapshot)
        self.assertLess(len(tsv.encode("utf-8")), 16384)
        lines = tsv.splitlines()
        self.assertEqual(lines[0], "SOLAR_EXPERIMENT_V1 2461200.5")
        self.assertEqual(len(lines), 7)
        for row in lines[1:]:
            fields = row.split("\t")
            self.assertEqual(len(fields), 12, row)
            spkid = int(fields[0])
            self.assertTrue(1_000_000 <= spkid <= 2_147_483_647)
            name = fields[1]
            self.assertTrue(0 < len(name.encode("utf-8")) < 96)
            self.assertFalse(any(ord(c) < 0x20 or ord(c) == 0x7F for c in name))
            for num in fields[2:10]:
                self.assertRegex(num, PLAIN_DECIMAL_RE, row)
            q, e, inc, _, _, _, mass, radius = (float(x) for x in fields[2:10])
            mq, rq = int(fields[10]), int(fields[11])
            self.assertTrue(0 < q <= 1000.0)
            self.assertGreaterEqual(e, 0.0)
            self.assertTrue(0.0 <= inc <= 180.0)
            self.assertTrue(0.0 <= mass <= 1e23)
            self.assertTrue(0.0 <= radius <= 2.4e6)
            self.assertEqual(mass > 0.0, mq != 2)
            self.assertEqual(radius > 0.0, rq != 2)

    def test_validation_rejects_v40_and_schema_violations(self):
        # V40 q_au > 1000 AU
        broken = copy.deepcopy(self.snapshot)
        broken["bodies"][0]["q_au"] = 1000.5
        with self.assertRaisesRegex(ValueError, "q_au"):
            self.comets.validate(broken)

        # V40 radius_m > 2,400 km
        broken = copy.deepcopy(self.snapshot)
        broken["bodies"][0]["radius_m"] = 2.5e6
        with self.assertRaisesRegex(ValueError, "radius_m"):
            self.comets.validate(broken)

        # V40 mass_kg > 1e23 kg
        broken = copy.deepcopy(self.snapshot)
        broken["bodies"][1]["mass_kg"] = 1.1e23
        with self.assertRaisesRegex(ValueError, "mass_kg"):
            self.comets.validate(broken)

        # Missing outgassing caveat
        broken = copy.deepcopy(self.snapshot)
        broken["bodies"][0]["note"] = "Pure Keplerian orbit."
        with self.assertRaisesRegex(ValueError, "outgassing"):
            self.comets.validate(broken)

        # Regime mismatch: interstellar with e < 1
        broken = copy.deepcopy(self.snapshot)
        iso = next(b for b in broken["bodies"] if b["kind"] == "interstellar")
        iso["e"] = 0.95
        with self.assertRaisesRegex(ValueError, "eccentricity"):
            self.comets.validate(broken)

        # Unknown radius must carry radius_quality == 2
        broken = copy.deepcopy(self.snapshot)
        iso = next(b for b in broken["bodies"] if b["spkid"] == 50788063)
        iso["radius_quality"] = 0
        with self.assertRaisesRegex(ValueError, "radius_quality"):
            self.comets.validate(broken)

        # Missing body
        broken = copy.deepcopy(self.snapshot)
        broken["bodies"].pop()
        with self.assertRaisesRegex(ValueError, "curated"):
            self.comets.validate(broken)

    def test_cli_check_passes_offline_and_detects_corruption(self):
        ok = subprocess.run([sys.executable, str(TOOL), "--check"], capture_output=True, text=True)
        self.assertEqual(ok.returncode, 0, ok.stderr)

        with tempfile.TemporaryDirectory() as directory:
            bad_path = Path(directory) / "comets_snapshot.json"
            broken = copy.deepcopy(self.snapshot)
            broken["bodies"][0]["epoch_jd"] = 2451545.0
            bad_path.write_text(json.dumps(broken))
            with patch.object(self.comets, "DATA", bad_path):
                with self.assertRaises(SystemExit) as ctx:
                    self.comets.main(["--check"])
                self.assertNotEqual(ctx.exception.code, 0)

    def test_physical_from_sbdb_horizons_parse_export_tsv_and_subsetting(self):
        # physical_from_sbdb: measured (sigma <= 10%), estimated (sigma > 10% or missing), unknown.
        self.assertEqual(self.comets.physical_from_sbdb([{"name": "diameter", "value": "10", "sigma": "0.5"}], "diameter", 500.0), (5000.0, 0))
        self.assertEqual(self.comets.physical_from_sbdb([{"name": "diameter", "value": "10", "sigma": "2.5"}], "diameter", 500.0), (5000.0, 1))
        self.assertEqual(self.comets.physical_from_sbdb([{"name": "diameter", "value": "10", "sigma": "n/a"}], "diameter", 500.0), (5000.0, 1))
        self.assertEqual(self.comets.physical_from_sbdb([], "GM", 1.0), (None, 2))

        # fetch_horizons_elements parses valid response and rejects mismatched epoch.
        sample = (
            "Target body name: 1P/Halley {source: JPL#J863/77}\n"
            "Reference frame : Ecliptic of J2000.0\n"
            "JDTDB, Calendar Date, EC, QR, IN, OM, W, Tp, N, MA, TA, A, AD, PR,\n"
            "$$SOE\n"
            "2461200.5, A.D. 2026-Jun-09, 0.967, 0.586, 162.2, 58.4, 111.3, 2446467.3, 0.01, 180.0, 180.0, 17.8, 35.1, 27500,\n"
            "$$EOE\n"
        )
        with patch.object(self.comets, "fetch_json", return_value={"result": sample}):
            target, tag, elems = self.comets.fetch_horizons_elements("DES=1P; CAP")
        self.assertEqual(target, "1P/Halley")
        self.assertIn("JPL#J863/77", tag)
        self.assertAlmostEqual(elems["q_au"], 0.586)

        with patch.object(self.comets, "fetch_json", return_value={"result": sample.replace("2461200.5", "2451545.0")}):
            with self.assertRaisesRegex(ValueError, "epoch mismatch"):
                self.comets.fetch_horizons_elements("DES=1P; CAP")

        # spkids subsetting and --export-tsv CLI output.
        subset = self.comets.experiment_tsv(self.snapshot, spkids=[1000036, 50788063])
        self.assertEqual(len(subset.splitlines()), 3)
        self.assertIn("1P/Halley", subset)
        self.assertIn("1I/'Oumuamua", subset)
        cli = subprocess.run([sys.executable, str(TOOL), "--export-tsv"], capture_output=True, text=True)
        self.assertEqual(cli.returncode, 0, cli.stderr)
        self.assertEqual(cli.stdout, self.comets.experiment_tsv(self.snapshot))

    def test_rejection_survives_optimized_python(self):
        script = (
            "import importlib.util, json, sys\n"
            f"spec = importlib.util.spec_from_file_location('c', {str(TOOL)!r})\n"
            "c = importlib.util.module_from_spec(spec); spec.loader.exec_module(c)\n"
            f"d = json.load(open({str(DATA)!r}))\n"
            "d['bodies'].pop()\n"
            "try:\n    c.validate(d)\nexcept ValueError:\n    sys.exit(0)\n"
            "sys.exit(1)\n"
        )
        result = subprocess.run([sys.executable, "-O", "-c", script], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)


if __name__ == "__main__":
    unittest.main()
