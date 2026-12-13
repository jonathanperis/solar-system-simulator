import { lessonOptions, sceneNames, type LessonName } from './lessonCatalog.ts';
import { implementedBodies } from './bodies.ts';
import { downloadText, errorMessage } from './browser.ts';
import { experimentStorageKey, sceneEpochJd } from './constants.ts';
import { findSkyEvent } from './skyEvents.ts';
import {
  clampDateRunSeconds,
  clockNote,
  dateRunArrived,
  dateRunMaxSeconds,
  dateRunNote,
  formatDistance,
  formatFromEarth,
  formatMass,
  formatPeriod,
  formatRadius,
  formatSpacing,
  formatSpeed,
  sceneDate,
  sceneSecondsAt,
  sceneSecondsAtDate,
  skyReadout,
  speedLabels
} from './simulatorFormat.ts';
import {
  barycentricLesson,
  buildDateCopyUrl,
  collisionLesson,
  experimentTextLimitBytes,
  lessonNames,
  linkForSceneSeconds,
  linkForSkyField,
  parsePreparedExperiment,
  parseSceneLink,
  resolveStartupPlan,
  sceneIndexOf,
  sceneIndices,
  sceneSecondsAtLink,
  skyFieldAtLink,
  type PreparedExperiment,
  type RequestedBody,
  type RequestedLesson,
  type StartupPlan
} from './simulatorLinks.ts';
import {
  firstWaveTextures,
  loadRuntimeBelt,
  loadRuntimeFaintStars,
  loadRuntimeTextures,
  type TextureRuntime
} from './simulatorAssets.ts';

export {
  barycentricLesson,
  buildDateCopyUrl,
  clampDateRunSeconds,
  clockNote,
  collisionLesson,
  dateRunArrived,
  dateRunMaxSeconds,
  dateRunNote,
  experimentTextLimitBytes,
  firstWaveTextures,
  formatDistance,
  formatFromEarth,
  formatMass,
  formatPeriod,
  formatRadius,
  formatSpacing,
  formatSpeed,
  lessonNames,
  linkForSceneSeconds,
  linkForSkyField,
  loadRuntimeBelt,
  loadRuntimeFaintStars,
  loadRuntimeTextures,
  parsePreparedExperiment,
  parseSceneLink,
  resolveStartupPlan,
  sceneDate,
  sceneEpochJd,
  sceneIndexOf,
  sceneIndices,
  sceneSecondsAt,
  sceneSecondsAtDate,
  sceneSecondsAtLink,
  skyFieldAtLink,
  skyReadout,
  speedLabels,
  type PreparedExperiment,
  type RequestedBody,
  type RequestedLesson,
  type StartupPlan,
  type TextureRuntime
};

type Readout = Pick<HTMLElement, 'textContent'>;
interface RuntimeReadouts {
  status: Readout;
  controls: Readout;
  /** Shows the date; `data-seconds` carries the exact simulated seconds (whole 15 s ticks in scenes) for tools and tests. */
  elapsed: Readout & { dataset?: DOMStringMap };
  clockNote?: Readout;
  today?: Pick<HTMLElement, 'textContent' | 'hidden' | 'dataset'>;
  dateOpen?: Pick<HTMLElement, 'hidden'>;
  sky?: Readout;
  interval: Readout;
  parent: Readout;
  distance: Readout;
  speed: Readout;
  period?: Readout;
  fromEarth?: Pick<HTMLElement, 'textContent'>;
  fromEarthRow?: Pick<HTMLElement, 'hidden'>[];
  name?: Readout;
  mass: Readout;
  radius: Readout;
  camera: Readout;
  achieved: Readout;
  pending: Readout;
  scene: Readout;
  acceleration: Readout;
  specificEnergy: Readout;
  energy: Readout;
  energyChange: Readout;
  momentum: Readout;
  angularMomentum: Readout;
  integration: Readout;
  magnification: Readout;
  position: Readout;
  velocity: Readout;
}

interface RuntimeControls {
  panels: HTMLFieldSetElement[];
  /** Optional `#advanced-panel` dialog: diagnostics & force-table DOM updates are deferred while closed. */
  advancedPanel?: Pick<HTMLDialogElement, 'open'>;
  /** Called once when the runtime enters its permanent failure state. */
  onFail?: () => void;
  /* Every state report (A141 waits on it for a linked instant). */
  onState?: (state: RuntimeState) => void;
  filterStatus: Readout;
  pause: HTMLButtonElement;
  step: HTMLButtonElement;
  /* A128: on/off controls are role="switch" buttons (aria-checked). */
  rotate: Switch;
  body: HTMLSelectElement;
  /* A130: live matches under the Find name box. */
  results?: HTMLElement;
  /* Speed slider over C's five presets (A120). */
  speed: HTMLInputElement;
  speedLabel?: Readout;
  /* Scale and trail-frame segmented buttons (A128). */
  scale?: HTMLButtonElement[];
  trailFrames?: HTMLButtonElement[];
  search: HTMLInputElement;
  group: HTMLSelectElement;
  lesson: HTMLSelectElement;
  scene: HTMLSelectElement;
  method: HTMLSelectElement;
  dt: HTMLInputElement;
  factor: HTMLInputElement;
  vectors: Switch;
  grid: Switch;
  labels: Switch;
  orbits: Switch;
  contact: HTMLButtonElement;
  follow?: Switch;
  sky?: Switch & { dataset?: DOMStringMap };
  tour?: HTMLButtonElement;
  belt?: Switch;
  constellations?: Switch;
  /* Called with the selected body's name whenever C's selection changes. */
  onSelection?: (name: string) => void;
}

interface LabState {
  lesson: number; method: number; dt: number; ticks: number; factor: number;
  acceleration: number; specificEnergy: number; energy: number; energyChange: number;
  isolated: boolean; momentum: number; angularMomentum: number; magnification: number;
  trailFrame: number; vectors: boolean; position: number[]; velocity: number[];
  contactMode: number;
  /* C's per-lesson lower speed bound and first contact time (0 = none). */
  minFactor?: number; contactSeconds?: number;
  /* Reference grid visibility (presentation only). */
  grid?: boolean;
  /* In-canvas body names (presentation only). */
  labels?: boolean;
  /* Osculating orbit guides (presentation only, SPEC A107). */
  orbits?: boolean;
  /* Follow camera and tour (SPEC A120), small-body cloud (A121). */
  follow?: boolean;
  touring?: boolean;
  belt?: boolean;
  constellations?: boolean;
  /* View from Earth (SPEC A143) and its field of view in degrees. */
  sky?: boolean;
  skyFov?: number;
  /* The view from Earth's target and its caption facts (A154). */
  skyTarget?: string;
  skyDisc?: number;
  skyElongation?: number;
  skyLit?: number;
}

interface ForceSample {
  time: number;
  rows: { name: string; magnitude: number; fraction: number; vector: number[] }[];
}

interface RuntimeState {
  body: string; parent: string; view: string; cameraTarget: string; selected: number;
  paused: boolean; speedPreset: number; autoRotate: boolean;
  elapsedSeconds: number; intervalSeconds: number; trailsFailed: boolean; hasParent: boolean;
  distanceM: number; speedMps: number; massKg: number; radiusM: number; zoom: number;
  massQuality: number; radiusQuality: number; achievedTimeScale: number; pendingSeconds: number;
  shortTimescale: boolean;
  /* Two-body period around the parent (s, NaN when unbound) and whether the
   * scene starts from the dated 2026-06-09 sky. */
  periodS?: number; dated?: boolean;
  /* The elapsed time a Today run is playing to (A133), or null. */
  untilSeconds?: number | null;
  /* Distance from Earth's centre in metres (A136), null for Earth itself or
   * a scene without Earth. */
  earthM?: number | null;
}

// Matches SolarCommand in src/main.c. All actions execute in the C runtime.
export const runtimeCommands = { pause: 0, step: 1, reset: 2, speed: 3, select: 4, view: 5, zoom: 6, rotate: 7, frame: 8, frameBody: 9,
  trails: 10, vectors: 11, background: 12, contact: 13, grid: 14, labels: 15, orbits: 16,
  follow: 17, tour: 18, belt: 19, constellations: 20, runUntil: 21, sky: 22 } as const;

interface RuntimeBody { index: number; name: string; group: string }

export function filterRuntimeBodies(bodies: RuntimeBody[], search: string, group: string, selected: number): RuntimeBody[] {
  const query = search.trim().toLowerCase();
  // Filtering changes menu visibility only. Keep C's current selection reachable
  // even if it falls outside the filter, until the user selects a different body.
  return bodies.filter(body => body.index === selected ||
    ((!group || body.group === group) && body.name.toLowerCase().includes(query)));
}

export function runtimeBodyFilterStatus(bodies: RuntimeBody[], search: string, group: string, selected: number): string {
  const matches = filterRuntimeBodies(bodies, search, group, -1);
  const current = bodies.find(body => body.index === selected);
  const retained = current && !matches.includes(current) ? ` ${current.name} remains selected.` : '';
  return `${matches.length ? `${matches.length} matching ${matches.length === 1 ? 'body' : 'bodies'}.` : 'No matching bodies.'}${retained}`;
}

/** An on/off control: a role="switch" button with aria-checked (A128). */
export type Switch = Pick<HTMLElement, 'setAttribute' | 'getAttribute'>;
export function setSwitch(element: Switch | undefined, on: boolean): void {
  if (element && element.getAttribute('aria-checked') !== String(on)) element.setAttribute('aria-checked', String(on));
}
/** Mark the one pressed button of a segmented control. */
export function setSegment(buttons: HTMLButtonElement[] | undefined, pressed: (button: HTMLButtonElement) => boolean): void {
  for (const button of buttons ?? []) {
    const on = String(pressed(button));
    if (button.getAttribute('aria-pressed') !== on) button.setAttribute('aria-pressed', on);
  }
}

function setText(element: Readout, text: string): void {
  if (element.textContent !== text) element.textContent = text;
}

function setAttr(element: Pick<HTMLElement, 'setAttribute' | 'getAttribute'>, name: string, value: string): void {
  if (element.getAttribute(name) !== value) element.setAttribute(name, value);
}

/** GLFW globally cancels Tab and Backspace. Stop only those listener calls;
 * other keys must reach native controls, while C gates shortcuts by focus. */
export function routeSimulatorKeyboard(event: Pick<KeyboardEvent, 'key' | 'stopImmediatePropagation' | 'preventDefault'>, canvasFocused: boolean): void {
  if (event.key === 'Tab' || event.key === 'Backspace') event.stopImmediatePropagation();
  // Space pauses and the arrows hop between bodies (A120): neither may scroll the page.
  else if (canvasFocused && (event.key === ' ' || event.key.startsWith('Arrow'))) event.preventDefault();
}

export function isEditableTarget(target: EventTarget | null): boolean {
  if (!target || typeof target !== 'object') return false;
  const element = target as { tagName?: string; isContentEditable?: boolean };
  const tag = element.tagName?.toUpperCase();
  return tag === 'INPUT' || tag === 'TEXTAREA' || tag === 'SELECT' || Boolean(element.isContentEditable);
}

export interface ToggleableHelpPanel {
  open: boolean;
  showModal(): void;
  close(): void;
}

export function toggleHelpPanel(
  panel: ToggleableHelpPanel,
  event: Pick<KeyboardEvent, 'key' | 'ctrlKey' | 'metaKey' | 'altKey' | 'target' | 'preventDefault' | 'stopImmediatePropagation'>,
  otherModalOpen: boolean,
  beforeOpen?: () => void,
  activeElement?: EventTarget | null
): boolean {
  if (event.key !== '?' || event.ctrlKey || event.metaKey || event.altKey) return false;
  if (isEditableTarget(event.target) || isEditableTarget(activeElement ?? null)) return false;
  if (!panel.open && otherModalOpen) return false;
  event.preventDefault();
  event.stopImmediatePropagation();
  if (panel.open) panel.close();
  else {
    beforeOpen?.();
    panel.showModal();
  }
  return true;
}

/** Find's live matches (A130): names that start with the query, then names
 * that contain it, at most eight, within the chosen group. */
export function findMatches(bodies: readonly RuntimeBody[], query: string, group: string): RuntimeBody[] {
  const q = query.trim().toLowerCase();
  if (!q) return [];
  const pool = bodies.filter(body => !group || body.group === group);
  const starts = pool.filter(body => body.name.toLowerCase().startsWith(q));
  const contains = pool.filter(body => !body.name.toLowerCase().startsWith(q) && body.name.toLowerCase().includes(q));
  return [...starts, ...contains].slice(0, 8);
}

export function moveSelectByKey(select: Pick<HTMLSelectElement, 'selectedIndex' | 'options' | 'dispatchEvent'>, key: string): boolean {
  const enabled = Array.from(select.options, (option, index) => option.disabled ? -1 : index).filter(index => index >= 0);
  if (!enabled.length) return false;
  let next = select.selectedIndex;
  if (key === 'Home') next = enabled[0];
  else if (key === 'End') next = enabled.at(-1)!;
  else if (key === 'ArrowDown') next = enabled.find(index => index > next) ?? next;
  else if (key === 'ArrowUp') next = enabled.findLast(index => index < next) ?? next;
  else return false;
  if (next !== select.selectedIndex) {
    select.selectedIndex = next;
    select.dispatchEvent(new Event('change', { bubbles: true }));
  }
  return true;
}

export function createSimulatorModule(canvas: HTMLCanvasElement, readouts: RuntimeReadouts, artifactUrl: URL, controls: RuntimeControls, requestedBody?: RequestedBody, requestedLesson?: RequestedLesson, requestedScene?: number) {
  let failed = false;
  const abortController = new AbortController();
  let reportedBody = -1;
  let reportedSpeed = -1;
  let reportedConfig = '';
  let activeScene: string | undefined = 'core';
  let hasParent = false;
  let activeBodyCount = 0;
  let shortTimescale = false, lastForceTime = -Infinity, lastForceBody = -1;
  let lastSkyKey = '', lastSkyAnnounceAt = -Infinity;
  let latestLabState: LabState | undefined;
  let latestForceSample: ForceSample | undefined;
  let initialSelectionApplied = false;
  // Name to select once the scene that holds it has published its body list.
  let pendingBody: string | undefined;
  const bodies: RuntimeBody[] = [];
  const groups = new Set<string>();

  const advancedOpen = (): boolean => !controls.advancedPanel || controls.advancedPanel.open;

  const renderLabDiagnostics = (state: LabState): void => {
    setText(readouts.acceleration, hasParent ? `${state.acceleration.toExponential(6)} m/s²` : 'N/A — no parent');
    setText(readouts.specificEnergy, hasParent ? `${state.specificEnergy.toExponential(6)} J/kg (two-body diagnostic)` : 'N/A — no parent');
    setText(readouts.energy, `${state.energy.toExponential(6)} J`);
    setText(readouts.energyChange, `${state.energyChange.toExponential(3)} · ΔE / (K₀ + |U₀|)`);
    setText(readouts.momentum, `${state.momentum.toExponential(6)} kg·m/s · ${state.isolated ? 'isolated system' : 'fixed-body constraint; not conserved'}`);
    setText(readouts.angularMomentum, `${state.angularMomentum.toExponential(6)} kg·m²/s`);
    const methodLabel = state.method === 1
      ? 'Euler (teaching comparison)'
      : state.method === 2
        ? 'Yoshida-4 (4th-order symplectic)'
        : 'Velocity-Verlet';
    setText(readouts.integration, `${methodLabel} · ${state.dt} s · ${state.ticks} ticks`);
    setText(readouts.magnification, state.magnification > 0 ? `${state.magnification.toPrecision(5)}× physical radius` : 'Unknown radius — marker only');
    setText(readouts.position, `${state.position.map(value => value.toExponential(6)).join(', ')} m`);
    setText(readouts.velocity, `${state.velocity.map(value => value.toExponential(6)).join(', ')} m/s`);
  };

  const renderForcesTable = (sample: ForceSample): void => {
    const root = canvas.closest?.('[data-simulator]');
    if (!root) return;
    const timeEl = root.querySelector('[data-forces-time]');
    const body = root.querySelector('[data-runtime-forces]');
    if (!timeEl || !body) return;
    setText(timeEl, `${Number(sample.time.toPrecision(12))} simulated seconds`);
    body.replaceChildren(...sample.rows.map(force => {
      const row = document.createElement('tr');
      for (const text of [force.name, `${force.magnitude.toExponential(4)} m/s²`, `${(force.fraction * 100).toFixed(3)}%`,
        force.vector.map(value => value.toExponential(4)).join(', ')]) {
        const cell = document.createElement('td'); cell.textContent = text; row.append(cell);
      }
      return row;
    }));
    if (!sample.rows.length) {
      const row = document.createElement('tr'), cell = document.createElement('td');
      cell.colSpan = 4; cell.textContent = 'No other known-mass gravitational sources.'; row.append(cell); body.append(row);
    }
  };

  const filterBodies = (): void => {
    const visible = filterRuntimeBodies(bodies, controls.search.value, controls.group.value, reportedBody);
    const options = visible.map(body => new Option(`${body.name} — ${body.group}`, String(body.index)));
    controls.body.replaceChildren(...options);
    controls.body.value = String(reportedBody);
    setText(controls.filterStatus, runtimeBodyFilterStatus(bodies, controls.search.value, controls.group.value, reportedBody));
    // A130: with a name typed, the best matches become one-click buttons
    // (names starting with the query first). The full list stays in Body.
    if (controls.results) {
      const query = controls.search.value.trim().toLowerCase();
      const matches = query ? findMatches(bodies, query, controls.group.value) : [];
      controls.results.replaceChildren(...matches.map(body => {
        const button = document.createElement('button');
        button.type = 'button';
        button.dataset.findIndex = String(body.index);
        const name = document.createElement('span');
        name.textContent = body.name;
        const group = document.createElement('span');
        group.className = 'find-group';
        group.textContent = body.group;
        button.append(name, group);
        return button;
      }));
      controls.results.hidden = matches.length === 0;
    }
  };

  const fail = (reason: unknown): void => {
    failed = true;
    abortController.abort();
    controls.onState = undefined;
    controls.onFail?.();
    controls.panels.forEach(panel => { panel.disabled = true; panel.closest<HTMLDialogElement>('dialog')?.close(); });
    canvas.closest?.('[data-simulator]')?.querySelectorAll<HTMLDialogElement>('dialog[open]').forEach(dialog => dialog.close());
    setText(readouts.status, `Runtime error: ${errorMessage(reason)}`);
  };

  return {
    canvas,
    abortSignal: abortController.signal,
    isFailed(): boolean { return failed; },
    flushAdvancedPanel(): void {
      if (failed) return;
      if (latestLabState) renderLabDiagnostics(latestLabState);
      if (latestForceSample) renderForcesTable(latestForceSample);
    },
    ccall: undefined as undefined | ((name:string, result:string|null, types:string[], args:unknown[])=>unknown),
    clearBodies(experiment:boolean, count:number) {
      activeBodyCount = count;
      bodies.length=0; groups.clear(); reportedBody=-1;
      controls.body.replaceChildren();
      controls.group.replaceChildren(new Option('All groups',''));
      controls.search.value='';
      const scene=canvas.closest?.('[data-simulator]')?.querySelector('[data-active-scene]');
      if(scene) scene.textContent=experiment?`${count} active bodies · catalog epoch JD 2461200.5 TDB`:`${count} active bodies · sky of 2026-06-09`;
    },
    _solar_web_command: undefined as ((command: number, value: number) => void) | undefined,
    _solar_web_stop: undefined as (() => void) | undefined,
    _malloc: undefined as ((bytes: number) => number) | undefined,
    _free: undefined as ((pointer: number) => void) | undefined,
    _solar_web_texture_count: undefined as (() => number) | undefined,
    _solar_web_load_texture: undefined as ((slot: number, pointer: number, length: number) => number) | undefined,
    _solar_web_load_belt: undefined as ((pointer: number, length: number) => number) | undefined,
    _solar_web_load_faint_stars: undefined as ((pointer: number, length: number) => number) | undefined,
    HEAPU8: undefined as Uint8Array | undefined,
    addBody(index: number, name: string, group: string) {
      bodies.push({ index, name, group });
      if (!groups.has(group)) {
        controls.group.add(new Option(group, group));
        groups.add(group);
      }
      controls.body.add(new Option(`${name} — ${group}`, String(index)));
    },
    filterBodies,
    /** Runtime index of a body in the active scene by name, or -1. */
    bodyIndex(name: string): number {
      return bodies.find(body => body.name === name)?.index ?? -1;
    },
    activeScene(): string | undefined {
      return activeScene;
    },
    locateFile(path: string) {
      const url = new URL(path, artifactUrl);
      url.search = artifactUrl.search;
      return url.href;
    },
    print: (message: string) => console.log(message),
    // Emscripten routes recoverable warnings through stderr (for example
    // "wasm streaming compile failed... falling back to ArrayBuffer
    // instantiation" or WebGL notices). Log them only: real failures arrive
    // through onAbort, onExit, script.onerror, WebGL unavailability or context
    // loss, and an early fail() here would freeze a working runtime.
    printErr: (message: string) => { console.warn(message); },
    setStatus(message: string) {
      if (!failed && message) setText(readouts.status, message);
    },
    onAbort: fail,
    onExit(status: number) {
      if (status !== 0) fail(`The simulator stopped (exit status ${status}). Reload to restart.`);
    },
    forceSample: { time: 0, rows: [] as ForceSample['rows'] },
    reportForces(sample: ForceSample) {
      if (failed) return;
      // Copy rows because C reuses the same forceSample container across frames.
      const snapshot: ForceSample = {
        time: sample.time,
        rows: sample.rows.map(row => ({ ...row, vector: [...row.vector] }))
      };
      latestForceSample = snapshot;
      if (!advancedOpen()) return;
      const now = performance.now();
      if (now - lastForceTime < 250 && lastForceBody === reportedBody) return;
      lastForceTime = now; lastForceBody = reportedBody;
      renderForcesTable(snapshot);
    },
    downloadCsv(text: string) {
      downloadText(text, 'solar-snapshot.csv', 'text/csv;charset=utf-8');
    },
    reportLabState(state: LabState) {
      if (failed) return;
      latestLabState = state;
      const slug = lessonOptions[state.lesson]?.[0];
      activeScene = slug && sceneNames.includes(slug as LessonName) ? slug : undefined;
      const config = `${state.lesson}:${state.method}:${state.dt}:${state.factor}`;
      if (config !== reportedConfig) {
        // Family scenes are chosen in the scene picker, not the lesson list.
        if (!sceneIndices.includes(state.lesson) || state.lesson === 0) controls.lesson.value = String(state.lesson);
        controls.scene.value = sceneIndices.includes(state.lesson) ? String(state.lesson) : '';
        // The lesson strip shows only while a guided lesson runs.
        const strip = canvas.closest?.('[data-simulator]')?.querySelector<HTMLElement>('[data-lesson-strip]');
        if (strip) {
          const hideStrip = state.lesson < 0 || sceneIndices.includes(state.lesson);
          if (strip.hidden !== hideStrip) strip.hidden = hideStrip;
        }
        controls.method.value = String(state.method);
        controls.dt.value = String(state.dt);
        controls.factor.value = String(state.factor);
        reportedConfig = config;
      }
      if (Number.isFinite(state.minFactor) && Number(controls.lesson.value) === state.lesson) {
        const minStr = String(state.minFactor);
        if (controls.factor.min !== minStr) controls.factor.min = minStr;
      }
      const contact = state.contactSeconds ? ` · Contact sphere crossed at ${Number(state.contactSeconds.toPrecision(12))} s: a step's straight-line drift passed within the bodies' radii (may be a coarse-step artifact); lesson errors are withheld` : '';
      setText(readouts.scene, `${activeBodyCount} active bodies · ${lessonNames[state.lesson] ?? 'Catalog epoch JD 2461200.5 TDB'}${contact}`);
      setText(controls.step, `Step +${state.dt} s`);
      setSegment(controls.trailFrames, button => Number(button.dataset.trailFrame) === state.trailFrame);
      setSwitch(controls.vectors, Boolean(state.vectors));
      setSwitch(controls.grid, state.grid !== false);
      setSwitch(controls.labels, state.labels !== false);
      setSwitch(controls.orbits, state.orbits !== false);
      setSwitch(controls.constellations, Boolean(state.constellations));
      setSwitch(controls.belt, state.belt !== false);
      setSwitch(controls.follow, Boolean(state.follow));
      setSwitch(controls.sky, Boolean(state.sky));
      if (readouts.sky) {
        // Announce immediately on mode/target/FOV changes; throttle slow metric drift.
        const skyKey = `${Boolean(state.sky)}:${state.skyTarget ?? ''}:${Number.isFinite(state.skyFov) ? state.skyFov!.toPrecision(3) : ''}`;
        const now = performance.now();
        if (skyKey !== lastSkyKey || now - lastSkyAnnounceAt >= 5000) {
          lastSkyKey = skyKey;
          lastSkyAnnounceAt = now;
          setText(readouts.sky, skyReadout(state));
        }
      }
      if (controls.sky?.dataset && Number.isFinite(state.skyFov)) {
        const fovStr = String(state.skyFov);
        if (controls.sky.dataset.fov !== fovStr) controls.sky.dataset.fov = fovStr;
      }
      if (controls.tour) {
        setText(controls.tour, state.touring ? 'Stop tour' : 'Tour');
        setAttr(controls.tour, 'aria-pressed', String(Boolean(state.touring)));
      }
      const hideContact = state.lesson !== collisionLesson;
      if (controls.contact.hidden !== hideContact) controls.contact.hidden = hideContact;
      setText(controls.contact, `Contact: ${state.contactMode === 2 ? 'Inelastic merge' : 'Elastic bounce'} (restart)`);
      if (advancedOpen()) renderLabDiagnostics(state);
    },
    reportState(state: RuntimeState) {
      if (failed) return;
      // Resolve scene/lesson before body selection and `?at=`/`?from=` so startup
      // commands never fire against the pre-switch core scene.
      if (!initialSelectionApplied) {
        initialSelectionApplied = true;
        void loadRuntimeTextures(
          this,
          canvas,
          artifactUrl,
          () => loadRuntimeBelt(this, canvas, artifactUrl, abortController.signal),
          () => loadRuntimeFaintStars(this, canvas, artifactUrl, abortController.signal),
          abortController.signal
        );
        pendingBody = requestedBody?.name;
        const startupScene = requestedScene !== undefined ? requestedScene : (requestedBody?.scene ?? 0);
        if (startupScene > 0) {
          if (this.ccall?.('solar_web_lesson', 'number', ['number', 'number', 'number', 'number'], [startupScene, 1, 0, 15])) return;
        } else if (requestedLesson && requestedLesson.index > 0) {
          if (this.ccall?.('solar_web_lesson', 'number', ['number', 'number', 'number', 'number'], [requestedLesson.index, 1, 0, requestedLesson.dt])) return;
        }
      }
      if (shortTimescale !== state.shortTimescale) {
        shortTimescale = state.shortTimescale;
        reportedSpeed = -1; // relabel the slider below
      }
      hasParent = state.hasParent;
      for (const panel of controls.panels) {
        if (panel.disabled) panel.disabled = false;
      }
      const stepDisabled = !state.paused;
      if (controls.step.disabled !== stepDisabled) controls.step.disabled = stepDisabled;
      setText(controls.pause, state.paused ? 'Resume' : 'Pause');
      setSegment(controls.scale, button => button.dataset.scale === state.view);
      setSwitch(controls.rotate, state.autoRotate);
      // A native select may expose a tentative arrow-key value before change.
      // Sync only when C state changes, not on every animation-frame report.
      if (reportedBody !== state.selected) {
        reportedBody = state.selected;
        filterBodies();
        controls.onSelection?.(state.body);
      }
      if (reportedSpeed !== state.speedPreset) {
        controls.speed.value = String(state.speedPreset);
        reportedSpeed = state.speedPreset;
        const labels = speedLabels(shortTimescale);
        if (controls.speedLabel) setText(controls.speedLabel, labels.short[state.speedPreset] ?? '');
        controls.speed.setAttribute?.('aria-valuetext', labels.spoken[state.speedPreset] ?? '');
      }
      setText(readouts.status, state.trailsFailed ? 'Trail recording paused: memory unavailable.'
        : state.paused ? 'Paused' : 'Running');
      setText(readouts.controls, `Selected body: ${state.body}; view: ${state.view}.`);
      setText(readouts.elapsed, state.dated ? sceneDate(state.elapsedSeconds)
        : `${(state.elapsedSeconds / 86400).toFixed(4)} d (${Number(state.elapsedSeconds.toPrecision(12))} s)`);
      if (readouts.elapsed.dataset) {
        const secondsStr = String(state.elapsedSeconds);
        if (readouts.elapsed.dataset.seconds !== secondsStr) readouts.elapsed.dataset.seconds = secondsStr;
      }
      if (readouts.clockNote) setText(readouts.clockNote, clockNote(state.elapsedSeconds, Boolean(state.dated), state.untilSeconds));
      if (readouts.today) {
        // Today plays dated scenes forward to the present; while it runs the
        // same button stops it.
        const running = state.untilSeconds != null;
        const hideDateControls = !state.dated;
        if (readouts.today.hidden !== hideDateControls) readouts.today.hidden = hideDateControls;
        if (readouts.dateOpen && readouts.dateOpen.hidden !== hideDateControls) readouts.dateOpen.hidden = hideDateControls;
        setText(readouts.today, running ? 'Stop' : 'Today');
        const runningStr = running ? 'true' : 'false';
        if (readouts.today.dataset.running !== runningStr) readouts.today.dataset.running = runningStr;
      }
      if (readouts.name) setText(readouts.name, state.body);
      if (readouts.fromEarth) {
        const known = state.earthM != null && Number.isFinite(state.earthM);
        readouts.fromEarthRow?.forEach(element => {
          const hideRow = !known;
          if (element.hidden !== hideRow) element.hidden = hideRow;
        });
        if (known) setText(readouts.fromEarth, formatFromEarth(state.earthM!));
      }
      if (readouts.period) setText(readouts.period, !state.hasParent ? 'N/A — no parent'
        : Number.isFinite(state.periodS) ? formatPeriod(state.periodS!) : 'Unbound (no closed orbit)');
      setText(readouts.interval, formatSpacing(state.intervalSeconds));
      setText(readouts.parent, state.parent);
      setText(readouts.distance, state.hasParent ? formatDistance(state.distanceM) : 'N/A — no parent');
      setText(readouts.speed, state.hasParent ? formatSpeed(state.speedMps) : 'N/A — no parent');
      setText(readouts.mass, state.massQuality === 2 ? 'Unknown (test particle)'
        : `${formatMass(state.massKg)}${state.massQuality === 1 ? ' (estimated)' : state.massQuality === 3 ? ' (published; quality unclassified)' : ''}`);
      setText(readouts.radius, state.radiusQuality === 2 ? 'Unknown (marker only)'
        : `${formatRadius(state.radiusM)}${state.radiusQuality === 1 ? ' (estimated)' : state.radiusQuality === 3 ? ' (published; quality unclassified)' : ''}`);
      setText(readouts.camera, `${state.cameraTarget} · ${state.zoom.toPrecision(4)} render units`);
      setText(readouts.achieved, shortTimescale ? `${(state.paused ? 0 : state.achievedTimeScale).toFixed(2)} seconds / second`
        : `${(state.paused ? 0 : state.achievedTimeScale / 86400).toFixed(2)} days / second`);
      setText(readouts.pending, `${(state.pendingSeconds / 86400).toFixed(3)} days`);
      if (pendingBody) {
        const target = bodies.find(body => body.name === pendingBody);
        if (target) {
          pendingBody = undefined;
          this._solar_web_command!(runtimeCommands.select, target.index);
          this._solar_web_command!(runtimeCommands.frame, 0);
          return;
        }
        if (requestedScene !== undefined || !requestedBody || requestedBody.scene === 0) pendingBody = undefined;
      }
      if (!pendingBody) controls.onState?.(state);
    }
  };
}

declare global {
  interface Window {
    Module: ReturnType<typeof createSimulatorModule>;
  }
}

export function mountSimulator(root: HTMLElement): void {
  const canvas = root.querySelector<HTMLCanvasElement>('canvas')!;
  const artifactUrl = new URL(root.dataset.runtimeSrc!, document.baseURI);
  const advancedPanel = root.querySelector<HTMLDialogElement>('#advanced-panel') ?? undefined;
  let sceneLoadTimer = 0;
  let sceneStatusTimer = 0;
  const controls: RuntimeControls = {
    panels: [...root.querySelectorAll<HTMLFieldSetElement>('[data-runtime-panel]')],
    advancedPanel,
    onFail: () => {
      window.clearTimeout(sceneLoadTimer);
      window.clearTimeout(sceneStatusTimer);
    },
    filterStatus: root.querySelector<HTMLElement>('[data-body-filter-status]')!,
    pause: root.querySelector<HTMLButtonElement>('[data-command="pause"]')!,
    step: root.querySelector<HTMLButtonElement>('[data-command="step"]')!,
    rotate: root.querySelector<HTMLButtonElement>('[data-runtime-rotate]')!,
    body: root.querySelector<HTMLSelectElement>('[data-runtime-body]')!,
    results: root.querySelector<HTMLElement>('[data-find-results]') ?? undefined,
    speed: root.querySelector<HTMLInputElement>('[data-runtime-speed]')!,
    speedLabel: root.querySelector<HTMLElement>('[data-speed-label]') ?? undefined,
    follow: root.querySelector<HTMLButtonElement>('[data-command="follow"]') ?? undefined,
    sky: root.querySelector<HTMLButtonElement>('[data-command="sky"]') ?? undefined,
    belt: root.querySelector<HTMLButtonElement>('[data-command="belt"]') ?? undefined,
    constellations: root.querySelector<HTMLButtonElement>('[data-command="constellations"]') ?? undefined,
    tour: root.querySelector<HTMLButtonElement>('[data-command="tour"]') ?? undefined,
    scale: [...root.querySelectorAll<HTMLButtonElement>('[data-scale]')],
    trailFrames: [...root.querySelectorAll<HTMLButtonElement>('[data-trail-frame]')],
    search: root.querySelector<HTMLInputElement>('[data-runtime-search]')!,
    group: root.querySelector<HTMLSelectElement>('[data-runtime-group]')!,
    lesson: root.querySelector<HTMLSelectElement>('[data-lesson]')!,
    scene: root.querySelector<HTMLSelectElement>('[data-runtime-scene]')!,
    method: root.querySelector<HTMLSelectElement>('[data-integrator]')!,
    dt: root.querySelector<HTMLInputElement>('[data-dt]')!,
    factor: root.querySelector<HTMLInputElement>('[data-velocity-factor]')!,
    vectors: root.querySelector<HTMLButtonElement>('[data-command="vectors"]')!,
    grid: root.querySelector<HTMLButtonElement>('[data-command="grid"]')!,
    labels: root.querySelector<HTMLButtonElement>('[data-command="labels"]')!,
    orbits: root.querySelector<HTMLButtonElement>('[data-command="orbits"]')!,
    contact: root.querySelector<HTMLButtonElement>('[data-command="contact"]')!
  };
  const startup = resolveStartupPlan(location.search);
  const runtime = createSimulatorModule(canvas, {
    status: root.querySelector<HTMLElement>('[data-runtime-status]')!,
    controls: root.querySelector<HTMLElement>('[data-runtime-controls]')!,
    elapsed: root.querySelector<HTMLElement>('[data-runtime-elapsed]')!,
    clockNote: root.querySelector<HTMLElement>('[data-clock-note]') ?? undefined,
    today: root.querySelector<HTMLButtonElement>('[data-today]') ?? undefined,
    dateOpen: root.querySelector<HTMLButtonElement>('[data-date-open]') ?? undefined,
    sky: root.querySelector<HTMLElement>('[data-sky-readout]') ?? undefined,
    interval: root.querySelector<HTMLElement>('[data-runtime-interval]')!,
    parent: root.querySelector<HTMLElement>('[data-inspector-parent]')!,
    distance: root.querySelector<HTMLElement>('[data-inspector-distance]')!,
    speed: root.querySelector<HTMLElement>('[data-inspector-speed]')!,
    period: root.querySelector<HTMLElement>('[data-inspector-period]') ?? undefined,
    fromEarth: root.querySelector<HTMLElement>('[data-inspector-earth]') ?? undefined,
    fromEarthRow: [...root.querySelectorAll<HTMLElement>('[data-from-earth]')],
    name: root.querySelector<HTMLElement>('[data-inspector-name]') ?? undefined,
    mass: root.querySelector<HTMLElement>('[data-inspector-mass]')!,
    radius: root.querySelector<HTMLElement>('[data-inspector-radius]')!,
    camera: root.querySelector<HTMLElement>('[data-runtime-camera]')!,
    achieved: root.querySelector<HTMLElement>('[data-runtime-achieved]')!,
    pending: root.querySelector<HTMLElement>('[data-runtime-pending]')!,
    scene: root.querySelector<HTMLElement>('[data-active-scene]')!,
    acceleration: root.querySelector<HTMLElement>('[data-inspector-acceleration]')!,
    specificEnergy: root.querySelector<HTMLElement>('[data-inspector-specific-energy]')!,
    energy: root.querySelector<HTMLElement>('[data-energy]')!,
    energyChange: root.querySelector<HTMLElement>('[data-energy-change]')!,
    momentum: root.querySelector<HTMLElement>('[data-momentum]')!,
    angularMomentum: root.querySelector<HTMLElement>('[data-angular-momentum]')!,
    integration: root.querySelector<HTMLElement>('[data-integration]')!,
    magnification: root.querySelector<HTMLElement>('[data-magnification]')!,
    position: root.querySelector<HTMLElement>('[data-inspector-position]')!,
    velocity: root.querySelector<HTMLElement>('[data-inspector-velocity]')!
  }, artifactUrl, controls, startup.requestedBody, startup.requestedLesson, startup.requestedScene);

  const send = (command: keyof typeof runtimeCommands, value = 0): void => {
    if (!runtime.isFailed() && !controls.panels[0].disabled) runtime._solar_web_command!(runtimeCommands[command], value);
  };
  // A120: the address follows the selection (?body=slug), so a copied link
  // shares the view and browser Back retraces the bodies visited. Lessons
  // and experiments keep their own addresses.
  const addressed = (): boolean => !new URLSearchParams(location.search).has('lesson')
    && !new URLSearchParams(location.search).has('experiment');
  let firstSelection = true, fromHistory = false, restoringHistory = false;
  controls.onSelection = name => {
    if (restoringHistory) return;
    const slug = implementedBodies.find(body => body.name === name)?.slug;
    if (!addressed() || !slug) return;
    const url = new URL(location.href);
    const requested = url.searchParams.get('body');
    // A deep link opens on the Sun for a frame before its body is selected:
    // leave the link's own entry alone until its body arrives.
    if (firstSelection && requested && requested !== slug && implementedBodies.some(body => body.slug === requested)) return;
    const unaddressedStart = firstSelection && !requested;
    if (!unaddressedStart) url.searchParams.set('body', slug);
    const depth: number = history.state?.solarDepth ?? 0;
    if (firstSelection || fromHistory || url.href === location.href) history.replaceState({ solarBody: slug, solarDepth: depth }, '', url);
    else history.pushState({ solarBody: slug, solarDepth: depth + 1 }, '', url);
    firstSelection = false;
    fromHistory = false;
  };
  window.addEventListener('popstate', () => {
    if (!addressed() || runtime.isFailed()) return;
    window.clearTimeout(sceneLoadTimer);
    const params = new URLSearchParams(location.search);
    const slug = params.get('body');
    const body = slug ? implementedBodies.find(item => item.slug === slug) : undefined;
    const explicitScene = parseSceneLink(params.get('scene'));
    const targetScene = explicitScene ?? (body && body.scene !== 'core' ? sceneIndexOf(body.scene) : 0);
    const currentScene = sceneIndexOf(runtime.activeScene() ?? '');
    if (targetScene !== currentScene) {
      restoringHistory = true;
      const accepted = runtime.ccall?.('solar_web_lesson', 'number', ['number', 'number', 'number', 'number'], [targetScene, 1, 0, 15]);
      restoringHistory = false;
      if (!accepted) { location.reload(); return; }
    }
    const index = body ? Math.max(0, runtime.bodyIndex(body.name)) : 0;
    fromHistory = true;
    send('select', index);
    send(index === 0 ? 'frame' : 'frameBody');
  });
  root.querySelectorAll<HTMLButtonElement>('[data-command]').forEach(button => {
    button.addEventListener('click', () => {
      const cmd = button.dataset.command;
      if (!cmd || !Object.hasOwn(runtimeCommands, cmd)) return;
      send(cmd as keyof typeof runtimeCommands, Number(button.dataset.value ?? 0));
    });
  });
  root.querySelector<HTMLButtonElement>('[data-today]')?.addEventListener('click', event => {
    const button = event.currentTarget as HTMLButtonElement;
    if (button.dataset.running === 'true') send('pause');
    else send('runUntil', Math.floor(clampDateRunSeconds(sceneSecondsAt(Date.now()))));
  });
  // Go to date (A134): opens on the present; Go runs to the chosen instant.
  const dateForm = root.querySelector<HTMLFormElement>('[data-date-form]');
  const eventSelect = root.querySelector<HTMLSelectElement>('[data-date-event]');
  if (dateForm) {
    const dateInput = dateForm.querySelector<HTMLInputElement>('[data-date-input]')!;
    const timeInput = dateForm.querySelector<HTMLInputElement>('[data-time-input]')!;
    const note = dateForm.querySelector<HTMLElement>('[data-date-note]')!;
    const elapsed = (): number => Number(root.querySelector<HTMLElement>('[data-runtime-elapsed]')?.dataset.seconds ?? 0);
    const target = (): number => sceneSecondsAtDate(dateInput.value, timeInput.value);
    const selectedEvent = () => findSkyEvent(eventSelect?.value);
    const refresh = (): void => {
      const chosen = selectedEvent();
      const runNote = dateRunNote(target(), elapsed());
      note.textContent = chosen ? `${chosen.summary} ${runNote}` : runNote;
    };
    root.querySelector<HTMLButtonElement>('[data-date-open]')?.addEventListener('click', () => {
      const [day, minute] = sceneDate(clampDateRunSeconds(sceneSecondsAt(Date.now()))).split(' ');
      dateInput.value = day; timeInput.value = minute;
      if (eventSelect) eventSelect.value = '';
      refresh();
    });
    eventSelect?.addEventListener('change', () => {
      const chosen = selectedEvent();
      if (chosen) {
        const [day, minute] = chosen.at.split('T');
        dateInput.value = day;
        timeInput.value = minute ?? '00:00';
      }
      refresh();
    });
    dateInput.addEventListener('input', () => { if (eventSelect) eventSelect.value = ''; refresh(); });
    timeInput.addEventListener('input', () => { if (eventSelect) eventSelect.value = ''; refresh(); });
    dateForm.querySelector<HTMLButtonElement>('[data-date-copy]')?.addEventListener('click', async () => {
      const seconds = target();
      if (!Number.isFinite(seconds)) { refresh(); return; }
      const chosen = selectedEvent();
      const sky = root.querySelector<HTMLElement>('[data-command="sky"]');
      const href = chosen
        ? buildDateCopyUrl(location.href, seconds, 'core', {
            checked: true,
            fov: chosen.fov ?? '40',
            body: chosen.body
          })
        : buildDateCopyUrl(location.href, seconds, runtime.activeScene(), {
            checked: sky?.getAttribute('aria-checked') === 'true',
            fov: sky?.dataset.fov
          });
      try { await navigator.clipboard.writeText(href); note.textContent = 'Link copied: it opens here and plays to this instant.'; }
      catch { note.textContent = href; }
    });
    dateForm.addEventListener('submit', event => {
      event.preventDefault();
      if (runtime.isFailed()) return;
      const seconds = target();
      if (!Number.isFinite(seconds)) { refresh(); dateInput.focus(); return; }
      const chosen = selectedEvent();
      if (chosen) {
        const bodyEntry = implementedBodies.find(item => item.slug === chosen.body);
        if (bodyEntry) {
          // Curated sky events assume the full core scene (e.g., Ganymede
          // shadow transit needs Ganymede alongside Jupiter).
          if (runtime.activeScene() !== 'core') {
            window.clearTimeout(sceneLoadTimer);
            runtime.ccall?.('solar_web_lesson', 'number', ['number', 'number', 'number', 'number'], [0, 1, 0, 15]);
            const url = new URL(location.href);
            if (url.searchParams.has('scene')) { url.searchParams.delete('scene'); history.replaceState(history.state, '', url); }
          }
          const idx = runtime.bodyIndex(bodyEntry.name);
          if (idx >= 0) send('select', idx);
        }
        const arcsec = skyFieldAtLink('earth', chosen.fov ?? null);
        if (Number.isFinite(arcsec)) send('sky', arcsec);
      }
      if (!dateRunArrived(seconds, elapsed())) send('runUntil', Math.round(seconds));
      dateForm.closest('dialog')?.close();
    });
  }
  // A linked instant (A141): once C reports a dated scene with the linked
  // body selected (a family scene loads first, which would reset a run), play
  // to it like Date's Go, then drop `at` so the address never claims a stale
  // instant. Copy link in the Date panel writes a new one.
  const linkParams = new URLSearchParams(location.search);
  const linkedAt = sceneSecondsAtLink(linkParams.get('at'));
  // A linked view from Earth (A147) opens with the same readiness test.
  const linkedSky = skyFieldAtLink(linkParams.get('from'), linkParams.get('fov'));
  if ((Number.isFinite(linkedAt) || Number.isFinite(linkedSky)) && addressed()) {
    const wanted = implementedBodies.find(body => body.slug === linkParams.get('body'))?.name;
    controls.onState = state => {
      if (!state.dated) { controls.onState = undefined; return; }
      if (wanted && state.body !== wanted) {
        if (runtime.bodyIndex(wanted) < 0) controls.onState = undefined;
        return;
      }
      controls.onState = undefined;
      // Commands report at once, so this can run inside the deep link's own
      // select, before its Frame system (which would leave a view from
      // Earth): act once that task is done.
      const elapsed = state.elapsedSeconds;
      setTimeout(() => {
        if (Number.isFinite(linkedAt) && !dateRunArrived(linkedAt, elapsed)) send('runUntil', Math.round(linkedAt));
        if (Number.isFinite(linkedSky)) send('sky', linkedSky);
      }, 0);
      const url = new URL(location.href);
      for (const key of ['at', 'from', 'fov']) url.searchParams.delete(key);
      history.replaceState(history.state, '', url);
    };
  }
  controls.body.addEventListener('change', () => send('select', Number(controls.body.value)));
  controls.speed.addEventListener('input', () => send('speed', Number(controls.speed.value)));
  controls.search.addEventListener('input', runtime.filterBodies);
  // A130: picking a match selects it, flies there and closes Find.
  const findPanel = root.querySelector<HTMLDialogElement>('#find-panel');
  const goTo = (index: number): void => {
    send('select', index);
    send('frameBody');
    findPanel?.close();
  };
  controls.results?.addEventListener('click', event => {
    const button = (event.target as HTMLElement).closest<HTMLButtonElement>('[data-find-index]');
    if (button) goTo(Number(button.dataset.findIndex));
  });
  controls.search.addEventListener('keydown', event => {
    if (event.key !== 'Enter') return;
    const first = controls.results?.querySelector<HTMLButtonElement>('[data-find-index]');
    if (!first) return;
    event.preventDefault();
    goTo(Number(first.dataset.findIndex));
  });
  controls.group.addEventListener('change', runtime.filterBodies);
  root.querySelector('[data-clear-filters]')!.addEventListener('click', () => {
    controls.search.value = ''; controls.group.value = ''; runtime.filterBodies(); controls.search.focus();
  });
  root.querySelector('[data-whole-system]')!.addEventListener('click', () => { send('select', 0); send('frame'); });
  let restorePopoverFocus = true;
  const popoverOpeners = new Map<HTMLDialogElement, HTMLButtonElement>();
  const closePopovers = (restoreFocus = false, except?: HTMLDialogElement): void => {
    restorePopoverFocus = restoreFocus;
    for (const popover of root.querySelectorAll<HTMLDialogElement>('dialog.popover[open]')) {
      if (popover !== except) popover.close();
    }
    restorePopoverFocus = true;
  };
  canvas.addEventListener('click', () => closePopovers(false));
  root.querySelectorAll<HTMLButtonElement>('[data-open-panel]').forEach(button => {
    const panel = root.querySelector<HTMLDialogElement>(`#${button.dataset.openPanel}`)!;
    if (!panel.classList.contains('popover')) {
      button.addEventListener('click', () => {
        closePopovers(false);
        panel.showModal();
        if (panel === advancedPanel) runtime.flushAdvancedPanel();
      });
      return;
    }
    // A128: popover panels are non-modal so the scene stays visible and
    // usable; the opener toggles them and Escape closes them (non-modal
    // dialogs get no cancel event), returning focus to the opener.
    popoverOpeners.set(panel, button);
    button.setAttribute('aria-expanded', 'false');
    button.addEventListener('click', () => {
      if (panel.open) panel.close();
      else { closePopovers(false, panel); panel.show(); panel.querySelector<HTMLElement>('input, button:not([data-close-panel])')?.focus(); }
      button.setAttribute('aria-expanded', String(panel.open));
    });
    // However it closes (Close, Escape, the opener), focus left inside the
    // panel goes back to the opener: non-modal dialogs do not restore it.
    panel.addEventListener('close', () => {
      button.setAttribute('aria-expanded', 'false');
      if (!restorePopoverFocus) return;
      const focused = document.activeElement;
      if (!focused || focused === document.body || panel.contains(focused)) button.focus();
    });
  });
  // DESIGN.md: Escape closes any open popover and returns focus to its opener,
  // even when focus has tabbed outside the non-modal dialog.
  document.addEventListener('keydown', event => {
    if (event.key !== 'Escape') return;
    if (root.querySelector('dialog[open]:not(.popover)')) return;
    const openPopover = root.querySelector<HTMLDialogElement>('dialog.popover[open]');
    if (!openPopover) return;
    event.preventDefault();
    event.stopPropagation();
    const opener = popoverOpeners.get(openPopover);
    restorePopoverFocus = false;
    openPopover.close();
    restorePopoverFocus = true;
    opener?.focus();
  });
  root.querySelectorAll<HTMLElement>('[data-close-panel]').forEach(button => {
    button.addEventListener('click', () => {
      button.closest('dialog')!.close();
    });
  });
  const sceneStatus = root.querySelector<HTMLElement>('[data-scene-status]')!;
  // A132: choosing a scene loads it; there is no separate Load button.
  // Keyboard browsing (arrows fire change on every step) waits until the
  // keys rest, so passing over a scene does not reload it.
  const loadScene = (): void => {
    if (runtime.isFailed() || !controls.scene.value) return;
    const lessonIndex = Number(controls.scene.value);
    const accepted = runtime.ccall?.('solar_web_lesson', 'number', ['number', 'number', 'number', 'number'],
      [lessonIndex, 1, 0, 15]);
    if (accepted && addressed()) {
      const slug = lessonOptions[lessonIndex]?.[0];
      const url = new URL(location.href);
      if (slug && slug !== 'core' && sceneNames.includes(slug as LessonName)) url.searchParams.set('scene', slug);
      else url.searchParams.delete('scene');
      if (url.href !== location.href) history.replaceState(history.state, '', url);
    }
    // The note fades after a few seconds instead of lingering over the view.
    window.clearTimeout(sceneStatusTimer);
    sceneStatusTimer = window.setTimeout(() => { sceneStatus.textContent = ''; }, 6000);
    sceneStatus.textContent = accepted ? `${controls.scene.selectedOptions[0].text} loaded from its initial state.`
      : 'The scene could not be loaded.';
  };
  let sceneKeyAt = -Infinity;
  controls.scene.addEventListener('keydown', () => { sceneKeyAt = performance.now(); });
  controls.scene.addEventListener('change', () => {
    window.clearTimeout(sceneLoadTimer);
    if (performance.now() - sceneKeyAt < 700) sceneLoadTimer = window.setTimeout(loadScene, 700);
    else loadScene();
  });
  for (const select of [controls.body, controls.group, controls.scene, controls.lesson, controls.method,
    ...(eventSelect ? [eventSelect] : [])]) {
    select.addEventListener('keydown', event => {
      if (moveSelectByKey(select, event.key)) {
        event.preventDefault();
        event.stopPropagation();
      }
    });
  }
  // Segmented controls send C's toggle only when the other option is chosen.
  controls.scale?.forEach(button => button.addEventListener('click', () => {
    if (button.getAttribute('aria-pressed') !== 'true') send('view');
  }));
  controls.trailFrames?.forEach(button => button.addEventListener('click', () => {
    if (button.getAttribute('aria-pressed') !== 'true') send('trails', Number(button.dataset.trailFrame));
  }));

  document.addEventListener('visibilitychange', () => send('background', document.hidden ? 1 : 0));
  const setLessonDefaults = () => {
    // C owns each lesson's lowest starting speed (slower orbits would pass
    // through the parent body); mirror it as the input's native minimum.
    const minimum = runtime.ccall?.('solar_web_minimum_factor', 'number', ['number'], [Number(controls.lesson.value)]);
    if (typeof minimum === 'number' && Number.isFinite(minimum)) controls.factor.min = String(minimum);
    controls.dt.value = Number(controls.lesson.value) === collisionLesson ? '0.1' : '15';
    if (controls.lesson.value === '0') {
      controls.method.value = '0'; controls.dt.value = '15'; controls.factor.value = '1';
    }
    if ([collisionLesson, barycentricLesson].includes(Number(controls.lesson.value))) controls.factor.value = '1';
  };
  controls.lesson.addEventListener('change', setLessonDefaults);
  const lessonStatus = root.querySelector<HTMLElement>('[data-lesson-status]')!;
  const lessonInputs = [controls.lesson, controls.method, controls.dt, controls.factor];
  const clearLessonValidity = () => lessonInputs.forEach(input => input.setCustomValidity(''));
  for (const input of lessonInputs) {
    input.addEventListener('input', clearLessonValidity);
    input.addEventListener('change', clearLessonValidity);
  }
  const loadLesson = () => {
    window.clearTimeout(sceneLoadTimer);
    if (runtime.isFailed()) return;
    clearLessonValidity();
    const settings = controls.dt.closest('details');
    if (settings && (!controls.dt.checkValidity() || !controls.factor.checkValidity())) settings.open = true;
    if (controls.factor.validity.rangeUnderflow) {
      const message = `Below ${controls.factor.min}× this starting orbit would pass through the parent body; point-mass gravity has no surface. Use at least ${controls.factor.min}.`;
      lessonStatus.textContent = message;
      controls.factor.setCustomValidity(message);
    }
    if (!controls.dt.reportValidity() || !controls.factor.reportValidity()) return;
    const accepted = runtime.ccall?.('solar_web_lesson', 'number', ['number', 'number', 'number', 'number'],
      [Number(controls.lesson.value), Number(controls.factor.value), Number(controls.method.value), Number(controls.dt.value)]);
    lessonStatus.textContent = accepted ? 'Lesson loaded from its initial state. If paused, press Resume; Restart repeats this configuration.'
      : 'Configuration rejected. Core uses 15-second Verlet; core/barycentric-core require speed factor 1; collision steps are 0.01–0.25 s; planet scenes load from the Scene picker.';
    if (!accepted) {
      // Explain C's lesson-specific rejection after validation; ordinary bounds
      // are already handled by the numeric inputs. C still owns acceptance.
      const lesson = Number(controls.lesson.value);
      const rejectAt = (input: HTMLInputElement | HTMLSelectElement, message: string) => {
        const details = input.closest('details');
        if (details) details.open = true;
        lessonStatus.textContent = message;
        input.setCustomValidity(message);
        input.reportValidity();
      };
      if (lesson < 0) rejectAt(controls.lesson, 'Choose a lesson preset. Prepared catalog experiments start from the Data panel.');
      else if ([0, barycentricLesson].includes(lesson) && Number(controls.factor.value) !== 1)
        rejectAt(controls.factor, 'This preset keeps its starting speed unchanged. Use a multiplier of 1.');
      else if (lesson === 0 && Number(controls.method.value) !== 0)
        rejectAt(controls.method, 'The core demonstration uses Velocity-Verlet. Choose a lesson to compare calculation methods.');
      else if (lesson === 0 && Number(controls.dt.value) !== 15)
        rejectAt(controls.dt, 'The core demonstration uses a 15-second timestep. Choose a lesson to vary it.');
      else if (lesson === collisionLesson && Number(controls.dt.value) > .25)
        rejectAt(controls.dt, 'The contact lesson needs a timestep from 0.01 to 0.25 seconds. Try 0.1 seconds.');
    }
  };
  root.querySelector('[data-apply-lesson]')!.addEventListener('click', loadLesson);
  root.querySelector('[data-export]')!.addEventListener('click', () => {
    const accepted = runtime.ccall?.('solar_web_export', 'number', [], []);
    root.querySelector('[data-export-status]')!.textContent = accepted ? 'CSV snapshot downloaded with physical SI state and run metadata.' : 'Could not export the snapshot.';
  });

  const experimentStatus=root.querySelector<HTMLElement>('[data-experiment-status]')!;
  let prepared: PreparedExperiment|undefined;
  let experimentAction=0;
  if(new URLSearchParams(location.search).has('experiment')) {
    advancedPanel?.showModal();
    runtime.flushAdvancedPanel();
    try {
      prepared=parsePreparedExperiment(sessionStorage.getItem(experimentStorageKey));
      experimentStatus.textContent=`Prepared: ${prepared.count} catalog bodies plus Sun/eight planets. Press Start prepared experiment to replace the demonstration.`;
    } catch(error) {experimentStatus.textContent=errorMessage(error);prepared=undefined;}
  }
  root.querySelector('[data-start-experiment]')!.addEventListener('click', async()=>{
    if (runtime.isFailed()) return;
    const action=++experimentAction;
    if(!prepared){experimentStatus.textContent='Choose bodies in the small-body atlas first.';return;}
    const chosen=prepared;
    try {
      const response=await fetch(root.dataset.catalogManifest!,{cache:'no-cache',signal:runtime.abortSignal});
      if(!response.ok) throw new Error('Could not verify the catalog snapshot. Retry.');
      const manifest=await response.json();
      if(action!==experimentAction || runtime.isFailed()) return;
      if(manifest.sourceSha256!==chosen.snapshot || manifest.epoch!==sceneEpochJd) throw new Error('Prepared catalog is stale. Prepare it again in the atlas.');
      const accepted=runtime.ccall?.('solar_web_experiment','number',['string'],[chosen.text]);
      if(!accepted) throw new Error('C rejected the experiment input. Return to the atlas to prepare it again.');
      experimentStatus.textContent=`Catalog experiment started with ${chosen.count+9} active bodies. Reset restores this same experiment.`;
    } catch(error) {if(action===experimentAction && !runtime.isFailed())experimentStatus.textContent=errorMessage(error);}
  });
  root.querySelector('[data-demo]')!.addEventListener('click',()=>{
    window.clearTimeout(sceneLoadTimer);
    if (runtime.isFailed()) return;
    ++experimentAction;
    runtime.ccall?.('solar_web_demo',null,[],[]);
    const url = new URL(location.href);
    if (url.searchParams.has('scene')) { url.searchParams.delete('scene'); history.replaceState(history.state, '', url); }
    experimentStatus.textContent='Main scene restored.';
  });

  // Configure the classic Emscripten module before its generated loader runs.
  // Both assets use the page revision so cached builds cannot mix their ABI.
  window.Module = runtime;
  const routeKeyboard = (event: KeyboardEvent): void => routeSimulatorKeyboard(event, document.activeElement === canvas);
  // A120: "/" opens body search from the view; Backspace on the view goes
  // back to the previously viewed body (browser history, below). Registered
  // before routeKeyboard, which stops Backspace from reaching GLFW.
  const keysPanel = root.querySelector<HTMLDialogElement>('#keys-panel')!;
  window.addEventListener('keydown', event => {
    const otherModalOpen = Boolean(root.querySelector('dialog[open]:not(.popover):not(#keys-panel)'));
    if (toggleHelpPanel(keysPanel, event, otherModalOpen, () => closePopovers(false), document.activeElement)) return;
    if (document.activeElement !== canvas) return;
    if (event.key === '/') {
      event.preventDefault();
      event.stopImmediatePropagation();
      closePopovers(false);
      root.querySelector<HTMLDialogElement>('#find-panel')!.showModal();
      controls.search.focus();
    } else if (event.key === 'Backspace' && (history.state?.solarDepth ?? 0) > 0) {
      // Only within the simulator's own path: never back out of the site.
      event.preventDefault();
      history.back();
    }
  }, true);
  window.addEventListener('keydown', routeKeyboard, true);
  window.addEventListener('keypress', routeKeyboard, true);
  // raylib's web backend needs WebGL. Probe a detached canvas so the runtime's
  // own canvas keeps the context attributes Emscripten requests.
  const probe = document.createElement('canvas');
  if (!probe.getContext('webgl2') && !probe.getContext('webgl')) {
    runtime.onAbort('WebGL is unavailable in this browser, so the 3D simulator cannot start. The documentation and comparison lab remain available.');
    return;
  }
  const script = document.createElement('script');
  script.src = artifactUrl.href;
  script.onerror = () => runtime.onAbort('Could not download simulator JavaScript. Reload to retry.');
  canvas.addEventListener('webglcontextlost', event => {
    event.preventDefault();
    runtime._solar_web_stop?.();
    runtime.onAbort('WebGL context lost. Reload to restart the simulation.');
  });
  document.body.append(script);
}
