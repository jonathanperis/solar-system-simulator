import { auMeters, sceneEpochJd } from './constants.ts';

/** Scenes and catalog experiments start at JD 2461200.5 TDB (2026-06-09,
 * SPEC A92). TDB runs ~69 s ahead of UTC; the minute shown is TDB. */
export { sceneEpochJd };

export function sceneDate(elapsedSeconds: number): string {
  const ms = (sceneEpochJd - 2440587.5) * 86400000 + elapsedSeconds * 1000;
  return `${new Date(ms).toISOString().slice(0, 16).replace('T', ' ')} TDB`;
}

/** Scene seconds at a UTC instant (A133), as scene_epoch_seconds_at_unix_time
 * in C: TDB runs 69.184 s ahead of UTC. */
export function sceneSecondsAt(unixMs: number): number {
  return unixMs / 1000 - (sceneEpochJd - 2440587.5) * 86400 + 69.184;
}

/** Scene seconds at a TDB calendar instant typed as "YYYY-MM-DD" and
 * "HH:MM" (A134), or NaN if it is not a valid date in the runnable range:
 * the epoch through 2076-06-08 23:59 (the C command carries whole seconds as
 * an int). */
export const dateRunMaxSeconds = (Date.UTC(2076, 5, 8, 23, 59) - Date.UTC(2026, 5, 9)) / 1000;

/** Clamp an instant (for example a misconfigured client clock) to the runnable range. */
export function clampDateRunSeconds(seconds: number): number {
  if (!Number.isFinite(seconds)) return 0;
  return Math.min(dateRunMaxSeconds, Math.max(0, seconds));
}

export function sceneSecondsAtDate(date: string, time: string): number {
  const d = /^(\d{4})-(\d{2})-(\d{2})$/.exec(date);
  const t = /^(\d{2}):(\d{2})$/.exec(time || '00:00');
  if (!d || !t) return NaN;
  const year = Number(d[1]);
  const month = Number(d[2]);
  const day = Number(d[3]);
  const hour = Number(t[1]);
  const minute = Number(t[2]);
  if (month < 1 || month > 12 || day < 1 || day > 31 || hour >= 24 || minute >= 60) return NaN;
  const ms = Date.UTC(year, month - 1, day, hour, minute);
  const check = new Date(ms);
  if (check.getUTCFullYear() !== year || check.getUTCMonth() !== month - 1 || check.getUTCDate() !== day) return NaN;
  const seconds = ms / 1000 - (sceneEpochJd - 2440587.5) * 86400;
  return seconds >= 0 && seconds <= dateRunMaxSeconds ? seconds : NaN;
}

/** True when the clock already shows `target`'s minute: the form works in
 * whole minutes, so a target up to a minute behind the clock is not a
 * reason to restart (Date opened right after Today, say). */
export function dateRunArrived(target: number, elapsed: number): boolean {
  return target <= elapsed && elapsed - target < 60;
}

/** The view from Earth's canvas captions as one sentence for screen readers
 * (A154); empty when the view is off. Units spelled out, as the captions. */
export function skyReadout(state: { sky?: boolean; skyFov?: number; skyTarget?: string; skyDisc?: number;
  skyElongation?: number; skyLit?: number }): string {
  if (!state.sky || !state.skyTarget) return '';
  const fov = state.skyFov ?? NaN;
  const field = fov >= 10 ? `${fov.toFixed(0)} degrees` : fov >= 1 ? `${fov.toFixed(1)} degrees`
    : fov * 60 >= 2 ? `${(fov * 60).toFixed(0)} arcminutes` : `${(fov * 3600).toFixed(0)} arcseconds`;
  const parts = [`From Earth: ${state.skyTarget}`];
  const disc = state.skyDisc ?? NaN;
  if (Number.isFinite(disc)) parts.push(disc >= 120 ? `disc ${(disc / 60).toFixed(1)} arcminutes` : `disc ${disc.toFixed(1)} arcseconds`);
  if (Number.isFinite(state.skyElongation)) parts.push(`${state.skyElongation!.toFixed(1)} degrees from the Sun`);
  if (Number.isFinite(state.skyLit)) parts.push(`${Math.round(state.skyLit! * 100)}% lit`);
  return `${parts.join(', ')}; field ${field}.`;
}

/** How a run to `target` will go from `elapsed` at 15 simulated days per
 * second (A134): a restart first when the target is behind the clock. */
export function dateRunNote(target: number, elapsed: number): string {
  if (!Number.isFinite(target)) return 'Choose a date from 2026-06-09 to 2076-06-08.';
  if (dateRunArrived(target, elapsed)) return 'The clock is already there.';
  const behind = target < elapsed;
  const seconds = (behind ? target : target - elapsed) / (15 * 86400);
  const span = seconds < 1 ? 'under a second' : seconds < 90 ? `about ${Math.round(seconds)} s`
    : `about ${Math.round(seconds / 60)} min`;
  return behind ? `Restarts at 2026-06-09, then plays ${span}.` : `Plays forward ${span} at 15 d/s.`;
}

/** The note beside the sky clock: how far the run has come from its starting
 * sky, or that a lesson clock counts from the lesson start. */
export function clockNote(elapsedSeconds: number, dated: boolean, untilSeconds?: number | null): string {
  const days = elapsedSeconds / 86400;
  if (!dated) return 'since the lesson started';
  const note = `${days >= 0 ? '+' : ''}${days.toFixed(2)} days since 2026-06-09`;
  // During a Today or Date run (A142) the note names where it is heading.
  // No-break spaces and word joiners around its hyphens keep the arrow and
  // destination one unbreakable piece on a narrow phone.
  if (untilSeconds == null || untilSeconds <= elapsedSeconds) return note;
  const destination = sceneDate(untilSeconds).slice(0, untilSeconds % 86400 ? 16 : 10)
    .replace(' ', '\u00a0').replaceAll('-', '\u2060-\u2060');
  return `${note} →\u00a0${destination}`;
}

/* Inspector readouts (SPEC A113). C supplies SI values; these only choose how
 * to print them: digits grouped in threes with narrow no-break spaces (the SI
 * style), AU beside planetary distances, powers of ten as superscripts. A
 * no-break space binds each value to its unit, so a narrow inspector wraps
 * only at the " · " between two readings. */
const nbsp = '\u00a0';
function grouped(value: number, decimals: number): string {
  const [whole, fraction] = value.toFixed(decimals).split('.');
  const digits = whole.replace(/\B(?=(\d{3})+(?!\d))/g, '\u202f');
  return fraction === undefined ? digits : `${digits}.${fraction}`;
}
export function formatDistance(meters: number): string {
  const km = meters / 1000;
  if (km >= 1e6) return `${grouped(km, 0)}${nbsp}km · ${(meters / auMeters).toFixed(4)}${nbsp}AU`;
  return km >= 100 ? `${grouped(km, 1)}${nbsp}km` : `${km.toFixed(3)}${nbsp}km`;
}
export function formatRadius(meters: number): string {
  const km = meters / 1000;
  return km >= 100 ? `${grouped(km, 1)}${nbsp}km` : `${km.toFixed(3)}${nbsp}km`;
}
export function formatSpeed(mps: number): string {
  if (mps >= 1000) return `${(mps / 1000).toFixed(4)}${nbsp}km/s`;
  return mps >= 1 ? `${mps.toFixed(2)}${nbsp}m/s` : `${mps.toFixed(3)}${nbsp}m/s`;
}
const superscript = '⁰¹²³⁴⁵⁶⁷⁸⁹';
export function formatMass(kg: number): string {
  if (!(kg > 0) || !Number.isFinite(kg)) return `${kg}${nbsp}kg`;
  let exponent = Math.floor(Math.log10(kg));
  let mantissa = (kg / 10 ** exponent).toFixed(4);
  if (mantissa.startsWith('10')) { exponent += 1; mantissa = (kg / 10 ** exponent).toFixed(4); }
  const power = String(exponent).replace('-', '⁻').replace(/\d/g, digit => superscript[Number(digit)]);
  return `${mantissa}${nbsp}×${nbsp}10${power}${nbsp}kg`;
}
/** From Earth (A136): the distance, in AU beyond a hundredth of one, and
 * how long light takes to cross it (c = 299 792 458 m/s, exact). */
export function formatFromEarth(meters: number): string {
  const distance = meters >= 0.01 * auMeters ? `${(meters / auMeters).toFixed(4)}${nbsp}AU`
    : `${grouped(meters / 1000, 0)}${nbsp}km`;
  // Round the total before splitting it, so no unit ever reads 60.
  const s = meters / 299792458, wholeS = Math.round(s), wholeMin = Math.round(s / 60);
  const light = s < 59.995 ? `${s.toFixed(2)}${nbsp}s`
    : wholeS < 3600 ? `${Math.floor(wholeS / 60)}${nbsp}min${nbsp}${wholeS % 60}${nbsp}s`
    : `${Math.floor(wholeMin / 60)}${nbsp}h${nbsp}${wholeMin % 60}${nbsp}min`;
  // Like the other readings (A113), it wraps only before the " · ".
  return `${distance} ·${nbsp}light${nbsp}${light}`;
}
export function formatPeriod(seconds: number): string {
  const days = seconds / 86400;
  if (days >= 730.5) return `${grouped(days, 2)}${nbsp}d · ${(days / 365.25).toFixed(2)}${nbsp}yr`;
  return days >= 1 ? `${days.toFixed(3)}${nbsp}d` : `${(seconds / 3600).toFixed(3)}${nbsp}h`;
}

/** Readable trail sample spacing for the Data sheet. */
export function formatSpacing(seconds: number): string {
  // Short spacings (contact lessons step in tenths of a second) keep three
  // significant figures rather than rounding to "0 s".
  if (seconds < 60) return `${Number(seconds.toPrecision(3))}\u00a0s between trail samples`;
  return seconds < 3600 ? `${Math.round(seconds)}\u00a0s between trail samples` : `${(seconds / 3600).toFixed(2)}\u00a0h between trail samples`;
}

/** Compact and spoken labels of C's speed presets (A120). */
export function speedLabels(shortTimescale: boolean): { short: string[]; spoken: string[] } {
  return shortTimescale
    ? { short: ['1 s/s', '5 s/s', '10 s/s', '25 s/s', '50 s/s'],
      spoken: ['1 second / second', '5 seconds / second', '10 seconds / second', '25 seconds / second', '50 seconds / second'] }
    : { short: ['1 h/s', '1 d/s', '5 d/s', '10 d/s', '15 d/s'],
      spoken: ['1 hour / second', '1 day / second', '5 days / second', '10 days / second', '15 days / second'] };
}
