import gzip
import importlib.util
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

spec = importlib.util.spec_from_file_location('catalog', Path(__file__).parents[1] / 'tools/small_body_catalog.py')
catalog = importlib.util.module_from_spec(spec)
spec.loader.exec_module(catalog)


class CatalogTest(unittest.TestCase):
    def test_snapshot_accounts_for_missing_orbits_and_rejects_duplicates(self):
        fields = catalog.FIELDS
        def row(id, kind='an', orbit='MBA', q=2):
            values = dict(spkid=id, pdes=str(id), full_name='Example', kind=kind,
                          **{'class': orbit}, epoch=2461200.5, equinox='J2000',
                          q=q, e=.1, i=3, om=4, w=5, tp=2461000.5,
                          GM=None, diameter=10, condition_code='2')
            return [values[f] for f in fields]
        payload = {'signature': {'version': '1.0'}, 'fields': fields, 'count': 3,
                   'data': [row(20000001), row(20000002, q=None), row(10000001, 'cn', 'JFC')]}
        records, excluded = catalog.normalize(payload)
        self.assertEqual((len(records), excluded), (2, 1))
        self.assertTrue(catalog.usable(records[0]))
        self.assertFalse(catalog.usable(records[1]))
        self.assertIsNone(records[0][11])
        payload['data'][1][0] = 20000001
        with self.assertRaises(ValueError):
            catalog.normalize(payload)

    def test_regeneration_audits_lookup_ranges_before_replacing_snapshot(self):
        record=[20000004,'4','Vesta','an','MBA',2461200.5,'J2000',2.148,.09,7,103,151,2461000.5,None,None,'0']
        payload={'signature':{'version':'1.0'},'fields':catalog.FIELDS,'count':1,'data':[record]}
        with tempfile.TemporaryDirectory() as directory:
            root=Path(directory); output=root/'catalog'; cache=root/'source.json.gz'
            cache.write_bytes(gzip.compress(json.dumps(payload).encode()))
            with patch.object(catalog,'OUT',output), patch.object(catalog,'CACHE',cache):
                # Use explicit path because the CLI's default argument is fixed
                # when the module is imported.
                original_check=catalog.check
                with patch.object(catalog,'check',side_effect=lambda path=None,allow_previous_schema=False:original_check(path or output,allow_previous_schema)):
                    catalog.generate()
                    manifest_path=output/'manifest.json'
                    manifest=json.loads(manifest_path.read_text())
                    manifest['schema']=1
                    for shard in manifest['shards']:
                        shard['index'].pop('contentSha256')
                        shard['data'].pop('contentSha256')
                    manifest['overview'].pop('contentSha256')
                    manifest_path.write_text(json.dumps(manifest))
                    catalog.generate()
                    self.assertFalse(output.with_name('catalog-previous').exists())
                    self.assertFalse((root/'catalog-previous').exists())
                    manifest=json.loads(manifest_path.read_text())
                    manifest['shards'][0]['minId']=1
                    (output/'manifest.json').write_text(json.dumps(manifest))
                    with self.assertRaisesRegex(ValueError,'lookup range'):
                        original_check(output)
        payload['signature']['version'] = 'unexpected'
        with self.assertRaises(ValueError):
            catalog.normalize(payload)

    def test_generation_refuses_to_replace_the_tracked_catalog_by_default(self):
        # SPEC C-catalog: regenerated gzip shards never delta-compress, so a
        # refresh must not silently add another full set to main's history.
        with self.assertRaisesRegex(ValueError, 'release assets'):
            catalog.generate()

    def test_failed_generation_leaves_nothing_publishable(self):
        # Astro copies everything under docs/public into the site, so a failed
        # run must not leave staging or backup directories beside the catalog.
        record=[20000004,'4','Vesta','an','MBA',2461200.5,'J2000',2.148,.09,7,103,151,2461000.5,None,None,'0']
        payload={'signature':{'version':'1.0'},'fields':catalog.FIELDS,'count':1,'data':[record]}
        with tempfile.TemporaryDirectory() as directory:
            root=Path(directory); public=root/'public'; public.mkdir(); output=public/'catalog'
            build=root/'build'; build.mkdir(); cache=build/'source.json.gz'
            cache.write_bytes(gzip.compress(json.dumps(payload).encode()))
            with patch.object(catalog,'OUT',output), patch.object(catalog,'CACHE',cache), \
                 patch.object(catalog,'check',side_effect=ValueError('simulated audit failure')):
                with self.assertRaisesRegex(ValueError,'simulated audit failure'):
                    catalog.generate()
            self.assertEqual(sorted(p.name for p in public.iterdir()), [])
            self.assertEqual(sorted(p.name for p in build.iterdir()), ['source.json.gz'])

    def test_usable_rejects_bool_and_check_rejects_path_escape_and_cli_requires_flag(self):
        self.assertFalse(catalog.usable([1, 'A', '1', 'MBA', 2461200.5, True, 0.1, 3.0, 4.0, 5.0, 2461000.5]))
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'manifest.json').write_text(json.dumps({
                'schema': 2, 'fields': catalog.RECORD_FIELDS, 'count': 1, 'mappable': 1,
                'unavailableOrbits': 0, 'excludedOtherComets': 0, 'sourceCount': 1, 'classes': {'MBA': 1},
                'shards': [{'class': 'MBA', 'count': 1, 'minId': 1, 'maxId': 1,
                            'index': {'file': '../escape.json.gz', 'bytes': 1, 'sha256': '0', 'contentSha256': '0'},
                            'data': {'file': 'a.json.gz', 'bytes': 1, 'sha256': '0', 'contentSha256': '0'}}],
                'overview': {'file': 'overview.json.gz', 'bytes': 1, 'sha256': '0', 'contentSha256': '0'},
            }), encoding='utf-8')
            with self.assertRaisesRegex(ValueError, 'escapes directory'):
                catalog.check(root)
        res = subprocess.run([sys.executable, str(Path(__file__).parents[1] / 'tools/small_body_catalog.py')],
                             capture_output=True, text=True)
        self.assertNotEqual(res.returncode, 0)

    def test_rename_failure_restores_previous_catalog(self):
        record = [20000004, '4', 'Vesta', 'an', 'MBA', 2461200.5, 'J2000', 2.148, .09, 7, 103, 151, 2461000.5, None, None, '0']
        payload = {'signature': {'version': '1.0'}, 'fields': catalog.FIELDS, 'count': 1, 'data': [record]}
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            output = root / 'catalog'
            cache = root / 'source.json.gz'
            cache.write_bytes(gzip.compress(json.dumps(payload).encode()))
            with patch.object(catalog, 'OUT', output), patch.object(catalog, 'CACHE', cache):
                original_check = catalog.check
                with patch.object(catalog, 'check', side_effect=lambda path=None, allow_previous_schema=False: original_check(path or output, allow_previous_schema)):
                    catalog.generate()
                    sentinel = output / 'manifest.json'
                    before = sentinel.read_text(encoding='utf-8')
                    real_rename = Path.rename
                    def fail_on_staging_to_out(self_path, target):
                        if target == output and self_path.name.startswith('.catalog-build-'):
                            raise OSError('simulated rename failure')
                        return real_rename(self_path, target)
                    with patch.object(Path, 'rename', fail_on_staging_to_out):
                        with self.assertRaisesRegex(OSError, 'simulated rename failure'):
                            catalog.generate()
                    self.assertTrue(output.is_dir())
                    self.assertEqual(sentinel.read_text(encoding='utf-8'), before)
                    self.assertFalse((root / 'catalog-previous').exists())


if __name__ == '__main__':
    unittest.main()
