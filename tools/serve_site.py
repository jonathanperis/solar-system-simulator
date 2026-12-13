#!/usr/bin/env python3
"""Serve built Pages on loopback; explicit fixtures exercise real loader failures."""

from __future__ import annotations

import argparse
import re
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import unquote, urlsplit

BASE_PATH = "/solar-system-simulator/"

TEST_FIXTURE_PAGES = {
    "/__test__/missing-runtime/": ("index.html", "data-runtime-src", "/missing-runtime.js"),
    "/__test__/bad-runtime/": ("index.html", "data-runtime-src", "/__test__/bad-runtime/solar-system-simulator.js"),
    "/__test__/bad-lab/": ("learn/compare/index.html", "data-lab-src", "/__test__/bad-lab/learning-lab.mjs"),
}


def resolve_site_path(root: Path, raw_path: str, base: str = BASE_PATH) -> Path:
    """Map a URL path under `base` to a file strictly inside `root`."""
    resolved_root = root.resolve()
    path = unquote(urlsplit(raw_path).path)
    if path.startswith(base):
        path = path[len(base):]
    target = (resolved_root / path.lstrip("/")).resolve()
    return target if target.is_relative_to(resolved_root) else (resolved_root / "missing")


def fixture_response(root: Path, raw_path: str) -> tuple[bytes, str] | None:
    """Build opt-in loopback failure-fixture responses for /__test__/ routes."""
    path = unquote(urlsplit(raw_path).path)
    if path in TEST_FIXTURE_PAGES:
        page, attribute, url = TEST_FIXTURE_PAGES[path]
        html = re.sub(
            rf'{attribute}="[^"]+"',
            f'{attribute}="{url}"',
            (root / page).read_text(encoding="utf-8"),
        )
        return html.encode("utf-8"), "text/html; charset=utf-8"
    if path in ("/__test__/bad-runtime/solar-system-simulator.js", "/__test__/bad-lab/learning-lab.mjs"):
        return (root / "wasm" / Path(path).name).read_bytes(), "text/javascript"
    if path in ("/__test__/bad-runtime/solar-system-simulator.wasm", "/__test__/bad-lab/learning-lab.wasm"):
        return b"invalid local test fixture", "application/wasm"
    return None


def make_handler(root: Path, test_fixtures: bool = False) -> type[SimpleHTTPRequestHandler]:
    resolved_root = root.resolve()

    class Handler(SimpleHTTPRequestHandler):
        def translate_path(self, path: str) -> str:
            return str(resolve_site_path(resolved_root, path))

        def send_bytes(self, data: bytes, content_type: str, send_body: bool = True) -> None:
            self.send_response(200)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            if send_body:
                self.wfile.write(data)

        def _maybe_serve_fixture(self, send_body: bool) -> bool:
            if not test_fixtures:
                return False
            path = unquote(urlsplit(self.path).path)
            if not path.startswith("/__test__/"):
                return False
            result = fixture_response(resolved_root, self.path)
            if result is None:
                return False
            data, content_type = result
            self.send_bytes(data, content_type, send_body=send_body)
            return True

        def do_GET(self) -> None:
            if self._maybe_serve_fixture(send_body=True):
                return
            super().do_GET()

        def do_HEAD(self) -> None:
            if self._maybe_serve_fixture(send_body=False):
                return
            super().do_HEAD()

    return Handler


class Server(ThreadingHTTPServer):
    # The simulator fetches 14+ texture maps at once. The default listen
    # backlog of 5 makes a busy machine reset some of those connections, which
    # surfaced as flaky texture-loading browser tests.
    request_queue_size = 64
    daemon_threads = True


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("directory", type=Path)
    parser.add_argument("--port", type=int, default=4318)
    parser.add_argument("--test-fixtures", action="store_true")
    args = parser.parse_args(argv)
    root = args.directory.resolve()
    print(f"Serving {BASE_PATH} at http://127.0.0.1:{args.port}", flush=True)
    Server(("127.0.0.1", args.port), make_handler(root, args.test_fixtures)).serve_forever()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
