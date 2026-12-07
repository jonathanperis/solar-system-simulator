import { comparisonPresets, guidedChallengeById } from './lessonCatalog.ts';
import { downloadText as download, errorMessage as messageOf } from './browser.ts';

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
type PlotPoint = { x: number; y: number };
export interface PlotCheckpoint {
  time: number;
  a: PlotPoint;
  b: PlotPoint;
}
export interface ChallengeFeedbackInput {
  challengeId: string;
  activeDefinition: string;
  time: number;
  difference: number;
  values: [Record<string, number>, Record<string, number>];
  maxPhaseError: [number, number];
}

export const DEFAULT_PLOT_READOUT = 'Hover or focus chart to inspect (t, A, B) values.';

/** A shared link's `revision` parameter is untrusted text from the URL. Show
 * it only when it looks like a commit hash (optionally marked dirty). */
export function sharedRevisionLabel(value: string | null): string {
  if (value === null) return 'not recorded';
  return /^[0-9a-f]{7,40}(-dirty)?$/.test(value) ? value : 'unrecognized revision';
}

export function plotBounds(series: PlotPoint[][], trajectory: boolean): [number, number, number, number] | undefined {
  const xs = series.flat().map(p => p.x).filter(Number.isFinite);
  const ys = series.flat().map(p => p.y).filter(Number.isFinite);
  if (!xs.length || !ys.length) return undefined;
  let xmin = Math.min(...xs), xmax = Math.max(...xs), ymin = Math.min(...ys), ymax = Math.max(...ys);
  if (trajectory) {
    // Equal physical scale on ecliptic X/Y: the plotting box is 435 by 150 CSS units.
    const xmid = (xmin + xmax) / 2, ymid = (ymin + ymax) / 2;
    const span = Math.max(xmax - xmin, (ymax - ymin) * 435 / 150, 1e-12);
    xmin = xmid - span / 2; xmax = xmid + span / 2;
    ymin = ymid - span * 150 / 435 / 2; ymax = ymid + span * 150 / 435 / 2;
  } else {
    const ymid = (ymin + ymax) / 2;
    const minSpan = 1e-9 * Math.max(Math.abs(ymid), 1);
    if (ymax - ymin < minSpan) {
      ymin = ymid - minSpan / 2;
      ymax = ymid + minSpan / 2;
    }
  }
  return [xmin, xmax, ymin, ymax];
}

export function plotPointToSvg(point: PlotPoint, bounds: [number, number, number, number]): PlotPoint {
  const [xmin, xmax, ymin, ymax] = bounds;
  return {
    x: 45 + 435 * (point.x - xmin) / (xmax - xmin || 1),
    y: 175 - 150 * (point.y - ymin) / (ymax - ymin || 1)
  };
}

export function plotSegments(points: PlotPoint[], bounds: [number, number, number, number], wrap = false): string[] {
  const segments: string[] = []; let current: string[] = []; let previous: number | undefined;
  const flush = () => { if (current.length) segments.push(current.join(' ')); current = []; };
  for (const point of points) {
    if (!Number.isFinite(point.x) || !Number.isFinite(point.y)) { flush(); previous = undefined; continue; }
    if (wrap && previous !== undefined && Math.abs(point.y - previous) > 180) flush();
    const { x, y } = plotPointToSvg(point, bounds);
    current.push(`${x.toFixed(2)},${y.toFixed(2)}`); previous = point.y;
  }
  flush(); return segments;
}

const finitePoint = (point: PlotPoint): boolean => Number.isFinite(point.x) && Number.isFinite(point.y);

function checkpointVisible(checkpoint: PlotCheckpoint, singleSeries: boolean): boolean {
  return finitePoint(checkpoint.a) || (!singleSeries && finitePoint(checkpoint.b));
}

export function nearestPlotIndex(
  checkpoints: PlotCheckpoint[],
  bounds: [number, number, number, number] | undefined,
  svgX: number,
  svgY: number,
  trajectory: boolean,
  singleSeries = false
): number {
  if (!bounds || !checkpoints.length) return -1;
  let bestIndex = -1;
  let bestDistance = Infinity;
  for (let i = 0; i < checkpoints.length; i++) {
    const candidates = singleSeries ? [checkpoints[i].a] : [checkpoints[i].a, checkpoints[i].b];
    for (const candidate of candidates) {
      if (!finitePoint(candidate)) continue;
      const mapped = plotPointToSvg(candidate, bounds);
      const distance = trajectory
        ? Math.hypot(mapped.x - svgX, mapped.y - svgY)
        : Math.abs(mapped.x - svgX);
      if (distance < bestDistance) {
        bestDistance = distance;
        bestIndex = i;
      }
    }
  }
  return bestIndex;
}

export function stepPlotIndex(checkpoints: PlotCheckpoint[], current: number, delta: number, singleSeries = false): number {
  const valid = checkpoints.reduce<number[]>((indices, point, index) => {
    if (checkpointVisible(point, singleSeries)) indices.push(index);
    return indices;
  }, []);
  if (!valid.length) return -1;
  if (delta === -Infinity) return valid[0];
  if (delta === Infinity) return valid[valid.length - 1];
  const position = valid.indexOf(current);
  if (position < 0) return valid[valid.length - 1];
  const next = Math.max(0, Math.min(valid.length - 1, position + delta));
  return valid[next];
}

const compact = (value: number) => Number.isFinite(value) ? value.toExponential(4) : 'Unavailable';

const fieldUnitSuffix: Record<string, string> = {
  radius_m: ' m',
  speed_mps: ' m/s',
  phase_error_deg: '°',
  resonant_angle_deg: '°'
};

const formatReadoutTime = (seconds: number): string =>
  Number.isFinite(seconds) ? `${Number.isInteger(seconds) ? seconds : Number(seconds.toPrecision(6))} s` : 'Unavailable';

const formatScalarValue = (value: number, suffix: string): string =>
  Number.isFinite(value) ? `${compact(value)}${suffix}` : 'Unavailable';

export function formatPlotReadout(field: string, checkpoint: PlotCheckpoint, trajectoryUnits: 'm' | 'au' = 'm'): string {
  const timeText = formatReadoutTime(checkpoint.time);
  if (field === 'trajectory') {
    const unit = trajectoryUnits === 'au' ? 'AU' : 'm';
    const pair = (point: PlotPoint) => finitePoint(point) ? `(${compact(point.x)}, ${compact(point.y)}) ${unit}` : 'Unavailable';
    return `t = ${timeText} · A: ${pair(checkpoint.a)} · B: ${pair(checkpoint.b)}`;
  }
  if (field === 'difference') {
    return `t = ${timeText} · A–B: ${formatScalarValue(checkpoint.a.y, ' m')}`;
  }
  const suffix = fieldUnitSuffix[field] ?? '';
  return `t = ${timeText} · A: ${formatScalarValue(checkpoint.a.y, suffix)} · B: ${formatScalarValue(checkpoint.b.y, suffix)}`;
}

// NaN means C withheld the maximum after a contact-sphere crossing: the
// budget is then unproven, not exceeded.
const phobosBudgetVerdict = (maximum: number): string => !Number.isFinite(maximum)
  ? 'Budget not demonstrated: run A crossed a contact sphere; reduce A timestep and repeat.'
  : maximum < 1 ? 'Budget met: below 1°.' : 'Budget exceeded: reduce A timestep and repeat.';

const formatPhase = (degrees: number): string =>
  Number.isFinite(degrees) ? `${degrees.toFixed(6)}°` : 'unavailable after a contact-sphere crossing';

const challengeFeedbackHandlers: Record<string, (ctx: ChallengeFeedbackInput, scene: string, factor: number) => string> = {
  timestep: (ctx, scene) => scene === 'circular'
    ? `Analytical phase error: A ${compact(ctx.values[0].phase_error_deg)}°, B ${compact(ctx.values[1].phase_error_deg)}°. Compare both at this same time; small energy change alone does not prove accurate motion.`
    : 'These measurements describe your selected preset. Load the circular-orbit question to compare timestep accuracy.',
  phase: (ctx, scene, factor) => scene !== 'phobos' || factor !== 1
    ? 'Load the Phobos challenge with initial speed factor 1 to measure its analytical phase error.'
    : ctx.time < 8640000 ? 'Complete 100 simulated days before judging the phase budget.'
    : `Run A maximum sampled phase error: ${formatPhase(ctx.maxPhaseError[0])}. ${phobosBudgetVerdict(ctx.maxPhaseError[0])} Run B: ${formatPhase(ctx.maxPhaseError[1])}.`,
  escape: (ctx) =>
    `Specific energy A: ${compact(ctx.values[0].specific_energy_jpkg)} J/kg. Negative is bound, positive unbound, near zero marginal. Repeat the escape preset at factors 0.99 and 1.01.`,
  momentum: (ctx) =>
    `Linear momentum magnitude A: ${compact(ctx.values[0].linear_momentum_kg_mps)} kg·m/s. Compare a moving-Sun or Earth–Moon run with the constrained core; interpret roundoff relative to the bodies' individual momenta.`,
  scale: () =>
    'Pause, export CSV, change the trajectory display units, then export again. The physical data should be identical. The 3D simulator also supports this check across illustrative/real scale.',
  resonance: (ctx, scene) => scene === 'resonance'
    ? `Resonant angle: A ${formatScalarValue(ctx.values[0].resonant_angle_deg, '°')}, B ${formatScalarValue(ctx.values[1].resonant_angle_deg, '°')}. Watch whether 3λ Jupiter − 2λ particle − ϖ librates or circulates across ±180° (wrap gaps are not physical jumps); try factor 1.05 to break the lock.`
    : 'Load the resonance challenge to inspect the 3:2 resonant angle over 100 simulated years.',
  encounter: (ctx, scene) => scene === 'encounter'
    ? `Minimum distance: A ${compact(ctx.values[0].minimum_distance_m)} m, B ${compact(ctx.values[1].minimum_distance_m)} m; A/B discrepancy ${compact(ctx.difference)} m. Compare how fixed step size alters closest approach and deflection.`
    : 'Load the encounter challenge to compare closest approach and deflection across step sizes.',
  collision: (ctx, scene) => scene === 'collision'
    ? `Collisions: A ${ctx.values[0].collision_count} (kinetic loss ${compact(ctx.values[0].kinetic_loss_j)} J, bodies ${ctx.values[0].body_count}), B ${ctx.values[1].collision_count} (kinetic loss ${compact(ctx.values[1].kinetic_loss_j)} J, bodies ${ctx.values[1].body_count}). Both conserve linear momentum; only elastic bounce preserves kinetic energy.`
    : 'Load the collision challenge to compare elastic bounce against inelastic merge.',
  dart: (ctx, scene) => scene === 'dart'
    ? `Minimum Didymos–Dimorphos distance: A ${compact(ctx.values[0].minimum_distance_m)} m; analytical phase error A ${compact(ctx.values[0].phase_error_deg)}°, B ${compact(ctx.values[1].phase_error_deg)}°. Halving the Verlet step cuts error by ~4×; compare factor 0.985 against 1.0.`
    : 'Load the DART challenge to measure Dimorphos’s inward-shifted orbit and step convergence.',
  j2: (ctx, scene) => scene === 'j2-precession'
    ? `Departure from point-mass Kepler reference: A ${compact(ctx.values[0].phase_error_deg)}°, B ${compact(ctx.values[1].phase_error_deg)}°; energy change A ${compact(ctx.values[0].energy_change)}, B ${compact(ctx.values[1].energy_change)}; A/B discrepancy ${compact(ctx.difference)} m.`
    : 'Load the J2 precession challenge to measure oblate orbital departure from the point-mass Kepler reference.',
  lagrange: (ctx, scene) => scene === 'lagrange'
    ? `Trojan distance from Sun: A ${compact(ctx.values[0].radius_m)} m, B ${compact(ctx.values[1].radius_m)} m; energy change A ${compact(ctx.values[0].energy_change)}, B ${compact(ctx.values[1].energy_change)}; A/B discrepancy ${compact(ctx.difference)} m.`
    : 'Load the L4 Trojan challenge to compare Verlet and Yoshida-4 over 10 simulated years.',
  transfer: (ctx, scene) => scene === 'transfer'
    ? `Probe heliocentric radius: A ${compact(ctx.values[0].radius_m)} m, B ${compact(ctx.values[1].radius_m)} m; speed A ${compact(ctx.values[0].speed_mps)} m/s; A/B discrepancy ${compact(ctx.difference)} m. Compare factor 1.0 against 0.95.`
    : 'Load the Hohmann transfer challenge to measure heliocentric transfer radius and departure-speed sensitivity.',
  gr: (ctx, scene) => scene === 'gr-precession'
    ? `Departure from Newtonian Kepler reference: A ${compact(ctx.values[0].phase_error_deg)}°, B ${compact(ctx.values[1].phase_error_deg)}°; energy change A ${compact(ctx.values[0].energy_change)}, B ${compact(ctx.values[1].energy_change)}; A/B discrepancy ${compact(ctx.difference)} m.`
    : 'Load the Mercury GR precession challenge to compare Verlet and Yoshida-4 with the 1PN Schwarzschild term.'
};

export function challengeFeedbackText(ctx: ChallengeFeedbackInput): string {
  const parts = ctx.activeDefinition.trim().split(/\s+/);
  const scene = parts[1] ?? '';
  const factor = Number(parts[2]);
  const handler = challengeFeedbackHandlers[ctx.challengeId] ?? challengeFeedbackHandlers.scale;
  let text = handler(ctx, scene, factor);
  const touched = [0, 1].filter(side => ctx.values[side].contact_sphere_crossed === 1).map(side => side ? 'B' : 'A');
  if (touched.length) {
    text += ` Run ${touched.join(' and ')}: a step's straight-line drift crossed the contact sphere (possibly a coarse-step artifact), so its analytical errors are withheld.`;
  }
  return text;
}

// Explain a rejected form at its field. C remains the authority for accepting
// descriptors (including imported/shared ones); this is not a second validator.
// minimumFactor is C's per-lesson lower speed bound (lab_minimum_velocity_factor).
export function comparisonInputIssue(values: Record<string, string>, minimumFactor?: number): { field: string; message: string } | undefined {
  const wholeTicks = (seconds: number, step: number) => Number.isFinite(seconds / step) && seconds / step >= 1 && Math.abs(seconds / step - Math.round(seconds / step)) <= 1e-8;
  if (['core', 'barycentric-core'].includes(values.scene) && Number(values.factor) !== 1)
    return { field: 'factor', message: 'This preset keeps its starting speed unchanged. Use a multiplier of 1.' };
  if (minimumFactor !== undefined && Number.isFinite(minimumFactor) && Number(values.factor) < minimumFactor)
    return { field: 'factor', message: `Below ${minimumFactor}× this starting orbit would pass through the parent body; point-mass gravity has no surface. Use at least ${minimumFactor}.` };
  for (const side of ['A', 'B']) {
    const dt = Number(values[`dt${side}`]);
    if (values.scene === 'core' && dt !== 15) return { field: `dt${side}`, message: `Core run ${side} uses a fixed 15-second timestep. Try a circular-orbit lesson to vary it.` };
    if (values.scene === 'core' && values[`method${side}`] !== 'verlet') return { field: `method${side}`, message: `Core run ${side} uses Velocity-Verlet. Choose a lesson to compare methods.` };
    if (values.scene === 'collision' && (dt < .01 || dt > .25)) return { field: `dt${side}`, message: `Contact run ${side} needs a timestep from 0.01 to 0.25 seconds. Try 0.1 seconds.` };
    if ((values.scene === 'collision') === (values[`collision${side}`] === 'none')) return { field: `collision${side}`, message: values.scene === 'collision' ? `Choose bounce or merge for contact run ${side}.` : `Choose None for run ${side}; contact policies belong to the head-on collision lesson.` };
  }
  const sample = Number(values.sample), duration = Number(values.duration), a = Number(values.dtA), b = Number(values.dtB);
  if (!wholeTicks(sample, a) || !wholeTicks(sample, b)) {
    const suggestion = Math.ceil(sample / Math.max(a, b)) * Math.max(a, b);
    return { field: 'sample', message: `Sample spacing must be a whole multiple of both timesteps.${wholeTicks(suggestion, a) && wholeTicks(suggestion, b) ? ` Try ${Number(suggestion.toPrecision(12))} seconds.` : ' Choose a common whole multiple of the two steps.'}` };
  }
  if (!wholeTicks(duration, sample)) return { field: 'duration', message: `Duration must contain whole samples. Try ${Number((Math.ceil(duration / sample) * sample).toPrecision(12))} seconds.` };
  return undefined;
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
      if (!(event.key in deltaMap) || !state.bounds || !state.checkpoints.length) return;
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
    root.querySelector('[data-plots]')?.toggleAttribute('data-empty', !drawable);
    const waiting = root.querySelector<HTMLElement>('[data-plots-waiting]');
    if (waiting) waiting.hidden = drawable;
    if (!drawable) {
      plotStates.forEach(state => { state.activeIndex = -1; state.hovered = false; });
    }
    if (!count) return;
    const points = Array.from({ length: count }, (_, index) => ({
      time: lab._lab_point(index, 0, -1), difference: lab._lab_point(index, 0, -2),
      values: [0, 1].map(side => Object.fromEntries(fieldNames.map((name, field) => [name, lab._lab_point(index, side, field)])))
    }));
    const latest = points.at(-1)!;
    root.querySelector('[data-displayed-definition]')!.textContent = activeDefinition;
    progress.value = lab._lab_status(3) / lab._lab_status(4);
    root.querySelector('[data-matched-time]')!.textContent = `${latest.time} s`;
    root.querySelector('[data-retention]')!.textContent = `${count} points; retaining every ${lab._lab_status(6)} checkpoint(s), plus the latest endpoint.`;
    root.querySelector('[data-subject]')!.textContent = lab.UTF8ToString(lab._lab_subject());
    const units = input('units').value === 'au' ? 'au' : 'm';
    const divisor = units === 'au' ? 149597870700 : 1;
    root.querySelectorAll<SVGSVGElement>('[data-plot]').forEach(svg => {
      const field = svg.dataset.plot!, trajectory = field === 'trajectory';
      const series = [0, 1].map(side => points.map(point => ({
        x: trajectory ? point.values[side].x_m / divisor : point.time,
        // Ecliptic Y is simulation -Z, so prograde orbits plot counterclockwise.
        y: trajectory ? -point.values[side].z_m / divisor : field === 'difference' ? point.difference : point.values[side][field]
      })));
      const checkpoints: PlotCheckpoint[] = points.map((point, index) => ({
        time: point.time,
        a: series[0][index],
        b: series[1][index]
      }));
      drawPlot(svg, checkpoints, field === 'difference' ? [series[0]] : series, trajectory, field === 'resonant_angle_deg', units);
    });
    root.querySelector('[data-trajectory-units]')!.textContent = `Ecliptic-plane projection seen from north (X right, Y = −z up) in ${divisor === 1 ? 'meters' : 'AU'}; equal axis scale; prograde motion is counterclockwise. Parent-relative when a parent exists, otherwise inertial. Lines join recorded checkpoints; coarse sampling can obscure orbital loops.`;
    const table = root.querySelector<HTMLTableSectionElement>('[data-measurements]')!;
    table.replaceChildren(...fieldNames.map(name => {
      const row = document.createElement('tr');
      for (const value of [name, compact(latest.values[0][name]), compact(latest.values[1][name])]) {
        const cell = document.createElement('td'); cell.textContent = value; row.append(cell);
      }
      return row;
    }));
    for (const side of [0, 1]) {
      const body = root.querySelector<HTMLTableSectionElement>(`[data-force-side="${side}"]`)!;
      const total = lab._lab_force_count(side);
      body.replaceChildren(...Array.from({ length: Math.min(total, 6) }, (_, index) => {
        const row = document.createElement('tr');
        const values = [lab.UTF8ToString(lab._lab_force_name(side, index)), compact(lab._lab_force(side, index, 0)),
          `${(100 * lab._lab_force(side, index, 1)).toFixed(3)}%`,
          [2, 3, 4].map(field => compact(lab._lab_force(side, index, field))).join(', ')];
        for (const value of values) { const cell = document.createElement('td'); cell.textContent = value; row.append(cell); }
        return row;
      }));
      if (!total) {
        const row = document.createElement('tr'), cell = document.createElement('td'); cell.colSpan = 4;
        cell.textContent = latest.values[side].subject_present ? 'No other known-mass sources.' : 'Tracked subject merged; per-body force is unavailable.';
        row.append(cell); body.append(row);
      }
    }
    const feedback = root.querySelector<HTMLElement>('[data-challenge-feedback]')!;
    feedback.textContent = challengeFeedbackText({
      challengeId: input('challenge').value,
      activeDefinition,
      time: latest.time,
      difference: latest.difference,
      values: [latest.values[0], latest.values[1]],
      maxPhaseError: [lab._lab_status(7), lab._lab_status(8)]
    });
  };

  const schedule = () => { if (!frame) frame = requestAnimationFrame(tick); };
  const tick = (now: number): void => {
    frame = 0; if (!running && !stepping) return;
    const state = lab._lab_advance(8192, stepping ? 1 : 0);
    if (state < 0) { running = stepping = false; setStatus('Numerical state became non-finite. Reduce the timestep; the last valid checkpoints are retained.'); }
    else if (state === 2) { running = stepping = false; setStatus('Comparison complete.'); }
    // 0 means C holds no configured run (lab_advance contract), so never spin.
    else if (state === 0) { running = stepping = false; setStatus('No comparison is configured. Start a comparison first.'); }
    else if (stepping && lab._lab_status(3) > stepStart) { stepping = false; setStatus('Paused at the next matched checkpoint.'); }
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
    fill(comparisonPresets[input('scene').value]);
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
    try { download(readForm(), 'experiment.solar', 'text/plain'); } catch (error) { setStatus(messageOf(error)); }
  });
  root.querySelector('[data-share-config]')!.addEventListener('click', () => {
    try {
      const url = new URL(location.pathname, location.origin); url.searchParams.set('lab', readForm().trim()); url.searchParams.set('revision', revision);
      const share = root.querySelector<HTMLInputElement>('[data-share-link]')!; share.value = url.href; share.focus(); share.select();
      setStatus('Share link ready. Opening it loads parameters without starting a run.');
    } catch (error) { setStatus(messageOf(error)); }
  });
  root.querySelector<HTMLInputElement>('[data-import-config]')!.addEventListener('change', async event => {
    const file = (event.target as HTMLInputElement).files?.[0]; if (!file) return;
    try {
      if (file.size >= 512) throw new Error('Configuration must be smaller than 512 bytes.');
      fill(await file.text()); describeCustomExperiment('Explore an imported experiment'); setStatus('Configuration imported. Press Start comparison to run it.');
    } catch (error) { setStatus(`${messageOf(error)} Previous configuration retained.`); }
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
