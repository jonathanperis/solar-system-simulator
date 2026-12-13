import type { Download } from '@playwright/test';
import { test, expect, assertReadableFontSizes } from './fixtures';
import { resolve } from 'node:path';

const base = '/solar-system-simulator/';
async function downloadText(download: Download): Promise<string> {
  const stream = await download.createReadStream();
  if (!stream) throw new Error('Expected task-owned download stream');
  const chunks: Buffer[] = [];
  for await (const chunk of stream) chunks.push(Buffer.from(chunk));
  return Buffer.concat(chunks).toString('utf8');
}

test('comparison, save/share/import and display units retain reproducible C measurements', async ({ page }) => {
  const errors: string[] = []; page.on('pageerror', error => errors.push(error.message));
  await page.goto(`${base}learn/compare/`);
  await expect(page.locator('[data-lab-status]')).toContainText('Comparison lab ready');
  // Before a run the plot cards collapse to titles (no blank chart boxes).
  await expect(page.locator('[data-plots]')).toHaveAttribute('data-empty', '');
  await expect(page.locator('[data-plot="trajectory"]')).toBeHidden();
  await expect(page.locator('[data-plots-waiting]')).toBeVisible();
  await page.getByRole('button', { name: 'Start comparison', exact: true }).click();
  await expect(page.getByRole('status')).toHaveText('Comparison complete.');
  await expect(page.locator('[data-matched-time]')).toHaveText('86400 s');
  await expect(page.locator('[data-plot="trajectory"]')).toBeVisible();
  await expect(page.locator('[data-plots-waiting]')).toBeHidden();
  // Reset keeps only the t = 0 checkpoint: the cards collapse again.
  await page.getByRole('button', { name: 'Reset comparison', exact: true }).click();
  await expect(page.locator('[data-plots]')).toHaveAttribute('data-empty', '');
  await expect(page.locator('[data-plots-waiting]')).toBeVisible();
  await page.getByRole('button', { name: 'Start comparison', exact: true }).click();
  await expect(page.getByRole('status')).toHaveText('Comparison complete.');
  await expect(page.locator('[data-plot="trajectory"]')).toBeVisible();
  await expect(page.locator('[data-plot="trajectory"] [data-series]')).toHaveCount(2);
  // Hovering and keyboard-stepping on plots move the crosshair and update exact (t, A, B) readouts.
  const energySvg = page.locator('[data-plot="energy_change"]');
  await energySvg.scrollIntoViewIfNeeded();
  await energySvg.hover();
  await expect(energySvg.locator('[data-crosshair]')).toHaveAttribute('visibility', 'visible');
  await expect(page.locator('#plot-readout-energy_change')).toContainText(/t = \d+ s · A: .* · B: /);
  const trajSvg = page.locator('[data-plot="trajectory"]');
  await trajSvg.focus();
  await page.keyboard.press('ArrowLeft');
  await expect(trajSvg.locator('[data-crosshair]')).toHaveAttribute('visibility', 'visible');
  await expect(page.locator('#plot-readout-trajectory')).toContainText(/t = \d+ s · A: \(.*\) m · B: \(.*\) m/);
  // Circular radius and speed plots clamp 1e-11 FP noise rather than amplifying it across the axis.
  for (const field of ['radius_m', 'speed_mps']) {
    const ys = await page.locator(`[data-plot="${field}"] polyline`).first().getAttribute('points');
    const yValues = (ys ?? '').trim().split(/\s+/).map(pair => Number(pair.split(',')[1]));
    expect(yValues.length).toBeGreaterThan(2);
    expect(Math.max(...yValues) - Math.min(...yValues), `${field} noise height`).toBeLessThan(10);
  }
  await expect(page.locator('[data-force-side="0"]')).toContainText('Sun');
  await page.getByText('Save, share, or download', { exact: true }).click();
  const csvBefore = page.waitForEvent('download');
  await page.getByRole('button', { name: 'Export both runs (CSV)' }).click();
  const before = await downloadText(await csvBefore);
  await page.getByLabel('Trajectory display units').selectOption('au');
  await expect(page.locator('[data-trajectory-units]')).toContainText('in AU');
  const csvAfter = page.waitForEvent('download');
  await page.getByRole('button', { name: 'Export both runs (CSV)' }).click();
  expect(await downloadText(await csvAfter)).toBe(before);
  const save = page.waitForEvent('download');
  await page.getByRole('button', { name: 'Save configuration', exact: true }).click();
  const definition = await downloadText(await save);
  expect(definition).toContain('SOLAR_LAB_V1 circular 1 verlet 300 none verlet 150 none 3600 86400');
  await page.getByRole('button', { name: 'Create share link' }).click();
  const link = await page.getByLabel('Shareable experiment URL').inputValue();
  await page.goto(link);
  await expect(page.getByRole('status')).toContainText('Shared configuration loaded');
  await expect(page.getByLabel('Timestep A (seconds)')).toHaveValue('300');
  await expect(page.locator('[data-matched-time]')).toHaveText('—');
  await page.getByText('Save, share, or download', { exact: true }).click();
  await page.getByLabel('Import configuration').setInputFiles(resolve('../examples/collision.solar'));
  await expect(page.getByRole('status')).toContainText('Configuration imported');
  await page.getByRole('button', { name: 'Start comparison', exact: true }).click();
  await expect(page.getByRole('status')).toHaveText('Comparison complete.');
  const present = page.locator('[data-measurements] tr').filter({ has: page.getByRole('cell', { name: 'subject_present', exact: true }) });
  await expect(present.locator('td').nth(2)).toHaveText('0.0000e+0');
  await expect(page.locator('[data-force-side="1"]')).toContainText('Tracked subject merged');
  await page.getByLabel('Import configuration').setInputFiles({ name: 'bad.solar', mimeType: 'text/plain', buffer: Buffer.from('SOLAR_LAB_V99 invalid') });
  await expect(page.getByRole('status')).toContainText('Previous configuration retained');
  await expect(page.getByRole('combobox', { name: 'Preset', exact: true })).toHaveValue('collision');
  await page.getByRole('combobox', { name: 'Preset', exact: true }).selectOption('circular');
  await expect(page.locator('[data-pending-config]')).toBeVisible();
  await expect(page.locator('[data-displayed-definition]')).toContainText('collision');
  // Re-importing the exact same .solar filename works because the file input value resets.
  await page.getByLabel('Import configuration').setInputFiles(resolve('../examples/collision.solar'));
  await expect(page.getByRole('status')).toContainText('Configuration imported');
  await expect(page.getByRole('combobox', { name: 'Preset', exact: true })).toHaveValue('collision');
  expect(errors).toEqual([]);
});

test('Phobos challenge uses analytical measurements rather than visual plausibility', async ({ page }) => {
  await page.goto(`${base}learn/compare/`);
  await expect(page.locator('[data-lab-status]')).toContainText('Comparison lab ready');
  await page.getByLabel('Guided challenges').selectOption('phase');
  await page.getByRole('button', { name: 'Load challenge' }).click();
  await expect(page.locator('[data-challenge-feedback]')).toContainText('100 simulated days');
  await page.getByText('Write a prediction (optional)', { exact: true }).click();
  await page.getByLabel('My prediction').fill('Reducing the timestep should reduce phase error.');
  await page.getByRole('button', { name: 'Start comparison', exact: true }).click();
  await expect(page.getByRole('status')).toHaveText('Comparison complete.', { timeout: 45000 });
  await expect(page.locator('[data-challenge-feedback]')).toContainText('Budget exceeded');
  await page.getByText('Adjust experiment settings', { exact: true }).click();
  await page.getByLabel('Timestep A (seconds)').fill('15');
  await page.getByRole('button', { name: 'Start comparison', exact: true }).click();
  await expect(page.getByRole('status')).toHaveText('Comparison complete.', { timeout: 45000 });
  await expect(page.locator('[data-challenge-feedback]')).toContainText('Budget met');
});

test('3D controls export the same SI snapshot across render scales', async ({ page }) => {
  test.setTimeout(180000);
  await page.goto(`${base}?lesson=circular`);
  await expect(page.locator('[data-runtime-status]')).toHaveText('Running');
  await expect(page.locator('[data-active-scene]')).toContainText('Circular orbit');
  await page.getByRole('button', { name: 'Pause', exact: true }).click();
  await page.getByRole('button', { name: 'Restart', exact: true }).click();
  await expect(page.locator('[data-runtime-elapsed]')).toContainText('(0 s)');
  const openSheet = async (name: string) => page.getByRole('button', { name, exact: true }).click();
  await openSheet('Data');
  await page.getByRole('button', { name: 'Step +15 s', exact: true }).click();
  await expect(page.locator('[data-runtime-elapsed]')).toContainText('(15 s)');
  await page.getByText('Gravity sources at').click();
  await expect(page.locator('[data-runtime-forces]')).toContainText('Sun');
  const first = page.waitForEvent('download'); await page.getByRole('button', { name: 'Download CSV' }).click();
  const before = await downloadText(await first);
  await page.getByRole('button', { name: 'Close data' }).click();
  await openSheet('View');
  await page.getByRole('button', { name: 'Real', exact: true }).click();
  await page.getByRole('button', { name: 'Close view' }).click();
  await openSheet('Data');
  const second = page.waitForEvent('download'); await page.getByRole('button', { name: 'Download CSV' }).click();
  expect(await downloadText(await second)).toBe(before);
  await page.getByRole('button', { name: 'Close data' }).click();

  // The lesson strip validates its own fields and keeps the previous lesson.
  const lesson = page.getByRole('combobox', { name: 'Lesson', exact: true });
  const timestep = page.getByRole('spinbutton', { name: 'Step (s)' });
  await lesson.selectOption({ label: 'Head-on collisions' });
  await timestep.fill('0.5');
  await page.getByRole('button', { name: 'Load', exact: true }).click();
  await expect(timestep).toBeFocused();
  await expect(page.locator('[data-lesson-status]')).toContainText('0.01 to 0.25 seconds');
  await expect(page.locator('[data-active-scene]')).toContainText('Circular orbit');
  await timestep.fill('0.1');
  await page.getByRole('button', { name: 'Load', exact: true }).click();
  await page.getByRole('button', { name: 'Contact: Elastic bounce (restart)', exact: true }).click();
  await page.getByRole('slider', { name: /^Speed/ }).fill('4');
  await page.getByRole('button', { name: 'Resume', exact: true }).click();
  const bodies = page.getByRole('combobox', { name: 'Body', exact: true, includeHidden: true }).locator('option');
  await expect(bodies).toHaveCount(1);
  // Opening Data flushes the cached force table immediately.
  await openSheet('Data');
  await expect(page.locator('[data-runtime-forces]')).toContainText('No other known-mass gravitational sources.');
  await page.getByRole('button', { name: 'Close data' }).click();
  await page.getByRole('button', { name: 'Pause', exact: true }).click();
  await page.getByRole('button', { name: 'Restart', exact: true }).click();
  await expect(bodies).toHaveCount(2);
  await lesson.selectOption({ label: 'Moving-Sun barycentric core' });
  const factor = page.getByRole('spinbutton', { name: 'Speed ×' });
  await factor.fill('1.1');
  await page.getByRole('button', { name: 'Load', exact: true }).click();
  await expect(factor).toBeFocused();
  await expect(page.locator('[data-lesson-status]')).toContainText('multiplier of 1');
  await expect(page.locator('[data-active-scene]')).toContainText('Head-on collisions');
  await factor.fill('1');
  await page.getByRole('button', { name: 'Load', exact: true }).click();
  await expect(page.locator('[data-active-scene]')).toContainText('36 active bodies');
  await expect(timestep).toHaveValue('15');
  await openSheet('Data');
  await page.getByRole('button', { name: 'Step +15 s', exact: true }).click();
  // The barycentric core starts from the dated sky, so its clock is a date.
  await expect(page.locator('[data-runtime-elapsed]')).toHaveText('2026-06-09 00:00 TDB');
  await expect(page.locator('[data-forces-time]')).toHaveText('15 simulated seconds');
  // Leaving the lesson for the main scene hides the strip again.
  await page.getByRole('button', { name: 'Main scene', exact: true }).click();
  await expect(page.locator('[data-lesson-strip]')).toBeHidden();
});

test.describe('missing/invalid asset failure', () => {
  // /__test__/bad-runtime/ serves non-WASM bytes so Emscripten intentionally
  // aborts with a CompileError pageerror while the UI disables all controls.
  test.use({ allowPageErrors: true });

  test('real missing/invalid local assets fail visibly and disable runtime controls', async ({ page }) => {
    for (const [path, status, panel] of [
      ['/__test__/missing-runtime/', '[data-runtime-status]', '[data-runtime-panel]'],
      ['/__test__/bad-runtime/', '[data-runtime-status]', '[data-runtime-panel]'],
      ['/__test__/bad-lab/', '[data-lab-status]', 'fieldset']
    ]) {
      await page.goto(path);
      await expect(page.locator(status)).toContainText(/Runtime error|Comparison runtime unavailable/);
      const fieldsets = await page.locator(panel).all();
      expect(fieldsets.length, `expected fieldsets matching ${panel} on ${path}`).toBeGreaterThan(0);
      for (const fieldset of fieldsets) {
        await expect(fieldset).toHaveAttribute('disabled', '');
        await expect(fieldset.locator('button').first()).toBeDisabled();
      }
    }
  });
});

test('Learn links open telescope views of the simulated sky (SPEC A148)', async ({ page }) => {
  test.setTimeout(90000);
  await page.goto(`${base}learn/`);
  const links = page.locator('.look-ups a');
  await expect(links).toHaveCount(6);
  await expect(links.filter({ hasText: 'Crescent Moon terminator relief' })).toHaveAttribute('href', /body=moon&at=2026-06-19T18:37&from=earth&fov=1/);
  await expect(links.filter({ hasText: "Ganymede's shadow on Jupiter" })).toHaveAttribute('href', /body=jupiter&at=2027-01-07T14:20&from=earth&fov=0\.035/);
  await links.filter({ hasText: 'The waxing gibbous Moon' }).click();
  await expect(page.locator('[data-runtime-elapsed]')).toHaveText('2026-06-25 00:00 TDB', { timeout: 60000 });
  await page.getByRole('button', { name: 'View', exact: true }).click();
  await expect(page.getByRole('switch', { name: 'From Earth' })).toHaveAttribute('aria-checked', 'true');
  await expect(page.locator('[data-runtime-controls]')).toContainText('Selected body: Moon');
});

test('Learn lesson Compare bridges open /learn/compare/?lab= with the matching preset', async ({ page }) => {
  await page.goto(`${base}learn/`);
  const compareLinks = page.locator('.lessons a.lesson-compare');
  await expect(compareLinks).toHaveCount(16);
  await page.locator('.lessons li', { hasText: 'How did DART move an asteroid?' }).getByRole('link', { name: 'Compare: How did DART move an asteroid?', exact: true }).click();
  await expect(page).toHaveURL(/\/learn\/compare\/\?lab=/);
  await expect(page.locator('[data-lab-status]')).toContainText('Shared configuration loaded');
  await expect(page.getByRole('combobox', { name: 'Preset', exact: true })).toHaveValue('dart');
  await page.getByRole('button', { name: 'Start comparison', exact: true }).click();
  await expect(page.getByRole('status')).toHaveText('Comparison complete.');
});

test('comparison lab offers 13 guided challenges and keeps controls plus top plots above the fold at 1440x900', async ({ page }) => {
  await page.setViewportSize({ width: 1440, height: 900 });
  await page.goto(`${base}learn/compare/`);
  await expect(page.locator('[data-lab-status]')).toContainText('Comparison lab ready');
  const challengeOptions = page.locator('select[name="challenge"] option');
  await expect(challengeOptions).toHaveCount(13);

  for (const [id, pattern] of [
    ['collision', /Collisions: A 1.*kinetic loss 1\.0000e\+3 J/],
    ['encounter', /Minimum distance: A .* B .* A\/B discrepancy/],
    ['dart', /Minimum Didymos–Dimorphos distance:.*analytical phase error/]
  ] as const) {
    await page.getByLabel('Guided challenges').selectOption(id);
    await page.getByRole('button', { name: 'Load challenge' }).click();
    await page.getByRole('button', { name: 'Start comparison', exact: true }).click();
    await expect(page.getByRole('status')).toHaveText('Comparison complete.');
    await expect(page.locator('[data-challenge-feedback]')).toContainText(pattern);
  }

  await page.getByLabel('Guided challenges').selectOption('resonance');
  await page.getByRole('button', { name: 'Load challenge' }).click();
  await expect(page.locator('[data-question]')).toHaveText('Does a 3:2 period ratio stay locked?');
  await page.getByLabel('Guided challenges').selectOption('dart');
  await page.getByRole('button', { name: 'Load challenge' }).click();
  await page.getByRole('button', { name: 'Start comparison', exact: true }).click();
  await expect(page.getByRole('status')).toHaveText('Comparison complete.');

  for (const locator of [
    page.getByRole('button', { name: 'Start comparison', exact: true }),
    page.getByRole('button', { name: 'Reset comparison', exact: true }),
    page.locator('[data-plot="trajectory"]'),
    page.locator('[data-plot="energy_change"]')
  ]) {
    const box = (await locator.boundingBox())!;
    expect(box.y).toBeGreaterThanOrEqual(0);
    expect(box.y + box.height).toBeLessThanOrEqual(900);
  }

  await page.setViewportSize({ width: 320, height: 800 });
  expect(await page.evaluate(() => document.documentElement.scrollWidth)).toBeLessThanOrEqual(320);
  await assertReadableFontSizes(page, 'compare 320px');
});

test('two-body lessons open framed on their pair, not 0.2 AU away (SPEC B60)', async ({ page }) => {
  for (const [lesson, body] of [['earth-moon', 'Moon'], ['phobos', 'Phobos']] as const) {
    await page.goto(`${base}?lesson=${lesson}`);
    await expect(page.locator('[data-lesson-strip]')).toBeVisible({ timeout: 30000 });
    await expect(page.locator('[data-runtime-controls]')).toContainText(`Selected body: ${body}`);
    // The camera readout gives its distance in render units (1 AU is 10):
    // the default camera sits about 20 away, a framed pair under 2.
    await expect.poll(async () => Number(((await page.locator('[data-runtime-camera]').textContent()) ?? '').split('·')[1]?.trim().split(' ')[0]))
      .toBeLessThan(2);
  }
});

test('Yoshida-4 runs in comparison lab, Lagrange defaults to co-rotating trails, and Learn launches comets', async ({ page }) => {
  await page.goto(`${base}learn/compare/`);
  await expect(page.locator('[data-lab-status]')).toContainText('Comparison lab ready');
  await page.getByLabel('Guided challenges').selectOption('j2');
  await page.getByRole('button', { name: 'Load challenge' }).click();
  await expect(page.getByLabel('Integrator B')).toHaveValue('yoshida4');
  await page.getByRole('button', { name: 'Start comparison', exact: true }).click();
  await expect(page.getByRole('status')).toHaveText('Comparison complete.');
  await expect(page.locator('[data-displayed-definition]')).toContainText('yoshida4');
  await expect(page.locator('[data-challenge-feedback]')).toContainText('Departure from point-mass Kepler reference');

  await page.goto(`${base}?lesson=lagrange`);
  await expect(page.locator('[data-lesson-strip]')).toBeVisible({ timeout: 30000 });
  await expect(page.locator('[data-active-scene]')).toContainText('L4 Trojan libration');
  await page.getByRole('button', { name: 'View', exact: true }).click();
  const corotating = page.getByRole('button', { name: 'Co-rotating', exact: true });
  await expect(corotating).toHaveAttribute('aria-pressed', 'true');
  await page.getByRole('button', { name: 'Parent', exact: true }).click();
  await expect(page.getByRole('button', { name: 'Parent', exact: true })).toHaveAttribute('aria-pressed', 'true');
  await expect(corotating).toHaveAttribute('aria-pressed', 'false');

  await page.goto(`${base}learn/`);
  await expect(page.locator('.comets')).toContainText('Non-gravitational outgassing caveat');
  await page.locator('.comets tr', { hasText: '1P/Halley' }).getByRole('button', { name: 'Launch in simulator' }).click();
  await expect(page).toHaveURL(new RegExp(`${base}\\?experiment=1$`));
  await expect(page.locator('[data-runtime-status]')).toHaveText('Running', { timeout: 30000 });
  await expect(page.locator('[data-experiment-status]')).toContainText('Prepared: 1 catalog bodies');
  await page.getByRole('button', { name: 'Start prepared experiment', exact: true }).click();
  await expect(page.locator('[data-experiment-status]')).toContainText('Catalog experiment started with 10 active bodies');
  await expect(page.locator('[data-active-scene]')).toContainText('10 active bodies · Catalog epoch JD 2461200.5 TDB');
  await expect(page.getByRole('combobox', { name: 'Body', exact: true, includeHidden: true }).locator('option', { hasText: '1P/Halley' })).toHaveCount(1);

  // Launch all 6 comets stages all six visitors.
  await page.goto(`${base}learn/`);
  await page.getByRole('button', { name: 'Launch all 6', exact: true }).click();
  await expect(page).toHaveURL(new RegExp(`${base}\\?experiment=1$`));
  await expect(page.locator('[data-experiment-status]')).toContainText('Prepared: 6 catalog bodies');
});

test('remaining 3D lessons, compare challenges, and Pause/Resume/Next-checkpoint controls work', async ({ page }) => {
  test.setTimeout(120000);
  // Smoke remaining 3D lessons via the lesson strip selector.
  await page.goto(`${base}?lesson=eccentric`);
  await expect(page.locator('[data-active-scene]')).toContainText('Eccentric orbit', { timeout: 30000 });
  const lessonSelect = page.getByRole('combobox', { name: 'Lesson', exact: true });
  for (const label of ['Escape threshold', 'Inclined orbit', '3:2 resonance experiment', 'Close Earth encounter', 'J2 nodal precession', 'Hohmann transfer', 'Mercury GR precession']) {
    await lessonSelect.selectOption({ label });
    await page.getByRole('button', { name: 'Load', exact: true }).click();
    await expect(page.locator('[data-active-scene]')).toContainText(label);
  }

  // Remaining guided challenges + Pause/Resume/Next checkpoint controls in /learn/compare/.
  await page.goto(`${base}learn/compare/`);
  await expect(page.locator('[data-lab-status]')).toContainText('Comparison lab ready');
  for (const [id, expected] of [
    ['escape', /Specific energy A:/],
    ['momentum', /Linear momentum magnitude A:/],
    ['scale', /export CSV/i],
    ['transfer', /Probe heliocentric radius:/],
    ['gr', /Departure from Newtonian Kepler reference:/],
    ['lagrange', /Trojan distance from Sun:/]
  ] as const) {
    await page.getByLabel('Guided challenges').selectOption(id);
    await page.getByRole('button', { name: 'Load challenge' }).click();
    await page.getByRole('button', { name: 'Start comparison', exact: true }).click();
    await expect(page.getByRole('status')).toHaveText('Comparison complete.', { timeout: 45000 });
    await expect(page.locator('[data-challenge-feedback]')).toContainText(expected);
  }

  // Reset, step one checkpoint with Next checkpoint, then Resume to completion.
  await page.getByLabel('Guided challenges').selectOption('timestep');
  await page.getByRole('button', { name: 'Load challenge' }).click();
  await page.getByRole('button', { name: 'Start comparison', exact: true }).click();
  await expect(page.getByRole('status')).toHaveText('Comparison complete.');
  await page.getByRole('button', { name: 'Reset comparison', exact: true }).click();
  await expect(page.locator('[data-matched-time]')).toHaveText('0 s');
  await page.getByRole('button', { name: 'Next checkpoint', exact: true }).click();
  await expect(page.getByRole('status')).toHaveText('Paused at the next matched checkpoint.');
  await expect(page.locator('[data-matched-time]')).toHaveText('3600 s');
  await page.getByRole('button', { name: 'Pause comparison', exact: true }).click();
  await expect(page.getByRole('status')).toContainText('Comparison paused');
  await page.getByRole('button', { name: 'Resume comparison', exact: true }).click();
  await expect(page.getByRole('status')).toHaveText('Comparison complete.');
});
