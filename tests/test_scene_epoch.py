"""Scene epoch snapshot: identity, coverage and generation hold offline."""
import copy
import importlib.util
import json
import math
import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TOOL = ROOT / 'tools/scene_epoch.py'
spec = importlib.util.spec_from_file_location('scene_epoch', TOOL)
scene_epoch = importlib.util.module_from_spec(spec)
spec.loader.exec_module(scene_epoch)


class SceneEpochSnapshot(unittest.TestCase):
    def setUp(self):
        self.snapshot = json.loads(scene_epoch.DATA.read_text())

    def test_committed_snapshot_is_valid_and_generated(self):
        scene_epoch.validate(self.snapshot)
        self.assertEqual(scene_epoch.GENERATED.read_text(), scene_epoch.generate(self.snapshot))

    def test_a_code_that_resolves_to_an_asteroid_is_not_a_moon(self):
        self.assertFalse(scene_epoch.identity_matches('75052 (1999 UM50)', 'S/2025 U 1', 75052))
        self.assertTrue(scene_epoch.identity_matches('S2023_S63 (65303)', 'S/2023 S 63', 65303))
        self.assertTrue(scene_epoch.identity_matches('Io (501)', 'Io', 501))
        self.assertTrue(scene_epoch.identity_matches('Pluto Barycenter (9)', 'Pluto Barycenter', 999))

    def test_every_catalogued_body_is_covered_once(self):
        broken = copy.deepcopy(self.snapshot)
        broken['bodies'].pop()
        with self.assertRaisesRegex(ValueError, 'cover every catalogued body'):
            scene_epoch.validate(broken)

    def test_undated_bodies_are_few_and_named(self):
        undated = self.snapshot['undated']
        self.assertLessEqual(len(undated), 5)
        for body in undated:
            self.assertTrue(body['name'] and body['code'])

    def test_states_are_in_kilometres(self):
        io = next(b for b in self.snapshot['bodies'] if b['code'] == 501)
        distance = sum(x * x for x in io['position_km']) ** 0.5
        self.assertTrue(400_000 < distance < 440_000)

    def test_a_moon_measured_from_the_wrong_centre_is_rejected(self):
        # A bare "499" centre once returned Phobos ~3e8 km away (PR #40 review).
        broken = copy.deepcopy(self.snapshot)
        phobos = next(b for b in broken['bodies'] if b['code'] == 6)
        phobos['position_km'] = [227883539.9, 230269982.1, -3101923.3]
        with self.assertRaisesRegex(ValueError, 'Phobos: .* check the Horizons centre'):
            scene_epoch.validate(broken)

    def test_inner_moons_are_measured_from_their_planet_centre(self):
        for code, center in ((4, '@399'), (6, '@499'), (7, '@499')):
            body = next(b for b in self.snapshot['bodies'] if b['code'] == code)
            self.assertEqual(body['center'], center)

    def test_dwarf_planet_identities_match(self):
        cases = (
            (20000001, 'Ceres', '1 Ceres', '1 Ceres (A801 AA)'),
            (20136199, 'Eris', '136199 Eris', '136199 Eris (2003 UB313)'),
            (20136108, 'Haumea', '136108 Haumea', '136108 Haumea (2003 EL61)'),
            (20136472, 'Makemake', '136472 Makemake', '136472 Makemake (2005 FY9)'),
        )
        for code, name, short_target, full_target in cases:
            self.assertTrue(scene_epoch.identity_matches(short_target, name, code))
            self.assertTrue(scene_epoch.identity_matches(full_target, name, code))
        self.assertFalse(scene_epoch.identity_matches('1 Ceres', 'Eris', 20136199))
        self.assertFalse(scene_epoch.identity_matches('136199 Eris', 'Ceres', 20000001))

    def test_dwarf_planets_have_heliocentric_epoch_states(self):
        au_km = 149597870.7
        expected_ranges_au = {
            20000001: ('Ceres', 2.0, 4.0),
            20136199: ('Eris', 85.0, 105.0),
            20136108: ('Haumea', 40.0, 60.0),
            20136472: ('Makemake', 40.0, 60.0),
        }
        inc_text = scene_epoch.GENERATED.read_text()
        for code, (name, lo_au, hi_au) in expected_ranges_au.items():
            body = next((b for b in self.snapshot['bodies'] if b['code'] == code), None)
            self.assertIsNotNone(body, f'missing {name} ({code}) in scene_epoch.json')
            self.assertEqual(body['name'], name)
            self.assertEqual(body['center'], '500@10')
            r_au = sum(x * x for x in body['position_km']) ** 0.5 / au_km
            self.assertTrue(lo_au <= r_au <= hi_au, f'{name} distance {r_au:.2f} AU out of range')
            self.assertIn(f'{{{code}, {{', inc_text)

    def test_heliocentric_body_outside_solar_range_is_rejected(self):
        broken = copy.deepcopy(self.snapshot)
        vesta = next(b for b in broken['bodies'] if b['code'] == 8)
        vesta['position_km'] = [1000.0, 0.0, 0.0]
        with self.assertRaisesRegex(ValueError, 'heliocentric range'):
            scene_epoch.validate(broken)

    def test_duplicate_too_many_undated_nonfinite_and_unclosed_paren(self):
        # Missing closing parenthesis must not mis-slice.
        self.assertFalse(scene_epoch.identity_matches('75052 (1999 UM50', 'S/2025 U 1', 75052))

        dup = copy.deepcopy(self.snapshot)
        dup['bodies'].append(copy.deepcopy(dup['bodies'][0]))
        with self.assertRaisesRegex(ValueError, 'duplicate body'):
            scene_epoch.validate(dup)

        many_undated = copy.deepcopy(self.snapshot)
        for _ in range(5):
            moved = many_undated['bodies'].pop()
            many_undated['undated'].append({'code': moved['code'], 'name': moved['name'], 'horizons_target': None})
        with self.assertRaisesRegex(ValueError, 'too many undated'):
            scene_epoch.validate(many_undated)

        nonfinite = copy.deepcopy(self.snapshot)
        nonfinite['bodies'][0]['velocity_km_s'][0] = math.nan
        with self.assertRaisesRegex(ValueError, 'nonfinite'):
            scene_epoch.validate(nonfinite)

        with self.assertRaisesRegex(ValueError, 'unknown --only'):
            scene_epoch.refresh(only={999999999})

    def test_rejection_survives_optimized_python(self):
        script = (
            "import importlib.util, json, sys\n"
            f"spec = importlib.util.spec_from_file_location('s', {str(TOOL)!r})\n"
            "s = importlib.util.module_from_spec(spec); spec.loader.exec_module(s)\n"
            "d = json.loads(s.DATA.read_text(encoding='utf-8'))\n"
            "d['bodies'].pop()\n"
            "try:\n    s.validate(d)\nexcept ValueError:\n    sys.exit(0)\n"
            "sys.exit(1)\n"
        )
        result = subprocess.run([sys.executable, '-O', '-c', script], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)


if __name__ == '__main__':
    unittest.main()
