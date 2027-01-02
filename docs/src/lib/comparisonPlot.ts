export type PlotPoint = { x: number; y: number };

export interface PlotCheckpoint {
  time: number;
  a: PlotPoint;
  b: PlotPoint;
}

export const DEFAULT_PLOT_READOUT = 'Hover or focus chart (←/→, Home/End) to inspect (t, A, B) values.';

export const compact = (value: number): string =>
  Number.isFinite(value) ? value.toExponential(4) : 'Unavailable';

export const formatForceShare = (fraction: number): string =>
  Number.isFinite(fraction) ? `${(100 * fraction).toFixed(3)}%` : 'Unavailable';

export const finitePoint = (point: PlotPoint): boolean =>
  Number.isFinite(point.x) && Number.isFinite(point.y);

export function plotBounds(series: PlotPoint[][], trajectory: boolean): [number, number, number, number] | undefined {
  let xmin = Infinity, xmax = -Infinity, ymin = Infinity, ymax = -Infinity;
  let hasX = false, hasY = false;
  for (let s = 0; s < series.length; s++) {
    const pts = series[s];
    for (let i = 0; i < pts.length; i++) {
      const { x, y } = pts[i];
      if (Number.isFinite(x)) {
        if (x < xmin) xmin = x;
        if (x > xmax) xmax = x;
        hasX = true;
      }
      if (Number.isFinite(y)) {
        if (y < ymin) ymin = y;
        if (y > ymax) ymax = y;
        hasY = true;
      }
    }
  }
  if (!hasX || !hasY) return undefined;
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

const fieldUnitSuffix: Record<string, string> = {
  radius_m: ' m',
  speed_mps: ' m/s',
  phase_error_deg: '°',
  resonant_angle_deg: '°'
};

const formatReadoutTime = (seconds: number): string =>
  Number.isFinite(seconds) ? `${Number.isInteger(seconds) ? seconds : Number(seconds.toPrecision(6))} s` : 'Unavailable';

export const formatScalarValue = (value: number, suffix: string): string =>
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
  const suffix = Object.hasOwn(fieldUnitSuffix, field) ? fieldUnitSuffix[field] : '';
  return `t = ${timeText} · A: ${formatScalarValue(checkpoint.a.y, suffix)} · B: ${formatScalarValue(checkpoint.b.y, suffix)}`;
}
