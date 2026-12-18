# Third-party notices

Solar System Simulator's original source code (`src/`, `tools/`, `tests/`, and
`docs/`) is licensed under the MIT License; see [`LICENSE`](LICENSE). Third-party
textures, astronomical catalogs, fonts, and libraries retain their own terms.

## Planet, Sun, Moon, and sky textures (`assets/textures/`)

See [`assets/textures/README.md`](assets/textures/README.md) for the complete
per-file inventory and processing pipeline.

- **Solar System Scope** (14 maps: Sun, planets, Earth clouds/night, Moon,
  Saturn rings, Milky Way backdrop) — **Creative Commons Attribution 4.0
  International (CC BY 4.0)**.
  > Planet, Sun and Milky Way textures © Solar System Scope, CC BY 4.0.
- **USGS Astrogeology Science Center, NASA/JPL, ESA/DLR** (14 moon/small-world
  global mosaics and 4 relief normal maps from LRO LOLA, MGS MOLA, MESSENGER,
  and Dawn FC/HAMO DLR) — **Public Domain** (U.S. Government / PDS works).
  > Moon maps: USGS Astrogeology Science Center, NASA/JPL, ESA/DLR.
  > Relief: NASA LRO LOLA, MGS MOLA, MESSENGER and Dawn FC/HAMO DLR topography (NASA SVS, PDS Geosciences Node, USGS Astrogeology, PDS Imaging Node).

## Astronomical ephemerides and catalogs (`data/`)

- **NASA/JPL Horizons, DE440, SBDB, NASA Planetary Fact Sheets, IAU WGCCRE 2015**
  — **Public Domain** (U.S. Government scientific data; see
  [`data/README.md`](data/README.md)).

## Sky overlays and star catalogs (`assets/sky/`)

- **d3-celestial** by Olaf Frohn (`constellations.lines.json`, `stars.6.json`,
  `stars_faint.bin`, and generated `src/render/constellation_lines.inc`,
  `src/render/star_catalog.inc`) — **BSD 3-Clause License**. Full notice in
  [`assets/sky/LICENSE-d3-celestial`](assets/sky/LICENSE-d3-celestial) (see also
  [`assets/sky/README.md`](assets/sky/README.md)).

## Embedded and linked libraries

- **stb_image** by Sean Barrett (`src/render/third_party/stb_image_impl.c`) —
  **MIT / Public Domain** (dual-licensed).
- **raylib** by Ramon Santamaria (`@raysan5`) and contributors (linked in native
  and WebAssembly builds) — **zlib/libpng License**.

## Fonts

All bundled fonts are licensed under the **SIL Open Font License 1.1**:

| Typeface | Location | License file |
|---|---|---|
| JetBrains Mono (ASCII subset) | `assets/fonts/jetbrains-mono-medium-ascii.ttf` | [`assets/fonts/OFL-JetBrainsMono.txt`](assets/fonts/OFL-JetBrainsMono.txt) |
| JetBrains Mono | `docs/public/fonts/jetbrains-mono-latin.woff2` | [`docs/public/fonts/OFL-JetBrainsMono.txt`](docs/public/fonts/OFL-JetBrainsMono.txt) |
| Cormorant Garamond | `docs/public/fonts/cormorant-garamond-*.woff2` | [`docs/public/fonts/OFL-CormorantGaramond.txt`](docs/public/fonts/OFL-CormorantGaramond.txt) |
