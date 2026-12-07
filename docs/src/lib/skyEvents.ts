/**
 * Curated 2026–2030 astronomical sky-event bookmarks verified by `solar-lab --events --days 1460`.
 * Instants are TDB in the simulator's fixed-Sun Newtonian + planetary J2 model starting
 * from the 2026-06-09 Horizons sky (SPEC A93: simulated dates drift from ephemerides over time).
 */
export interface SkyEvent {
  id: string;
  label: string;
  body: string;
  at: string;
  fov?: string;
  summary: string;
}

export const skyEvents: readonly SkyEvent[] = [
  {
    id: 'moon-crescent',
    label: '2026-06 · Moon crescent',
    body: 'moon',
    at: '2026-06-19T18:37',
    fov: '1',
    summary: 'Waxing crescent Moon: 28% lit, 63.8° from Sun, disc 31.8′.'
  },
  {
    id: 'moon-quarter',
    label: '2026-06 · Moon quarter',
    body: 'moon',
    at: '2026-06-21T21:40',
    fov: '1',
    summary: 'Waxing quarter Moon: 50% lit, 89.9° from Sun, disc 30.8′.'
  },
  {
    id: 'venus-crescent',
    label: '2026-10 · Venus crescent',
    body: 'venus',
    at: '2026-10-01T01:07',
    fov: '0.03',
    summary: 'Evening Venus crescent: 15% lit, 31.2° from Sun, disc 48.0″.'
  },
  {
    id: 'ganymede-shadow',
    label: '2027-01 · Ganymede shadow',
    body: 'jupiter',
    at: '2027-01-07T14:20',
    fov: '0.035',
    summary: 'Ganymede shadow transit on Jupiter: miss 0.00 R_J, 141.1° from Sun, disc 42.5″.'
  },
  {
    id: 'jupiter-opposition',
    label: '2027-02 · Jupiter opp.',
    body: 'jupiter',
    at: '2027-02-11T00:00',
    fov: '0.15',
    summary: 'Jupiter opposition: 178.9° from Sun, 100% lit, disc 44.2″.'
  },
  {
    id: 'venus-mars-conjunction',
    label: '2027-11 · Venus-Mars 0.3°',
    body: 'venus',
    at: '2027-11-24T21:30',
    fov: '1',
    summary: 'Venus–Mars conjunction: 0.31° separation, 26.9° from Sun.'
  },
  {
    id: 'lunar-eclipse',
    label: '2029-06 · Lunar eclipse',
    body: 'moon',
    at: '2029-06-26T03:07',
    fov: '1',
    summary: 'Total lunar eclipse: umbra miss 0.02 R_Moon, 180.0° from Sun.'
  },
  {
    id: 'saturn-rings-open',
    label: '2029-11 · Saturn rings 22°',
    body: 'saturn',
    at: '2029-11-13T19:30',
    fov: '0.03',
    summary: 'Saturn opposition: 177.5° from Sun, rings tilted 22.0°, disc 19.7″.'
  }
];

export function findSkyEvent(id: string | null | undefined): SkyEvent | undefined {
  return id ? skyEvents.find(event => event.id === id) : undefined;
}

export function skyEventHref(base: string, event: SkyEvent): string {
  const params = new URLSearchParams({ body: event.body, at: event.at, from: 'earth' });
  if (event.fov) params.set('fov', event.fov);
  return `${base}?${params.toString()}`;
}
