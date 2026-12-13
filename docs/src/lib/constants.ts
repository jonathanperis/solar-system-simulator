/** Shared physical and experiment constants across the simulator, comparison
 * lab, and small-body atlas. Authoritative values live in src/sim/. */

/** IAU 2012 exact astronomical unit in metres. */
export const auMeters = 149_597_870_700;

/** JD 2461200.5 TDB (2026-06-09 00:00 TDB), starting epoch of scenes and catalog experiments (SPEC A92). */
export const sceneEpochJd = 2461200.5;

/** Maximum small bodies staged into one catalog experiment (mirrors C's bounded experiment limit). */
export const maxExperimentBodies = 16;

/** sessionStorage key passing a staged small-body or comet experiment to the simulator. */
export const experimentStorageKey = 'solar-catalog-experiment';

/** Mirrors SOLAR_EXPERIMENT_TEXT_BYTES in src/sim/experiment.h: C rejects any
 * experiment whose UTF-8 text (excluding the terminator) reaches this size. */
export const experimentTextLimitBytes = 16384;
