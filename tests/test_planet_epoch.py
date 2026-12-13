"""The planetary epoch snapshot must record each planet's own Horizons body."""
import copy
import importlib.util
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
TOOL = ROOT / 'tools/planet_epoch.py'
spec = importlib.util.spec_from_file_location('planet_epoch', TOOL)
planet_epoch = importlib.util.module_from_spec(spec)
spec.loader.exec_module(planet_epoch)


class PlanetEpochProvenance(unittest.TestCase):
    def setUp(self):
        self.snapshot = json.loads(planet_epoch.DATA.read_text(encoding='utf-8'))

    def output_for(self, snapshot):
        with tempfile.TemporaryDirectory() as directory:
            data_path = Path(directory) / 'planet_epoch.json'
            data_path.write_text(json.dumps(snapshot), encoding='utf-8')
            with patch.object(planet_epoch, 'DATA', data_path):
                return planet_epoch.output()

    def test_committed_snapshot_generates_and_rotates_axes(self):
        generated = self.output_for(self.snapshot)
        self.assertEqual(generated, planet_epoch.GENERATED.read_text(encoding='utf-8'))
        # Verify ecliptic (X, Y, Z) km -> simulation (X, Z, -Y) m for Mercury.
        merc = self.snapshot['planets'][0]
        px, py, pz = merc['position_km']
        vx, vy, vz = merc['velocity_km_s']
        expected = '{' + ','.join(format(v * 1000, '.17g') for v in (px, pz, -py, vx, vz, -vy)) + '},'
        self.assertIn(expected, generated)

    def test_target_must_name_the_entrys_own_body(self):
        broken = copy.deepcopy(self.snapshot)
        earth = next(p for p in broken['planets'] if p['name'] == 'Earth')
        earth['target'] = 'Jupiter Barycenter (5)'
        with self.assertRaisesRegex(ValueError, 'not Horizons body 3'):
            self.output_for(broken)

    def test_planet_centre_is_rejected_for_moon_systems(self):
        broken = copy.deepcopy(self.snapshot)
        earth = next(p for p in broken['planets'] if p['name'] == 'Earth')
        earth['target'] = 'Earth (3)'
        with self.assertRaisesRegex(ValueError, 'not a system barycenter'):
            self.output_for(broken)

    def test_horizons_id_source_frame_and_state_bounds_checked(self):
        broken_id = copy.deepcopy(self.snapshot)
        broken_id['planets'][2]['horizons_id'] = 399
        with self.assertRaisesRegex(ValueError, 'Horizons body 3'):
            self.output_for(broken_id)

        broken_cmd = copy.deepcopy(self.snapshot)
        broken_cmd['planets'][2]['source'] = 'https://ssd.jpl.nasa.gov/api/horizons.api?COMMAND=399&x=1'
        with self.assertRaisesRegex(ValueError, 'Horizons body 3'):
            self.output_for(broken_cmd)

        broken_frame = copy.deepcopy(self.snapshot)
        broken_frame['frame'] = 'ICRF equator'
        with self.assertRaisesRegex(ValueError, 'review changed'):
            self.output_for(broken_frame)

        broken_vec = copy.deepcopy(self.snapshot)
        broken_vec['planets'][0]['position_km'] = [1.0, 2.0]
        with self.assertRaisesRegex(ValueError, '3 finite numbers'):
            self.output_for(broken_vec)

    def test_check_detects_stale_include(self):
        with tempfile.TemporaryDirectory() as directory:
            stale = Path(directory) / 'planet_epoch.inc'
            stale.write_text('// stale\n', encoding='utf-8')
            with patch.object(planet_epoch, 'GENERATED', stale):
                with self.assertRaises(SystemExit):
                    planet_epoch.main(['--check'])

    def test_rejection_survives_optimized_python(self):
        script = (
            "import importlib.util, json, sys, tempfile\n"
            "from pathlib import Path\n"
            f"spec = importlib.util.spec_from_file_location('p', {str(TOOL)!r})\n"
            "p = importlib.util.module_from_spec(spec); spec.loader.exec_module(p)\n"
            "d = json.loads(p.DATA.read_text(encoding='utf-8'))\n"
            "d['planets'][2]['target'] = 'Earth (3)'\n"
            "with tempfile.TemporaryDirectory() as td:\n"
            "    f = Path(td) / 'p.json'; f.write_text(json.dumps(d), encoding='utf-8')\n"
            "    p.DATA = f\n"
            "    try:\n        p.output()\n    except ValueError:\n        sys.exit(0)\n"
            "sys.exit(1)\n"
        )
        result = subprocess.run([sys.executable, '-O', '-c', script], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)


if __name__ == '__main__':
    unittest.main()
