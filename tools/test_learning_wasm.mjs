import assert from 'node:assert/strict';
import { readdir, readFile } from 'node:fs/promises';
import { execFileSync } from 'node:child_process';
import { resolve } from 'node:path';
import { pathToFileURL } from 'node:url';

const path = resolve(process.argv[2] ?? 'build/web/learning-lab.mjs');
const { default: createLab } = await import(pathToFileURL(path));
const lab = await createLab();
// Before any configuration nothing can advance: 0 tells a JS loop to stop
// instead of spinning on "still running".
assert.equal(lab._lab_advance(8192, 0), 0, 'unconfigured lab_advance must report no work');
const minimumFactor = name => lab.ccall('lab_minimum_velocity_factor', 'number', ['string'], [name]);
assert(Number.isFinite(minimumFactor('circular')) && minimumFactor('circular') > 0, 'known lesson has a minimum factor');
assert(Number.isNaN(minimumFactor('no-such-lesson')), 'unknown lesson has no minimum factor');
// Replay every shipped example so a new lesson descriptor cannot skip parity.
const examples = (await readdir(resolve('examples')))
  .filter(name => name.endsWith('.solar'))
  .map(name => name.slice(0, -'.solar'.length))
  .sort();
assert(examples.length > 0, 'examples/*.solar must not be empty');
async function replayAndVerify(example, budget) {
  const filename = resolve(`examples/${example}.solar`);
  const definition = await readFile(filename, 'utf8');
  assert.equal(lab.ccall('lab_start', 'number', ['string'], [definition]), 1);
  let batches = 0;
  while (!lab._lab_status(1) && !lab._lab_status(2)) {
    lab._lab_advance(budget, 0);
    assert(++batches < 100000, 'bounded fixture must complete');
  }
  assert.equal(lab._lab_status(2), 0);
  const exported = lab.ccall('lab_export_csv', 'string', [], []);
  const native = execFileSync(resolve('build/solar-lab'), ['--compare', filename], { encoding: 'utf8', maxBuffer: 256e6 });
  const csvLines = text => text.trim().split('\n').filter(line => !line.startsWith('#'));
  const actualLines = csvLines(exported);
  const expectedLines = csvLines(native);
  const header = expectedLines[0].split(',');
  const refErrRadiusCol = new Map([
    [header.indexOf('reference_error_m_a'), header.indexOf('radius_m_a')],
    [header.indexOf('reference_error_m_b'), header.indexOf('radius_m_b')],
  ]);
  const actualRows = actualLines.slice(1);
  const expectedRows = expectedLines.slice(1);
  const stride = Math.round(lab._lab_status(6));
  assert(actualRows.length > 0 && expectedRows.length > 0, `${example} must produce at least one checkpoint row`);
  // Native --compare streams every checkpoint; WASM retains bounded compacted history
  // (SOLAR_COMPARISON_MAX_POINTS = 1025) with stride >= 1 plus the final live endpoint.
  const expectedByTime = new Map(expectedRows.map(line => {
    const cols = line.split(',');
    return [cols[0], cols];
  }));
  if (stride === 1) {
    assert.equal(actualRows.length, expectedRows.length,
      `${example} uncompacted checkpoint row count mismatch: native ${expectedRows.length}, WASM ${actualRows.length}`);
  } else {
    const lastIndex = expectedRows.length - 1;
    const retainedCount = Math.floor(lastIndex / stride) + 1 + (lastIndex % stride === 0 ? 0 : 1);
    assert.equal(actualRows.length, retainedCount,
      `${example} compacted row count mismatch (stride=${stride}): expected ${retainedCount}, WASM ${actualRows.length}`);
  }
  assert.equal(actualRows[0].split(',')[0], expectedRows[0].split(',')[0], `${example} first checkpoint time mismatch`);
  assert.equal(actualRows.at(-1).split(',')[0], expectedRows.at(-1).split(',')[0], `${example} final checkpoint time mismatch`);
  for (let rowIndex = 0; rowIndex < actualRows.length; rowIndex++) {
    const actual = actualRows[rowIndex].split(',');
    const expected = stride === 1 ? expectedRows[rowIndex].split(',') : expectedByTime.get(actual[0]);
    assert.ok(expected, `${example} WASM checkpoint at t=${actual[0]} missing from native output`);
    assert.equal(actual.length, expected.length, `${example} row ${rowIndex} column count mismatch`);
    actual.forEach((value, i) => {
      if (expected[i] === '') assert.equal(value, '', `${example} row ${rowIndex} unavailable field ${i}`);
      else {
        // reference_error_m = |r_sim - r_ref| subtracts two ~radius_m vectors where r_ref
        // uses host vs musl libm sin/cos (up to ~1-2 ULP of radius_m, e.g. ~1.5e-5 m at 0.5 AU).
        const radiusCol = refErrRadiusCol.get(i);
        const radiusTerm = radiusCol !== undefined && radiusCol >= 0 ? Math.abs(Number(expected[radiusCol])) * 1e-14 : 0;
        const tol = 1e-7 + Math.abs(Number(expected[i])) * 1e-10 + radiusTerm;
        assert(Math.abs(Number(value) - Number(expected[i])) <= tol,
          `${example} row ${rowIndex} (t=${actual[0]}) field ${i}: native ${expected[i]}, WASM ${value}`);
      }
    });
  }
  return { batches, exported };
}

for (const example of examples) {
  await replayAndVerify(example, 8192);
}
assert.equal(lab.ccall('lab_start', 'number', ['string'], ['SOLAR_LAB_V99 invalid']), 0);

// Verify budgets > 8192 work in lab_advance and match native output.
const largeBudgetExample = 'phobos';
const baselinePhobos = await replayAndVerify(largeBudgetExample, 8192);
const largePhobos = await replayAndVerify(largeBudgetExample, 65536);
assert(largePhobos.batches < baselinePhobos.batches && largePhobos.batches <= 15,
  `expected fewer batches at budget=65536 (got ${largePhobos.batches} vs ${baselinePhobos.batches})`);
assert.equal(largePhobos.exported, baselinePhobos.exported, 'budget=65536 CSV must match budget=8192 CSV exactly');
console.log(`Comparison C/native/WASM replay verified: ${examples.join(', ')} (plus budget=65536 on ${largeBudgetExample}: ${largePhobos.batches} batches vs ${baselinePhobos.batches}).`);
