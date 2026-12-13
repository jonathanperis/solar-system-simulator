"""Build the moon and small-world surface maps in assets/textures/ (SPEC A109).

Sources are USGS Astrogeology global mosaics (Voyager, Galileo, Cassini,
New Horizons, Mars Express and Dawn data), public-domain U.S. Government
works served from the PDS Imaging Node's open bucket. Each map is reduced to
1024 x 512, rotated so longitude 0 sits at the image centre with east to the
right (the layout render_build_sphere expects), and saved as a baseline JPEG.

Panchromatic mosaics carry albedo but no colour. They are tinted with an
approximate true-colour hue (Triton too: its Voyager colour
composite has a green filter cast) so that the map's mean equals that hue; the
features are measured, the hue is a presentation choice (assets/textures/
README.md lists both). Areas no spacecraft imaged (Pluto's and Charon's far
south, Vesta's north, Triton's north) are filled with the mean surface
colour rather than black.

Usage:
  python3 tools/moon_maps.py --check    # verify committed maps offline (stdlib only)
  python3 tools/moon_maps.py            # convert from the cache in build/moon-maps/
  python3 tools/moon_maps.py --refresh  # download missing sources first (~2.2 GB)
  python3 tools/moon_maps.py --only pluto charon  # process only selected maps
"""
from __future__ import annotations

import argparse
import hashlib
import sys
from pathlib import Path
from typing import TYPE_CHECKING

if str(Path(__file__).resolve().parent) not in sys.path:
    sys.path.insert(0, str(Path(__file__).resolve().parent))
from _common import download_file, jpeg_dimensions

if TYPE_CHECKING:
    from PIL import Image

MAX_IMAGE_PIXELS = 500_000_000

ROOT = Path(__file__).resolve().parent.parent
CACHE = ROOT / "build" / "moon-maps"
OUTPUT = ROOT / "assets" / "textures"
BUCKET = "https://asc-pds-services.s3.us-west-2.amazonaws.com/mosaic/"
SIZE = (1024, 512)

PINNED_SHA256 = {
    "io": "f1c72a03e7e8a4cab1aba2afb77b574520a72ee7c76271e2767f83aaf488c35c",
    "europa": "58430b3a5c75670b35c8cdcc660611db907697294ab2058fd4f43ca74a2e1a56",
    "ganymede": "857a1960c3ffc3d05b62cc188b79577f3c160c678e66711ef95910e6319fa896",
    "callisto": "f02815b7333d564f527f527813da5903785863907fa05525b10c200c17157891",
    "enceladus": "d4c1408a6f5d4f05cdf2269f92724ed345df709ef5ccec7544242f259a812a49",
    "tethys": "aa7a348440b73d46ab7288675549158f866e6d8e94a7a97bad43c346013c5313",
    "dione": "4b8a81e80ad0f043b1daa5a0a8d438fbabd3ee98c19852f8557e6cb3de87d287",
    "rhea": "5ee89eb484f3719692661394f5cfc75c38113d85988d3d6897a8cfd5f2286a43",
    "iapetus": "3ef4a8659eac4d689fb61190bd7d19264f0e8a503e0dfe1cf95e95f4ebd61b86",
    "triton": "64bde9484d0c1f66403c6b53d6dc4088844dd2f36539d1fdcfb3ef98daea0cf8",
    "pluto": "d3ba18507321faee35342a0bac30a057b4d50c964e8a3752db34214ef17a77c7",
    "charon": "a114280076f4e6894e44a3d9e796066c3cbb3bf7b416c5dc2b15023ee6562b6b",
    "phobos": "d0ec6a25a3588ed57847d54027f07e98f6c1c5543fb029cb1f4df76b3d80d4f4",
    "vesta": "e43f023eb5cfe6e2ebefeba67b64a6a3e039675ae290597e38ff94b73d893e25",
}


def _pillow():
    from PIL import Image as PilImage, ImageFilter as PilImageFilter

    PilImage.MAX_IMAGE_PIXELS = MAX_IMAGE_PIXELS
    return PilImage, PilImageFilter

# name, USGS file stem, left-edge east longitude (from the ISIS label:
# PositiveEast maps start at MinimumLongitude, PositiveWest maps at
# -MaximumLongitude; both keep east to the right), tint (None = colour map),
# local-brightness cutoff for unilluminated polar regions (Vesta's winter pole).
MAPS = [
    ("io", "Io_GalileoSSI-Voyager_Global_Mosaic_ClrMerge_1km", -180, None, 0),
    ("europa", "Europa_Voyager_GalileoSSI_global_mosaic_500m", 0, (214, 206, 186), 0),
    ("ganymede", "Ganymede_Voyager_GalileoSSI_Global_ClrMosaic_1435m", 0, None, 0),
    ("callisto", "Callisto_Voyager_GalileoSSI_global_mosaic_1km", 0, (150, 138, 122), 0),
    ("enceladus", "Enceladus_Cassini_mosaic_global_110m", -180, (238, 241, 244), 0),
    ("tethys", "Tethys_Cassini_mosaic_global_293m", -180, (226, 224, 220), 0),
    ("dione", "Dione_Cassini_Voyager_mosaic_global_154m", -180, (214, 212, 208), 0),
    ("rhea", "Rhea_Cassini_Voyager_mosaic_global_417m", -180, (206, 202, 196), 0),
    ("iapetus", "Iapetus_Cassini_Voyager_mosaic_global_783m", -180, (196, 182, 160), 0),
    ("triton", "Triton_Voyager2_ClrMosaic_GlobalFill_600m", -180, (220, 202, 192), 0),
    ("pluto", "Pluto_NewHorizons_Global_Mosaic_300m_Jul2017_8bit", 0, (222, 188, 150), 0),
    ("charon", "Charon_NewHorizons_Global_Mosaic_300m_Jul2017_8bit", -180, (176, 170, 164), 0),
    ("phobos", "Phobos_ME_SRC_Mosaic_Global_16ppd", -180, (132, 118, 104), 0),
    ("vesta", "Vesta_Dawn_FC_HAMO_Mosaic_Global_74ppd", -180, (176, 168, 158), 26),
]


def source_path(name: str) -> Path:
    return CACHE / f"{name}.tif"


def download(name: str, stem: str) -> None:
    path = source_path(name)
    if path.exists() and path.stat().st_size > 0:
        return
    download_file(BUCKET + stem + ".tif", path, timeout=120)


def recentre(image: Image.Image, left_east: float) -> Image.Image:
    """Roll columns so the left edge is longitude -180 (centre 0)."""
    PilImage, _ = _pillow()
    shift = round((left_east + 180) / 360 * image.width) % image.width
    if not shift:
        return image
    rolled = PilImage.new(image.mode, image.size)
    rolled.paste(image.crop((0, 0, image.width - shift, image.height)), (shift, 0))
    rolled.paste(image.crop((image.width - shift, 0, image.width, image.height)), (0, 0))
    return rolled


def pixels_of(image: Image.Image) -> list:
    """Flat pixel list (get_flattened_data from Pillow 12, getdata before)."""
    return list(getattr(image, "get_flattened_data", image.getdata)())


def _blur_wrapped(image: Image.Image, radius: float) -> Image.Image:
    """Gaussian blur that wraps horizontally around +/-180 deg longitude."""
    PilImage, PilImageFilter = _pillow()
    pad = min(image.width, max(16, int(round(radius * 3))))
    wide = PilImage.new(image.mode, (image.width + 2 * pad, image.height))
    wide.paste(image.crop((image.width - pad, 0, image.width, image.height)), (0, 0))
    wide.paste(image, (pad, 0))
    wide.paste(image.crop((0, 0, pad, image.height)), (pad + image.width, 0))
    return wide.filter(PilImageFilter.GaussianBlur(radius)).crop((pad, 0, pad + image.width, image.height))


def filled(image: Image.Image, tint, dark_region_max: int = 0) -> Image.Image:
    """Reduce to SIZE, smoothly feathering unimaged areas toward the mean of
    the imaged surface; with a tint, scale a panchromatic map to that tint."""
    PilImage, _ = _pillow()
    # Normalized convolution: area-average the data and its validity mask
    # together and divide, so the edges of unimaged areas are not darkened by
    # averaging in zeros.
    lum = image.convert("L")
    mask = lum.point(lambda v: 255 if v > 0 else 0)
    cover = pixels_of(mask.resize(SIZE, PilImage.Resampling.BOX))
    data = pixels_of(image.resize(SIZE, PilImage.Resampling.BOX))
    if image.mode == "L":
        data = [(d,) for d in data]
    values = [tuple(x / c * 255 for x in d) if c > 32 else None for d, c in zip(data, cover)]
    if dark_region_max > 0:
        # Exclude broad unlit polar darkness (e.g. Vesta's northern winter cap)
        # using local smoothed luminance so real sunlit-hemisphere crater shadows
        # keep their crisp contrast.
        local_lum = pixels_of(_blur_wrapped(lum.resize(SIZE, PilImage.Resampling.BOX), 16))
        values = [None if ll < dark_region_max else v for v, ll in zip(values, local_lum)]
    known = [v for v in values if v is not None]
    mean = tuple(sum(v[k] for v in known) / len(known) for k in range(len(known[0])))
    mean_rgb = tint if tint is not None else tuple(min(255, round(c)) for c in mean)

    known_pixels = []
    valid_pixels = []
    for v in values:
        if v is None:
            known_pixels.append((0, 0, 0))
            valid_pixels.append(0)
        elif tint is None:
            known_pixels.append(tuple(min(255, round(x)) for x in v))
            valid_pixels.append(255)
        else:
            known_pixels.append(tuple(min(255, round(channel * v[0] / mean[0])) for channel in tint))
            valid_pixels.append(255)

    if 0 in valid_pixels:
        known_img = PilImage.new("RGB", SIZE)
        known_img.putdata(known_pixels)
        valid_img = PilImage.new("L", SIZE)
        valid_img.putdata(valid_pixels)

        # Multi-scale harmonic fill: seed voids with the mean surface colour,
        # blur with shrinking wrapped Gaussian radii, and re-pin imaged pixels
        # at each step so local boundary colours glide smoothly into the pole
        # without darkening or 8-bit division banding.
        work = PilImage.new("RGB", SIZE, mean_rgb)
        work = PilImage.composite(known_img, work, valid_img)
        for radius in (48, 24, 12, 6):
            work = PilImage.composite(known_img, _blur_wrapped(work, radius), valid_img)

        # Feather across the imaged rim (~10 px inside valid territory) so
        # approach edges and polar boundaries have no hard cutout line.
        soft = _blur_wrapped(work, 6)
        w_feather = pixels_of(_blur_wrapped(valid_img, 10))
        soft_pixels = pixels_of(soft)
        work_pixels = pixels_of(work)
        pixels = []
        for orig, fill, soft_px, valid, wf in zip(known_pixels, work_pixels, soft_pixels, valid_pixels, w_feather):
            if not valid:
                pixels.append(fill)
            elif wf >= 245:
                pixels.append(orig)
            else:
                alpha = max(0.0, min(1.0, (wf - 120.0) / 125.0))
                pixels.append(tuple(min(255, round(orig[k] * alpha + soft_px[k] * (1.0 - alpha))) for k in range(3)))
    else:
        pixels = known_pixels

    out = PilImage.new("RGB", SIZE)
    out.putdata(pixels)
    return out


def convert(name: str, left_east: float, tint, dark_region_max: int = 0) -> Path:
    PilImage, _ = _pillow()
    with PilImage.open(source_path(name)) as image:
        image = recentre(image, left_east)
        result = filled(image.convert("RGB" if tint is None else "L"), tint, dark_region_max)
    target = OUTPUT / f"{name}.jpg"
    result.save(target, "JPEG", quality=84, optimize=True)
    return target


def check(output_dir: Path = OUTPUT, names: list[str] | None = None) -> int:
    """Offline stdlib-only integrity check: existence, JPEG dimensions, and pinned SHA-256."""
    selected = names or [m[0] for m in MAPS]
    for name in selected:
        target = output_dir / f"{name}.jpg"
        if not target.is_file():
            raise SystemExit(f"missing moon map: {target}")
        data = target.read_bytes()
        dims = jpeg_dimensions(data)
        if dims != SIZE:
            raise SystemExit(f"{target.name}: expected {SIZE}, got {dims}")
        digest = hashlib.sha256(data).hexdigest()
        expected = PINNED_SHA256[name]
        if digest != expected:
            raise SystemExit(f"{target.name}: SHA-256 mismatch (got {digest}, expected {expected})")
    print(f"Moon maps OK: {len(selected)} maps verified ({SIZE[0]}x{SIZE[1]} JPEG)")
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--check", action="store_true", help="verify committed moon maps offline without Pillow")
    parser.add_argument("--refresh", action="store_true", help="download missing sources into build/moon-maps/")
    parser.add_argument("--only", nargs="+", choices=[m[0] for m in MAPS],
                        help="regenerate or check only the named maps")
    args = parser.parse_args(argv)
    if args.check:
        return check(OUTPUT, args.only)
    selected = [m for m in MAPS if not args.only or m[0] in args.only]
    for name, stem, left_east, tint, dark_region_max in selected:
        if args.refresh:
            download(name, stem)
        if not source_path(name).exists():
            print(f"missing {source_path(name)}; run with --refresh", file=sys.stderr)
            return 1
        target = convert(name, left_east, tint, dark_region_max)
        print(f"{target.relative_to(ROOT)} {target.stat().st_size // 1024} KB")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
