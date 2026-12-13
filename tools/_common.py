"""Shared stdlib helpers for offline/online data, WASM, and asset tools."""

from __future__ import annotations

import hashlib
import os
import struct
import tempfile
import time
from pathlib import Path
from urllib.error import HTTPError, URLError
from urllib.parse import urlencode
from urllib.request import Request, urlopen

USER_AGENT = "solar-system-simulator/1.0"
HORIZONS_URL = "https://ssd.jpl.nasa.gov/api/horizons.api"

# Single source of truth for the compiled WebAssembly companions and manifest.
WASM_ARTIFACTS: tuple[str, ...] = (
    "solar-system-simulator.js",
    "solar-system-simulator.wasm",
    "catalog-orbits.wasm",
    "learning-lab.mjs",
    "learning-lab.wasm",
)
WASM_BUNDLE_FILES: tuple[str, ...] = (*WASM_ARTIFACTS, "build-info.json")


def atomic_write_bytes(path: Path, data: bytes) -> None:
    """Write bytes via a sibling temporary file so partial files never appear."""
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp_path: Path | None = None
    try:
        with tempfile.NamedTemporaryFile(
            mode="wb", dir=path.parent, prefix=f".{path.name}.", suffix=".tmp", delete=False
        ) as handle:
            tmp_path = Path(handle.name)
            handle.write(data)
            handle.flush()
            os.fsync(handle.fileno())
        os.replace(tmp_path, path)
    except BaseException:
        if tmp_path is not None:
            tmp_path.unlink(missing_ok=True)
        raise


def atomic_write_text(path: Path, text: str, encoding: str = "utf-8") -> None:
    """Write UTF-8 text atomically via a sibling temporary file."""
    atomic_write_bytes(path, text.encode(encoding))


def sha256_file(path: Path, chunk_size: int = 1 << 20) -> str:
    """Stream-compute the lowercase SHA-256 hex digest of a file."""
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        while True:
            chunk = handle.read(chunk_size)
            if not chunk:
                break
            digest.update(chunk)
    return digest.hexdigest()


def download_file(
    url: str,
    dest: Path,
    *,
    expected_sha256: str | None = None,
    user_agent: str = USER_AGENT,
    timeout: int = 120,
    attempts: int = 3,
) -> Path:
    """Stream-download a URL to `dest` via a `.part` file with optional SHA-256 check."""
    dest.parent.mkdir(parents=True, exist_ok=True)
    part = dest.with_suffix(dest.suffix + ".part")
    last_error: Exception | None = None
    for attempt in range(1, attempts + 1):
        try:
            request = Request(url, headers={"User-Agent": user_agent})
            digest = hashlib.sha256()
            with urlopen(request, timeout=timeout) as response, part.open("wb") as out:
                while True:
                    chunk = response.read(1 << 20)
                    if not chunk:
                        break
                    digest.update(chunk)
                    out.write(chunk)
                out.flush()
                os.fsync(out.fileno())
            actual = digest.hexdigest()
            if expected_sha256 is not None and actual != expected_sha256.lower():
                part.unlink(missing_ok=True)
                raise ValueError(f"{dest.name}: SHA-256 mismatch (got {actual}, expected {expected_sha256})")
            os.replace(part, dest)
            return dest
        except (HTTPError, URLError, TimeoutError, OSError) as exc:
            part.unlink(missing_ok=True)
            last_error = exc
            if attempt < attempts:
                time.sleep(min(2.0 * attempt, 6.0))
        except BaseException:
            part.unlink(missing_ok=True)
            raise
    raise RuntimeError(f"download failed for {url}: {last_error}") from last_error


def jpeg_dimensions(data: bytes) -> tuple[int, int]:
    """Parse (width, height) from a baseline/progressive JPEG header using stdlib only."""
    if len(data) < 4 or data[:2] != b"\xff\xd8":
        raise ValueError("not a JPEG (missing SOI marker)")
    i = 2
    while i < len(data):
        while i < len(data) and data[i] == 0xFF:
            i += 1
        if i >= len(data):
            break
        marker = data[i]
        i += 1
        if marker in (0xD8, 0xD9, 0x01) or (0xD0 <= marker <= 0xD7):
            continue
        if i + 2 > len(data):
            raise ValueError("truncated JPEG segment length")
        length = struct.unpack(">H", data[i:i + 2])[0]
        if length < 2 or i + length > len(data):
            raise ValueError("invalid JPEG segment length")
        if marker in (0xC0, 0xC1, 0xC2):
            if length < 7:
                raise ValueError("truncated JPEG SOF segment")
            height, width = struct.unpack(">HH", data[i + 3:i + 7])
            return width, height
        i += length
    raise ValueError("JPEG missing SOF dimension marker")


def horizons_request(
    params: dict[str, str],
    *,
    url: str = HORIZONS_URL,
    user_agent: str = USER_AGENT,
    timeout: int = 30,
    attempts: int = 3,
) -> str:
    """Fetch a JPL Horizons API response with proper URL encoding and retries."""
    query = urlencode(params)
    full_url = f"{url}?{query}"
    last_error: Exception | None = None
    for attempt in range(1, attempts + 1):
        try:
            request = Request(full_url, headers={"User-Agent": user_agent})
            with urlopen(request, timeout=timeout) as response:
                return response.read().decode("utf-8")
        except (HTTPError, URLError, TimeoutError, OSError) as exc:
            last_error = exc
            if attempt < attempts:
                time.sleep(min(1.5 * attempt, 5.0))
    raise RuntimeError(f"Horizons request failed: {last_error}") from last_error
