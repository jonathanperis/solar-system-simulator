"""Offline unit tests (synthetic inputs & negative paths) for Python pipeline tools."""

from __future__ import annotations

import gzip
import hashlib
import http.client
import json
import math
import os
import struct
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import _common
import belt_sample
import build_revision
import constellations
import embed_binary
import export_experiment
import moon_maps
import prepare_wasm
import relief_maps
import serve_site
import write_wasm_manifest


def _minimal_jpeg(width: int, height: int) -> bytes:
    """Construct a minimal valid JPEG header containing SOI, SOF0(width, height), and EOI."""
    sof0_payload = struct.pack(">BHHB", 8, height, width, 3) + b"\x01\x11\x00\x02\x11\x00\x03\x11\x00"
    sof0 = b"\xff\xc0" + struct.pack(">H", len(sof0_payload) + 2) + sof0_payload
    return b"\xff\xd8" + sof0 + b"\xff\xd9"


def _synthetic_classic_tiff(width: int, height: int, *, trailing_ifd: bool = False) -> tuple[bytes, int]:
    """Build a minimal uncompressed little-endian classic TIFF (16-bit signed int)."""
    entries = [
        (256, 4, 1, struct.pack("<I", width)),        # ImageWidth
        (257, 4, 1, struct.pack("<I", height)),       # ImageLength
        (258, 3, 1, struct.pack("<HH", 16, 0)),       # BitsPerSample
        (259, 3, 1, struct.pack("<HH", 1, 0)),        # Compression = None
        (273, 4, 1, struct.pack("<I", 256)),          # StripOffsets
        (278, 4, 1, struct.pack("<I", height)),       # RowsPerStrip
        (339, 3, 1, struct.pack("<HH", 2, 0)),        # SampleFormat = int
    ]
    ifd_offset = 1024 if trailing_ifd else 8
    header = b"II" + struct.pack("<HI", 42, ifd_offset)
    ifd = struct.pack("<H", len(entries))
    for tag, kind, count, val in entries:
        ifd += struct.pack("<HHI", tag, kind, count) + val
    ifd += struct.pack("<I", 0)
    if trailing_ifd:
        blob = header + b"\x00" * (ifd_offset - len(header)) + ifd
    else:
        blob = header + ifd
    return blob, ifd_offset


def _synthetic_bigtiff(width: int, height: int) -> bytes:
    """Build a minimal uncompressed little-endian BigTIFF (32-bit float)."""
    entries = [
        (256, 4, 1, struct.pack("<Q", width)),
        (257, 4, 1, struct.pack("<Q", height)),
        (258, 3, 1, struct.pack("<H", 32).ljust(8, b"\x00")),
        (259, 3, 1, struct.pack("<H", 1).ljust(8, b"\x00")),
        (273, 16, 1, struct.pack("<Q", 4096)),
        (278, 4, 1, struct.pack("<Q", height)),
        (339, 3, 1, struct.pack("<H", 3).ljust(8, b"\x00")),
    ]
    ifd_offset = 16
    header = b"II" + struct.pack("<HHHQ", 43, 8, 0, ifd_offset)
    ifd = struct.pack("<Q", len(entries))
    for tag, kind, count, val in entries:
        ifd += struct.pack("<HHQ", tag, kind, count) + val
    ifd += struct.pack("<Q", 0)
    return header + ifd


class CommonHelpersTests(unittest.TestCase):
    def test_atomic_write_and_sha256_and_jpeg_dimensions(self):
        with tempfile.TemporaryDirectory() as td:
            p = Path(td) / "sub" / "file.txt"
            _common.atomic_write_text(p, "hello\n")
            self.assertEqual(p.read_text(encoding="utf-8"), "hello\n")
            self.assertEqual(_common.sha256_file(p), hashlib.sha256(b"hello\n").hexdigest())
            self.assertEqual(list(p.parent.iterdir()), [p])

        self.assertEqual(_common.jpeg_dimensions(_minimal_jpeg(1024, 512)), (1024, 512))
        with self.assertRaises(ValueError):
            _common.jpeg_dimensions(b"not-a-jpeg")
        with self.assertRaises(ValueError):
            _common.jpeg_dimensions(b"\xff\xd8\xff\xd9")


class BeltSampleTests(unittest.TestCase):
    def test_record_filtering_and_quantization(self):
        good = [1, "Ceres", "1", "MBA", 2461200.5, 2.55, 0.08, 10.59, 80.3, 73.6, 2461000.5]
        packed = belt_sample.record(good, 0)
        self.assertIsNotNone(packed)
        self.assertEqual(len(packed), 16)
        a_au, e_u16, i_u16, _, _, _, cls_code, reserved = struct.unpack("<fHHHHHBB", packed)
        self.assertAlmostEqual(a_au, 2.55 / (1 - 0.08), places=4)
        self.assertAlmostEqual(e_u16 / 65535.0, 0.08, places=4)
        self.assertAlmostEqual(i_u16 / 65535.0 * 180.0, 10.59, places=2)
        self.assertEqual((cls_code, reserved), (0, 0))

        # Reject e >= 0.97, e < 0, q <= 0, a > 1000 AU, non-finite, bool.
        for bad in (
            [1, "A", "1", "MBA", 2461200.5, 2.0, 0.97, 5.0, 0.0, 0.0, 2461000.5],
            [1, "A", "1", "MBA", 2461200.5, 2.0, -0.01, 5.0, 0.0, 0.0, 2461000.5],
            [1, "A", "1", "MBA", 2461200.5, 0.0, 0.1, 5.0, 0.0, 0.0, 2461000.5],
            [1, "A", "1", "MBA", 2461200.5, 600.0, 0.5, 5.0, 0.0, 0.0, 2461000.5],
            [1, "A", "1", "MBA", 2461200.5, math.nan, 0.1, 5.0, 0.0, 0.0, 2461000.5],
            [1, "A", "1", "MBA", 2461200.5, True, 0.1, 5.0, 0.0, 0.0, 2461000.5],
        ):
            with self.subTest(bad=bad):
                self.assertIsNone(belt_sample.record(bad, 0))


class ConstellationsTests(unittest.TestCase):
    def test_ra_wrapping_and_generation(self):
        with tempfile.TemporaryDirectory() as td:
            src = Path(td) / "lines.json"
            lic = Path(td) / "LICENSE"
            src.write_text(json.dumps({
                "features": [{
                    "id": "Ori",
                    "geometry": {"coordinates": [[[-90.0, 10.0], [15.25, -5.5]]]},
                }]
            }), encoding="utf-8")
            lic.write_text("BSD 3-Clause test notice\n", encoding="utf-8")
            with patch.object(constellations, "SOURCE", src), patch.object(constellations, "LICENSE", lic):
                generated = constellations.generate()
        self.assertIn("#define RENDER_CONSTELLATION_SEGMENTS 1", generated)
        self.assertIn("{270.0000f, 10.0000f, 15.2500f, -5.5000f}, /* Ori */", generated)


class ExportExperimentTests(unittest.TestCase):
    def _make_catalog(self, td: Path, row: list, shard_file: str = "MBA-0000.json.gz") -> tuple[Path, Path]:
        cat = td / "catalog"
        cat.mkdir()
        shard_path = cat / "MBA-0000.json.gz"
        shard_path.write_bytes(gzip.compress(json.dumps([row]).encode("utf-8")))
        manifest = {
            "epoch": 2461200.5,
            "shards": [{"class": "MBA", "minId": row[0], "maxId": row[0], "data": {"file": shard_file}}],
        }
        (cat / "manifest.json").write_text(json.dumps(manifest), encoding="utf-8")
        supp = td / "supplement.json"
        supp.write_text(json.dumps({"bodies": {}}), encoding="utf-8")
        return cat, supp

    def test_export_valid_and_v40_negative_paths(self):
        good_row = [20000001, "1 Ceres", "1", "MBA", 2461200.5, 2.55, 0.08, 10.59, 80.3, 73.6, 2461000.5, 62.6284, 939.4, "0"]
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            cat, supp = self._make_catalog(root, good_row)
            tsv = export_experiment.export([20000001], directory=cat, supplement_path=supp)
            lines = tsv.splitlines()
            self.assertEqual(lines[0], "SOLAR_EXPERIMENT_V1 2461200.5")
            cols = lines[1].split("\t")
            self.assertEqual(len(cols), 12)
            self.assertEqual(cols[0], "20000001")
            self.assertEqual(cols[1], "1 Ceres")

        # Negative paths: duplicate/empty ids, V40 q/mass/radius/control-char/name-length, shard path traversal.
        with self.assertRaisesRegex(ValueError, "1–16"):
            export_experiment.export([])
        with self.assertRaisesRegex(ValueError, "1–16"):
            export_experiment.export([1, 1])

        cases = [
            ("q > 1000", [20000001, "BadQ", "1", "MBA", 2461200.5, 1001.0, 0.1, 1.0, 0.0, 0.0, 2461000.5, None, None, "0"], "V40"),
            ("mass > 1e23", [20000001, "Huge", "1", "MBA", 2461200.5, 2.0, 0.1, 1.0, 0.0, 0.0, 2461000.5, 1e10, None, "0"], "mass"),
            ("radius > 2400 km", [20000001, "Wide", "1", "MBA", 2461200.5, 2.0, 0.1, 1.0, 0.0, 0.0, 2461000.5, None, 5000.0, "0"], "radius"),
            ("control char", [20000001, "Bad\tName", "1", "MBA", 2461200.5, 2.0, 0.1, 1.0, 0.0, 0.0, 2461000.5, None, None, "0"], "control"),
            ("long name", [20000001, "X" * 100, "1", "MBA", 2461200.5, 2.0, 0.1, 1.0, 0.0, 0.0, 2461000.5, None, None, "0"], "UTF-8"),
        ]
        for label, bad_row, pattern in cases:
            with self.subTest(case=label), tempfile.TemporaryDirectory() as td:
                cat, supp = self._make_catalog(Path(td), bad_row)
                with self.assertRaisesRegex(ValueError, pattern):
                    export_experiment.export([20000001], directory=cat, supplement_path=supp)

        with tempfile.TemporaryDirectory() as td:
            cat, supp = self._make_catalog(Path(td), good_row, shard_file="../escape.json.gz")
            with self.assertRaisesRegex(ValueError, "escapes"):
                export_experiment.export([20000001], directory=cat, supplement_path=supp)


class EmbedBinaryAndBuildRevisionTests(unittest.TestCase):
    def test_embed_binary_valid_and_negative(self):
        with tempfile.TemporaryDirectory() as td:
            src = Path(td) / "data.bin"
            dst = Path(td) / "out.inc"
            src.write_bytes(b"\x01\xab\xff")
            self.assertEqual(embed_binary.main([str(src), str(dst), "sample_asset"]), 0)
            text = dst.read_text(encoding="utf-8")
            self.assertIn("static const unsigned char sample_asset[] = {", text)
            self.assertIn("0x01, 0xab, 0xff", text)
            self.assertIn("static const int sample_asset_size = 3;", text)

            # Reject Unicode identifier and 0-byte empty input.
            self.assertEqual(embed_binary.main([str(src), str(dst), "αβγ"]), 2)
            empty = Path(td) / "empty.bin"
            empty.write_bytes(b"")
            self.assertEqual(embed_binary.main([str(empty), str(dst), "empty_sym"]), 1)

    def test_build_revision_sanitizes_and_preserves_mtime(self):
        self.assertEqual(build_revision.sanitize_revision("abc\x00\x07def-123"), "abcdef-123")
        with tempfile.TemporaryDirectory() as td:
            header = Path(td) / "revision.h"
            with patch.dict(os.environ, {"SOURCE_REVISION": "abc\x07\x1bdef-123"}):
                self.assertEqual(build_revision.main([str(header)]), 0)
            content = header.read_text(encoding="utf-8")
            self.assertEqual(content, '#define SOLAR_BUILD_REVISION "abcdef-123"\n')
            mtime_before = header.stat().st_mtime_ns
            time.sleep(0.02)
            with patch.dict(os.environ, {"SOURCE_REVISION": "abc\x07\x1bdef-123"}):
                self.assertEqual(build_revision.main([str(header)]), 0)
            self.assertEqual(header.stat().st_mtime_ns, mtime_before)
            self.assertEqual(build_revision.main([]), 2)


class WasmManifestAndPrepareTests(unittest.TestCase):
    def test_write_manifest_and_prepare_wasm(self):
        with tempfile.TemporaryDirectory() as td:
            src = Path(td) / "build"
            nested = src / "sub"
            nested.mkdir(parents=True)
            dst = Path(td) / "public"
            rev = Path(td) / "revision.h"
            rev.write_text('#define SOLAR_BUILD_REVISION "deadbeef1234"\n', encoding="utf-8")
            js_markers = (
                "solar-system-simulator.wasm reportState _solar_web_command _solar_web_experiment _solar_web_demo "
                "_solar_web_lesson _solar_web_export reportLabState downloadCsv clearBodies ccall addBody "
                "distanceM speedMps massKg radiusM massQuality radiusQuality achievedTimeScale pendingSeconds"
            )
            (nested / "solar-system-simulator.js").write_text(js_markers, encoding="utf-8")
            (nested / "solar-system-simulator.wasm").write_bytes(b"\x00asm\x01\x00\x00\x00")
            (nested / "catalog-orbits.wasm").write_bytes(b"\x00asm\x01\x00\x00\x00")
            (nested / "learning-lab.mjs").write_text("learning-lab.wasm _lab_start _lab_advance _lab_point _lab_export_csv", encoding="utf-8")
            (nested / "learning-lab.wasm").write_bytes(b"\x00asm\x01\x00\x00\x00")

            self.assertEqual(write_wasm_manifest.main([str(nested), str(rev)]), 0)
            manifest = json.loads((nested / "build-info.json").read_text(encoding="utf-8"))
            self.assertEqual(manifest["revision"], "deadbeef1234")
            self.assertEqual(set(manifest["files"]), set(_common.WASM_ARTIFACTS))

            self.assertEqual(prepare_wasm.main([str(src), str(dst)]), 0)
            for name in _common.WASM_BUNDLE_FILES:
                self.assertTrue((dst / name).is_file(), name)

            # Duplicate match must fail cleanly.
            (src / "catalog-orbits.wasm").write_bytes(b"\x00asm\x01\x00\x00\x00")
            with self.assertRaisesRegex(SystemExit, "found 2"):
                prepare_wasm.prepare(src, dst)


class ServeSiteTests(unittest.TestCase):
    def test_resolve_path_unquotes_and_blocks_traversal(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td) / "dist"
            root.mkdir()
            (root / "hello world.txt").write_text("ok", encoding="utf-8")
            (Path(td) / "secret.txt").write_text("no", encoding="utf-8")
            self.assertEqual(
                serve_site.resolve_site_path(root, "/solar-system-simulator/hello%20world.txt"),
                (root / "hello world.txt").resolve(),
            )
            for evil in (
                "/solar-system-simulator/../secret.txt",
                "/solar-system-simulator/%2e%2e/secret.txt",
                "/%2e%2e/secret.txt",
            ):
                self.assertEqual(serve_site.resolve_site_path(root, evil), root.resolve() / "missing")

    def test_http_fixtures_head_and_get_gating(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            (root / "index.html").write_text('<div data-runtime-src="/wasm/sim.js"></div>', encoding="utf-8")
            for fixtures_on in (False, True):
                server = serve_site.Server(("127.0.0.1", 0), serve_site.make_handler(root, test_fixtures=fixtures_on))
                port = server.server_address[1]
                thread = threading.Thread(target=server.serve_forever, daemon=True)
                thread.start()
                try:
                    conn = http.client.HTTPConnection("127.0.0.1", port, timeout=5)
                    conn.request("HEAD", "/__test__/missing-runtime/")
                    resp = conn.getresponse()
                    body = resp.read()
                    if fixtures_on:
                        self.assertEqual(resp.status, 200)
                        self.assertEqual(body, b"")
                        self.assertGreater(int(resp.getheader("Content-Length")), 0)
                        conn.request("GET", "/__test__/missing-runtime/")
                        resp2 = conn.getresponse()
                        self.assertEqual(resp2.status, 200)
                        self.assertIn(b"/missing-runtime.js", resp2.read())
                    else:
                        self.assertEqual(resp.status, 404)
                    conn.close()
                finally:
                    server.shutdown()
                    server.server_close()


class ReliefAndMoonMapsTests(unittest.TestCase):
    def test_tiff_layout_classic_trailing_ifd_and_bigtiff(self):
        classic, _ = _synthetic_classic_tiff(64, 32, trailing_ifd=False)
        layout = relief_maps.tiff_layout(classic, "https://example.invalid/test.tif")
        self.assertEqual((layout["width"], layout["height"], layout["bits"], layout["sample_format"]), (64, 32, 16, 2))

        # Trailing IFD beyond head triggers range-read instead of crashing.
        trailing, _ = _synthetic_classic_tiff(128, 64, trailing_ifd=True)
        head_only = trailing[:64]
        with patch.object(relief_maps, "read_range", side_effect=lambda url, start, length: trailing[start:start + length]):
            layout_t = relief_maps.tiff_layout(head_only, "https://example.invalid/trailing.tif")
        self.assertEqual((layout_t["width"], layout_t["height"]), (128, 64))

        big = _synthetic_bigtiff(256, 128)
        layout_b = relief_maps.tiff_layout(big, "https://example.invalid/big.tif")
        self.assertEqual((layout_b["width"], layout_b["height"], layout_b["bits"], layout_b["sample_format"]), (256, 128, 32, 3))

    def test_offline_map_checks_pass_and_reject_tampering(self):
        self.assertEqual(relief_maps.check(), 0)
        self.assertEqual(moon_maps.check(), 0)
        self.assertEqual(moon_maps.MAX_IMAGE_PIXELS, 500_000_000)
        self.assertEqual(relief_maps.MAX_IMAGE_PIXELS, 500_000_000)

        with tempfile.TemporaryDirectory() as td:
            d = Path(td)
            (d / "moon_relief.jpg").write_bytes(_minimal_jpeg(2048, 1024))
            with self.assertRaisesRegex(SystemExit, "SHA-256 mismatch"):
                relief_maps.check(d, ["moon"])
            (d / "moon_relief.jpg").write_bytes(_minimal_jpeg(512, 256))
            with self.assertRaisesRegex(SystemExit, "expected"):
                relief_maps.check(d, ["moon"])

            (d / "io.jpg").write_bytes(_minimal_jpeg(1024, 512))
            with self.assertRaisesRegex(SystemExit, "SHA-256 mismatch"):
                moon_maps.check(d, ["io"])
            (d / "io.jpg").write_bytes(_minimal_jpeg(64, 32))
            with self.assertRaisesRegex(SystemExit, "expected"):
                moon_maps.check(d, ["io"])

    def test_optional_pillow_math_if_installed(self):
        try:
            from PIL import Image
        except ImportError:
            self.skipTest("Pillow not installed")
            return
        # Flat height field yields neutral (128, 128, 255) tangent-space normal.
        # _subtract_ellipsoid subsamples every 4 pixels (9 basis functions), so use 32x16 (>= 32 samples).
        flat = Image.new("F", (32, 16), 100.0)
        normals = relief_maps.normal_map(flat, 1_000_000.0, 4.0)
        self.assertEqual(normals.getpixel((8, 4)), (128, 128, 255))
        detrended = relief_maps._subtract_ellipsoid(flat)
        lo, hi = detrended.getextrema()
        self.assertLess(max(abs(lo), abs(hi)), 1e-3)
        # Wrapped recentre preserves pixel values.
        img = Image.new("RGB", (8, 4), (10, 20, 30))
        img.putpixel((0, 0), (200, 100, 50))
        rolled = moon_maps.recentre(img, 0.0)
        self.assertEqual(rolled.getpixel((4, 0)), (200, 100, 50))


if __name__ == "__main__":
    unittest.main()
