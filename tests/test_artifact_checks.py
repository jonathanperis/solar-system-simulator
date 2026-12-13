"""Negative contract tests for structural bundle and internal-route validation."""
import gzip
import hashlib
import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from check_docs_routes import (
    check_astro_generated,
    check_internal_references,
    check_legacy_redirects,
    check_not_found_page,
    check_page_security,
    check_preview_tags,
    check_public_sources,
    check_runtime_assets,
    check_site_images,
    check_sitemap,
    check_svg_static,
)
from check_wasm_artifacts import main as check_wasm


class ArtifactChecks(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        (ROOT / "build").mkdir(exist_ok=True)
    def test_every_generated_html_document_carries_the_astro_marker(self):
        astro = '<html><head><meta name="generator" content="Astro v7.3.6"></head></html>'
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as directory:
            root = Path(directory)
            (root / "docs").mkdir()
            (root / "index.html").write_text(astro)
            (root / "docs/index.html").write_text(astro)
            (root / "legacy.html").write_text(astro)
            check_astro_generated(root)
            for name, html in (("docs/index.html", "<html><head></head></html>"),
                               ("stray.htm", "<html>hand written</html>"),
                               ("legacy.html", '<meta name="generator" content="Hugo">'),
                               ("docs/index.html", "<!-- Astro v7 --><html></html>")):
                with self.subTest(name=name, html=html), self.assertRaises(SystemExit):
                    (root / name).write_text(html)
                    check_astro_generated(root)
                (root / name).write_text(astro)

    def test_pages_carry_a_leading_strict_csp_without_inline_code(self):
        csp = ('<meta http-equiv="Content-Security-Policy" content="default-src \'self\'; '
               'script-src \'self\' \'wasm-unsafe-eval\'; style-src \'self\'; object-src \'none\'">')
        head = f'<html><head><meta charset="utf-8">{csp}<link rel="stylesheet" href="a.css">'
        check_page_security("index.html", head + '<script type="module" src="a.js"></script></head><body></body></html>')
        # Google's documented GA4 subdomain wildcards are the only permitted
        # wildcards, and only in the fetch directives analytics needs (V17).
        analytics = head.replace("object-src 'none'", "object-src 'none'; connect-src 'self' https://*.google-analytics.com "
                                 "https://*.analytics.google.com https://*.googletagmanager.com; "
                                 "img-src 'self' https://*.google-analytics.com https://*.googletagmanager.com")
        check_page_security("index.html", analytics + '</head></html>')
        for html in (
            '<html><head><meta charset="utf-8"><script src="a.js"></script></head></html>',
            '<html><head><link rel="stylesheet" href="a.css">' + csp + '</head></html>',
            head + '<script>alert(1)</script></head></html>',
            head + '</head><body><style>p{}</style></body></html>',
            head + '</head><body><p style="color:red">x</p></body></html>',
            head.replace("style-src 'self'", "style-src 'self' 'unsafe-inline'") + '</head></html>',
            head.replace("script-src 'self'", "script-src 'self' 'unsafe-eval'") + '</head></html>',
            head.replace("script-src 'self'", "script-src 'self' 'unsafe-hashes'") + '</head></html>',
            head.replace("script-src 'self'", "script-src 'self' data:") + '</head></html>',
            head.replace("script-src 'self'", "SCRIPT-SRC 'SELF' 'UNSAFE-INLINE'") + '</head></html>',
            head.replace("script-src 'self' 'wasm-unsafe-eval'", "script-src 'unsafe-inline'; script-src 'self'") + '</head></html>',
            head.replace("object-src 'none'", "") + '</head></html>',
            head + '</head><body><img src="a.png" onclick="alert(1)"></body></html>',
            head.replace("object-src 'none'", "object-src 'none'; img-src https://*.example.com") + '</head></html>',
            head.replace("script-src 'self'", "script-src 'self' https://*.google-analytics.com") + '</head></html>',
            head.replace("object-src 'none'", "object-src 'none'; connect-src *") + '</head></html>',
        ):
            with self.subTest(html=html), self.assertRaises(SystemExit):
                check_page_security("index.html", html)

    def test_scriptable_document_types_need_an_explicit_allow_list(self):
        astro = '<html><head><meta name="generator" content="Astro v7.3.6"></head></html>'
        for name in ("icon.svg", "logo.SVGZ", "page.xhtml", "page.xht", "include.shtml"):
            with tempfile.TemporaryDirectory(dir=ROOT / "build") as directory:
                dist = Path(directory) / "dist"
                public = Path(directory) / "public"
                dist.mkdir()
                public.mkdir()
                (dist / "index.html").write_text(astro)
                check_astro_generated(dist)
                check_public_sources(public)
                with self.subTest(where="dist", name=name), self.assertRaises(SystemExit):
                    (dist / name).write_text('<svg xmlns="http://www.w3.org/2000/svg"><script>alert(1)</script></svg>')
                    check_astro_generated(dist)
                with self.subTest(where="public", name=name), self.assertRaises(SystemExit):
                    (public / name).write_text("<svg/>")
                    check_public_sources(public)
                with self.subTest(where="allow-list", name=name):
                    check_astro_generated(dist, allowed={name})
                    check_public_sources(public, allowed={name})

    def test_site_images_are_a_1200x630_card_and_a_static_icon_set(self):
        def png(width, height):
            return b"\x89PNG\r\n\x1a\n" + b"\x00\x00\x00\x0dIHDR" + width.to_bytes(4, "big") + height.to_bytes(4, "big") + bytes(5)
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as directory:
            dist = Path(directory)
            (dist / "social-preview.png").write_bytes(png(1200, 630))
            (dist / "favicon-32x32.png").write_bytes(png(32, 32))
            (dist / "apple-touch-icon.png").write_bytes(png(180, 180))
            (dist / "favicon.svg").write_text('<svg xmlns="http://www.w3.org/2000/svg"><circle r="4"/></svg>')
            check_site_images(dist)
            for svg in ('<svg><script>alert(1)</script></svg>', '<svg><rect onload="x()"/></svg>',
                        '<svg><image href="https://example.test/a.png"/></svg>', '<svg><rect style="fill:url(https://x)"/></svg>',
                        '<svg><style>@import "https://example.test/icon.css";</style></svg>'):
                with self.subTest(svg=svg), self.assertRaises(SystemExit):
                    (dist / "favicon.svg").write_text(svg)
                    check_site_images(dist)
            (dist / "favicon.svg").write_text("<svg/>")
            (dist / "nested").mkdir()
            (dist / "nested/extra.svg").write_text('<svg><script>alert(1)</script></svg>')
            with self.subTest(case="non-favicon svg"), self.assertRaises(SystemExit):
                check_svg_static(dist)
            (dist / "nested/extra.svg").unlink()
            (dist / "nested/extra.svgz").write_bytes(gzip.compress(b'<svg><rect onload="x()"/></svg>'))
            with self.subTest(case="svgz active content"), self.assertRaises(SystemExit):
                check_svg_static(dist)
            (dist / "nested/extra.svgz").unlink()
            (dist / "favicon-32x32.png").unlink()
            with self.subTest(case="missing icon"), self.assertRaises(SystemExit):
                check_site_images(dist)
            (dist / "favicon-32x32.png").write_bytes(png(32, 32))
            (dist / "social-preview.png").write_bytes(png(1200, 600))
            with self.assertRaises(SystemExit):
                check_site_images(dist)

    def test_every_page_carries_the_link_preview_tags(self):
        html = ('<meta property="og:image" content="https://jonathanperis.dev/solar-system-simulator/social-preview.png">'
                '<meta name="twitter:card" content="summary_large_image"><meta property="og:image:width" content="1200">'
                '<link rel="apple-touch-icon" href="/solar-system-simulator/apple-touch-icon.png">')
        check_preview_tags("404.html", html)
        with self.assertRaises(SystemExit):
            check_preview_tags("physics/index.html", html.replace('summary_large_image', 'summary'))

    def test_not_found_page_is_an_astro_noindex_page_linking_home(self):
        good = ('<html><head><meta name="generator" content="Astro v7.3.6"><meta name="robots" content="noindex">'
                '</head><body><a href="/solar-system-simulator/">Simulator</a>'
                '<a href="/solar-system-simulator/learn/">Learn</a><a href="/solar-system-simulator/catalog/">Catalog</a>'
                '<a href="/solar-system-simulator/about/">About</a></body></html>')
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as directory:
            dist = Path(directory)
            with self.assertRaises(SystemExit):
                check_not_found_page(dist)
            (dist / "404.html").write_text(good)
            check_not_found_page(dist)
            for html in (good.replace('<meta name="generator" content="Astro v7.3.6">', ""),
                         good.replace('<meta name="robots" content="noindex">', ""),
                         good.replace('href="/solar-system-simulator/learn/"', 'href="learn/"'),
                         good.replace('href="/solar-system-simulator/"', 'href="../"'),
                         good.replace('href="/solar-system-simulator/"', 'href="/"'),
                         good.replace("</head>", '<link rel="canonical" href="https://example.test/"></head>')):
                with self.subTest(html=html), self.assertRaises(SystemExit):
                    (dist / "404.html").write_text(html)
                    check_not_found_page(dist)

    def test_public_assets_cannot_contain_hand_written_html_or_robots(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as directory:
            public = Path(directory)
            (public / "wasm").mkdir()
            (public / "wasm/runtime.js").write_text("// generated runtime")
            (public / "favicon.ico").write_bytes(b"\x00\x00\x01\x00")
            check_public_sources(public)
            for name in ("wasm/solar-system-simulator.html", "notes.HTM", "sitemap.xml", "robots.txt"):
                with self.subTest(name=name), self.assertRaises(SystemExit):
                    (public / name).write_text("<html></html>")
                    try:
                        check_public_sources(public)
                    finally:
                        (public / name).unlink()

    def test_sitemap_matches_generated_pages(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as directory:
            root = Path(directory)
            (root / "index.html").write_text("home")
            (root / "small-bodies").mkdir()
            (root / "small-bodies/index.html").write_text("catalog")
            # A retired URL's redirect stub is noindex and not a sitemap page.
            (root / "physics").mkdir()
            (root / "physics/index.html").write_text('<meta name="robots" content="noindex">')
            base = "https://jonathanperis.dev/solar-system-simulator/"
            expected = [base, base + "small-bodies/"]

            def sitemap(urls):
                (root / "sitemap.xml").write_text(
                    '<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">' +
                    "".join(f"<url><loc>{url}</loc></url>" for url in urls) + "</urlset>")

            sitemap(expected)
            check_sitemap(root)
            for urls in ([base], expected + [base + "removed/"], expected + [base]):
                with self.subTest(urls=urls), self.assertRaises(SystemExit):
                    sitemap(urls)
                    check_sitemap(root)
            (root / "sitemap.xml").write_text("<urlset><unclosed>")
            with self.subTest(case="malformed xml"), self.assertRaises(SystemExit):
                check_sitemap(root)

    def test_legacy_redirects_and_runtime_assets_checks(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as directory:
            dist = Path(directory) / "dist"
            dist.mkdir()
            (dist / "simulator").mkdir()
            (dist / "simulator/index.html").write_text('<meta name="robots" content="noindex">')
            with self.assertRaises(SystemExit):
                check_legacy_redirects(dist)
            with self.assertRaises(SystemExit):
                check_runtime_assets(dist)

    def test_missing_assets_and_base_path_escape_are_rejected(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as directory:
            root = Path(directory) / "dist"
            root.mkdir()
            (root.parent / "outside.js").write_text("// outside published tree")
            (root / "asset.js").write_text("// fixture")
            check_internal_references(root, "index.html", '<script src="/solar-system-simulator/asset.js"></script>')
            for reference in ("/asset.js", "/solar-system-simulator/missing.js", "/solar-system-simulator/../outside.js",
                              "/solar-system-simulator/%2e%2e/outside.js"):
                with self.subTest(reference=reference), self.assertRaises(SystemExit):
                    check_internal_references(root, "index.html", f'<script src="{reference}"></script>')

    def test_bundle_provenance_detects_changed_or_missing_companions(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as directory:
            root = Path(directory)
            names = ["solar-system-simulator.js", "solar-system-simulator.wasm", "catalog-orbits.wasm", "learning-lab.mjs", "learning-lab.wasm"]
            markers = "solar-system-simulator.wasm reportState _solar_web_command _solar_web_experiment _solar_web_demo " \
                "_solar_web_lesson _solar_web_export reportLabState downloadCsv clearBodies ccall addBody distanceM speedMps " \
                "massKg radiusM massQuality radiusQuality achievedTimeScale pendingSeconds"
            (root / names[0]).write_text(markers)
            for name in (names[1], names[2], names[4]):
                (root / name).write_bytes(b"\x00asm\x01\x00\x00\x00")
            (root / names[3]).write_text('learning-lab.wasm _lab_start _lab_advance _lab_point _lab_export_csv')
            manifest = {"schema": 1, "revision": "test-fixture", "files": {
                name: hashlib.sha256((root / name).read_bytes()).hexdigest() for name in names}}
            (root / "build-info.json").write_text(json.dumps(manifest))
            with patch.object(sys, "argv", ["checker", str(root)]):
                self.assertEqual(check_wasm(), 0)
                # A custom section is id 0, then its byte size, name length and name.
                def leb(n):
                    out = bytearray()
                    while True:
                        b = n & 0x7F
                        n >>= 7
                        if n:
                            out.append(b | 0x80)
                        else:
                            out.append(b)
                            return bytes(out)

                def custom(name, payload=b"x"):
                    body = leb(len(name)) + name + payload
                    return b"\x00" + leb(len(body)) + body

                def update_wasm(name, content):
                    (root / name).write_bytes(content)
                    manifest["files"][name] = hashlib.sha256(content).hexdigest()
                    (root / "build-info.json").write_text(json.dumps(manifest))

                def restore_wasm(name):
                    update_wasm(name, b"\x00asm\x01\x00\x00\x00")

                for name, section_name, expect_fail in (
                    (names[1], b".debug_info", True),
                    (names[2], b".debug_line", True),
                    (names[4], b".debug_str", True),
                    (names[1], b"name", True),
                    (names[1], b"sourceMappingURL", True),
                    (names[1], b"external_debug_info", True),
                    (names[1], b"producers", False),
                ):
                    # Also exercise multi-byte LEB128 via a >128-byte payload on producers.
                    payload = b"x" * (200 if not expect_fail else 1)
                    section = custom(section_name, payload)
                    with self.subTest(module=name, section=section_name):
                        update_wasm(name, b"\x00asm\x01\x00\x00\x00" + section)
                        try:
                            if expect_fail:
                                with self.assertRaisesRegex(SystemExit, "debug"):
                                    check_wasm()
                            else:
                                self.assertEqual(check_wasm(), 0)
                        finally:
                            restore_wasm(name)

                for label, payload, pattern in (
                    ("truncated section", b"\x00asm\x01\x00\x00\x00\x00\x05", "truncated"),
                    ("truncated leb128", b"\x00asm\x01\x00\x00\x00\x00\x80", "truncated"),
                    ("leb128 u32 overflow", b"\x00asm\x01\x00\x00\x00\x00\x80\x80\x80\x80\x80\x00", "overflows u32"),
                    ("name runs past section", b"\x00asm\x01\x00\x00\x00\x00\x02\x03x\x01\x00", "name runs past"),
                    ("bad main magic", b"not wasm", "magic"),
                ):
                    with self.subTest(case=label):
                        update_wasm(names[1], payload)
                        try:
                            with self.assertRaisesRegex(SystemExit, pattern):
                                check_wasm()
                        finally:
                            restore_wasm(names[1])

                for mod_name, pattern in ((names[2], "standalone catalog"), (names[4], "comparison module")):
                    with self.subTest(case=f"bad magic {mod_name}"):
                        update_wasm(mod_name, b"bad!0000")
                        try:
                            with self.assertRaisesRegex(SystemExit, pattern):
                                check_wasm()
                        finally:
                            restore_wasm(mod_name)

                with self.subTest(case="0-byte artifact"):
                    update_wasm(names[1], b"")
                    try:
                        with self.assertRaisesRegex(SystemExit, "empty artifact"):
                            check_wasm()
                    finally:
                        restore_wasm(names[1])

                with self.subTest(case="checksum mismatch"):
                    (root / names[1]).write_bytes(b"not wasm")
                    try:
                        with self.assertRaisesRegex(SystemExit, "checksum mismatch"):
                            check_wasm()
                    finally:
                        restore_wasm(names[1])

                with self.subTest(case="bad build-info json"):
                    (root / "build-info.json").write_text("{bad json")
                    try:
                        with self.assertRaisesRegex(SystemExit, "invalid build-info.json"):
                            check_wasm()
                    finally:
                        (root / "build-info.json").write_text(json.dumps(manifest))

                with self.subTest(case="bad schema revision"):
                    bad_manifest = {**manifest, "schema": 99}
                    (root / "build-info.json").write_text(json.dumps(bad_manifest))
                    try:
                        with self.assertRaisesRegex(SystemExit, "revision"):
                            check_wasm()
                    finally:
                        (root / "build-info.json").write_text(json.dumps(manifest))

                with self.subTest(case="missing js bridge marker"):
                    bad_js = markers.replace("reportState", "")
                    (root / names[0]).write_text(bad_js)
                    manifest["files"][names[0]] = hashlib.sha256(bad_js.encode()).hexdigest()
                    (root / "build-info.json").write_text(json.dumps(manifest))
                    try:
                        with self.assertRaisesRegex(SystemExit, "report live simulation state"):
                            check_wasm()
                    finally:
                        (root / names[0]).write_text(markers)
                        manifest["files"][names[0]] = hashlib.sha256(markers.encode()).hexdigest()
                        (root / "build-info.json").write_text(json.dumps(manifest))

                with self.subTest(case="missing required artifact"):
                    (root / names[1]).unlink()
                    with self.assertRaisesRegex(SystemExit, "missing required artifact"):
                        check_wasm()


if __name__ == "__main__":
    unittest.main()
