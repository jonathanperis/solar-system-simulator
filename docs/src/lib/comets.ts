import cometsSnapshot from '../../../data/comets_snapshot.json' with { type: 'json' };
import { errorMessage } from './browser.ts';
import { experimentStorageKey, experimentTextLimitBytes, maxExperimentBodies } from './constants.ts';

export interface CometSnapshotBody {
  spkid: number;
  name: string;
  kind: string;
  orbit_class?: string;
  orbit_id?: string;
  epoch_jd: number;
  q_au: number;
  e: number;
  i_deg: number;
  om_deg: number;
  w_deg: number;
  tp_jd: number;
  ma_deg?: number;
  mass_kg: number | null;
  radius_m: number | null;
  quality: string;
  mass_quality: number;
  radius_quality: number;
  note: string;
}

export interface PreparedCometExperiment {
  text: string;
  snapshot: string;
  count: number;
}

export interface CometLaunchEnvironment {
  storage?: Pick<Storage, 'setItem'>;
  navigate?: (url: string) => void;
}

const maxNameBytes = 96;
const encoder = new TextEncoder();

export const curatedComets: readonly CometSnapshotBody[] = cometsSnapshot.bodies;
export const curatedCometsEpochJd: number = cometsSnapshot.epoch_jd;

/** Format 12-field SOLAR_EXPERIMENT_V1 TSV lines matching src/sim/experiment.c.
 * Missing mass or radius values stay explicit unknowns (0 and quality 2). */
export function cometExperimentText(bodies: readonly CometSnapshotBody[], epoch = curatedCometsEpochJd): string {
  if (!bodies.length || bodies.length > maxExperimentBodies) {
    throw new Error(`Select between 1 and ${maxExperimentBodies} bodies.`);
  }
  if (!Number.isFinite(epoch)) {
    throw new Error('Invalid experiment epoch.');
  }
  const seen = new Set<number>();
  const lines = bodies.map(body => {
    if (!Number.isInteger(body.spkid) || body.spkid < 1_000_000 || body.spkid > 2_147_483_647) {
      throw new Error(`Invalid SPK ID for ${body.name}.`);
    }
    if (seen.has(body.spkid)) {
      throw new Error(`Duplicate visitor identity: ${body.spkid}.`);
    }
    seen.add(body.spkid);

    const cleanName = body.name.replace(/[\u0000-\u001f\u007f]/g, ' ').trim();
    const nameBytes = encoder.encode(cleanName).length;
    if (!cleanName || nameBytes >= maxNameBytes) {
      throw new Error(`Invalid visitor name: ${body.name}.`);
    }

    const elements = [body.q_au, body.e, body.i_deg, body.om_deg, body.w_deg, body.tp_jd];
    if (!elements.every(Number.isFinite) || body.q_au <= 0 || body.q_au > 1000 || body.e < 0 || body.i_deg < 0 || body.i_deg > 180) {
      throw new Error(`Invalid orbital elements for ${cleanName}.`);
    }

    const massKnown = body.mass_kg !== null;
    const radiusKnown = body.radius_m !== null;
    const mass = massKnown ? body.mass_kg! : 0;
    const radius = radiusKnown ? body.radius_m! : 0;
    if (!Number.isFinite(mass) || mass < 0 || mass > 1e23 || (massKnown && mass <= 0)) {
      throw new Error(`Invalid mass for ${cleanName}.`);
    }
    if (!Number.isFinite(radius) || radius < 0 || radius > 2.4e6 || (radiusKnown && radius <= 0)) {
      throw new Error(`Invalid radius for ${cleanName}.`);
    }

    const massQuality = massKnown ? body.mass_quality : 2;
    const radiusQuality = radiusKnown ? body.radius_quality : 2;
    if (![0, 1, 3].includes(massKnown ? massQuality : 0) || ![0, 1, 3].includes(radiusKnown ? radiusQuality : 0)) {
      throw new Error(`Invalid physical quality code for ${cleanName}.`);
    }

    return [
      body.spkid,
      cleanName,
      body.q_au,
      body.e,
      body.i_deg,
      body.om_deg,
      body.w_deg,
      body.tp_jd,
      mass,
      radius,
      massQuality,
      radiusQuality
    ].join('\t');
  });

  const text = `SOLAR_EXPERIMENT_V1 ${epoch}\n${lines.join('\n')}\n`;
  if (encoder.encode(text).length >= experimentTextLimitBytes) {
    throw new Error('Prepared comet experiment exceeds simulator size limit.');
  }
  return text;
}

export function prepareCometExperiment(
  bodies: readonly CometSnapshotBody[],
  snapshot: string,
  epoch = curatedCometsEpochJd
): PreparedCometExperiment {
  if (!/^[0-9a-f]{1,128}$/i.test(snapshot)) {
    throw new Error('Invalid catalog manifest snapshot hash.');
  }
  return {
    text: cometExperimentText(bodies, epoch),
    snapshot,
    count: bodies.length
  };
}

export function launchCometExperiment(
  bodies: readonly CometSnapshotBody[],
  snapshot: string,
  base: string,
  env: CometLaunchEnvironment = {}
): PreparedCometExperiment {
  const prepared = prepareCometExperiment(bodies, snapshot);
  const storage = env.storage ?? globalThis.sessionStorage;
  const navigate = env.navigate ?? ((url: string) => { globalThis.location.href = url; });
  storage.setItem(experimentStorageKey, JSON.stringify(prepared));
  navigate(`${base}?experiment=1`);
  return prepared;
}

const qualityLabel = (quality: number): string =>
  quality === 0 ? 'measured' : quality === 1 ? 'estimated' : quality === 3 ? 'published' : 'unknown';

export function formatCometProvenance(body: Pick<CometSnapshotBody, 'mass_kg' | 'radius_m' | 'mass_quality' | 'radius_quality'>): string {
  const massText = body.mass_kg !== null
    ? `Mass: ${qualityLabel(body.mass_quality)}`
    : 'Mass: unknown (test particle)';
  const radiusText = body.radius_m !== null
    ? `Radius: ${(body.radius_m / 1000).toFixed(1)} km (${qualityLabel(body.radius_quality)})`
    : 'Radius: unknown (marker only)';
  return `${massText}; ${radiusText}`;
}

export function mountCometLauncher(root: HTMLElement, env: CometLaunchEnvironment = {}): void {
  const base = root.dataset.base ?? '/';
  const snapshot = root.dataset.snapshot ?? '';
  const status = root.querySelector<HTMLElement>('[data-comet-status]');

  const runLaunch = (bodies: readonly CometSnapshotBody[]) => {
    try {
      launchCometExperiment(bodies, snapshot, base, env);
    } catch (error) {
      if (status) status.textContent = errorMessage(error);
    }
  };

  root.querySelectorAll<HTMLButtonElement>('[data-comet-launch]').forEach(button => {
    button.addEventListener('click', () => {
      const spkid = Number(button.dataset.cometLaunch);
      const match = curatedComets.find(body => body.spkid === spkid);
      if (!match) {
        if (status) status.textContent = 'Visitor record unavailable.';
        return;
      }
      runLaunch([match]);
    });
  });

  root.querySelector<HTMLButtonElement>('[data-comet-launch-all]')?.addEventListener('click', () => {
    runLaunch(curatedComets);
  });
}
