import assert from 'node:assert/strict';
import test from 'node:test';
import {
  COMPARISON_CHUNK_TICKS,
  COMPARISON_FRAME_BUDGET_MS,
  COMPARISON_FRAME_MAX_TICKS,
  DEFAULT_PLOT_READOUT,
  advanceComparisonFrame,
  challengeFeedbackText,
  comparisonInputIssue,
  formatForceShare,
  formatPlotReadout,
  nearestPlotIndex,
  plotBounds,
  plotPointToSvg,
  plotSegments,
  sharedRevisionLabel,
  stepPlotIndex
} from '../src/lib/comparison.ts';
import { comparisonPresets, guidedChallengeById, guidedChallenges } from '../src/lib/lessonCatalog.ts';

test('plotting preserves unavailable gaps and periodic angle seams', () => {
  assert.equal(plotSegments([{x:0,y:1},{x:1,y:NaN},{x:2,y:2}], [0,2,0,2]).length, 2);
  assert.equal(plotSegments([{x:0,y:179},{x:1,y:-179}], [0,1,-180,180], true).length, 2);
  assert.deepEqual(plotSegments([], [0,1,0,1]), []);
  assert.equal(plotSegments([{x:0,y:0},{x:1,y:1}], [0,1,0,1])[0], '45.00,175.00 480.00,25.00');
});

test('rejected comparison settings identify the responsible field without unrelated collision advice', () => {
  const values = { scene: 'circular', factor: '1', methodA: 'verlet', dtA: '300', collisionA: 'none',
    methodB: 'verlet', dtB: '150', collisionB: 'none', sample: '3500', duration: '7200' };
  const issue = comparisonInputIssue(values);
  assert.equal(issue.field, 'sample');
  assert.match(issue.message, /both timesteps.*3600 seconds/);
  assert.doesNotMatch(issue.message, /collision/i);
  assert.equal(comparisonInputIssue({ ...values, sample: '3600', duration: '7100' }).field, 'duration');
  assert.equal(comparisonInputIssue({ ...values, sample: '3600' }), undefined);
  // C's lesson minimum explains a too-slow start at the factor field.
  assert.equal(comparisonInputIssue({ ...values, sample: '3600', scene: 'phobos', factor: '0.5' }, 0.73).field, 'factor');
  assert.match(comparisonInputIssue({ ...values, sample: '3600', scene: 'phobos', factor: '0.5' }, 0.73).message, /0\.73.*parent body/);
  assert.equal(comparisonInputIssue({ ...values, sample: '3600', scene: 'phobos', factor: '0.73' }, 0.73), undefined);
  assert.equal(comparisonInputIssue({ ...values, scene: 'collision', dtA: '1' }).field, 'dtA');
  assert.equal(comparisonInputIssue({ ...values, scene: 'core', sample: '3600' }).field, 'dtA');
  assert.equal(comparisonInputIssue({ ...values, scene: 'core', dtA: '15', dtB: '15', methodB: 'yoshida4', sample: '3600' }).field, 'methodB');
  assert.equal(comparisonInputIssue({ ...values, scene: 'lagrange', methodA: 'verlet', methodB: 'yoshida4', dtA: '3600', dtB: '3600', sample: '864000', duration: '315360000' }), undefined);
  // Zero/negative steps, samples, durations, factors, barycentric-core factor, and collision policy mismatches.
  assert.equal(comparisonInputIssue({ ...values, dtA: '0' }).field, 'dtA');
  assert.equal(comparisonInputIssue({ ...values, dtB: '-5' }).field, 'dtB');
  assert.equal(comparisonInputIssue({ ...values, sample: '0' }).field, 'sample');
  assert.equal(comparisonInputIssue({ ...values, sample: '3600', duration: '0' }).field, 'duration');
  assert.equal(comparisonInputIssue({ ...values, sample: '3600', factor: '0' }).field, 'factor');
  assert.equal(comparisonInputIssue({ ...values, scene: 'barycentric-core', factor: '1.1', sample: '3600' }).field, 'factor');
  assert.equal(comparisonInputIssue({ ...values, scene: 'collision', dtA: '0.1', dtB: '0.1', collisionA: 'none', collisionB: 'merge', sample: '1', duration: '10' }).field, 'collisionA');
  assert.equal(comparisonInputIssue({ ...values, sample: '3600', collisionB: 'bounce' }).field, 'collisionB');
});

test('shared-link revisions are shown only when they look like a commit hash', () => {
  assert.equal(sharedRevisionLabel(null), 'not recorded');
  assert.equal(sharedRevisionLabel('4cdffdc'), '4cdffdc');
  assert.equal(sharedRevisionLabel('ad43708e9f1c2b3a4d5e6f708192a3b4c5d6e7f8'), 'ad43708e9f1c2b3a4d5e6f708192a3b4c5d6e7f8');
  assert.equal(sharedRevisionLabel('ad43708-dirty'), 'ad43708-dirty');
  for (const value of ['', 'abc', 'Click here to claim', 'ad43708; rm -rf', 'AD43708', 'g'.repeat(7), 'a'.repeat(41)])
    assert.equal(sharedRevisionLabel(value), 'unrecognized revision', value);
});

test('plotBounds clamps floating-point noise on flat curves without distorting real trajectories', () => {
  const r0 = 1.495978707e11;
  const flatNoisy = [
    [{ x: 0, y: r0 }, { x: 3600, y: r0 + 1.5 }, { x: 7200, y: r0 - 1.5 }],
    [{ x: 0, y: r0 }, { x: 3600, y: r0 + 0.5 }, { x: 7200, y: r0 - 0.5 }]
  ];
  const bounds = plotBounds(flatNoisy, false);
  assert.ok(bounds);
  const [xmin, xmax, ymin, ymax] = bounds;
  assert.equal(xmin, 0);
  assert.equal(xmax, 7200);
  assert.ok(Math.abs((ymax - ymin) - 1e-9 * r0) < 1e-3);
  assert.ok(Math.abs((ymin + ymax) / 2 - r0) < 1);
  // Points stay centered near y = 100 CSS units instead of filling 25..175.
  const segments = plotSegments(flatNoisy[0], bounds);
  const ys = segments[0].split(' ').map(pair => Number(pair.split(',')[1]));
  assert.ok(ys.every(y => Math.abs(y - 100) < 3), `noisy curve points should stay flat near 100: ${ys}`);

  // Exact zero and extreme-magnitude flat lines also get non-zero symmetric padding.
  const zeroBounds = plotBounds([[{ x: 0, y: 0 }, { x: 1, y: 0 }]], false);
  assert.deepEqual(zeroBounds, [0, 1, -5e-10, 5e-10]);
  const huge = -5.3e33;
  const hugeBounds = plotBounds([[{ x: 0, y: huge }, { x: 1, y: huge }]], false);
  assert.ok(hugeBounds && hugeBounds[3] > hugeBounds[2]);

  // Real physical variation (> 1e-9 relative) keeps exact bounds, and trajectory keeps equal aspect.
  assert.deepEqual(plotBounds([[{ x: 0, y: 1.4e11 }, { x: 1, y: 1.6e11 }]], false), [0, 1, 1.4e11, 1.6e11]);
  const traj = plotBounds([[{ x: -1, y: -1 }, { x: 1, y: 1 }]], true);
  assert.ok(traj);
  assert.ok(Math.abs((traj[1] - traj[0]) / (traj[3] - traj[2]) - 435 / 150) < 1e-9);
});

test('guidedChallenges exposes all 13 presets with valid comparison descriptors and feedback', () => {
  assert.equal(guidedChallenges.length, 13);
  assert.deepEqual(
    guidedChallenges.map(item => item.id),
    ['timestep', 'escape', 'momentum', 'phase', 'scale', 'resonance', 'encounter', 'collision', 'dart', 'j2', 'lagrange', 'transfer', 'gr']
  );
  for (const challenge of guidedChallenges) {
    assert.ok(comparisonPresets[challenge.preset], `missing preset for ${challenge.id}`);
    assert.ok(challenge.question.length > 5);
    assert.ok(challenge.description.length > 10);
    assert.ok(challenge.loadGoal.length > 10);
    assert.equal(guidedChallengeById(challenge.id), challenge);
  }
  assert.equal(guidedChallengeById('unknown-id').id, 'timestep');
  for (const preset of ['j2-precession', 'lagrange', 'transfer', 'gr-precession']) {
    assert.match(comparisonPresets[preset], /\byoshida4\b/);
  }

  const emptySide = { phase_error_deg: 0.002, specific_energy_jpkg: -0.015, linear_momentum_kg_mps: 1e20,
    resonant_angle_deg: -144.78, minimum_distance_m: 1158.3, collision_count: 1, kinetic_loss_j: 0,
    body_count: 2, contact_sphere_crossed: 0 };
  assert.match(challengeFeedbackText({
    challengeId: 'resonance', activeDefinition: comparisonPresets.resonance, time: 3153600000, difference: 52.4,
    values: [emptySide, { ...emptySide, resonant_angle_deg: -144.79 }], maxPhaseError: [NaN, NaN]
  }), /Resonant angle:.*-144\.78.*librate|librates/i);
  assert.match(challengeFeedbackText({
    challengeId: 'encounter', activeDefinition: comparisonPresets.encounter, time: 86400, difference: 66591.7,
    values: [{ ...emptySide, minimum_distance_m: 2.2163e7 }, { ...emptySide, minimum_distance_m: 2.2102e7 }], maxPhaseError: [NaN, NaN]
  }), /Minimum distance:.*A\/B discrepancy/);
  assert.match(challengeFeedbackText({
    challengeId: 'collision', activeDefinition: comparisonPresets.collision, time: 20, difference: NaN,
    values: [emptySide, { ...emptySide, kinetic_loss_j: 1000, body_count: 1 }], maxPhaseError: [NaN, NaN]
  }), /Collisions: A 1.*B 1.*kinetic loss 1\.0000e\+3 J/);
  assert.match(challengeFeedbackText({
    challengeId: 'dart', activeDefinition: comparisonPresets.dart, time: 172800, difference: 0.035,
    values: [emptySide, { ...emptySide, phase_error_deg: 0.0005 }], maxPhaseError: [0.002, 0.0005]
  }), /Minimum Didymos–Dimorphos distance:.*analytical phase error/);
  assert.match(challengeFeedbackText({
    challengeId: 'phase', activeDefinition: comparisonPresets.phobos, time: 8640000, difference: 1,
    values: [{ ...emptySide, contact_sphere_crossed: 1 }, emptySide], maxPhaseError: [NaN, 0.4]
  }), /Budget not demonstrated.*crossed the contact sphere/);
  assert.match(challengeFeedbackText({
    challengeId: 'j2', activeDefinition: comparisonPresets['j2-precession'], time: 86400, difference: 12.5,
    values: [{ ...emptySide, energy_change: 1e-10 }, { ...emptySide, phase_error_deg: 0.25, energy_change: 1e-13 }], maxPhaseError: [0.25, 0.25]
  }), /Departure from point-mass Kepler reference:.*energy change/);
  assert.match(challengeFeedbackText({
    challengeId: 'lagrange', activeDefinition: comparisonPresets.lagrange, time: 315360000, difference: 500,
    values: [{ ...emptySide, radius_m: 7.78e11, energy_change: 1e-9 }, { ...emptySide, radius_m: 7.79e11, energy_change: 1e-13 }], maxPhaseError: [NaN, NaN]
  }), /Trojan distance from Sun:.*A\/B discrepancy/);
  assert.match(challengeFeedbackText({
    challengeId: 'transfer', activeDefinition: comparisonPresets.transfer, time: 25920000, difference: 15,
    values: [{ ...emptySide, radius_m: 2.279e11, speed_mps: 24100 }, { ...emptySide, radius_m: 2.279e11, speed_mps: 24100 }], maxPhaseError: [NaN, NaN]
  }), /Probe heliocentric radius:.*Compare factor 1\.0 against 0\.95/);
  assert.match(challengeFeedbackText({
    challengeId: 'gr', activeDefinition: comparisonPresets['gr-precession'], time: 31536000, difference: 2,
    values: [{ ...emptySide, energy_change: 1e-9 }, { ...emptySide, phase_error_deg: 1.2e-4, energy_change: 1e-14 }], maxPhaseError: [1.2e-4, 1.2e-4]
  }), /Departure from Newtonian Kepler reference:.*energy change/);

  // Remaining challenge handlers, scene-mismatch fallbacks, Phobos branches, non-finite collision counts, and Object.hasOwn safety.
  assert.match(challengeFeedbackText({
    challengeId: 'timestep', activeDefinition: comparisonPresets.circular, time: 86400, difference: 1,
    values: [emptySide, emptySide], maxPhaseError: [0.002, 0.001]
  }), /Analytical phase error: A 2\.0000e-3°/);
  assert.match(challengeFeedbackText({
    challengeId: 'timestep', activeDefinition: comparisonPresets.escape, time: 86400, difference: 1,
    values: [emptySide, emptySide], maxPhaseError: [NaN, NaN]
  }), /Load the circular-orbit question/);
  assert.match(challengeFeedbackText({
    challengeId: 'escape', activeDefinition: comparisonPresets.escape, time: 86400, difference: 1,
    values: [emptySide, emptySide], maxPhaseError: [NaN, NaN]
  }), /Specific energy A:/);
  assert.match(challengeFeedbackText({
    challengeId: 'escape', activeDefinition: comparisonPresets.circular, time: 86400, difference: 1,
    values: [emptySide, emptySide], maxPhaseError: [NaN, NaN]
  }), /Load the escape challenge/);
  assert.match(challengeFeedbackText({
    challengeId: 'momentum', activeDefinition: comparisonPresets['barycentric-core'], time: 86400, difference: 1,
    values: [emptySide, emptySide], maxPhaseError: [NaN, NaN]
  }), /Linear momentum magnitude A:/);
  assert.match(challengeFeedbackText({
    challengeId: 'momentum', activeDefinition: comparisonPresets.circular, time: 86400, difference: 1,
    values: [emptySide, emptySide], maxPhaseError: [NaN, NaN]
  }), /Load the moving-Sun challenge/);
  assert.match(challengeFeedbackText({
    challengeId: 'scale', activeDefinition: comparisonPresets.circular, time: 86400, difference: 1,
    values: [emptySide, emptySide], maxPhaseError: [NaN, NaN]
  }), /export CSV/i);
  assert.match(challengeFeedbackText({
    challengeId: 'phase', activeDefinition: comparisonPresets.phobos, time: 8640000, difference: 1,
    values: [emptySide, emptySide], maxPhaseError: [0.25, 0.05]
  }), /Budget met: below 1°/);
  assert.match(challengeFeedbackText({
    challengeId: 'phase', activeDefinition: comparisonPresets.phobos, time: 8640000, difference: 1,
    values: [emptySide, emptySide], maxPhaseError: [1.5, 0.05]
  }), /Budget exceeded/);
  assert.match(challengeFeedbackText({
    challengeId: 'phase', activeDefinition: comparisonPresets.phobos, time: 86400, difference: 1,
    values: [emptySide, emptySide], maxPhaseError: [0.1, 0.05]
  }), /Complete 100 simulated days/);
  assert.match(challengeFeedbackText({
    challengeId: 'collision', activeDefinition: comparisonPresets.collision, time: 20, difference: NaN,
    values: [{ ...emptySide, collision_count: NaN, body_count: NaN }, { ...emptySide, body_count: Infinity }], maxPhaseError: [NaN, NaN]
  }), /Collisions: A Unavailable \(.*bodies Unavailable\).*bodies Unavailable/);
  // Prototype keys must not crash handler dispatch.
  assert.match(challengeFeedbackText({
    challengeId: 'toString', activeDefinition: comparisonPresets.circular, time: 86400, difference: 0,
    values: [emptySide, emptySide], maxPhaseError: [NaN, NaN]
  }), /export CSV/i);
});

test('plot crosshair helpers find nearest checkpoints, step cleanly, and format readouts', () => {
  const checkpoints = [
    { time: 0, a: { x: 0, y: 10 }, b: { x: 0, y: 12 } },
    { time: 3600, a: { x: 3600, y: 20 }, b: { x: 3600, y: 24 } },
    { time: 7200, a: { x: 7200, y: NaN }, b: { x: 7200, y: NaN } },
    { time: 10800, a: { x: 10800, y: 30 }, b: { x: 10800, y: 36 } }
  ];
  const bounds = plotBounds([checkpoints.map(c => c.a), checkpoints.map(c => c.b)], false);
  assert.ok(bounds);
  const midSvg = plotPointToSvg(checkpoints[1].a, bounds);
  assert.equal(nearestPlotIndex(checkpoints, bounds, midSvg.x + 1, 100, false), 1);
  assert.equal(stepPlotIndex(checkpoints, 1, 1), 3);
  assert.equal(stepPlotIndex(checkpoints, 3, -1), 1);
  assert.equal(stepPlotIndex(checkpoints, 1, -Infinity), 0);
  assert.equal(stepPlotIndex(checkpoints, 0, Infinity), 3);

  const trajPoints = [
    { time: 0, a: { x: 100, y: 0 }, b: { x: 100, y: 0 } },
    { time: 10, a: { x: 0, y: 100 }, b: { x: 0, y: 90 } }
  ];
  const trajBounds = plotBounds([trajPoints.map(c => c.a), trajPoints.map(c => c.b)], true);
  assert.ok(trajBounds);
  const topSvg = plotPointToSvg(trajPoints[1].a, trajBounds);
  assert.equal(nearestPlotIndex(trajPoints, trajBounds, topSvg.x, topSvg.y, true), 1);

  assert.equal(formatPlotReadout('radius_m', checkpoints[1]), 't = 3600 s · A: 2.0000e+1 m · B: 2.4000e+1 m');
  assert.equal(formatPlotReadout('energy_change', checkpoints[2]), 't = 7200 s · A: Unavailable · B: Unavailable');
  assert.equal(formatPlotReadout('difference', { time: 3600, a: { x: 3600, y: 42 }, b: { x: 3600, y: NaN } }),
    't = 3600 s · A–B: 4.2000e+1 m');
  assert.equal(formatPlotReadout('trajectory', trajPoints[1], 'au'),
    't = 10 s · A: (0.0000e+0, 1.0000e+2) AU · B: (0.0000e+0, 9.0000e+1) AU');
  assert.match(DEFAULT_PLOT_READOUT, /←\/→/);
  assert.equal(formatForceShare(0.5), '50.000%');
  assert.equal(formatForceShare(NaN), 'Unavailable');
  assert.equal(formatForceShare(Infinity), 'Unavailable');
});

test('advanceComparisonFrame time-slices multiple chunks within one RAF tick and obeys terminal/checkpoint exits', () => {
  // 1. Multi-chunk stepping within a ~10 ms frame budget.
  let t = 0;
  const seenBudgets = [];
  const multi = advanceComparisonFrame(
    (budget, oneCheckpoint) => {
      seenBudgets.push([budget, oneCheckpoint]);
      t += 2;
      return 1;
    },
    () => 0,
    false,
    0,
    () => t,
    COMPARISON_CHUNK_TICKS,
    COMPARISON_FRAME_BUDGET_MS,
    COMPARISON_FRAME_MAX_TICKS
  );
  assert.equal(multi.state, 1);
  assert.equal(multi.chunks, 5);
  assert.equal(multi.ticksUsed, 5 * COMPARISON_CHUNK_TICKS);
  assert.equal(multi.reachedCheckpoint, false);
  assert.ok(seenBudgets.every(([b, c]) => b === COMPARISON_CHUNK_TICKS && c === 0));

  // 2. Stops immediately on terminal/error/unconfigured states (2, 0, -1).
  for (const terminal of [2, 0, -1]) {
    let calls = 0;
    const stopEarly = advanceComparisonFrame(
      () => (++calls === 2 ? terminal : 1),
      () => 0,
      false,
      0,
      () => 0,
      4096,
      10,
      524288
    );
    assert.equal(stopEarly.state, terminal);
    assert.equal(stopEarly.chunks, 2);
    assert.equal(stopEarly.ticksUsed, 8192);
  }

  // 3. Respects per-frame tick cap even if clock does not advance.
  const capped = advanceComparisonFrame(
    () => 1,
    () => 0,
    false,
    0,
    () => 0,
    4096,
    10,
    10000
  );
  assert.equal(capped.state, 1);
  assert.equal(capped.ticksUsed, 10000);
  assert.equal(capped.chunks, 3);

  // 4. Single-checkpoint stepping passes oneCheckpoint=1 and stops as soon as sample_index advances.
  let sample = 3;
  let stepCalls = 0;
  const stepped = advanceComparisonFrame(
    (budget, oneCheckpoint) => {
      stepCalls++;
      assert.equal(oneCheckpoint, 1);
      if (stepCalls === 2) sample = 4;
      return 1;
    },
    () => sample,
    true,
    3,
    () => 0,
    4096,
    10,
    524288
  );
  assert.equal(stepped.state, 1);
  assert.equal(stepped.chunks, 2);
  assert.equal(stepped.reachedCheckpoint, true);

  // If frame budget expires before the checkpoint finishes, yield cleanly for next RAF.
  let slowTime = 0;
  const yielded = advanceComparisonFrame(
    () => {
      slowTime += 12;
      return 1;
    },
    () => 3,
    true,
    3,
    () => slowTime,
    4096,
    10,
    524288
  );
  assert.equal(yielded.state, 1);
  assert.equal(yielded.chunks, 1);
  assert.equal(yielded.reachedCheckpoint, false);
});

test('plotBounds handles large series and non-finite values without stack overflow', () => {
  const n = 100_000;
  const series = new Array(n);
  for (let i = 0; i < n; i++) {
    series[i] = i % 1000 === 0 ? { x: Number.NaN, y: Number.POSITIVE_INFINITY } : { x: i, y: i * 2 - 50 };
  }
  const bounds = plotBounds([series], false);
  assert.ok(bounds);
  assert.equal(bounds[0], 1);
  assert.equal(bounds[1], n - 1);
  assert.equal(bounds[2], -48);
  assert.equal(bounds[3], (n - 1) * 2 - 50);
  assert.equal(plotBounds([[{ x: Number.NaN, y: Number.NaN }]], false), undefined);
});
