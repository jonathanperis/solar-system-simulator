import { test, expect, assertReadableFontSizes } from './fixtures';
import type { Page } from '@playwright/test';

const base = '/solar-system-simulator/';

const rectsOverlap = (a: { x: number; y: number; width: number; height: number }, b: typeof a) =>
  Math.min(a.x + a.width, b.x + b.width) - Math.max(a.x, b.x) > 1 && Math.min(a.y + a.height, b.y + b.height) - Math.max(a.y, b.y) > 1;

async function expectConsentClearOf(page: Page, selectors: string[], context: string) {
  const overlap = await page.evaluate((sels) => {
    const banner = document.getElementById('analytics-consent');
    if (!banner || !banner.checkVisibility()) return null;
    const b = banner.getBoundingClientRect();
    if (b.width <= 0 || b.height <= 0) return null;
    for (const selector of sels) {
      const el = document.querySelector(selector);
      if (!el || !el.checkVisibility()) continue;
      const r = el.getBoundingClientRect();
      if (r.width <= 0 || r.height <= 0) continue;
      if (Math.min(b.right, r.right) - Math.max(b.left, r.left) > 1 && Math.min(b.bottom, r.bottom) - Math.max(b.top, r.top) > 1) {
        return { selector, banner: [b.left, b.top, b.right, b.bottom], target: [r.left, r.top, r.right, r.bottom] };
      }
    }
    return null;
  }, selectors);
  expect(overlap, `consent banner overlaps ${overlap?.selector} (${context}): ${JSON.stringify(overlap)}`).toBeNull();
}

test('phone simulator keeps every panel clear of the view, with object handoffs, filtering and dialog focus', async ({ page }) => {
  await page.setViewportSize({ width: 390, height: 844 });
  await page.goto(`${base}?body=earth`);
  await expect(page.locator('[data-runtime-controls]')).toContainText('Selected body: Earth');
  await expectConsentClearOf(page, ['.hud', '[data-date-open]', '.inspector', '.dock'], '390x844 earth');
  // On a phone the panels stack around the canvas instead of covering it.
  const canvas = (await page.locator('#canvas').boundingBox())!;
  const inspector = (await page.locator('.inspector').boundingBox())!;
  const dock = (await page.locator('.dock').boundingBox())!;
  expect(canvas.height).toBeGreaterThan(250);
  expect(canvas.y + canvas.height).toBeLessThanOrEqual(inspector.y + 1);
  expect(inspector.y + inspector.height).toBeLessThanOrEqual(dock.y + 1);
  expect(dock.y + dock.height).toBeLessThanOrEqual(844);
  for (const name of ['Pause', 'Restart', 'Tour', 'Find', 'View', 'Keys', 'Data', 'Frame system', 'Frame body', 'Whole scene', 'Today', 'Date']) {
    const box = (await page.getByRole('button', { name, exact: true }).boundingBox())!;
    expect(box.height, `${name} button height on phone`).toBeGreaterThanOrEqual(43.5);
  }
  const navLinks = await page.locator('.site-header nav a').all();
  expect(navLinks.length).toBeGreaterThan(0);
  for (const link of navLinks) {
    const box = (await link.boundingBox())!;
    expect(box.height, 'phone header nav link touch height').toBeGreaterThanOrEqual(43.5);
  }
  await page.getByRole('button', { name: 'Pause', exact: true }).click();
  await page.getByRole('button', { name: 'Find', exact: true }).click();
  const dialog = page.getByRole('dialog', { name: 'Find a body', exact: true });
  await expect(dialog).toBeVisible();
  await expect(dialog.getByRole('searchbox', { name: 'Name' })).toHaveAttribute('placeholder', 'Titan, Triton, Phobos…');
  await dialog.getByRole('searchbox', { name: 'Name' }).fill('not-a-real-body');
  await expect(page.locator('[data-body-filter-status]')).toHaveText('No matching bodies. Earth remains selected.');
  await dialog.getByRole('button', { name: 'Clear', exact: true }).click();
  // A130: typing lists matches; Enter flies to the first and closes Find.
  await dialog.getByRole('searchbox', { name: 'Name' }).fill('mar');
  await expect(dialog.getByRole('group', { name: 'Matches' }).getByRole('button').first()).toHaveText(/^Mars/);
  await page.keyboard.press('Enter');
  await expect(dialog).toBeHidden();
  await expect(page.locator('[data-runtime-controls]')).toContainText('Selected body: Mars');
  await page.getByRole('button', { name: 'Find', exact: true }).click();
  await dialog.getByRole('button', { name: 'Clear', exact: true }).click();
  await dialog.getByRole('combobox', { name: 'Body', exact: true }).selectOption({ label: 'Moon — Earth and Mars moons' });
  await page.keyboard.press('Escape');
  await expect(page.getByRole('button', { name: 'Find', exact: true })).toBeFocused();
  await page.getByRole('button', { name: 'Whole scene', exact: true }).click();
  await expect(page.locator('[data-runtime-controls]')).toContainText('Selected body: Sun');
  await page.getByRole('button', { name: 'Restart', exact: true }).click();
  await expect(page.locator('[data-runtime-elapsed]')).toHaveText('2026-06-09 00:00 TDB');
  await expect(page.getByRole('button', { name: 'Resume', exact: true })).toBeVisible();
  // The data sheet fits a narrow phone and its close button stays inside it.
  await page.setViewportSize({ width: 320, height: 844 });
  await expectConsentClearOf(page, ['.hud', '[data-date-open]', '.inspector', '.dock'], '320x844 earth');
  await page.getByRole('button', { name: 'Data', exact: true }).click();
  const sheet = (await page.getByRole('dialog', { name: 'Data' }).boundingBox())!;
  const close = page.getByRole('button', { name: 'Close data' });
  const closeBox = (await close.boundingBox())!;
  expect(closeBox.y).toBeGreaterThanOrEqual(sheet.y);
  expect(closeBox.y + closeBox.height).toBeLessThanOrEqual(sheet.y + sheet.height);
  await close.click();
  await expect(page.getByRole('button', { name: 'Data', exact: true })).toBeFocused();
});

test('instrument panels never cover each other, from short phones to desktops, during a lesson', async ({ page }) => {
  await page.goto(`${base}?lesson=collision`);
  await expect(page.locator('[data-lesson-strip]')).toBeVisible({ timeout: 30000 });
  for (const [width, height] of [[375, 548], [844, 390], [820, 1180], [1024, 768], [1280, 800], [1440, 900]]) {
    await page.setViewportSize({ width, height });
    // A long status line must wrap inside the strip, not widen it.
    await page.getByRole('button', { name: 'Load', exact: true }).click();
    await expect(page.locator('[data-lesson-status]')).not.toBeEmpty();
    const panels = await Promise.all(['.lesson-strip', '.inspector', '.dock'].map(selector => page.locator(selector).boundingBox()));
    for (let i = 0; i < panels.length; i++) for (let j = i + 1; j < panels.length; j++)
      expect(rectsOverlap(panels[i]!, panels[j]!), `panels ${i}/${j} overlap at ${width}x${height}`).toBe(false);
    await expectConsentClearOf(page, ['.hud', '.lesson-strip', '.inspector', '.dock'], `${width}x${height} lesson`);
    // Every dock control stays reachable: in view or reachable by scrolling the instrument.
    const pause = page.getByRole('button', { name: /^(Pause|Resume)$/ });
    await pause.scrollIntoViewIfNeeded();
    await expect(pause).toBeInViewport();
    expect((await page.locator('#canvas').boundingBox())!.height, `canvas at ${width}x${height}`).toBeGreaterThanOrEqual(180);
  }
});

test('the instrument stays lean and every page keeps readable text', async ({ page }) => {
  await page.setViewportSize({ width: 1440, height: 900 });
  await page.goto(base);
  await expect(page.locator('[data-runtime-status]')).toHaveText('Running');
  // DESIGN.md: the simulator shows controls and readouts, not prose.
  // A reading bound by no-break spaces ("1 416 488 183 km", "5.68 × 10²⁶ kg") is one token.
  const words = await page.evaluate(() => {
    const count = (text: string) => text.split(/[^\S\u00a0\u202f]+/).filter(Boolean).length;
    const banner = document.getElementById('analytics-consent');
    const bannerWords = banner && !banner.hidden ? count(banner.innerText) : 0;
    return count(document.body.innerText) - bannerWords;
  });
  expect(words).toBeLessThan(145);
  await expect(page.locator('h1')).toHaveCount(1);
  expect((await page.locator('.wordmark').boundingBox())!.height).toBeGreaterThanOrEqual(24);
  for (const path of ['', 'learn/', 'catalog/', 'about/']) {
    for (const width of [320, 1280]) {
      await page.setViewportSize({ width, height: 800 });
      await page.goto(`${base}${path}`);
      await assertReadableFontSizes(page, `/${path} at ${width}px`);
      expect(await page.evaluate(() => document.documentElement.scrollWidth), `/${path} at ${width}px scrolls sideways`).toBeLessThanOrEqual(width);
      if (width === 320) {
        const lines = await page.locator('.wordmark').evaluate(el => {
          const r = document.createRange();
          r.selectNodeContents(el);
          return new Set([...r.getClientRects()].map(rect => Math.round(rect.top))).size;
        });
        expect(lines, `.wordmark lines on /${path} at 320px`).toBeLessThanOrEqual(2);
        if (path === '') await expect(page.getByRole('button', { name: 'Keys', exact: true })).toBeVisible();
      }
    }
  }
});

test('the simulator canvas exposes an application role with keyboard help and text readouts', async ({ page }) => {
  await page.goto(base);
  const canvas = page.getByRole('application', { name: 'Live solar system simulation' });
  await expect(canvas).toHaveAttribute('aria-describedby', /canvas-keys/);
  await expect(page.locator('#canvas-keys')).toContainText('Tab leaves the view');
  await expect(page.locator('[data-runtime-controls]')).toContainText('Selected body:');
});

test('catalog search hands a body to the simulator, and Learn links open their lesson', async ({ page }) => {
  await page.goto(`${base}catalog/`);
  await page.getByRole('searchbox', { name: 'Search' }).fill('earth');
  await expect(page.locator('[data-body-count]')).toHaveText('1 body.');
  await page.getByRole('link', { name: 'Earth', exact: true }).click();
  await expect(page).toHaveURL(new RegExp(`${base}\\?body=earth$`));
  await expect(page.locator('[data-runtime-controls]')).toContainText('Selected body: Earth');
  await page.goto(`${base}learn/`);
  await page.locator(`a[href="${base}?lesson=dart"]`).click();
  await expect(page.locator('[data-active-scene]')).toContainText('2 active bodies · DART impact');
  await expect(page.locator('[data-lesson-strip]')).toBeVisible();
  await expect(page.getByRole('combobox', { name: 'Lesson', exact: true })).toHaveValue(/\d+/);
  await expect(page.locator('[data-inspector-period]')).toHaveText(/^\d+\.\d{3}\u00a0h$/); // a period under a day reads in hours
});

test('comparison starts with a question and points invalid spacing to its field', async ({ page }) => {
  await page.goto(`${base}learn/compare/`);
  await expect(page.locator('[data-lab-status]')).toContainText('Comparison lab ready');
  await expect(page.getByRole('heading', { name: 'Does a smaller timestep improve an orbit?', exact: true })).toBeVisible();
  await page.getByRole('button', { name: 'Start comparison', exact: true }).click();
  await expect(page.locator('[data-lab-status]')).toHaveText('Comparison complete.');
  await page.getByText('Adjust experiment settings', { exact: true }).click();
  await page.getByLabel('Sample spacing (seconds)').fill('3500');
  await page.getByText('Adjust experiment settings', { exact: true }).click();
  await page.getByRole('button', { name: 'Start comparison', exact: true }).click();
  await expect(page.getByLabel('Sample spacing (seconds)')).toBeFocused();
  await expect(page.locator('[data-config-error]')).toContainText('Try 3600 seconds');
  await expect(page.locator('[data-lab-status]')).toContainText('Previous run retained and paused');
  await expect(page.locator('[data-matched-time]')).toHaveText('86400 s');
});

test('mobile small-body details are visible and return to the refreshed result', async ({ page }) => {
  await page.setViewportSize({ width: 390, height: 844 });
  await page.goto(`${base}catalog/small-bodies/`);
  await expect(page.locator('[data-search-status]')).toContainText('matches');
  // Use Ceres's catalog number ('1') to route directly without a redundant 33 MB scan.
  await page.getByRole('searchbox', { name: 'Name, designation, or SPK ID' }).fill('1');
  await page.getByRole('button', { name: 'Search catalog', exact: true }).click();
  const result = page.getByRole('button', { name: '1 Ceres (A801 AA)', exact: true });
  await result.click({ timeout: 30000 });
  await expect(result).toHaveAttribute('aria-haspopup', 'dialog');
  await expect(result).not.toHaveAttribute('aria-pressed');
  await expect(page.getByRole('dialog', { name: 'Object details' })).toBeVisible();
  await expect(page.locator('[data-object-title]')).toHaveText('1 Ceres (A801 AA)');
  await expect(page.getByRole('button', { name: 'Add to experiment', exact: true })).toBeEnabled();
  await page.getByRole('button', { name: 'Add to experiment', exact: true }).click();
  await page.keyboard.press('Escape');
  await expect(result).toBeFocused();
  await expect(page.locator('[data-basket-summary]')).toContainText('1 / 16');
});

test('Today plays the dated sky forward to the present and stops there (SPEC A133)', async ({ page }) => {
  // The page and the C runtime both read Date.now(); pin it three days in.
  await page.clock.setFixedTime(new Date(Date.UTC(2026, 5, 12, 6, 30)));
  await page.goto(base);
  const today = page.getByRole('button', { name: 'Today', exact: true });
  await expect(today).toBeVisible({ timeout: 30000 });
  await today.click();
  // 06:30 UTC is 06:31 TDB; the run pauses within one 15 s tick of it.
  await expect(page.locator('[data-runtime-elapsed]')).toHaveText('2026-06-12 06:31 TDB', { timeout: 30000 });
  await expect(page.getByRole('button', { name: 'Resume', exact: true })).toBeVisible();
  await expect(today).toHaveText('Today');
  // The run hands back the speed it found (A153), not its 15 d/s.
  await expect(page.locator('[data-speed-label]')).toHaveText('1 d/s');
  const seconds = Number(await page.locator('[data-runtime-elapsed]').getAttribute('data-seconds'));
  const target = Math.floor((Date.UTC(2026, 5, 12, 6, 30) - Date.UTC(2026, 5, 9)) / 1000 + 69.184);
  expect(seconds).toBeLessThanOrEqual(target);
  expect(seconds).toBeGreaterThan(target - 15);
  // Date opened now shows the present minute, just behind the clock: Go
  // leaves the clock where it is instead of restarting (Bugbot on #66).
  await page.getByRole('button', { name: 'Date', exact: true }).click();
  const panel = page.getByRole('dialog', { name: 'Go to date' });
  await expect(panel.locator('[data-date-note]')).toHaveText('The clock is already there.');
  await panel.getByRole('button', { name: 'Go', exact: true }).click();
  await expect(panel).toBeHidden();
  await expect(page.locator('[data-runtime-elapsed]')).toHaveText('2026-06-12 06:31 TDB');
  // Lessons have no calendar, so Today is not offered.
  await page.goto(`${base}?lesson=collision`);
  await expect(page.locator('[data-lesson-strip]')).toBeVisible({ timeout: 30000 });
  await expect(today).toBeHidden();
});

test('Go to date plays to a chosen instant, restarting for a past one (SPEC A134)', async ({ page }) => {
  await page.goto(base);
  const open = page.getByRole('button', { name: 'Date', exact: true });
  await expect(open).toBeVisible({ timeout: 30000 });
  await open.click();
  const panel = page.getByRole('dialog', { name: 'Go to date' });
  await expect(panel.getByLabel('Date', { exact: true })).toBeFocused();
  await panel.getByLabel('Date', { exact: true }).fill('2026-06-11');
  await panel.getByLabel('Time (TDB)').fill('12:00');
  await expect(panel.locator('[data-date-note]')).toHaveText(/^(Plays forward|Restarts)/);
  await panel.getByRole('button', { name: 'Go', exact: true }).click();
  await expect(panel).toBeHidden();
  await expect(open).toBeFocused();
  await expect(page.locator('[data-runtime-elapsed]')).toHaveText('2026-06-11 12:00 TDB', { timeout: 30000 });
  await expect(page.getByRole('button', { name: 'Resume', exact: true })).toBeVisible();
  // Targets on the 15 s tick grid are reached exactly. A date behind the
  // clock restarts the scene, then plays to it.
  await open.click();
  await panel.getByLabel('Date', { exact: true }).fill('2026-06-10');
  await panel.getByLabel('Time (TDB)').fill('00:00');
  await expect(panel.locator('[data-date-note]')).toHaveText('Restarts at 2026-06-09, then plays under a second.');
  await page.keyboard.press('Enter');
  await expect(page.locator('[data-runtime-elapsed]')).toHaveText('2026-06-10 00:00 TDB', { timeout: 30000 });
  // Out of range: Go keeps the panel open and explains the range.
  await open.click();
  await panel.getByLabel('Date', { exact: true }).fill('2080-01-01');
  await panel.getByRole('button', { name: 'Go', exact: true }).click();
  await expect(panel).toBeVisible();
  await expect(panel.locator('[data-date-note]')).toHaveText('Choose a date from 2026-06-09 to 2076-06-08.');
});

test('the inspector says how far a body is from Earth and how old its light is (SPEC A136)', async ({ page }) => {
  await page.goto(`${base}?body=mars`);
  await expect(page.locator('[data-runtime-controls]')).toContainText('Selected body: Mars', { timeout: 30000 });
  const fromEarth = page.locator('[data-inspector-earth]');
  await expect(fromEarth).toBeVisible();
  await expect(fromEarth).toHaveText(/^\d+\.\d{4} AU · light \d+ min \d+ s$/);
  await page.goto(`${base}?body=earth`);
  await expect(page.locator('[data-runtime-controls]')).toContainText('Selected body: Earth', { timeout: 30000 });
  await expect(fromEarth).toBeHidden();
  await page.goto(`${base}?body=moon`);
  await expect(page.locator('[data-runtime-controls]')).toContainText('Selected body: Moon', { timeout: 30000 });
  await expect(fromEarth).toHaveText(/^3[5-9]\d \d{3} km · light 1\.\d\d s$/);
});

test('the dock keeps one row on portrait tablets, and phones read one value per row (SPEC A137)', async ({ page }) => {
  await page.goto(`${base}?body=pan`);
  await expect(page.locator('[data-runtime-controls]')).toContainText('Selected body: Pan', { timeout: 30000 });
  for (const width of [768, 820, 1024]) {
    await page.setViewportSize({ width, height: 1024 });
    // Compare vertical midpoints rather than top edges: native range sliders
    // can be shorter than buttons while remaining centred on the same single row.
    const spread = await page.locator('.dock button:visible, .dock select:visible, .dock input:visible')
      .evaluateAll(elements => {
        const mids = elements.map(element => {
          const rect = element.getBoundingClientRect();
          return (rect.top + rect.bottom) / 2;
        });
        return Math.max(...mids) - Math.min(...mids);
      });
    expect(spread, `dock row vertical spread at ${width}px`).toBeLessThanOrEqual(6);
  }
  await page.setViewportSize({ width: 390, height: 844 });
  // Each reading sits on one line beside its label.
  for (const readout of ['distance', 'speed', 'period', 'mass', 'radius']) {
    const box = (await page.locator(`[data-inspector-${readout}]`).boundingBox())!;
    expect(box.height, `${readout} on one line`).toBeLessThan(24);
  }
});

test('landscape phones keep the view full height with the controls beside it (SPEC A138)', async ({ page }) => {
  await page.setViewportSize({ width: 844, height: 390 });
  await page.goto(`${base}?body=saturn`);
  await expect(page.locator('[data-runtime-controls]')).toContainText('Selected body: Saturn', { timeout: 30000 });
  const canvas = (await page.locator('#canvas').boundingBox())!;
  const header = (await page.locator('.site-header').boundingBox())!;
  // The view fills everything under the header on the left.
  expect(canvas.y + canvas.height).toBeGreaterThanOrEqual(389);
  expect(canvas.height).toBeGreaterThanOrEqual(390 - header.height - 2);
  // Playback controls sit beside it, on screen without scrolling.
  const pause = (await page.getByRole('button', { name: 'Pause', exact: true }).boundingBox())!;
  expect(pause.x).toBeGreaterThanOrEqual(canvas.x + canvas.width - 1);
  expect(pause.y + pause.height).toBeLessThanOrEqual(390);
  await expect(page.getByRole('button', { name: 'Keys', exact: true })).toBeVisible();
  await expectConsentClearOf(page, ['.hud', '.dock'], '844x390 saturn');
  await page.setViewportSize({ width: 600, height: 390 });
  await expectConsentClearOf(page, ['.hud', '.dock'], '600x390 saturn');
  await page.setViewportSize({ width: 844, height: 390 });
  // A lesson's longer column scrolls to its last control.
  await page.goto(`${base}?lesson=collision`);
  await expect(page.locator('[data-lesson-strip]')).toBeVisible({ timeout: 30000 });
  const load = page.getByRole('button', { name: 'Load', exact: true });
  await load.scrollIntoViewIfNeeded();
  await expect(load).toBeInViewport();
  expect((await page.locator('#canvas').boundingBox())!.height).toBeGreaterThanOrEqual(390 - header.height - 2);
});

test('a link with ?at= opens on its body and plays the sky to that instant (SPEC A141)', async ({ page }) => {
  await page.goto(`${base}?body=mars&at=2026-06-12T06:30`);
  await expect(page.locator('[data-runtime-elapsed]')).toHaveText('2026-06-12 06:30 TDB', { timeout: 30000 });
  await expect(page.getByRole('button', { name: 'Resume', exact: true })).toBeVisible();
  await expect(page.locator('[data-runtime-controls]')).toContainText('Selected body: Mars');
  // The instant is applied once, then leaves the address.
  await expect.poll(() => new URL(page.url()).searchParams.get('at')).toBeNull();
  expect(new URL(page.url()).searchParams.get('body')).toBe('mars');
  // A family-scene body loads its scene first, then runs.
  await page.goto(`${base}?body=pan&at=2026-06-10`);
  await expect(page.locator('[data-runtime-elapsed]')).toHaveText('2026-06-10 00:00 TDB', { timeout: 30000 });
  await expect(page.locator('[data-active-scene]')).toContainText('Saturn system');
  // Copy link writes the exact URL to navigator.clipboard.
  await page.evaluate(() => {
    (window as unknown as { __copied: string[] }).__copied = [];
    Object.defineProperty(navigator, 'clipboard', {
      value: { writeText: (text: string) => { (window as unknown as { __copied: string[] }).__copied.push(text); return Promise.resolve(); } },
      configurable: true
    });
  });
  await page.getByRole('button', { name: 'Date', exact: true }).click();
  const panel = page.getByRole('dialog', { name: 'Go to date' });
  await panel.getByLabel('Date', { exact: true }).fill('2027-03-23');
  await panel.getByLabel('Time (TDB)').fill('12:00');
  await panel.getByRole('button', { name: 'Copy link', exact: true }).click();
  await expect(panel.locator('[data-date-note]')).toContainText('Link copied');
  const copied = await page.evaluate(() => (window as unknown as { __copied: string[] }).__copied);
  expect(copied[0]).toContain('at=2027-03-23T12%3A00');
});

test('View from Earth switches to real scale, aims at the selection and restores the view (SPEC A143)', async ({ page }) => {
  await page.goto(`${base}?body=jupiter`);
  await expect(page.locator('[data-runtime-controls]')).toContainText('Selected body: Jupiter', { timeout: 30000 });
  await page.getByRole('button', { name: 'View', exact: true }).click();
  const sky = page.getByRole('switch', { name: 'From Earth' });
  const real = page.getByRole('button', { name: 'Real', exact: true });
  await expect(sky).toHaveAttribute('aria-checked', 'false');
  await sky.click();
  await expect(sky).toHaveAttribute('aria-checked', 'true');
  // Directions from Earth are only true in real scale.
  await expect(real).toHaveAttribute('aria-pressed', 'true');
  // Screen readers get the canvas captions as text (A154).
  await expect(page.locator('[data-sky-readout]')).toHaveText(/^From Earth: Jupiter, disc \d+\.\d arcseconds, \d+\.\d degrees from the Sun, \d+% lit; field 40 degrees\.$/);
  // The selection stays the target; zoom narrows the field without leaving.
  const fovBefore = Number(await sky.getAttribute('data-fov'));
  await page.getByRole('button', { name: 'Zoom in', exact: true }).click();
  await expect(sky).toHaveAttribute('aria-checked', 'true');
  await expect.poll(async () => Number(await sky.getAttribute('data-fov'))).toBeLessThan(fovBefore);
  // Dragging looks around the sky (A144) without leaving the view or
  // changing the selection; Frame body re-centres.
  await page.getByRole('button', { name: 'Close view' }).click();
  const canvas = (await page.locator('#canvas').boundingBox())!;
  await page.mouse.move(canvas.x + canvas.width / 2, canvas.y + canvas.height / 2);
  await page.mouse.down();
  await page.mouse.move(canvas.x + canvas.width / 2 + 200, canvas.y + canvas.height / 2 + 60, { steps: 10 });
  await page.mouse.up();
  await page.getByRole('button', { name: 'Frame body', exact: true }).click();
  await page.getByRole('button', { name: 'View', exact: true }).click();
  await expect(sky).toHaveAttribute('aria-checked', 'true');
  await expect(page.locator('[data-runtime-controls]')).toContainText('Selected body: Jupiter');
  // Turning it off restores the illustrative scale it left.
  await sky.click();
  await expect(sky).toHaveAttribute('aria-checked', 'false');
  await expect(page.locator('[data-sky-readout]')).toHaveText('');
  await expect(page.getByRole('button', { name: 'Illustrative', exact: true })).toHaveAttribute('aria-pressed', 'true');
  // Choosing a scale also leaves the view.
  await sky.click();
  await expect(sky).toHaveAttribute('aria-checked', 'true');
  await page.getByRole('button', { name: 'Illustrative', exact: true }).click();
  await expect(sky).toHaveAttribute('aria-checked', 'false');
  // Entered from real scale, choosing Illustrative still lands there.
  await real.click();
  await expect(real).toHaveAttribute('aria-pressed', 'true');
  await sky.click();
  await expect(sky).toHaveAttribute('aria-checked', 'true');
  await page.getByRole('button', { name: 'Illustrative', exact: true }).click();
  await expect(sky).toHaveAttribute('aria-checked', 'false');
  await expect(page.getByRole('button', { name: 'Illustrative', exact: true })).toHaveAttribute('aria-pressed', 'true');
  // A new scene starts from the orbit view (Bugbot on #75).
  await sky.click();
  await expect(sky).toHaveAttribute('aria-checked', 'true');
  await page.getByRole('button', { name: 'Close view' }).click();
  await page.getByRole('combobox', { name: 'Scene', exact: true }).selectOption({ label: 'Uranus (29 moons)' });
  await expect(page.locator('[data-active-scene]')).toContainText('Uranus system', { timeout: 30000 });
  await page.getByRole('button', { name: 'View', exact: true }).click();
  await expect(sky).toHaveAttribute('aria-checked', 'false');
});

test('a link can open the view from Earth at a telescope field, and Copy link writes one (SPEC A147)', async ({ page }) => {
  await page.goto(`${base}?body=jupiter&at=2026-06-12T06:30&from=earth&fov=0.05`);
  await expect(page.locator('[data-runtime-elapsed]')).toHaveText('2026-06-12 06:30 TDB', { timeout: 30000 });
  await page.getByRole('button', { name: 'View', exact: true }).click();
  const sky = page.getByRole('switch', { name: 'From Earth' });
  await expect(sky).toHaveAttribute('aria-checked', 'true');
  await expect(sky).toHaveAttribute('data-fov', /^0\.05/);
  await expect.poll(() => new URL(page.url()).searchParams.get('from')).toBeNull();
  await page.getByRole('button', { name: 'Close view' }).click();
  await page.getByRole('button', { name: 'Date', exact: true }).click();
  const panel = page.getByRole('dialog', { name: 'Go to date' });
  await panel.getByRole('button', { name: 'Copy link', exact: true }).click();
  await expect(panel.locator('[data-date-note]')).toHaveText(/Link copied|from=earth&fov=0\.05/);
});

test('? toggles Keys, popovers stay mutually exclusive and close on canvas click, and labels stay 12px', async ({ page }) => {
  await page.goto(base);
  await expect(page.locator('[data-runtime-status]')).toHaveText('Running');
  const keysPanel = page.getByRole('dialog', { name: 'Keys' });
  await page.locator('#canvas').focus();
  await page.keyboard.press('?');
  await expect(keysPanel).toBeVisible();
  await expect(keysPanel).toContainText('export CSV, bounce/merge');
  await page.keyboard.press('?');
  await expect(keysPanel).toBeHidden();

  // Typing ? in Find search does not toggle Keys.
  await page.getByRole('button', { name: 'Find', exact: true }).click();
  const findBox = page.getByRole('searchbox', { name: 'Name' });
  await findBox.focus();
  await findBox.pressSequentially('?');
  await expect(keysPanel).toBeHidden();
  await expect(findBox).toHaveValue('?');
  await page.getByRole('button', { name: 'Close find' }).click();
  await expect(page.locator('#find-panel')).toBeHidden();

  // Popovers are mutually exclusive, readable (>=12px), and close when clicking #canvas.
  const viewPanel = page.locator('#view-panel');
  const datePanel = page.locator('#date-panel');
  await page.getByRole('button', { name: 'View', exact: true }).click();
  await expect(viewPanel).toBeVisible();
  expect(await viewPanel.locator('.group-label').first().evaluate(el => parseFloat(getComputedStyle(el).fontSize))).toBeGreaterThanOrEqual(12);
  await page.getByRole('button', { name: 'Date', exact: true }).click();
  await expect(datePanel).toBeVisible();
  await expect(viewPanel).toBeHidden();
  expect(await datePanel.locator('label').first().evaluate(el => parseFloat(getComputedStyle(el).fontSize))).toBeGreaterThanOrEqual(12);
  await page.getByRole('button', { name: 'View', exact: true }).click();
  await expect(viewPanel).toBeVisible();
  await expect(datePanel).toBeHidden();
  await page.locator('#canvas').click({ position: { x: 10, y: 10 } });
  await expect(viewPanel).toBeHidden();
});

test('?scene= loads before ?body= and ?at=, and Copy link preserves non-core scenes', async ({ page }) => {
  await page.goto(`${base}?scene=saturn-system&body=titan&at=2026-06-10`);
  await expect(page.locator('[data-active-scene]')).toContainText('300 active bodies · Saturn system', { timeout: 30000 });
  await expect(page.locator('[data-runtime-controls]')).toContainText('Selected body: Titan');
  await expect(page.locator('[data-runtime-elapsed]')).toHaveText('2026-06-10 00:00 TDB', { timeout: 30000 });
  await expect.poll(() => new URL(page.url()).searchParams.get('at')).toBeNull();
  expect(new URL(page.url()).searchParams.get('scene')).toBe('saturn-system');
  expect(new URL(page.url()).searchParams.get('body')).toBe('titan');

  // Copy link carries ?scene=saturn-system even when clipboard access is stubbed/denied.
  await page.evaluate(() => {
    Object.defineProperty(navigator, 'clipboard', {
      value: { writeText: () => Promise.reject(new Error('denied')) },
      configurable: true
    });
  });
  await page.getByRole('button', { name: 'Date', exact: true }).click();
  const datePanel = page.getByRole('dialog', { name: 'Go to date' });
  await datePanel.getByRole('button', { name: 'Copy link', exact: true }).click();
  await expect(datePanel.locator('[data-date-note]')).toContainText('scene=saturn-system');

  // Returning to Solar system (36) omits ?scene= from Copy link.
  await page.getByRole('button', { name: 'Close date' }).click();
  await page.getByRole('combobox', { name: 'Scene', exact: true }).selectOption('0');
  await expect(page.locator('[data-active-scene]')).toContainText('36 active bodies · Main scene', { timeout: 30000 });
  await page.getByRole('button', { name: 'Date', exact: true }).click();
  await datePanel.getByRole('button', { name: 'Copy link', exact: true }).click();
  await expect(datePanel.locator('[data-date-note]')).not.toContainText('scene=');
});

test('Ganymede shadow event from Saturn scene switches to core, popstate switches scenes, and Escape closes popovers after Tab-out', async ({ page }) => {
  // 1. Choosing Ganymede shadow while in saturn-system must switch to core (where Ganymede exists).
  await page.goto(`${base}?scene=saturn-system&body=saturn`);
  await expect(page.locator('[data-active-scene]')).toContainText('300 active bodies · Saturn system', { timeout: 30000 });
  await page.getByRole('button', { name: 'Date', exact: true }).click();
  const datePanel = page.getByRole('dialog', { name: 'Go to date' });
  await datePanel.getByLabel('Sky event').selectOption('ganymede-shadow');
  await datePanel.getByRole('button', { name: 'Go', exact: true }).click();
  await expect(datePanel).toBeHidden();
  await expect(page.locator('[data-active-scene]')).toContainText('36 active bodies · Main scene');
  await expect(page.locator('[data-runtime-controls]')).toContainText('Selected body: Jupiter');
  const bodies = page.getByRole('combobox', { name: 'Body', exact: true, includeHidden: true });
  await expect(bodies.locator('option', { hasText: /^Ganymede —/ })).toHaveCount(1);
  // Stop the forward run cleanly.
  await page.getByRole('button', { name: 'Pause', exact: true }).click();

  // 2. Popover Escape closes #view-panel and returns focus to View even after focus moves outside.
  const viewOpener = page.getByRole('button', { name: 'View', exact: true });
  await viewOpener.click();
  await expect(page.locator('#view-panel')).toBeVisible();
  await page.getByRole('button', { name: 'Data', exact: true }).focus();
  await page.keyboard.press('Escape');
  await expect(page.locator('#view-panel')).toBeHidden();
  await expect(viewOpener).toBeFocused();

  // 3. popstate across scene boundaries switches scenes in-place and defaults unknown ?body= to Sun.
  await page.evaluate(() => { (window as unknown as { __alive: boolean }).__alive = true; });
  await page.getByRole('combobox', { name: 'Scene', exact: true }).selectOption({ label: 'Saturn (291 moons)' });
  await expect(page.locator('[data-active-scene]')).toContainText('Saturn system');
  await page.evaluate(() => {
    const url = new URL(location.href);
    url.searchParams.delete('scene');
    url.searchParams.set('body', 'earth');
    history.pushState({ solarDepth: 2 }, '', url);
    history.pushState({ solarDepth: 3 }, '', `${url.pathname}?body=not-a-real-slug`);
  });
  await page.goBack();
  await expect(page.locator('[data-active-scene]')).toContainText('36 active bodies · Main scene');
  await expect(page.locator('[data-runtime-controls]')).toContainText('Selected body: Earth');
  await page.goForward();
  await expect(page.locator('[data-runtime-controls]')).toContainText('Selected body: Sun');
  expect(await page.evaluate(() => (window as unknown as { __alive?: boolean }).__alive)).toBe(true);
});

test('accessibility: skip-link, keyboard help, ARIA groups, and reduced-motion switch pseudo-elements', async ({ page }) => {
  await page.emulateMedia({ reducedMotion: 'reduce' });
  await page.goto(base);
  await expect(page.locator('[data-runtime-status]')).toHaveText('Running');

  // Skip link becomes visible on focus and targets #main-content.
  const skip = page.locator('.skip-link');
  await skip.focus();
  const skipBox = (await skip.boundingBox())!;
  expect(skipBox.x).toBeGreaterThanOrEqual(0);
  await expect(skip).toHaveAttribute('href', '#main-content');

  // View panel exposes ARIA groups for Show and Camera, and reduced-motion disables ::before transitions.
  await page.getByRole('button', { name: 'View', exact: true }).click();
  await expect(page.locator('#view-panel [role="group"][aria-labelledby="show-label"]')).toHaveCount(1);
  await expect(page.locator('#view-panel [role="group"][aria-labelledby="camera-label"]')).toHaveCount(1);
  const knobTransition = await page.locator('#view-panel button[role="switch"]').first()
    .evaluate(el => getComputedStyle(el, '::before').transitionDuration);
  expect(knobTransition).toBe('0s');
  await page.keyboard.press('Escape');

  // Keys modal documents U and ? and returns focus on Escape.
  const keysOpener = page.getByRole('button', { name: 'Keys', exact: true });
  await keysOpener.click();
  await expect(page.locator('#keys-panel')).toContainText('tour the planets');
  await expect(page.locator('#keys-panel')).toContainText('toggle this key list');
  await page.keyboard.press('Escape');
  await expect(keysOpener).toBeFocused();
});
