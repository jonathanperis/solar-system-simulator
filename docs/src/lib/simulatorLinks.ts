import { implementedBodies } from './bodies.ts';
import { experimentTextLimitBytes, maxExperimentBodies } from './constants.ts';
import { lessonOptions, sceneNames, type LessonName } from './lessonCatalog.ts';
import { sceneDate, sceneSecondsAtDate } from './simulatorFormat.ts';

export const lessonNames = lessonOptions.map(([, label]) => label);

/** Preset indices of the astronomy scenes (main and family), as C numbers them. */
export const sceneIndices = lessonOptions.flatMap(([name], index) => sceneNames.includes(name) ? [index] : []);

/** Preset index C uses for a body's home scene (0 = main scene). */
export const sceneIndexOf = (scene: string): number => lessonOptions.findIndex(([name]) => name === scene);
export const collisionLesson = lessonOptions.findIndex(([name]) => name === 'collision');
export const barycentricLesson = lessonOptions.findIndex(([name]) => name === 'barycentric-core');

/** A linked instant (A141): `?at=YYYY-MM-DD` or `?at=YYYY-MM-DDTHH:MM`, in
 * TDB like the clock; NaN when malformed or outside the runnable range. */
export function sceneSecondsAtLink(value: string | null): number {
  const match = /^(\d{4}-\d{2}-\d{2})(?:T(\d{2}:\d{2}))?$/.exec(value ?? '');
  return match ? sceneSecondsAtDate(match[1], match[2] ?? '00:00') : NaN;
}

/** A linked view from Earth (A147): `?from=earth&fov=DEG` as the field in
 * whole arcseconds for C's sky command, clamped to the telescope's 72 arcsec
 * to 70 degrees; 40 degrees without a usable `fov`; NaN unless from=earth. */
export function skyFieldAtLink(from: string | null, fov: string | null): number {
  if (from !== 'earth') return NaN;
  const degrees = fov === null || fov.trim() === '' ? NaN : Number(fov);
  const field = Number.isFinite(degrees) && degrees > 0 ? Math.min(70, Math.max(0.02, degrees)) : 40;
  return Math.round(field * 3600);
}

/** The `fov` value for a field of view in degrees: three significant figures. */
export function linkForSkyField(degrees: number): string {
  return String(Number(degrees.toPrecision(3)));
}

/** The `at` value for a scene time, to the minute (A141). */
export function linkForSceneSeconds(seconds: number): string {
  return sceneDate(seconds).slice(0, 16).replace(' ', 'T');
}

export { experimentTextLimitBytes };

export interface PreparedExperiment { text: string; snapshot: string; count: number }

/** Validate a prepared catalog experiment read from sessionStorage before any
 * of it reaches C. Session storage is writable by any script on this origin,
 * so its content is untrusted: the shape is checked here and the text
 * is bounded by the C parser limit. ccall('string') copies the argument onto
 * the 256 KiB WebAssembly stack, so an unbounded value could exhaust it before
 * C can reject it. C still performs the authoritative parse. */
export function parsePreparedExperiment(stored: string | null): PreparedExperiment {
  if (!stored) throw new Error('No prepared experiment. Choose bodies in the small-body atlas first.');
  let value: unknown;
  try { value = JSON.parse(stored); } catch { throw new Error('The prepared experiment could not be read. Prepare it again in the atlas.'); }
  const prepared = value as Partial<PreparedExperiment> | null;
  if (!prepared || typeof prepared.text !== 'string' || typeof prepared.snapshot !== 'string' || !/^[0-9a-f]{1,128}$/i.test(prepared.snapshot)
    || !Number.isInteger(prepared.count) || prepared.count! < 1 || prepared.count! > maxExperimentBodies || !prepared.text.startsWith('SOLAR_EXPERIMENT_V1 '))
    throw new Error('Invalid prepared experiment. Return to the atlas.');
  if (new TextEncoder().encode(prepared.text).length >= experimentTextLimitBytes)
    throw new Error(`Prepared experiment is too large (limit ${experimentTextLimitBytes.toLocaleString('en-US')} bytes). Prepare it again in the atlas.`);
  return { text: prepared.text, snapshot: prepared.snapshot, count: prepared.count! };
}

/** A body requested by `?body=slug`, with the preset index of its home scene. */
export interface RequestedBody { name: string; scene: number }

/** A guided lesson requested by `?lesson=name` (Learn page links). */
export interface RequestedLesson { index: number; dt: number }

export interface StartupPlan {
  requestedBody?: RequestedBody;
  requestedLesson?: RequestedLesson;
  requestedScene?: number;
}

/** Preset index for a valid `?scene=` slug (`core` or `*-system`), or undefined. */
export function parseSceneLink(value: string | null): number | undefined {
  if (!value || !sceneNames.includes(value as LessonName)) return undefined;
  const index = sceneIndexOf(value);
  return index >= 0 ? index : undefined;
}

/** Resolve URL query parameters (`?scene=`, `?body=`, `?lesson=`) for startup. */
export function resolveStartupPlan(search: string): StartupPlan {
  const params = new URLSearchParams(search);
  const requestedScene = parseSceneLink(params.get('scene'));
  const body = implementedBodies.find(item => item.slug === params.get('body'));
  const requestedBody = body && { name: body.name, scene: sceneIndexOf(body.scene) };
  const lessonName = params.get('lesson');
  const lessonIndex = lessonOptions.findIndex(([lesson]) => lesson === lessonName);
  const requestedLesson = lessonIndex > 0 && !sceneIndices.includes(lessonIndex)
    ? { index: lessonIndex, dt: lessonName === 'collision' ? 0.1 : 15 }
    : undefined;
  return { requestedBody, requestedLesson, requestedScene };
}

/** Build a shareable Date link preserving non-core `?scene=` and telescope view when active. */
export function buildDateCopyUrl(
  currentHref: string,
  seconds: number,
  activeScene: string | undefined,
  sky?: { checked: boolean; fov?: string; body?: string }
): string {
  const url = new URL(currentHref);
  if (sky?.body) url.searchParams.set('body', sky.body);
  url.searchParams.set('at', linkForSceneSeconds(seconds));
  if (activeScene && activeScene !== 'core' && sceneNames.includes(activeScene as LessonName)) {
    url.searchParams.set('scene', activeScene);
  } else {
    url.searchParams.delete('scene');
  }
  if (sky?.checked && sky.fov) {
    url.searchParams.set('from', 'earth');
    url.searchParams.set('fov', linkForSkyField(Number(sky.fov)));
  } else {
    url.searchParams.delete('from');
    url.searchParams.delete('fov');
  }
  return url.href;
}
