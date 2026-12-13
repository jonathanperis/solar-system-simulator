"""Build the relief (tangent-space normal) maps in assets/textures/ (SPEC A164, C9).

Sources are measured global topography, all public-domain NASA/USGS/DLR works:

  Moon     LRO LOLA, 16 px/degree float32 kilometres (NASA SVS CGI Moon Kit,
           ldem_16.tif; area-averaged from the LOLA LDEM).
  Mars     MGS MOLA MEGDR, 16 px/degree big-endian int16 metres
           (PDS Geosciences Node, megt90n000eb.img; left edge 0 E).
  Mercury  MESSENGER USGS global DEM 665 m, little-endian int16
           (USGS Astrogeology, PDS Imaging Node bucket). The file is 530 MB
           of uncompressed strips, so only the rows needed are range-read
           (two per output row, ~94 MB).
  Vesta    Dawn FC/HAMO DLR global DTM, 48 px/degree little-endian float32
           planetocentric radii in metres (PDS Imaging Node bucket). The file is
           597 MB of uncompressed strips, range-read at two rows per output row
           (~142 MB). Because the DLR DTM stores total radius from Vesta's
           centre rather than elevation above an areoid, the best-fit degree-2
           triaxial ellipsoid is subtracted before computing slopes so flat
           terrain on our sphere stays neutral instead of saturating with
           Vesta's ~55 km oblate flattening.

Each height field is reduced to 2048 x 1024 by area averaging (with normalized
convolution across any nodata pixels so missing tiles never leave dark seams),
recentred on longitude 0 with east to the right (the layout render_build_sphere
expects), turned into slopes on the sphere (east: dh / (R cos(lat) dlon),
north: dh / (R dlat)) and stored as a tangent-space normal (east, north, up) in
RGB, n = normalize(-k dh/dx, -k dh/dy, 1), encoded n * 0.5 + 0.5. On planets
(~5 km per texel) true slopes are a few degrees, so relief is exaggerated by
k = 4.0; Vesta's craters and Rheasilvia scarps span ~5-8% of its 261 km radius
already, so k = 1.0 preserves true slopes without clipping. The shapes and
their placement are measured; the height scale is presentation. Near the poles,
where a texel's east-west width shrinks to nothing, the east slope is faded
out with cos(latitude).

Usage:
  python3 tools/relief_maps.py --check             # verify committed maps offline (stdlib only)
  python3 tools/relief_maps.py                     # convert from build/relief-maps/
  python3 tools/relief_maps.py --refresh           # download missing sources first
  python3 tools/relief_maps.py --only vesta mercury
"""
from __future__ import annotations

import argparse
import array
import concurrent.futures
import hashlib
import http.client
import json
import math
import struct
import sys
import threading
import time
import urllib.parse
from pathlib import Path
from typing import TYPE_CHECKING, NamedTuple

if str(Path(__file__).resolve().parent) not in sys.path:
    sys.path.insert(0, str(Path(__file__).resolve().parent))
from _common import atomic_write_bytes, atomic_write_text, download_file, jpeg_dimensions

if TYPE_CHECKING:
    from PIL import Image

MAX_IMAGE_PIXELS = 500_000_000

ROOT = Path(__file__).resolve().parent.parent
CACHE = ROOT / "build" / "relief-maps"
OUTPUT = ROOT / "assets" / "textures"
SIZE = (2048, 1024)
RELIEF_EXAGGERATION = 4.0

PINNED_SHA256 = {
    "moon": "65d829d775b0aff365653c2c25ebe450e2894b1017d2a7e24d4802d9b8f086b2",
    "mars": "25902423c771643cd4edd618b47081ecee399c4cd1346b1d789518472d25ab1f",
    "mercury": "d1202a5ee803371f44dd921455776976e30c4567c8ae27a86508b88c077b61fd",
    "vesta": "7beec8b7bfee77738311abefc3713560b94d58bba78e541d331850d1b290f46e",
}


def _pillow_image():
    from PIL import Image as PilImage

    PilImage.MAX_IMAGE_PIXELS = MAX_IMAGE_PIXELS
    return PilImage

MOON_URL = "https://svs.gsfc.nasa.gov/vis/a000000/a004700/a004720/ldem_16.tif"
MARS_URL = "https://pds-geosciences.wustl.edu/mgs/mgs-m-mola-5-megdr-l3-v1/mgsl_300x/meg016/megt90n000eb.img"
MERCURY_URL = "https://asc-pds-services.s3.us-west-2.amazonaws.com/mosaic/Mercury_Messenger_USGS_DEM_Global_665m_v2.tif"
VESTA_URL = "https://asc-pds-services.s3.us-west-2.amazonaws.com/mosaic/Vesta_Dawn_HAMO_DTM_DLR_Global_48ppd.tif"


class BodyReliefSpec(NamedTuple):
    radius_m: float
    left_east: float
    size: tuple[int, int]
    exaggeration: float
    detrend_ellipsoid: bool


BODIES = {
    "moon": BodyReliefSpec(1737.4e3, -180.0, SIZE, RELIEF_EXAGGERATION, False),
    "mars": BodyReliefSpec(3389.5e3, 0.0, SIZE, RELIEF_EXAGGERATION, False),
    # The DEM's equirectangular projection is centred on 180 E (GeoKey 3088),
    # so its left edge (tiepoint -pi R) is 0 E: Caloris (31 N, 170 E) wraps there.
    "mercury": BodyReliefSpec(2439.4e3, 0.0, SIZE, RELIEF_EXAGGERATION, False),
    # DLR HAMO DTM is SimpleCylindrical centred on 0 E (left edge -180 E),
    # holding total planetocentric radius in float32 metres (212-293 km).
    "vesta": BodyReliefSpec(261385.0, -180.0, SIZE, 1.0, True),
}

_HTTP_LOCAL = threading.local()
_CONNS_LOCK = threading.Lock()
_ALL_CONNS: list[http.client.HTTPConnection] = []


def close_http_connections() -> None:
    """Close every pooled HTTP/HTTPS connection deterministically."""
    with _CONNS_LOCK:
        conns = list(_ALL_CONNS)
        _ALL_CONNS.clear()
    for conn in conns:
        try:
            conn.close()
        except OSError:
            pass
    local_conns = getattr(_HTTP_LOCAL, "conns", None)
    if local_conns is not None:
        local_conns.clear()


def fetch(url: str, path: Path) -> None:
    if path.exists() and path.stat().st_size > 0:
        return
    download_file(url, path, timeout=120)


def read_range(url: str, start: int, length: int) -> bytes:
    """Range-read bytes over a thread-local keep-alive HTTP/1.1 connection with redirect handling."""
    current_url = url
    for _hop in range(6):
        parsed = urllib.parse.urlsplit(current_url)
        target = parsed.path + (f"?{parsed.query}" if parsed.query else "")
        redirect_to: str | None = None
        for attempt in range(4):
            conns = getattr(_HTTP_LOCAL, "conns", None)
            if conns is None:
                conns = {}
                _HTTP_LOCAL.conns = conns
            key = (parsed.scheme, parsed.netloc)
            conn = conns.get(key)
            if conn is None:
                cls = http.client.HTTPSConnection if parsed.scheme == "https" else http.client.HTTPConnection
                conn = cls(parsed.netloc, timeout=60)
                conns[key] = conn
                with _CONNS_LOCK:
                    _ALL_CONNS.append(conn)
            try:
                conn.request("GET", target, headers={"Range": f"bytes={start}-{start + length - 1}"})
                response = conn.getresponse()
                data = response.read()
                if response.status in (301, 302, 303, 307, 308):
                    location = response.getheader("Location")
                    if not location:
                        raise RuntimeError(f"HTTP {response.status} redirect without Location for {current_url}")
                    redirect_to = urllib.parse.urljoin(current_url, location)
                    break
                if response.status not in (200, 206) or len(data) != length:
                    raise RuntimeError(f"short range read at {start}: HTTP {response.status}, {len(data)} of {length} bytes")
                return data
            except Exception:
                conn.close()
                conns.pop(key, None)
                if attempt == 3:
                    raise
                time.sleep(0.25 * (attempt + 1))
        if redirect_to is None:
            raise AssertionError("unreachable")
        current_url = redirect_to
    raise RuntimeError(f"too many HTTP redirects for {url}")


def _slice_or_range(head: bytes, url: str, start: int, length: int) -> bytes:
    if start + length <= len(head):
        return head[start:start + length]
    return read_range(url, start, length)


def tiff_layout(head: bytes, url: str) -> dict:
    """Width, height, strip offsets, rows per strip, sample format and nodata
    of a classic or BigTIFF holding one uncompressed band."""
    if len(head) < 16 or head[:2] not in (b"II", b"MM"):
        raise RuntimeError("invalid TIFF header")
    order = "<" if head[:2] == b"II" else ">"
    magic = struct.unpack(order + "H", head[2:4])[0]
    if magic not in (42, 43):
        raise RuntimeError(f"unsupported TIFF version: {magic}")
    big = magic == 43
    offset = struct.unpack(order + ("Q" if big else "I"), head[8:16] if big else head[4:8])[0]
    count_size, entry_size = (8, 20) if big else (2, 12)
    count_bytes = _slice_or_range(head, url, offset, count_size)
    count = struct.unpack(order + ("Q" if big else "H"), count_bytes)[0]
    ifd_bytes = _slice_or_range(head, url, offset + count_size, count * entry_size)
    sizes = {2: 1, 3: 2, 4: 4, 16: 8}
    tags = {}
    for k in range(count):
        entry = ifd_bytes[k * entry_size: (k + 1) * entry_size]
        tag, kind = struct.unpack(order + "HH", entry[:4])
        n = struct.unpack(order + ("Q" if big else "I"), entry[4:12] if big else entry[4:8])[0]
        value = entry[12:20] if big else entry[8:12]
        if kind not in sizes:
            continue  # only ASCII and integer tags below are needed
        width = sizes[kind]
        if n * width <= len(value):
            blob = value[:n * width]
        else:
            where = struct.unpack(order + ("Q" if big else "I"), value[:8] if big else value[:4])[0]
            blob = _slice_or_range(head, url, where, n * width)
        if kind == 2:
            tags[tag] = blob.rstrip(b"\x00").decode("ascii", errors="replace").strip()
        else:
            tags[tag] = list(struct.unpack(order + {2: "H", 4: "I", 8: "Q"}[width] * n, blob))
    if tags.get(259, [1])[0] != 1:
        raise RuntimeError("compressed TIFF: unsupported")
    nodata = None
    if 42113 in tags:
        try:
            nodata = float(tags[42113])
        except ValueError:
            nodata = None
    return {
        "order": order,
        "width": tags[256][0],
        "height": tags[257][0],
        "offsets": tags[273],
        "rows_per_strip": tags.get(278, [tags[257][0]])[0],
        "bits": tags[258][0],
        "sample_format": tags.get(339, [1])[0],  # 1=uint, 2=int, 3=float
        "nodata": nodata,
    }


def _raw_format(layout: dict) -> tuple[str, int, str]:
    """Return Pillow raw mode, bytes per sample, and struct format char."""
    order = layout["order"]
    bits = layout["bits"]
    sf = layout["sample_format"]
    big_endian = order == ">"
    if bits == 32 and sf == 3:
        return ("F;32BF" if big_endian else "F;32F"), 4, order + "f"
    if bits == 16 and sf in (1, 2):
        if sf == 1:
            return ("F;16B" if big_endian else "F;16"), 2, order + "H"
        return ("F;16BS" if big_endian else "F;16S"), 2, order + "h"
    raise RuntimeError(f"unsupported TIFF sample format: bits={bits}, sample_format={sf}")


def range_read_rows(name: str, url: str, target_height: int, refresh: bool) -> tuple[Image.Image, float | None]:
    """Range-read two rows per output row from a large uncompressed GeoTIFF."""
    PilImage = _pillow_image()
    raw_path = CACHE / f"{name}_rows.raw"
    meta_path = CACHE / f"{name}_rows.json"
    row_count = target_height * 2
    if not refresh and raw_path.exists() and meta_path.exists():
        meta = json.loads(meta_path.read_text(encoding="utf-8"))
        expected = meta["row_count"] * meta["width"] * meta["sample_bytes"]
        if meta["row_count"] == row_count and raw_path.stat().st_size == expected:
            return PilImage.frombytes("F", (meta["width"], row_count), raw_path.read_bytes(), "raw", meta["raw_mode"]), meta["nodata"]
    if not refresh:
        raise FileNotFoundError(f"missing {raw_path}; run with --refresh")

    try:
        head = read_range(url, 0, 1 << 20)
        layout = tiff_layout(head, url)
        width, height = layout["width"], layout["height"]
        raw_mode, sample_bytes, _ = _raw_format(layout)
        row_bytes_len = width * sample_bytes
        rows = [min(height - 1, int((y + 0.5) * height / row_count)) for y in range(row_count)]
        if not (raw_path.exists() and raw_path.stat().st_size == len(rows) * row_bytes_len):
            CACHE.mkdir(parents=True, exist_ok=True)

            def fetch_row(row: int) -> bytes:
                strip, within = divmod(row, layout["rows_per_strip"])
                return read_range(url, layout["offsets"][strip] + within * row_bytes_len, row_bytes_len)

            with concurrent.futures.ThreadPoolExecutor(8) as pool:
                data = list(pool.map(fetch_row, rows))
            atomic_write_bytes(raw_path, b"".join(data))
    finally:
        close_http_connections()
    meta = {
        "width": width,
        "row_count": row_count,
        "sample_bytes": sample_bytes,
        "raw_mode": raw_mode,
        "nodata": layout["nodata"],
    }
    atomic_write_text(meta_path, json.dumps(meta, indent=2) + "\n")
    return PilImage.frombytes("F", (width, row_count), raw_path.read_bytes(), "raw", raw_mode), layout["nodata"]


def _is_nodata(value: float, nodata: float | None) -> bool:
    if not math.isfinite(value):
        return True
    if nodata is None:
        return False
    tol = max(1e-6 * abs(nodata), 1e-6) if abs(nodata) > 1e6 else 0.5
    return abs(value - nodata) <= tol


def _resize_clean(image: Image.Image, size: tuple[int, int], nodata: float | None) -> Image.Image:
    """Area-average heights to `size`, masking and filling any nodata cleanly."""
    PilImage = _pillow_image()
    raw = array.array("f")
    raw.frombytes(image.tobytes())
    lo, hi = image.getextrema()
    needs_clean = not (math.isfinite(lo) and math.isfinite(hi) and math.isfinite(sum(raw)))
    if not needs_clean and nodata is not None:
        tol = max(1e-6 * abs(nodata), 1e-6) if abs(nodata) > 1e6 else 0.5
        if lo <= nodata + tol and hi >= nodata - tol:
            needs_clean = True
    if not needs_clean:
        return image.resize(size, PilImage.Resampling.BOX)

    valid = array.array("f", [0.0]) * len(raw)
    clean = array.array("f", raw)
    has_invalid = False
    for i, v in enumerate(raw):
        if _is_nodata(v, nodata):
            clean[i] = 0.0
            has_invalid = True
        else:
            valid[i] = 1.0
    if not has_invalid:
        return image.resize(size, PilImage.Resampling.BOX)

    clean_img = PilImage.frombytes("F", image.size, clean.tobytes())
    mask_img = PilImage.frombytes("F", image.size, valid.tobytes())
    clean_box = clean_img.resize(size, PilImage.Resampling.BOX)
    mask_box = mask_img.resize(size, PilImage.Resampling.BOX)
    sum_px = list(getattr(clean_box, "get_flattened_data", clean_box.getdata)())
    cov_px = list(getattr(mask_box, "get_flattened_data", mask_box.getdata)())

    w, h = size
    out = [None] * (w * h)
    total = 0.0
    count = 0
    for idx, (s, c) in enumerate(zip(sum_px, cov_px)):
        if c > 1e-6:
            v = s / c
            out[idx] = v
            total += v
            count += 1
    mean = total / count if count else 0.0
    work = [v if v is not None else mean for v in out]
    if count < w * h:
        # Harmonic relaxation with wrapped longitude so missing cells glide smoothly.
        for _ in range(32):
            nxt = list(work)
            for y in range(h):
                up, dn = max(y - 1, 0), min(y + 1, h - 1)
                row = y * w
                for x in range(w):
                    if out[row + x] is not None:
                        continue
                    nxt[row + x] = 0.25 * (
                        work[row + (x - 1) % w] + work[row + (x + 1) % w] + work[up * w + x] + work[dn * w + x]
                    )
            work = nxt
    res = PilImage.new("F", size)
    res.putdata(work)
    return res


def _subtract_ellipsoid(heights: Image.Image) -> Image.Image:
    """Remove the cos(lat)-weighted best-fit degree <= 2 spherical harmonic
    shape (triaxial ellipsoid + offset) so raw radii read as local relief."""
    PilImage = _pillow_image()
    w, h = heights.size
    px = list(getattr(heights, "get_flattened_data", heights.getdata)())
    d_lon, d_lat = 2 * math.pi / w, math.pi / h
    A = [[0.0] * 9 for _ in range(9)]
    b = [0.0] * 9
    for y in range(0, h, 4):
        lat = math.pi / 2 - (y + 0.5) * d_lat
        sl, cl = math.sin(lat), math.cos(lat)
        for x in range(0, w, 4):
            lon = -math.pi + (x + 0.5) * d_lon
            clon, slon = math.cos(lon), math.sin(lon)
            c2lon, s2lon = math.cos(2 * lon), math.sin(2 * lon)
            phi = (1.0, sl, cl * clon, cl * slon, 1.5 * sl * sl - 0.5, cl * cl * c2lon, cl * cl * s2lon, sl * cl * clon, sl * cl * slon)
            val = px[y * w + x]
            for i in range(9):
                b[i] += cl * phi[i] * val
                for j in range(9):
                    A[i][j] += cl * phi[i] * phi[j]
    for i in range(9):
        piv = max(range(i, 9), key=lambda r: abs(A[r][i]))
        A[i], A[piv] = A[piv], A[i]
        b[i], b[piv] = b[piv], b[i]
        for r in range(i + 1, 9):
            f = A[r][i] / A[i][i]
            for c in range(i, 9):
                A[r][c] -= f * A[i][c]
            b[r] -= f * b[i]
    coeffs = [0.0] * 9
    for i in range(8, -1, -1):
        coeffs[i] = (b[i] - sum(A[i][c] * coeffs[c] for c in range(i + 1, 9))) / A[i][i]

    detrended = [0.0] * (w * h)
    for y in range(h):
        lat = math.pi / 2 - (y + 0.5) * d_lat
        sl, cl = math.sin(lat), math.cos(lat)
        for x in range(w):
            lon = -math.pi + (x + 0.5) * d_lon
            clon, slon = math.cos(lon), math.sin(lon)
            c2lon, s2lon = math.cos(2 * lon), math.sin(2 * lon)
            phi = (1.0, sl, cl * clon, cl * slon, 1.5 * sl * sl - 0.5, cl * cl * c2lon, cl * cl * s2lon, sl * cl * clon, sl * cl * slon)
            detrended[y * w + x] = px[y * w + x] - sum(coeffs[i] * phi[i] for i in range(9))
    out = PilImage.new("F", (w, h))
    out.putdata(detrended)
    return out


def height_field(name: str, spec: BodyReliefSpec, refresh: bool) -> tuple[Image.Image, float | None]:
    """Heights in metres as a 32-bit float image and optional nodata value."""
    PilImage = _pillow_image()
    if name == "moon":
        path = CACHE / "ldem_16.tif"
        if refresh:
            fetch(MOON_URL, path)
        if not path.exists():
            raise FileNotFoundError(f"missing {path}; run with --refresh")
        data = path.read_bytes()
        layout = tiff_layout(data, MOON_URL)  # its directory sits at the end
        width, height = layout["width"], layout["height"]
        raw_mode, sample_bytes, _ = _raw_format(layout)
        rows = bytearray()
        for row in range(height):
            strip, within = divmod(row, layout["rows_per_strip"])
            start = layout["offsets"][strip] + within * width * sample_bytes
            rows += data[start:start + width * sample_bytes]
        image = PilImage.frombytes("F", (width, height), bytes(rows), "raw", raw_mode)
        nodata = layout["nodata"]
        return image.point(lambda km: km * 1000.0), (nodata * 1000.0 if nodata is not None else None)
    if name == "mars":
        path = CACHE / "megt90n000eb.img"
        if refresh:
            fetch(MARS_URL, path)
        if not path.exists():
            raise FileNotFoundError(f"missing {path}; run with --refresh")
        return PilImage.frombytes("F", (5760, 2880), path.read_bytes(), "raw", "F;16BS"), -32768.0
    if name == "mercury":
        return range_read_rows("mercury", MERCURY_URL, spec.size[1], refresh)
    if name == "vesta":
        return range_read_rows("vesta", VESTA_URL, spec.size[1], refresh)
    raise ValueError(f"unknown body: {name}")


def recentre(image: Image.Image, left_east: float) -> Image.Image:
    """Roll columns so the left edge is longitude -180 (centre 0)."""
    PilImage = _pillow_image()
    shift = round((left_east + 180) / 360 * image.width) % image.width
    if not shift:
        return image
    rolled = PilImage.new(image.mode, image.size)
    rolled.paste(image.crop((0, 0, image.width - shift, image.height)), (shift, 0))
    rolled.paste(image.crop((image.width - shift, 0, image.width, image.height)), (0, 0))
    return rolled


def normal_map(heights: Image.Image, radius_m: float, exaggeration: float) -> Image.Image:
    PilImage = _pillow_image()
    width, height = heights.size
    h = list(heights.get_flattened_data()) if hasattr(heights, "get_flattened_data") else list(heights.getdata())
    d_lon = 2 * math.pi / width
    d_lat = math.pi / height
    out = bytearray(width * height * 3)
    k = exaggeration
    for y in range(height):
        latitude = math.pi / 2 - (y + 0.5) * d_lat
        cos_lat = math.cos(latitude)
        east_scale = cos_lat / (2 * radius_m * max(cos_lat, 0.05) * d_lon)  # fades with cos(lat) at the poles
        north_scale = 1 / (2 * radius_m * d_lat)
        up, down = max(y - 1, 0), min(y + 1, height - 1)
        row, row_up, row_down = y * width, up * width, down * width
        for x in range(width):
            left, right = (x - 1) % width, (x + 1) % width
            sx = (h[row + right] - h[row + left]) * east_scale
            sy = (h[row_up + x] - h[row_down + x]) * north_scale * (2 if up == y or down == y else 1)
            nx, ny, nz = -k * sx, -k * sy, 1.0
            norm = math.sqrt(nx * nx + ny * ny + nz * nz)
            i = (row + x) * 3
            out[i] = round((nx / norm * 0.5 + 0.5) * 255)
            out[i + 1] = round((ny / norm * 0.5 + 0.5) * 255)
            out[i + 2] = round((nz / norm * 0.5 + 0.5) * 255)
    return PilImage.frombytes("RGB", (width, height), bytes(out))


def check(output_dir: Path = OUTPUT, names: list[str] | None = None) -> int:
    """Offline stdlib-only integrity check: existence, JPEG dimensions, and pinned SHA-256."""
    selected = names or list(BODIES)
    for name in selected:
        spec = BODIES[name]
        target = output_dir / f"{name}_relief.jpg"
        if not target.is_file():
            raise SystemExit(f"missing relief map: {target}")
        data = target.read_bytes()
        dims = jpeg_dimensions(data)
        if dims != spec.size:
            raise SystemExit(f"{target.name}: expected {spec.size}, got {dims}")
        digest = hashlib.sha256(data).hexdigest()
        expected = PINNED_SHA256[name]
        if digest != expected:
            raise SystemExit(f"{target.name}: SHA-256 mismatch (got {digest}, expected {expected})")
    print(f"Relief maps OK: {len(selected)} maps verified ({SIZE[0]}x{SIZE[1]} JPEG)")
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--check", action="store_true", help="verify committed relief maps offline without Pillow")
    parser.add_argument("--refresh", action="store_true", help="download missing sources into build/relief-maps/")
    parser.add_argument("--only", nargs="+", choices=list(BODIES), help="regenerate or check only the named maps")
    args = parser.parse_args(argv)
    if args.check:
        return check(OUTPUT, args.only)
    selected = [(name, BODIES[name]) for name in (args.only or BODIES)]
    try:
        for name, spec in selected:
            try:
                raw_heights, nodata = height_field(name, spec, args.refresh)
            except FileNotFoundError as exc:
                print(exc, file=sys.stderr)
                return 1
            heights = _resize_clean(raw_heights, spec.size, nodata)
            heights = recentre(heights, spec.left_east)
            if spec.detrend_ellipsoid:
                heights = _subtract_ellipsoid(heights)
            image = normal_map(heights, spec.radius_m, spec.exaggeration)
            target = OUTPUT / f"{name}_relief.jpg"
            image.save(target, "JPEG", quality=90, subsampling=0, optimize=True)
            print(f"{target.relative_to(ROOT)}: {image.width} x {image.height}, {target.stat().st_size // 1024} KB")
    finally:
        close_http_connections()
    return 0


if __name__ == "__main__":
    sys.exit(main())
