// Order matches C's LessonPreset (tools/check_catalog.mjs). The seven "-system"
// entries are family scenes, chosen from the simulator's scene picker; the
// two binaries after them are guided lessons again.
export const lessonOptions = [
  ['core', 'Main scene'], ['circular', 'Circular orbit'], ['eccentric', 'Eccentric orbit'],
  ['escape', 'Escape threshold'], ['earth-moon', 'Barycentric Earth–Moon'], ['inclined', 'Inclined orbit'],
  ['phobos', 'Phobos resolution'], ['barycentric-core', 'Moving-Sun barycentric core'],
  ['resonance', '3:2 resonance experiment'], ['encounter', 'Close Earth encounter'], ['collision', 'Head-on collisions'],
  ['jupiter-system', 'Jupiter system'], ['saturn-system', 'Saturn system'], ['uranus-system', 'Uranus system'],
  ['neptune-system', 'Neptune system'], ['pluto-system', 'Pluto system'], ['didymos-system', 'Didymos system'],
  ['patroclus-system', 'Patroclus system'], ['pluto-charon', 'Pluto–Charon binary'], ['dart', 'DART impact'],
  ['j2-precession', 'J2 nodal precession'], ['lagrange', 'L4 Trojan libration'],
  ['transfer', 'Hohmann transfer'], ['gr-precession', 'Mercury GR precession']
] as const;

export type LessonName = (typeof lessonOptions)[number][0];
/** Astronomy scenes (fixed 15 s Verlet): the main scene and the family scenes. */
export const sceneNames: readonly LessonName[] = ['core', 'jupiter-system', 'saturn-system', 'uranus-system', 'neptune-system',
  'pluto-system', 'didymos-system', 'patroclus-system'];
/** Guided lessons offered in the Learn panel and on the comparison page. */
export const guidedLessons = lessonOptions.filter(([name]) => name === 'core' || !sceneNames.includes(name));

export const comparisonPresets: Record<string, string> = {
  core: 'SOLAR_LAB_V1 core 1 verlet 15 none verlet 15 none 3600 86400',
  circular: 'SOLAR_LAB_V1 circular 1 verlet 300 none verlet 150 none 3600 86400',
  eccentric: 'SOLAR_LAB_V1 eccentric 1 verlet 300 none euler 300 none 3600 864000',
  escape: 'SOLAR_LAB_V1 escape 1 verlet 300 none verlet 150 none 3600 864000',
  'earth-moon': 'SOLAR_LAB_V1 earth-moon 1 verlet 300 none verlet 150 none 3600 864000',
  inclined: 'SOLAR_LAB_V1 inclined 1 verlet 300 none verlet 150 none 3600 864000',
  phobos: 'SOLAR_LAB_V1 phobos 1 verlet 300 none verlet 15 none 21600 8640000',
  'barycentric-core': 'SOLAR_LAB_V1 barycentric-core 1 verlet 15 none verlet 15 none 3600 86400',
  resonance: 'SOLAR_LAB_V1 resonance 1 verlet 300 none verlet 150 none 86400 3153600000',
  encounter: 'SOLAR_LAB_V1 encounter 1 verlet 300 none verlet 15 none 1800 86400',
  collision: 'SOLAR_LAB_V1 collision 1 verlet 0.1 bounce verlet 0.1 merge 1 20',
  'pluto-charon': 'SOLAR_LAB_V1 pluto-charon 1 verlet 300 none verlet 150 none 21600 2764800',
  dart: 'SOLAR_LAB_V1 dart 0.985 verlet 15 none verlet 7.5 none 600 172800',
  'j2-precession': 'SOLAR_LAB_V1 j2-precession 1 verlet 15 none yoshida4 15 none 3600 86400',
  lagrange: 'SOLAR_LAB_V1 lagrange 1 verlet 3600 none yoshida4 3600 none 864000 315360000',
  transfer: 'SOLAR_LAB_V1 transfer 1 verlet 600 none yoshida4 600 none 86400 25920000',
  'gr-precession': 'SOLAR_LAB_V1 gr-precession 1 verlet 300 none yoshida4 300 none 86400 31536000'
};

export interface GuidedChallenge {
  id: 'timestep' | 'escape' | 'momentum' | 'phase' | 'scale' | 'resonance' | 'encounter' | 'collision' | 'dart' | 'j2' | 'lagrange' | 'transfer' | 'gr';
  preset: LessonName;
  question: string;
  description: string;
  loadGoal: string;
}

/** Thirteen guided comparison questions covering numerical integration, conservation,
 * phase budgets, display-scale invariance, resonance, encounters, collisions, DART,
 * oblate precession, L4 libration, Hohmann transfers, and 1PN Schwarzschild precession. */
export const guidedChallenges: readonly GuidedChallenge[] = [
  {
    id: 'timestep',
    preset: 'circular',
    question: 'Does a smaller timestep improve an orbit?',
    description: 'Run A calculates motion every 300 seconds; run B every 150 seconds. Which will stay closer to an ideal circular orbit?',
    loadGoal: 'Settings are ready. Start the comparison, then look at analytical phase error and energy change.'
  },
  {
    id: 'escape',
    preset: 'escape',
    question: 'Can an object escape?',
    description: 'Start on the two-body parabolic threshold (specific energy near 0 J/kg), then test speed factors just below and above 1.',
    loadGoal: 'Goal: run the escape preset at factors 0.99 and 1.01, then explain the specific-energy sign.'
  },
  {
    id: 'momentum',
    preset: 'barycentric-core',
    question: 'What changes when the Sun can move?',
    description: 'All 36 solar-system bodies start free around their barycenter. Compare linear momentum against the fixed-Sun core preset.',
    loadGoal: 'Goal: compare momentum behavior in the moving-Sun and constrained core presets. Explain the external constraint and floating-point scale.'
  },
  {
    id: 'phase',
    preset: 'phobos',
    question: "Find Phobos's timestep budget",
    description: 'Phobos loops Mars every 7.7 hours, so a coarse step drifts in phase even when energy holds steady. Stay under 1° over 100 days.',
    loadGoal: 'Goal: complete 100 simulated days with initial speed factor 1 and maximum sampled phase error below 1°. Reduce run A timestep; keep the initial conditions fixed.'
  },
  {
    id: 'scale',
    preset: 'circular',
    question: 'Does display scale change the physics?',
    description: 'Switching Trajectory display units (meters vs AU) or 3D render scale changes presentation only, never SI integration.',
    loadGoal: 'Goal: pause a completed run, export CSV, change display units, then verify the next CSV is identical.'
  },
  {
    id: 'resonance',
    preset: 'resonance',
    question: 'Does a 3:2 period ratio stay locked?',
    description: 'A test particle starts in a 3:2 period ratio inside Jupiter for 100 years. Inspect the resonant angle for libration versus circulation.',
    loadGoal: 'Goal: run 100 years, read the resonant angle plot, then repeat at initial speed factor 1.05 to break the resonance.'
  },
  {
    id: 'encounter',
    preset: 'encounter',
    question: 'How strongly does timestep change a close flyby?',
    description: 'A probe overtakes Earth at 10 km/s; run A steps every 300 seconds and run B every 15 seconds. Compare closest approach and deflection.',
    loadGoal: 'Goal: compare minimum Earth distance, specific energy, and A/B position discrepancy through perigee.'
  },
  {
    id: 'collision',
    preset: 'collision',
    question: 'What changes between bounce and merge?',
    description: 'Two identical 10 kg spheres meet head on with a 0.1-second step: run A bounces elastically while run B merges inelastically.',
    loadGoal: 'Goal: compare energy change, kinetic loss, linear momentum, and tracked body count after impact.'
  },
  {
    id: 'dart',
    preset: 'dart',
    question: "How much did DART shift Dimorphos's orbit?",
    description: 'Dimorphos starts on its JPL Horizons s547 pre-impact orbit slowed to 0.985× along-track speed (run A 15 s, run B 7.5 s). Compare period and periapsis.',
    loadGoal: 'Goal: run 48 hours at factor 0.985, then re-run at factor 1.0 to see the unperturbed 12.34-hour orbit and closest-approach drop.'
  },
  {
    id: 'j2',
    preset: 'j2-precession',
    question: 'How does Earth’s J2 bulge precess an inclined orbit?',
    description: 'An inclined test satellite circles oblate Earth (J2 = 1082.63 × 10⁻⁶): run A uses Velocity-Verlet (15 s) and run B uses Yoshida-4 (15 s). Compare both against the unperturbed Kepler reference.',
    loadGoal: 'Goal: compare analytical phase error (departure from the point-mass Kepler plane), energy change, and A/B position discrepancy.'
  },
  {
    id: 'lagrange',
    preset: 'lagrange',
    question: 'Does an L4 Trojan stay near Jupiter’s leading Lagrange point?',
    description: 'A massless Trojan starts +5° ahead of L4 in the barycentric Sun–Jupiter pair at dt = 3,600 s over 10 years: run A uses Velocity-Verlet and run B uses 4th-order Yoshida-4.',
    loadGoal: 'Goal: compare Verlet vs Yoshida-4 trajectory stability, orbital radius, energy change, and A/B discrepancy over 10 years.'
  },
  {
    id: 'transfer',
    preset: 'transfer',
    question: 'How sensitive is a Hohmann transfer to departure speed?',
    description: 'A spacecraft departs Earth’s 1 AU orbit toward Mars on a minimum-energy Hohmann ellipse (run A Verlet 600 s, run B Yoshida-4 600 s). Compare arrival at factor 1 against 0.95 or 1.05.',
    loadGoal: 'Goal: run 300 days at factor 1 (probe climbs to ~2.28 × 10¹¹ m, Mars’s orbit), then change factor to 0.95 to see it fall short.'
  },
  {
    id: 'gr',
    preset: 'gr-precession',
    question: 'How much does 1PN relativity precess Mercury?',
    description: 'Mercury includes the 1PN Schwarzschild correction (teaching-lesson model; 42.98″/century). Run A uses Verlet (300 s) and run B uses Yoshida-4 (300 s); compare energy conservation and departure from Newtonian Kepler motion.',
    loadGoal: 'Goal: compare 4th-order Yoshida-4 vs 2nd-order Verlet energy conservation and A/B discrepancy over one Earth year.'
  }
];

export function guidedChallengeById(id: string): GuidedChallenge {
  return guidedChallenges.find(item => item.id === id) ?? guidedChallenges[0];
}
