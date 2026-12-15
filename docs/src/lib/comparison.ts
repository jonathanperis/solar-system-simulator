import { comparisonPresets, guidedChallengeById } from './lessonCatalog.ts';
import { downloadText as download, errorMessage as messageOf } from './browser.ts';
import { auMeters } from './constants.ts';
import {
  DEFAULT_PLOT_READOUT,
  compact,
  finitePoint,
  formatForceShare,
  formatPlotReadout,
  nearestPlotIndex,
  plotBounds,
  plotPointToSvg,
  plotSegments,
  stepPlotIndex,
  type PlotCheckpoint,
  type PlotPoint
} from './comparisonPlot.ts';
import {
  challengeFeedbackText,
  comparisonInputIssue,
  sharedRevisionLabel,
  type ChallengeFeedbackInput
} from './comparisonFeedback.ts';

export {
  DEFAULT_PLOT_READOUT,
  challengeFeedbackText,
  comparisonInputIssue,
  formatForceShare,
  formatPlotReadout,
  nearestPlotIndex,
  plotBounds,
  plotPointToSvg,
  plotSegments,
  sharedRevisionLabel,
  stepPlotIndex,
  type ChallengeFeedbackInput,
  type PlotCheckpoint,
  type PlotPoint
};

interface LabModule {
  ccall(name: string, result: string, types: string[], args: unknown[]): unknown;
  UTF8ToString(pointer: number): string;
  _lab_revision(): number;
  _lab_field_count(): number;
  _lab_field_name(index: number): number;
  _lab_advance(budget: number, oneCheckpoint: number): number;
  _lab_status(field: number): number;
  _lab_point_count(): number;
  _lab_point(index: number, side: number, field: number): number;
  _lab_subject(): number;
  _lab_force_count(side: number): number;
  _lab_force_name(side: number, index: number): number;
  _lab_force(side: number, index: number, field: number): number;
}

interface PlotChartState {
  field: string;
  trajectory: boolean;
  singleSeries: boolean;
  trajectoryUnits: 'm' | 'au';
  bounds: [number, number, number, number] | undefined;
  checkpoints: PlotCheckpoint[];
  activeIndex: number;
  hovered: boolean;
  focused: boolean;
  crosshair?: SVGGElement;
  lineX?: SVGLineElement;
  lineY?: SVGLineElement;
  dotA?: SVGCircleElement;
  dotB?: SVGCircleElement;
}

export const COMPARISON_CHUNK_TICKS = 4096;
export const COMPARISON_FRAME_BUDGET_MS = 10;
export const COMPARISON_FRAME_MAX_TICKS = 524_288;

export interface FrameAdvanceResult {
  state: number;
  ticksUsed: number;
  chunks: number;
  reachedCheckpoint: boolean;
}

/**
 * Time-slice C comparison integration across one animation frame: fast 2–3 body
 * lessons (e.g. resonance) run multiple 4,096-tick chunks within ~10 ms while
 * heavy 36-body scenes (core) yield after one chunk to keep the UI responsive.
 */
export function advanceComparisonFrame(
  advance: (budget: number, oneCheckpoint: number) => number,
  sampleIndex: () => number,
  stepping: boolean,
  stepStart: number,
  now: () => number = () => performance.now(),
  chunkTicks = COMPARISON_CHUNK_TICKS,
  budgetMs = COMPARISON_FRAME_BUDGET_MS,
  maxFrameTicks = COMPARISON_FRAME_MAX_TICKS
): FrameAdvanceResult {
  const started = now();
  let state = 1;
  let ticksUsed = 0;
  let chunks = 0;
  let reachedCheckpoint = false;

  while (ticksUsed < maxFrameTicks) {
    const budget = Math.min(chunkTicks, maxFrameTicks - ticksUsed);
    state = advance(budget, stepping ? 1 : 0);
    ticksUsed += budget;
    chunks++;
    if (state !== 1) break;
    if (stepping && sampleIndex() > stepStart) {
      reachedCheckpoint = true;
      break;
    }
    if (now() - started >= budgetMs) break;
  }

  return { state, ticksUsed, chunks, reachedCheckpoint };
}

export async function mountComparison(root: HTMLElement): Promise<void> {
  const form = root.querySelector<HTMLFormElement>('form')!;
  const panel = root.querySelector<HTMLFieldSetElement>('fieldset')!;
  const status = root.querySelector<HTMLElement>('[data-lab-status]')!;
  const progress = root.querySelector<HTMLProgressElement>('progress')!;
  const input = (name: string) => form.elements.namedItem(name) as HTMLInputElement | HTMLSelectElement;
  const names = ['scene', 'factor', 'methodA', 'dtA', 'collisionA', 'methodB', 'dtB', 'collisionB', 'sample', 'duration'];
  const settings = root.querySelector<HTMLDetailsElement>('[data-config-settings]')!;
  const errorMessage = root.querySelector<HTMLElement>('[data-config-error]')!;
  const clearIssue = () => {
    errorMessage.hidden = true;
    for (const name of names) { input(name).removeAttribute('aria-invalid'); input(name).removeAttribute('aria-describedby'); }
  };
  form.addEventListener('invalid', () => { settings.open = true; }, true);
  let lab: LabModule, activeDefinition = '', running = false, stepping = false, stepStart = 0, frame = 0, lastDraw = 0;
  const fail = (error: unknown): void => { running = stepping = false; panel.disabled = true; status.textContent = `Comparison runtime unavailable: ${messageOf(error)}`; };
  try {
    const url = new URL(root.dataset.labSrc!, document.baseURI);
    const { default: createLab } = await import(/* @vite-ignore */ url.href);
    lab = await createLab({ locateFile: (path: string) => { const file = new URL(path, url); file.search = url.search; return file.href; }, onAbort: fail });
  } catch (error) { fail(error); return; }
  const revision = lab.UTF8ToString(lab._lab_revision());
  root.querySelector('[data-lab-revision]')!.textContent = revision;
  const fieldNames = Array.from({ length: lab._lab_field_count() }, (_, i) => lab.UTF8ToString(lab._lab_field_name(i)));
  const fieldIndexByName = new Map(fieldNames.map((name, index) => [name, index]));
  const plotsContainer = root.querySelector('[data-plots]');
  const plotsWaiting = root.querySelector<HTMLElement>('[data-plots-waiting]');
  const displayedDefinitionEl = root.querySelector('[data-displayed-definition]')!;
  const matchedTimeEl = root.querySelector('[data-matched-time]')!;
  const retentionEl = root.querySelector('[data-retention]')!;
  const subjectEl = root.querySelector('[data-subject]')!;
  const trajectoryUnitsEl = root.querySelector('[data-trajectory-units]')!;
  const measurementsTable = root.querySelector<HTMLTableSectionElement>('[data-measurements]')!;
  const forceTables = [0, 1].map(side => root.querySelector<HTMLTableSectionElement>(`[data-force-side="${side}"]`)!);
  const feedbackEl = root.querySelector<HTMLElement>('[data-challenge-feedback]')!;
  const plotSvgs = [...root.querySelectorAll<SVGSVGElement>('[data-plot]')];
  const normalize = (text: string): string => {
    if (text.includes('\0') || new TextEncoder().encode(text).length >= 512) throw new Error('Descriptor exceeds 511 bytes or contains a null character.');
    const normalized = lab.ccall('lab_normalize', 'string', ['string'], [text]);
    if (typeof normalized !== 'string' || !normalized) throw new Error('Invalid configuration. Sample spacing must be a whole multiple of both timesteps, duration a whole multiple of sample spacing, and collision steps 0.01–0.25 s with bounce/merge policies.');
    return normalized;
  };
  const readForm = (): string => {
    clearIssue();
    try { return normalize(`SOLAR_LAB_V1 ${names.map(name => input(name).value).join(' ')}`); }
    catch (error) {
      const values = Object.fromEntries(names.map(name => [name, input(name).value]));
      const minimum = lab.ccall('lab_minimum_velocity_factor', 'number', ['string'], [values.scene]);
      const issue = comparisonInputIssue(values, typeof minimum === 'number' ? minimum : undefined);
      if (issue) {
        settings.open = true; errorMessage.hidden = false; errorMessage.textContent = issue.message;
        input(issue.field).setAttribute('aria-invalid', 'true'); input(issue.field).setAttribute('aria-describedby', 'config-error'); input(issue.field).focus();
        throw new Error(issue.message);
      }
      throw error;
    }
  };
  const markPending = (): void => {
    const values = activeDefinition.split(/\s+/).slice(1);
    const changed = activeDefinition && names.some((name, i) => ['factor', 'dtA', 'dtB', 'sample', 'duration'].includes(name)
      ? Number(input(name).value) !== Number(values[i]) : input(name).value !== values[i]);
    root.querySelector<HTMLElement>('[data-pending-config]')!.hidden = !changed;
  };
  const fill = (definition: string): void => {
    const values = normalize(definition).trim().split(/\s+/).slice(1);
    clearIssue();
    names.forEach((name, index) => { input(name).value = ['factor', 'dtA', 'dtB', 'sample', 'duration'].includes(name)
      ? String(Number(values[index])) : values[index]; });
    markPending();
  };
  const describeCustomExperiment = (title: string): void => {
    root.querySelector('[data-question]')!.textContent = title;
    root.querySelector('[data-question-description]')!.textContent = 'Review the settings before starting. Change one variable, then compare measurements at the same simulated time.';
    settings.open = true;
  };
  const setStatus = (text: string) => { if (status.textContent !== text) status.textContent = text; };

  const plotStates = new Map<SVGSVGElement, PlotChartState>();
  const applyCrosshair = (svg: SVGSVGElement, state: PlotChartState): void => {
    const figure = svg.closest('figure')!;
    const readout = figure.querySelector<HTMLElement>('[data-plot-readout]')!;
    if (!state.bounds || !state.checkpoints.length) {
      state.crosshair?.setAttribute('visibility', 'hidden');
      readout.textContent = 'Unavailable for the current preset or subject.';
      return;
    }
    if ((!state.hovered && !state.focused) || state.activeIndex < 0 || state.activeIndex >= state.checkpoints.length) {
      state.crosshair?.setAttribute('visibility', 'hidden');
      readout.textContent = DEFAULT_PLOT_READOUT;
      return;
    }
    const checkpoint = state.checkpoints[state.activeIndex];
    const svgA = finitePoint(checkpoint.a) ? plotPointToSvg(checkpoint.a, state.bounds) : undefined;
    const svgB = !state.singleSeries && finitePoint(checkpoint.b) ? plotPointToSvg(checkpoint.b, state.bounds) : undefined;
    const anchor = svgA ?? svgB;
    if (state.crosshair && anchor) {
      state.crosshair.setAttribute('visibility', 'visible');
      if (state.lineX) {
        state.lineX.setAttribute('x1', anchor.x.toFixed(2));
        state.lineX.setAttribute('x2', anchor.x.toFixed(2));
      }
      if (state.lineY) {
        state.lineY.setAttribute('visibility', state.trajectory ? 'visible' : 'hidden');
        if (state.trajectory) {
          state.lineY.setAttribute('y1', anchor.y.toFixed(2));
          state.lineY.setAttribute('y2', anchor.y.toFixed(2));
        }
      }
      if (state.dotA) {
        state.dotA.setAttribute('visibility', svgA ? 'visible' : 'hidden');
        if (svgA) { state.dotA.setAttribute('cx', svgA.x.toFixed(2)); state.dotA.setAttribute('cy', svgA.y.toFixed(2)); }
      }
      if (state.dotB) {
        state.dotB.setAttribute('visibility', svgB ? 'visible' : 'hidden');
        if (svgB) { state.dotB.setAttribute('cx', svgB.x.toFixed(2)); state.dotB.setAttribute('cy', svgB.y.toFixed(2)); }
      }
    } else {
      state.crosshair?.setAttribute('visibility', 'hidden');
    }
    readout.textContent = formatPlotReadout(state.field, checkpoint, state.trajectoryUnits);
  };

  root.querySelectorAll<SVGSVGElement>('[data-plot]').forEach(svg => {
    const field = svg.dataset.plot!;
    const state: PlotChartState = {
      field,
      trajectory: field === 'trajectory',
      singleSeries: field === 'difference',
      trajectoryUnits: 'm',
      bounds: undefined,
      checkpoints: [],
      activeIndex: -1,
      hovered: false,
      focused: false
    };
    plotStates.set(svg, state);
    const updateFromPointer = (event: PointerEvent) => {
      if (!state.bounds || !state.checkpoints.length) return;
      const rect = svg.getBoundingClientRect();
      if (!rect.width || !rect.height) return;
      const svgX = (event.clientX - rect.left) * 500 / rect.width;
      const svgY = (event.clientY - rect.top) * 210 / rect.height;
      const index = nearestPlotIndex(state.checkpoints, state.bounds, svgX, svgY, state.trajectory, state.singleSeries);
      if (index >= 0) {
        state.hovered = true;
        state.activeIndex = index;
        applyCrosshair(svg, state);
      }
    };
    svg.addEventListener('pointerenter', updateFromPointer);
    svg.addEventListener('pointermove', updateFromPointer);
    svg.addEventListener('pointerleave', () => {
      state.hovered = false;
      if (!state.focused) state.activeIndex = -1;
      applyCrosshair(svg, state);
    });
    svg.addEventListener('focus', () => {
      state.focused = true;
      if (state.activeIndex < 0 || state.activeIndex >= state.checkpoints.length) {
        state.activeIndex = stepPlotIndex(state.checkpoints, -1, 0, state.singleSeries);
      }
      applyCrosshair(svg, state);
    });
    svg.addEventListener('blur', () => {
      state.focused = false;
      if (!state.hovered) state.activeIndex = -1;
      applyCrosshair(svg, state);
    });
    svg.addEventListener('keydown', event => {
      const deltaMap: Record<string, number> = { ArrowLeft: -1, ArrowRight: 1, Home: -Infinity, End: Infinity };
      if (!Object.hasOwn(deltaMap, event.key) || !state.bounds || !state.checkpoints.length) return;
      event.preventDefault();
      state.focused = true;
      state.activeIndex = stepPlotIndex(state.checkpoints, state.activeIndex, deltaMap[event.key], state.singleSeries);
      applyCrosshair(svg, state);
    });
  });

  const drawPlot = (svg: SVGSVGElement, checkpoints: PlotCheckpoint[], series: PlotPoint[][], trajectory: boolean, wrap: boolean, units: 'm' | 'au'): void => {
    const bounds = plotBounds(series, trajectory);
    svg.replaceChildren();
    const state = plotStates.get(svg)!;
    state.bounds = bounds;
    state.checkpoints = checkpoints;
    state.trajectoryUnits = units;
    state.crosshair = undefined;
    // Compaction halves checkpoints mid-run: clamp an active crosshair so focus survives.
    if ((state.focused || state.hovered) && checkpoints.length > 0 && state.activeIndex >= checkpoints.length) {
      state.activeIndex = stepPlotIndex(checkpoints, checkpoints.length - 1, 0, state.singleSeries);
    }
    const range = svg.closest('figure')!.querySelector('[data-plot-range]')!;
    if (!bounds) {
      range.textContent = 'Unavailable for the current preset or subject.';
      applyCrosshair(svg, state);
      return;
    }
    const [xmin, xmax, ymin, ymax] = bounds;
    const node = <K extends keyof SVGElementTagNameMap>(parent: Element, tag: K, attributes: Record<string, string>) => {
      const element = document.createElementNS('http://www.w3.org/2000/svg', tag);
      Object.entries(attributes).forEach(([key, value]) => element.setAttribute(key, value));
      parent.append(element); return element;
    };
    node(svg, 'path', { d: 'M45 25V175H480', fill: 'none', stroke: 'currentColor', 'stroke-opacity': '.4' });
    series.forEach((points, side) => plotSegments(points, bounds, wrap).forEach(pts => {
      node(svg, 'polyline', { points: pts, fill: 'none', stroke: side ? '#9a3b17' : '#0e5682', 'stroke-width': '2',
        'stroke-dasharray': side ? '6 3' : 'none', 'data-series': side ? 'B' : 'A' });
    }));
    const crosshair = node(svg, 'g', { 'data-crosshair': '', visibility: 'hidden', 'aria-hidden': 'true' });
    state.crosshair = crosshair;
    state.lineX = node(crosshair, 'line', { 'data-crosshair-x': '', y1: '25', y2: '175', stroke: 'currentColor', 'stroke-opacity': '.45', 'stroke-dasharray': '3 3' });
    state.lineY = node(crosshair, 'line', { 'data-crosshair-y': '', x1: '45', x2: '480', stroke: 'currentColor', 'stroke-opacity': '.45', 'stroke-dasharray': '3 3', visibility: 'hidden' });
    state.dotA = node(crosshair, 'circle', { 'data-crosshair-dot': 'A', r: '4', fill: '#0e5682', stroke: '#ffffff', 'stroke-width': '1.5', visibility: 'hidden' });
    state.dotB = node(crosshair, 'circle', { 'data-crosshair-dot': 'B', r: '4', fill: '#9a3b17', stroke: '#ffffff', 'stroke-width': '1.5', visibility: 'hidden' });
    range.textContent = `Y: ${compact(ymin)} … ${compact(ymax)} · X: ${compact(xmin)} … ${compact(xmax)}`;
    applyCrosshair(svg, state);
  };

  const render = (): void => {
    const count = lab._lab_point_count();
    // Start and Reset record a t = 0 checkpoint at once; one point draws no
    // line, so the plot cards stay collapsed until there are two (Bugbot).
    const drawable = count >= 2;
    plotsContainer?.toggleAttribute('data-empty', !drawable);
    if (plotsWaiting) plotsWaiting.hidden = drawable;
    if (!drawable) {
      plotStates.forEach(state => { state.activeIndex = -1; state.hovered = false; });
    }
    if (!count) return;

    // Fetch only time, discrepancy, and plotted fields across history; build
    // the full 20-field dictionary once for the latest checkpoint.
    const times = new Float64Array(count);
    const differences = new Float64Array(count);
    for (let i = 0; i < count; i++) {
      times[i] = lab._lab_point(i, 0, -1);
      differences[i] = lab._lab_point(i, 0, -2);
    }
    const lastIndex = count - 1;
    const latestTime = times[lastIndex];
    const latestDifference = differences[lastIndex];
    const latestValues: [Record<string, number>, Record<string, number>] = [
      Object.fromEntries(fieldNames.map((name, field) => [name, lab._lab_point(lastIndex, 0, field)])),
      Object.fromEntries(fieldNames.map((name, field) => [name, lab._lab_point(lastIndex, 1, field)]))
    ];

    if (displayedDefinitionEl.textContent !== activeDefinition) displayedDefinitionEl.textContent = activeDefinition;
    const doneSamples = lab._lab_status(3), totalSamples = lab._lab_status(4);
    const ratio = totalSamples > 0 ? doneSamples / totalSamples : 0;
    progress.value = Number.isFinite(ratio) ? Math.min(1, Math.max(0, ratio)) : 0;
    matchedTimeEl.textContent = `${latestTime} s`;
    retentionEl.textContent = `${count} points; retaining every ${lab._lab_status(6)} checkpoint(s), plus the latest endpoint.`;
    const subjectName = lab.UTF8ToString(lab._lab_subject());
    if (subjectEl.textContent !== subjectName) subjectEl.textContent = subjectName;

    const units = input('units').value === 'au' ? 'au' : 'm';
    const divisor = units === 'au' ? auMeters : 1;
    const xField = fieldIndexByName.get('x_m') ?? -1;
    const zField = fieldIndexByName.get('z_m') ?? -1;
    for (const svg of plotSvgs) {
      const field = svg.dataset.plot!, trajectory = field === 'trajectory';
      if (field === 'difference') {
        const seriesA: PlotPoint[] = new Array(count);
        const checkpoints: PlotCheckpoint[] = new Array(count);
        for (let i = 0; i < count; i++) {
          const point = { x: times[i], y: differences[i] };
          seriesA[i] = point;
          checkpoints[i] = { time: times[i], a: point, b: point };
        }
        drawPlot(svg, checkpoints, [seriesA], false, false, units);
        continue;
      }
      const seriesA: PlotPoint[] = new Array(count);
      const seriesB: PlotPoint[] = new Array(count);
      const checkpoints: PlotCheckpoint[] = new Array(count);
      if (trajectory) {
        for (let i = 0; i < count; i++) {
          const a = { x: lab._lab_point(i, 0, xField) / divisor, y: -lab._lab_point(i, 0, zField) / divisor };
          const b = { x: lab._lab_point(i, 1, xField) / divisor, y: -lab._lab_point(i, 1, zField) / divisor };
          seriesA[i] = a;
          seriesB[i] = b;
          checkpoints[i] = { time: times[i], a, b };
        }
      } else {
        const fieldIdx = fieldIndexByName.get(field) ?? -1;
        for (let i = 0; i < count; i++) {
          const t = times[i];
          const a = { x: t, y: fieldIdx >= 0 ? lab._lab_point(i, 0, fieldIdx) : NaN };
          const b = { x: t, y: fieldIdx >= 0 ? lab._lab_point(i, 1, fieldIdx) : NaN };
          seriesA[i] = a;
          seriesB[i] = b;
          checkpoints[i] = { time: t, a, b };
        }
      }
      drawPlot(svg, checkpoints, [seriesA, seriesB], trajectory, field === 'resonant_angle_deg', units);
    }
    const unitsText = `Ecliptic-plane projection seen from north (X right, Y = −z up) in ${divisor === 1 ? 'meters' : 'AU'}; equal axis scale; prograde motion is counterclockwise. Parent-relative when a parent exists, otherwise inertial. Lines join recorded checkpoints; coarse sampling can obscure orbital loops.`;
    if (trajectoryUnitsEl.textContent !== unitsText) trajectoryUnitsEl.textContent = unitsText;

    measurementsTable.replaceChildren(...fieldNames.map(name => {
      const row = document.createElement('tr');
      for (const value of [name, compact(latestValues[0][name]), compact(latestValues[1][name])]) {
        const cell = document.createElement('td'); cell.textContent = value; row.append(cell);
      }
      return row;
    }));
    for (const side of [0, 1]) {
      const body = forceTables[side];
      const total = lab._lab_force_count(side);
      body.replaceChildren(...Array.from({ length: Math.min(total, 6) }, (_, index) => {
        const row = document.createElement('tr');
        const values = [lab.UTF8ToString(lab._lab_force_name(side, index)), compact(lab._lab_force(side, index, 0)),
          formatForceShare(lab._lab_force(side, index, 1)),
          [2, 3, 4].map(field => compact(lab._lab_force(side, index, field))).join(', ')];
        for (const value of values) { const cell = document.createElement('td'); cell.textContent = value; row.append(cell); }
        return row;
      }));
      if (!total) {
        const row = document.createElement('tr'), cell = document.createElement('td'); cell.colSpan = 4;
        cell.textContent = latestValues[side].subject_present ? 'No other known-mass sources.' : 'Tracked subject merged; per-body force is unavailable.';
        row.append(cell); body.append(row);
      }
    }
    feedbackEl.textContent = challengeFeedbackText({
      challengeId: input('challenge').value,
      activeDefinition,
      time: latestTime,
      difference: latestDifference,
      values: latestValues,
      maxPhaseError: [lab._lab_status(7), lab._lab_status(8)]
    });
  };

  const schedule = () => { if (!frame) frame = requestAnimationFrame(tick); };
  const tick = (now: number): void => {
    frame = 0; if (!running && !stepping) return;
    const { state, reachedCheckpoint } = advanceComparisonFrame(
      (budget, oneCheckpoint) => lab._lab_advance(budget, oneCheckpoint),
      () => lab._lab_status(3),
      stepping,
      stepStart
    );
    if (state < 0) { running = stepping = false; setStatus('Numerical state became non-finite. Reduce the timestep; the last valid checkpoints are retained.'); }
    else if (state === 2) { running = stepping = false; setStatus('Comparison complete.'); }
    // 0 means C holds no configured run (lab_advance contract), so never spin.
    else if (state === 0) { running = stepping = false; setStatus('No comparison is configured. Start a comparison first.'); }
    else if (stepping && (reachedCheckpoint || lab._lab_status(3) > stepStart)) { stepping = false; setStatus('Paused at the next matched checkpoint.'); }
    if (now-lastDraw >= 150 || (!running && !stepping)) { render(); lastDraw = now; }
    if (running || stepping) schedule();
  };
  form.addEventListener('submit', event => {
    event.preventDefault(); running = stepping = false;
    try {
      const definition = readForm();
      if (!lab.ccall('lab_start', 'number', ['string'], [definition])) throw new Error('C rejected configuration.');
      activeDefinition = definition.trim(); markPending(); running = true; setStatus('Computing matched checkpoints…'); render(); schedule();
    } catch (error) { setStatus(`${messageOf(error)} Previous run retained and paused.`); }
  });
  root.querySelector('[data-pause-comparison]')!.addEventListener('click', () => { running = stepping = false; render(); setStatus('Comparison paused. Plots show the last matched checkpoint.'); });
  root.querySelector('[data-resume-comparison]')!.addEventListener('click', () => {
    if (lab._lab_status(0) && !lab._lab_status(1) && !lab._lab_status(2)) { running = true; setStatus('Computing matched checkpoints…'); schedule(); }
  });
  root.querySelector('[data-next-checkpoint]')!.addEventListener('click', () => {
    if (lab._lab_status(0) && !lab._lab_status(1) && !lab._lab_status(2)) { running = false; stepping = true; stepStart = lab._lab_status(3); schedule(); }
  });
  root.querySelector('[data-reset-comparison]')!.addEventListener('click', () => {
    if (!activeDefinition) return;
    running = stepping = false; lab.ccall('lab_start', 'number', ['string'], [activeDefinition]); render(); setStatus('Comparison reset and paused.');
  });
  input('scene').addEventListener('change', () => {
    const selectedScene = input('scene').value;
    if (!Object.hasOwn(comparisonPresets, selectedScene)) return;
    fill(comparisonPresets[selectedScene]);
    describeCustomExperiment((input('scene') as HTMLSelectElement).selectedOptions[0].text);
  });
  form.addEventListener('input', markPending);
  form.addEventListener('change', markPending);
  input('units').addEventListener('change', render);
  root.querySelector('[data-export-comparison]')!.addEventListener('click', () => {
    const csv = lab.ccall('lab_export_csv', 'string', [], []);
    if (typeof csv === 'string' && csv) download(csv, 'solar-comparison.csv', 'text/csv');
    else setStatus('Start a comparison before exporting measurements.');
  });
  root.querySelector('[data-save-config]')!.addEventListener('click', () => {
    if (!form.reportValidity()) return;
    try { download(readForm(), 'experiment.solar', 'text/plain'); } catch (error) { setStatus(messageOf(error)); }
  });
  root.querySelector('[data-share-config]')!.addEventListener('click', () => {
    if (!form.reportValidity()) return;
    try {
      const url = new URL(location.pathname, location.origin); url.searchParams.set('lab', readForm().trim()); url.searchParams.set('revision', revision);
      const share = root.querySelector<HTMLInputElement>('[data-share-link]')!; share.value = url.href; share.focus(); share.select();
      setStatus('Share link ready. Opening it loads parameters without starting a run.');
    } catch (error) { setStatus(messageOf(error)); }
  });
  root.querySelector<HTMLInputElement>('[data-import-config]')!.addEventListener('change', async event => {
    const fileInput = event.target as HTMLInputElement;
    const file = fileInput.files?.[0];
    if (!file) return;
    try {
      if (file.size >= 512) throw new Error('Configuration must be smaller than 512 bytes.');
      fill(await file.text()); describeCustomExperiment('Explore an imported experiment'); setStatus('Configuration imported. Press Start comparison to run it.');
    } catch (error) { setStatus(`${messageOf(error)} Previous configuration retained.`); }
    finally { fileInput.value = ''; }
  });
  root.querySelector('[data-load-challenge]')!.addEventListener('click', () => {
    const challenge = guidedChallengeById(input('challenge').value);
    fill(comparisonPresets[challenge.preset]);
    root.querySelector('[data-question]')!.textContent = challenge.question;
    root.querySelector('[data-question-description]')!.textContent = challenge.description;
    root.querySelector('[data-challenge-feedback]')!.textContent = challenge.loadGoal;
    setStatus('Challenge loaded. Write a prediction, then start the comparison.');
  });
  panel.disabled = false;
  const params = new URL(location.href).searchParams;
  try {
    fill(params.get('lab') ?? comparisonPresets.circular);
    if (params.has('lab')) describeCustomExperiment('Explore a shared experiment');
    setStatus(params.has('lab') ? `Shared configuration loaded; press Start comparison. Created revision: ${sharedRevisionLabel(params.get('revision'))}; running revision: ${revision}.` : 'Comparison lab ready. Your first experiment is configured; press Start comparison.');
  } catch (error) { fill(comparisonPresets.circular); setStatus(`Shared configuration rejected: ${messageOf(error)}`); }
}
