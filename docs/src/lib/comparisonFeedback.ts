import { compact, formatScalarValue } from './comparisonPlot.ts';

export interface ChallengeFeedbackInput {
  challengeId: string;
  activeDefinition: string;
  time: number;
  difference: number;
  values: [Record<string, number>, Record<string, number>];
  maxPhaseError: [number, number];
}

/** A shared link's `revision` parameter is untrusted text from the URL. Show
 * it only when it looks like a commit hash (optionally marked dirty). */
export function sharedRevisionLabel(value: string | null): string {
  if (value === null) return 'not recorded';
  return /^[0-9a-f]{7,40}(-dirty)?$/.test(value) ? value : 'unrecognized revision';
}

// NaN means C withheld the maximum after a contact-sphere crossing: the
// budget is then unproven, not exceeded.
const phobosBudgetVerdict = (maximum: number): string => !Number.isFinite(maximum)
  ? 'Budget not demonstrated: run A crossed a contact sphere; reduce A timestep and repeat.'
  : maximum < 1 ? 'Budget met: below 1°.' : 'Budget exceeded: reduce A timestep and repeat.';

const formatPhase = (degrees: number): string =>
  Number.isFinite(degrees) ? `${degrees.toFixed(6)}°` : 'unavailable after a contact-sphere crossing';

const formatFiniteCount = (value: number): string =>
  Number.isFinite(value) ? String(value) : 'Unavailable';

const challengeFeedbackHandlers: Record<string, (ctx: ChallengeFeedbackInput, scene: string, factor: number) => string> = {
  timestep: (ctx, scene) => scene === 'circular'
    ? `Analytical phase error: A ${compact(ctx.values[0].phase_error_deg)}°, B ${compact(ctx.values[1].phase_error_deg)}°. Compare both at this same time; small energy change alone does not prove accurate motion.`
    : 'These measurements describe your selected preset. Load the circular-orbit question to compare timestep accuracy.',
  phase: (ctx, scene, factor) => scene !== 'phobos' || factor !== 1
    ? 'Load the Phobos challenge with initial speed factor 1 to measure its analytical phase error.'
    : ctx.time < 8640000 ? 'Complete 100 simulated days before judging the phase budget.'
    : `Run A maximum sampled phase error: ${formatPhase(ctx.maxPhaseError[0])}. ${phobosBudgetVerdict(ctx.maxPhaseError[0])} Run B: ${formatPhase(ctx.maxPhaseError[1])}.`,
  escape: (ctx, scene) => scene === 'escape'
    ? `Specific energy A: ${compact(ctx.values[0].specific_energy_jpkg)} J/kg. Negative is bound, positive unbound, near zero marginal. Repeat the escape preset at factors 0.99 and 1.01.`
    : 'Load the escape challenge to test specific energy below and above the parabolic escape threshold.',
  momentum: (ctx, scene) => ['barycentric-core', 'earth-moon', 'core'].includes(scene)
    ? `Linear momentum magnitude A: ${compact(ctx.values[0].linear_momentum_kg_mps)} kg·m/s. Compare a moving-Sun or Earth–Moon run with the constrained core; interpret roundoff relative to the bodies' individual momenta.`
    : 'Load the moving-Sun challenge (or Earth–Moon / core) to compare linear momentum behavior.',
  scale: () =>
    'Pause, export CSV, change the trajectory display units, then export again. The physical data should be identical. The 3D simulator also supports this check across illustrative/real scale.',
  resonance: (ctx, scene) => scene === 'resonance'
    ? `Resonant angle: A ${formatScalarValue(ctx.values[0].resonant_angle_deg, '°')}, B ${formatScalarValue(ctx.values[1].resonant_angle_deg, '°')}. Watch whether 3λ Jupiter − 2λ particle − ϖ librates or circulates across ±180° (wrap gaps are not physical jumps); try factor 1.05 to break the lock.`
    : 'Load the resonance challenge to inspect the 3:2 resonant angle over 100 simulated years.',
  encounter: (ctx, scene) => scene === 'encounter'
    ? `Minimum distance: A ${compact(ctx.values[0].minimum_distance_m)} m, B ${compact(ctx.values[1].minimum_distance_m)} m; A/B discrepancy ${compact(ctx.difference)} m. Compare how fixed step size alters closest approach and deflection.`
    : 'Load the encounter challenge to compare closest approach and deflection across step sizes.',
  collision: (ctx, scene) => scene === 'collision'
    ? `Collisions: A ${formatFiniteCount(ctx.values[0].collision_count)} (kinetic loss ${compact(ctx.values[0].kinetic_loss_j)} J, bodies ${formatFiniteCount(ctx.values[0].body_count)}), B ${formatFiniteCount(ctx.values[1].collision_count)} (kinetic loss ${compact(ctx.values[1].kinetic_loss_j)} J, bodies ${formatFiniteCount(ctx.values[1].body_count)}). Both conserve linear momentum; only elastic bounce preserves kinetic energy.`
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
  const handler = Object.hasOwn(challengeFeedbackHandlers, ctx.challengeId)
    ? challengeFeedbackHandlers[ctx.challengeId]
    : challengeFeedbackHandlers.scale;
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
  const wholeTicks = (seconds: number, step: number) =>
    Number.isFinite(seconds) && Number.isFinite(step) && seconds > 0 && step > 0
    && seconds / step >= 1 && Math.abs(seconds / step - Math.round(seconds / step)) <= 1e-8;
  const factor = Number(values.factor);
  if (!Number.isFinite(factor) || factor <= 0)
    return { field: 'factor', message: 'Initial speed factor must be a positive number.' };
  if (['core', 'barycentric-core'].includes(values.scene) && factor !== 1)
    return { field: 'factor', message: 'This preset keeps its starting speed unchanged. Use a multiplier of 1.' };
  if (minimumFactor !== undefined && Number.isFinite(minimumFactor) && factor < minimumFactor)
    return { field: 'factor', message: `Below ${minimumFactor}× this starting orbit would pass through the parent body; point-mass gravity has no surface. Use at least ${minimumFactor}.` };
  for (const side of ['A', 'B']) {
    const dt = Number(values[`dt${side}`]);
    if (!Number.isFinite(dt) || dt <= 0) return { field: `dt${side}`, message: `Timestep ${side} must be a positive number of seconds.` };
    if (values.scene === 'core' && dt !== 15) return { field: `dt${side}`, message: `Core run ${side} uses a fixed 15-second timestep. Try a circular-orbit lesson to vary it.` };
    if (values.scene === 'core' && values[`method${side}`] !== 'verlet') return { field: `method${side}`, message: `Core run ${side} uses Velocity-Verlet. Choose a lesson to compare methods.` };
    if (values.scene === 'collision' && (dt < .01 || dt > .25)) return { field: `dt${side}`, message: `Contact run ${side} needs a timestep from 0.01 to 0.25 seconds. Try 0.1 seconds.` };
    if ((values.scene === 'collision') === (values[`collision${side}`] === 'none')) return { field: `collision${side}`, message: values.scene === 'collision' ? `Choose bounce or merge for contact run ${side}.` : `Choose None for run ${side}; contact policies belong to the head-on collision lesson.` };
  }
  const sample = Number(values.sample), duration = Number(values.duration), a = Number(values.dtA), b = Number(values.dtB);
  if (!Number.isFinite(sample) || sample <= 0)
    return { field: 'sample', message: 'Sample spacing must be a positive number of seconds.' };
  if (!wholeTicks(sample, a) || !wholeTicks(sample, b)) {
    const suggestion = Math.ceil(sample / Math.max(a, b)) * Math.max(a, b);
    return { field: 'sample', message: `Sample spacing must be a whole multiple of both timesteps.${wholeTicks(suggestion, a) && wholeTicks(suggestion, b) ? ` Try ${Number(suggestion.toPrecision(12))} seconds.` : ' Choose a common whole multiple of the two steps.'}` };
  }
  if (!Number.isFinite(duration) || duration <= 0)
    return { field: 'duration', message: 'Duration must be a positive number of seconds.' };
  if (!wholeTicks(duration, sample)) return { field: 'duration', message: `Duration must contain whole samples. Try ${Number((Math.ceil(duration / sample) * sample).toPrecision(12))} seconds.` };
  return undefined;
}
