import { errorMessage } from './browser.ts';

/** Emscripten calls this boundary; all physics remains inside the C runtime. */
export type TextureRuntime = {
  ccall?: (name: string, result: string | null, types: string[], args: unknown[]) => unknown;
  _malloc?: (bytes: number) => number;
  _free?: (pointer: number) => void;
  _solar_web_texture_count?: () => number;
  _solar_web_load_texture?: (slot: number, pointer: number, length: number) => number;
  _solar_web_load_belt?: (pointer: number, length: number) => number;
  _solar_web_load_faint_stars?: (pointer: number, length: number) => number;
  HEAPU8?: Uint8Array;
  isFailed?: () => boolean;
};

const stopped = (runtime: TextureRuntime, signal?: AbortSignal): boolean =>
  Boolean(signal?.aborted || runtime.isFailed?.());

async function loadRuntimeBinary(
  runtime: TextureRuntime,
  canvas: HTMLCanvasElement,
  artifactUrl: URL,
  relativePath: string,
  loader: ((pointer: number, length: number) => number) | undefined,
  datasetKey: 'belt' | 'faintStars',
  label: string,
  signal?: AbortSignal
): Promise<void> {
  if (!runtime._malloc || !runtime._free || !loader || stopped(runtime, signal)) return;
  try {
    const response = await fetch(new URL(relativePath, artifactUrl), signal ? { signal } : undefined);
    if (stopped(runtime, signal)) return;
    if (!response.ok) throw new Error(`HTTP ${response.status}`);
    const bytes = new Uint8Array(await response.arrayBuffer());
    if (stopped(runtime, signal)) return;
    const pointer = runtime._malloc(bytes.length);
    if (!pointer) throw new Error('out of WebAssembly memory');
    try {
      // Read HEAPU8 after malloc: memory growth replaces the heap view.
      runtime.HEAPU8!.set(bytes, pointer);
      canvas.dataset[datasetKey] = loader(pointer, bytes.length) ? 'loaded' : 'invalid';
    } finally {
      runtime._free(pointer);
    }
  } catch (error) {
    if (stopped(runtime, signal)) return;
    canvas.dataset[datasetKey] = 'unavailable';
    console.warn(`${label} unavailable (${errorMessage(error)}).`);
  }
}

/** Fetch the small-body sample (SPEC A121) and hand it to C. It is optional:
 * a failure leaves the cloud off and is reported on the canvas. */
export async function loadRuntimeBelt(runtime: TextureRuntime, canvas: HTMLCanvasElement, artifactUrl: URL, signal?: AbortSignal): Promise<void> {
  return loadRuntimeBinary(runtime, canvas, artifactUrl, '../belt/small_bodies.bin',
    runtime._solar_web_load_belt, 'belt', 'Small-body cloud', signal);
}

/** Fetch the telescopic faint-star tier (6.0 < V <= 8.0) and hand it to C
 * after Wave 2 textures finish. It is optional: a failure keeps bright stars
 * and is reported on the canvas via `data-faint-stars`. */
export async function loadRuntimeFaintStars(runtime: TextureRuntime, canvas: HTMLCanvasElement, artifactUrl: URL, signal?: AbortSignal): Promise<void> {
  return loadRuntimeBinary(runtime, canvas, artifactUrl, '../sky/stars_faint.bin',
    runtime._solar_web_load_faint_stars, 'faintStars', 'Telescopic faint stars', signal);
}

/** Texture slots fetched before the rest (A131): the 14 Solar System Scope
 * maps that come first in the C inventory (Sun, planets, Moon, rings, sky). */
export const firstWaveTextures = 14;

/**
 * Fetch the planet/backdrop maps after the first frame so the scene starts at
 * once with lit colours and sharpens as each texture arrives (SPEC A65). C owns
 * the inventory (file names and order); this only moves bytes. A failed file is
 * logged and skipped: the body keeps its lit-colour fallback. Textures live in
 * the site's textures/ folder beside wasm/, so the URL is base-path safe.
 */
export async function loadRuntimeTextures(runtime: TextureRuntime, canvas: HTMLCanvasElement, artifactUrl: URL,
  afterFirstWave?: () => Promise<void>, afterSecondWave?: () => Promise<void>, signal?: AbortSignal): Promise<void> {
  // The first-wave callback (the belt) runs exactly once on every path: between
  // the waves normally, or at the end when texture setup gave up early. Any
  // second-wave callback (telescopic faint stars) runs once Wave 2 finishes
  // (all 32 maps including vesta_relief.jpg).
  let started = false;
  const between = async (): Promise<void> => {
    if (started || !afterFirstWave || stopped(runtime, signal)) return;
    started = true;
    try { await afterFirstWave(); } catch { /* optional layer */ }
  };
  await loadTexturesInWaves(runtime, canvas, artifactUrl, between, signal);
  await between();
  if (afterSecondWave && !stopped(runtime, signal)) {
    try { await afterSecondWave(); } catch { /* optional layer */ }
  }
}

async function loadTexturesInWaves(runtime: TextureRuntime, canvas: HTMLCanvasElement, artifactUrl: URL,
  between: () => Promise<void>, signal?: AbortSignal): Promise<void> {
  if (stopped(runtime, signal)) return;
  let count = 0;
  const files: string[] = [];
  try {
    count = runtime._solar_web_texture_count?.() ?? 0;
    for (let slot = 0; slot < count; slot++) files.push(String(runtime.ccall?.('solar_web_texture_file', 'string', ['number'], [slot]) ?? ''));
  } catch (error) {
    console.warn(`Texture inventory unavailable (${errorMessage(error)}); keeping lit-colour fallbacks.`);
    return;
  }
  if (!count || !runtime._malloc || !runtime._free || !runtime._solar_web_load_texture || stopped(runtime, signal)) return;
  const folder = new URL('../textures/', artifactUrl);
  let loaded = 0;
  canvas.dataset.textures = `0/${count}`;
  // Download in two waves (A131): the 14 Solar System Scope Sun, planet, ring
  // and sky maps first, which every view shows, then the remaining 18 Wave 2
  // moon and measured relief maps (through vesta_relief.jpg, 32 textures in
  // all), so on a slow connection the planets are not starved by maps of moons
  // too small to see yet. Within a wave the network overlaps; maps go to C
  // one at a time in inventory order so decoded pixels never pile up in WASM.
  const fetchMap = async (file: string): Promise<Uint8Array> => {
    if (stopped(runtime, signal)) throw new DOMException('Aborted', 'AbortError');
    if (!/^[a-z_]+\.(jpg|png)$/.test(file)) throw new Error(`unexpected texture name ${JSON.stringify(file)}`);
    const response = await fetch(new URL(file, folder), signal ? { signal } : undefined);
    if (!response.ok) throw new Error(`HTTP ${response.status}`);
    return new Uint8Array(await response.arrayBuffer());
  };
  const firstWave = files.slice(0, Math.min(firstWaveTextures, files.length)).map(fetchMap);
  // The overview shows the asteroid belt long before any moon is big enough
  // to show its map, so the belt comes between the waves: the Wave 2 moon
  // and relief maps start once it has arrived (or failed).
  const settled = Promise.allSettled(firstWave).then(between);
  const downloads = [...firstWave, ...files.slice(firstWave.length).map(file => settled.then(() => fetchMap(file)))];
  downloads.forEach(download => download.catch(() => undefined)); // reported below, in order
  for (let slot = 0; slot < count; slot++) {
    if (stopped(runtime, signal)) return;
    const file = files[slot];
    try {
      const bytes = await downloads[slot];
      if (stopped(runtime, signal)) return;
      const pointer = runtime._malloc(bytes.length);
      // With memory growth enabled, malloc reports exhaustion by returning 0
      // instead of aborting; writing there would overwrite static data.
      if (!pointer) throw new Error('out of WebAssembly memory');
      try {
        // Read HEAPU8 after malloc: memory growth replaces the heap view.
        runtime.HEAPU8!.set(bytes, pointer);
        if (runtime._solar_web_load_texture(slot, pointer, bytes.length)) loaded++;
        else console.warn(`Texture ${file} could not be decoded; keeping the lit-colour fallback.`);
      } finally {
        runtime._free(pointer);
      }
    } catch (error) {
      if (stopped(runtime, signal)) return;
      console.warn(`Texture ${file || slot} unavailable (${errorMessage(error)}); keeping the lit-colour fallback.`);
    }
    canvas.dataset.textures = `${loaded}/${count}`;
  }
}
