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
  ['patroclus-system', 'Patroclus system'], ['pluto-charon', 'Pluto–Charon binary'], ['dart', 'DART impact']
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
  dart: 'SOLAR_LAB_V1 dart 0.985 verlet 15 none verlet 7.5 none 600 172800'
};

export interface GuidedChallenge {
  id: 'timestep' | 'escape' | 'momentum' | 'phase' | 'scale' | 'resonance' | 'encounter' | 'collision' | 'dart';
  preset: LessonName;
  question: string;
  description: string;
  loadGoal: string;
}

/** Nine guided comparison questions covering numerical integration, conservation,
 * phase budgets, display-scale invariance, resonance, encounters, collisions, and DART. */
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
    description: 'All 32 solar-system bodies start free around their barycenter. Compare linear momentum against the fixed-Sun core preset.',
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
  }
];

export function guidedChallengeById(id: string): GuidedChallenge {
  return guidedChallenges.find(item => item.id === id) ?? guidedChallenges[0];
}
