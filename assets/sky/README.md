# Sky overlays

`constellations.lines.json` holds the IAU constellation stick figures
(right ascension wrapped to ±180°, declination, J2000) from
[d3-celestial](https://github.com/ofrohn/d3-celestial) by Olaf Frohn, used
under its BSD 3-Clause licence (`LICENSE-d3-celestial`, reproduced in the
generated `src/render/constellation_lines.inc` and credited on the About
page). `python3 tools/constellations.py` regenerates the C table; `make test`
checks it is current (SPEC A124). Presentation only.

`stars.6.json` holds every star to visual magnitude 6 (5,044, Hipparcos-derived:
right ascension, declination, V magnitude, B-V colour index; J2000) from the
same project and licence, at commit `7e720a3` of `ofrohn/d3-celestial` (where the
constellation file is byte-identical). `python3 tools/stars.py` regenerates
`src/render/star_catalog.inc`; `make test` checks it is current (SPEC A165).

`stars_faint.bin` holds the telescopic faint-star tier (`6.0 < V <= 8.0`,
36,367 stars, 363,678 bytes) extracted from `stars.8.json` at commit
`7e720a3de062059d4c5400a379146a601d9010e0` of `ofrohn/d3-celestial` (BSD
3-Clause, `LICENSE-d3-celestial`). The 5.4 MB source JSON is cached in ignored
`build/sky/stars.8.json` rather than committed. Little-endian binary layout:

- **Header (8 bytes):** 4-byte ASCII magic `"SST2"` + `uint32_t count`.
- **Records (`count × 10` bytes, sorted brightest first by `V`):**
  - `uint24_t ra_u24` (3 bytes LE) — `round((RA % 360.0) / 360.0 * 16777215.0)` (0.077″ step)
  - `int24_t dec_i24` (3 bytes LE signed) — `round(clamp(Dec, -90.0, 90.0) / 90.0 * 8388607.0)` (0.039″ step)
  - `int16_t mag_centi` — `round(V * 100.0)` in `(600, 800]`
  - `int16_t bv_milli` — `round(clamp(B-V, -0.5, 3.5) * 1000.0)` (default `650` when absent)

`python3 tools/stars.py --refresh` downloads `stars.8.json` into `build/sky/` if
missing and regenerates `assets/sky/stars_faint.bin`. `python3 tools/stars.py --check`
(and `make test`) verifies both `src/render/star_catalog.inc` and
`assets/sky/stars_faint.bin` (magic, byte size, non-empty count, monotonic
magnitude ordering, field bounds, and pinned SHA-256) completely offline.
Presentation only (drawn only in narrow telescopic views).
