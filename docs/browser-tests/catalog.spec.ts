import { readFileSync } from 'node:fs';
import { test, expect, assertReadableFontSizes } from './fixtures';

const base = '/solar-system-simulator/';
type Shard = { index: { file: string }; minId: number; maxId: number };
const manifest = JSON.parse(readFileSync(new URL('../public/catalog/manifest.json', import.meta.url), 'utf8')) as { shards: Shard[] };
const order = new Map(manifest.shards.map((shard, index) => [shard.index.file, index]));
// Index shards that an identity look-up of asteroid 433 reads.
const identityFiles = new Set(manifest.shards.filter(shard => shard.minId <= 20000433 && shard.maxId >= 20000433).map(shard => shard.index.file));

test('full-index journey: consent, superseding search mid-download, Stop, restart and in-memory reuse', async ({ page }) => {
  test.setTimeout(180000);
  // Hold the full scan partway (but never the identity shards) so Stop and the
  // superseding search happen deterministically while the download is active.
  let holding = true, release = () => {};
  const gate = new Promise<void>(resolve => { release = resolve; });
  const indexRequests: string[] = [];
  await page.route(/\/catalog\/[A-Z]{3}-\d{4}-index\.json\.gz/, async route => {
    const file = new URL(route.request().url()).pathname.split('/').at(-1)!;
    indexRequests.push(file);
    if (holding && (order.get(file) ?? 0) >= 20 && !identityFiles.has(file)) await gate;
    try { await route.continue(); } catch { /* the request was aborted by Stop */ }
  });
  try {
    await page.goto(`${base}catalog/small-bodies/`);
    await expect(page.locator('[data-search-status]')).toContainText('matches');
    await page.evaluate(() => {
      const region = document.querySelector('[data-scan-announce]')!;
      (window as unknown as { spoken: string[] }).spoken = [];
      new MutationObserver(() => (window as unknown as { spoken: string[] }).spoken.push(region.textContent ?? ''))
        .observe(region, { childList: true, characterData: true, subtree: true });
    });
    const search = async (query: string) => {
      await page.getByRole('searchbox', { name: 'Name, designation, or SPK ID' }).fill(query);
      await page.getByRole('button', { name: 'Search catalog', exact: true }).click();
    };
    const progress = page.locator('[data-scan-progress]');
    const stop = page.getByRole('button', { name: 'Stop index download', exact: true });

    await search('Vesta');
    await page.getByRole('button', { name: 'Download index and search', exact: true }).click();
    await expect(progress).toBeVisible();
    await expect(page.locator('[data-scan-progress-text]')).toContainText(`of ${manifest.shards.length} files`);
    await expect(page.locator('[data-search-status]')).toContainText('Waiting for the catalog index download');

    // A number search mid-download answers from its own shards; the download keeps running visibly.
    await search('433');
    await expect(page.getByRole('button', { name: '433 Eros (A898 PA)', exact: true })).toBeVisible();
    await expect(progress).toBeVisible();
    await expect(stop).toBeVisible();

    await stop.click();
    await expect(progress).toBeHidden();
    await expect(page.locator('[data-scan-announce]')).toHaveText('Catalog index download stopped.');
    holding = false; release();

    // After Stop, a name search asks again before downloading.
    await search('Vesta');
    await expect(page.getByRole('button', { name: 'Download index and search', exact: true })).toBeFocused();
    await page.getByRole('button', { name: 'Download index and search', exact: true }).click();
    await expect(page.getByRole('button', { name: '4 Vesta (A807 FA)', exact: true })).toBeVisible({ timeout: 120000 });
    await expect(progress).toBeHidden();
    await expect(page.locator('[data-scan-announce]')).toHaveText('Catalog index ready; searches now run from memory.');
    const spoken = await page.evaluate(() => (window as unknown as { spoken: string[] }).spoken);
    expect(spoken.length, spoken.join(' | ')).toBeLessThanOrEqual(16);

    const downloaded = indexRequests.length;
    await search('Pallas');
    await expect(page.getByRole('button', { name: '2 Pallas (A802 FA)', exact: true })).toBeVisible();
    await page.getByLabel('Physical size').selectOption('known');
    await page.getByRole('button', { name: 'Search catalog', exact: true }).click();
    await expect(page.locator('[data-search-status]')).toHaveText(/^\d+ match(es)?; /);
    await expect(page.getByRole('button', { name: '2 Pallas (A802 FA)', exact: true })).toBeVisible();
    expect(indexRequests.length).toBe(downloaded);
  } finally {
    holding = false;
    release();
  }
});

test('on a phone every catalog table fits without sideways scrolling (SPEC A140)', async ({ page }) => {
  await page.setViewportSize({ width: 390, height: 844 });
  await page.goto(`${base}catalog/`);
  await page.evaluate(() => document.querySelectorAll('details').forEach(details => { details.open = true; }));
  const overflow = await page.evaluate(() => [...document.querySelectorAll('.table-wrap')].map(wrap => wrap.scrollWidth - wrap.clientWidth));
  expect(overflow.length).toBeGreaterThan(0);
  expect(overflow.every(pixels => pixels <= 0), `overflowing tables: ${overflow}`).toBe(true);
  // Group stays: it is the moon's family (Galilean, Norse, Inuit...).
  await expect(page.locator('[data-moon-section] th', { hasText: 'Group' }).first()).toBeVisible();
  await expect(page.locator('.fine-print').last()).toContainText('Daphnis');
  await expect(page.locator('.fine-print').last()).toContainText('S/2025 U 1');
});

test('orbital-density map renders mapped records and AU ring labels without errors', async ({ page }) => {
  const errors: string[] = [];
  page.on('pageerror', error => errors.push(error.message));
  await page.goto(`${base}catalog/small-bodies/`);
  await page.getByText('Explore the orbital-density map', { exact: true }).click();
  await expect(page.locator('[data-density]')).toBeVisible();
  await expect(page.locator('[data-map-status]')).toContainText('mapped records', { timeout: 30000 });
  expect(errors).toEqual([]);
});

test('desktop renders small-body details inline beside the density map and updates the highlighted orbit', async ({ page }) => {
  await page.setViewportSize({ width: 1280, height: 800 });
  await page.goto(`${base}catalog/small-bodies/`);
  const mapDisclosure = page.locator('[data-map-disclosure]');
  const dialog = page.locator('[data-object-dialog]');
  const canvas = page.locator('[data-density]');
  await expect(mapDisclosure).not.toHaveAttribute('open', '');
  await expect(dialog).toBeHidden();

  await page.getByRole('searchbox', { name: 'Name, designation, or SPK ID' }).fill('4');
  await page.getByRole('button', { name: 'Search catalog', exact: true }).click();
  const vestaButton = page.getByRole('button', { name: '4 Vesta (A807 FA)', exact: true });
  await expect(vestaButton).toBeVisible();
  await expect(vestaButton).not.toHaveAttribute('aria-haspopup');
  await vestaButton.click();

  await expect(mapDisclosure).toHaveAttribute('open', '');
  await expect(canvas).toBeVisible();
  await expect(dialog).toBeVisible();
  await expect(page.locator('[data-object-title]')).toHaveText('4 Vesta (A807 FA)');
  await expect(page.locator('[data-map-status]')).toContainText('4 Vesta (A807 FA) highlighted.');
  await expect(canvas).toHaveAttribute('data-highlighted-id', '20000004');
  await expect.poll(() => dialog.evaluate((el: HTMLDialogElement) => el.matches(':modal'))).toBe(false);

  const mapBox = (await mapDisclosure.boundingBox())!;
  const detailsBox = (await dialog.boundingBox())!;
  expect(detailsBox.x).toBeGreaterThanOrEqual(mapBox.x + mapBox.width - 1);
  expect(Math.abs(detailsBox.y - mapBox.y)).toBeLessThan(40);
  const vestaCanvas = await canvas.evaluate((el: HTMLCanvasElement) => el.toDataURL());

  // Desktop inline details stay non-blocking: search and pick another body directly.
  await page.getByRole('button', { name: 'Add to experiment', exact: true }).click();
  await expect(page.locator('[data-basket-count]')).toHaveText('1 / 16');
  await page.getByRole('searchbox', { name: 'Name, designation, or SPK ID' }).fill('433');
  await page.getByRole('button', { name: 'Search catalog', exact: true }).click();
  const erosButton = page.getByRole('button', { name: '433 Eros (A898 PA)', exact: true });
  await expect(erosButton).toBeVisible();
  await erosButton.click();

  await expect(page.locator('[data-object-title]')).toHaveText('433 Eros (A898 PA)');
  await expect(page.locator('[data-map-status]')).toContainText('433 Eros (A898 PA) highlighted.');
  await expect(canvas).toHaveAttribute('data-highlighted-id', '20000433');
  const erosCanvas = await canvas.evaluate((el: HTMLCanvasElement) => el.toDataURL());
  expect(erosCanvas).not.toBe(vestaCanvas);

  await page.getByRole('button', { name: 'Back to results', exact: true }).click();
  await expect(dialog).toBeHidden();
  await expect(erosButton).toBeFocused();
});

test('small-body explorer uses modal dialog on mobile, transitions across 900px, and fits 320px without sub-12px text', async ({ page }) => {
  await page.setViewportSize({ width: 390, height: 844 });
  await page.goto(`${base}catalog/small-bodies/`);
  await page.getByRole('searchbox', { name: 'Name, designation, or SPK ID' }).fill('4');
  await page.getByRole('button', { name: 'Search catalog', exact: true }).click();
  const vestaButton = page.getByRole('button', { name: '4 Vesta (A807 FA)', exact: true });
  await expect(vestaButton).toHaveAttribute('aria-haspopup', 'dialog');
  await vestaButton.click();

  const dialog = page.locator('[data-object-dialog]');
  await expect(dialog).toBeVisible();
  await expect(page.locator('[data-object-title]')).toHaveText('4 Vesta (A807 FA)');
  await expect.poll(() => dialog.evaluate((el: HTMLDialogElement) => el.matches(':modal'))).toBe(true);

  // Resizing wider converts the open modal into the inline desktop workspace.
  await page.setViewportSize({ width: 1280, height: 800 });
  await expect(dialog).toBeVisible();
  await expect(page.locator('[data-map-disclosure]')).toHaveAttribute('open', '');
  await expect.poll(() => dialog.evaluate((el: HTMLDialogElement) => el.matches(':modal'))).toBe(false);
  await expect(vestaButton).not.toHaveAttribute('aria-haspopup');

  // Resizing narrower restores modal dialog behavior with Escape focus return.
  await page.setViewportSize({ width: 390, height: 844 });
  await expect(dialog).toBeVisible();
  await expect.poll(() => dialog.evaluate((el: HTMLDialogElement) => el.matches(':modal'))).toBe(true);
  await expect(vestaButton).toHaveAttribute('aria-haspopup', 'dialog');
  await page.keyboard.press('Escape');
  await expect(dialog).toBeHidden();
  await expect(vestaButton).toBeFocused();

  // 320px narrow-phone check across map, search results, and open modal details.
  await page.setViewportSize({ width: 320, height: 800 });
  await page.goto(`${base}catalog/small-bodies/`);
  const checkLayout = async (label: string) => {
    await assertReadableFontSizes(page, label);
    expect(await page.evaluate(() => document.documentElement.scrollWidth), `scrollWidth at 320px (${label})`).toBeLessThanOrEqual(320);
  };
  await checkLayout('initial');
  await page.getByText('Explore the orbital-density map', { exact: true }).click();
  await expect(page.locator('[data-density]')).toBeVisible();
  await page.getByRole('searchbox', { name: 'Name, designation, or SPK ID' }).fill('4');
  await page.getByRole('button', { name: 'Search catalog', exact: true }).click();
  const narrowVesta = page.getByRole('button', { name: '4 Vesta (A807 FA)', exact: true });
  await expect(narrowVesta).toBeVisible();
  await checkLayout('map + results');
  await narrowVesta.click();
  await expect(page.locator('[data-object-title]')).toHaveText('4 Vesta (A807 FA)');
  expect(await dialog.evaluate(el => getComputedStyle(el).borderTopLeftRadius)).toBe('0px');
  await checkLayout('modal details');
});

test('small-body validation, error handling, pagination, consent dismiss, malformed catalog hash, and basket handoff', async ({ page }) => {
  // 1. Malformed percent-encoded hash on /catalog/ never throws an uncaught URIError.
  await page.goto(`${base}catalog/#%E0%A4%A`);
  await expect(page.locator('[data-body-count]')).toContainText('bodies.');

  // 2. Invalid qmax=0 + group change is blocked by form validation instead of triggering worker error.
  await page.goto(`${base}catalog/small-bodies/`);
  await expect(page.locator('[data-search-status]')).toContainText('matches');
  const qmax = page.getByLabel('Closest approach to Sun (AU)');
  await qmax.fill('0');
  await page.getByLabel('Orbital class').selectOption('TNO');
  await expect(page.locator('[data-search-status]')).not.toContainText('Invalid catalog request');
  await qmax.fill('');

  // 3. Pagination (Next 50 / Previous 50) and Not now consent dismiss.
  await page.getByLabel('Orbital class').selectOption('');
  await expect(page.locator('[data-search-status]')).toContainText('matches');
  await page.getByRole('button', { name: 'Next 50', exact: true }).click();
  await expect(page.locator('[data-page]')).toHaveText('Page 2');
  await page.getByRole('button', { name: 'Previous 50', exact: true }).click();
  await expect(page.locator('[data-page]')).toHaveText('Page 1');

  await page.getByRole('searchbox', { name: 'Name, designation, or SPK ID' }).fill('Vesta');
  await page.getByRole('button', { name: 'Search catalog', exact: true }).click();
  await page.getByRole('button', { name: 'Not now', exact: true }).click();
  await expect(page.locator('[data-scan-consent]')).toBeHidden();
  await expect(page.locator('[data-search-status]')).toContainText('Search not run');

  // 4. Basket add, remove, and Prepare live experiment handoff to the 3D simulator.
  await page.getByRole('searchbox', { name: 'Name, designation, or SPK ID' }).fill('4');
  await page.getByRole('button', { name: 'Search catalog', exact: true }).click();
  await page.getByRole('button', { name: '4 Vesta (A807 FA)', exact: true }).click();
  await expect(page.getByRole('button', { name: 'Add to experiment', exact: true })).toBeEnabled();
  await page.getByRole('button', { name: 'Add to experiment', exact: true }).click();
  await expect(page.locator('[data-basket-count]')).toHaveText('1 / 16');
  await page.locator('[data-basket-summary]').click();
  await page.getByRole('button', { name: 'Remove 4 Vesta (A807 FA)', exact: true }).click();
  await expect(page.locator('[data-basket-count]')).toHaveText('0 / 16');
  await page.getByRole('button', { name: 'Add to experiment', exact: true }).click();
  await expect(page.locator('[data-basket-count]')).toHaveText('1 / 16');
  await page.getByRole('button', { name: 'Prepare live experiment', exact: true }).click();
  await expect(page).toHaveURL(new RegExp(`${base}\\?experiment=1$`));
  await expect(page.locator('[data-runtime-status]')).toHaveText('Running', { timeout: 30000 });
  await expect(page.locator('[data-experiment-status]')).toContainText('Prepared: 1 catalog bodies');
  await page.getByRole('button', { name: 'Start prepared experiment', exact: true }).click();
  await expect(page.locator('[data-experiment-status]')).toContainText('Catalog experiment started with 10 active bodies');

  // 5. Worker shard HTTP 500 and tampered-shard SHA-256 errors display cleanly.
  let mode: 'ok' | '500' | 'tamper' = '500';
  await page.route(/\/catalog\/TNO-\d{4}-index\.json\.gz/, route => {
    if (mode === '500') return route.fulfill({ status: 500, body: '' });
    if (mode === 'tamper') return route.fulfill({ status: 200, body: '[]', contentType: 'application/json' });
    return route.continue();
  });
  await page.goto(`${base}catalog/small-bodies/`);
  await expect(page.locator('[data-search-status]')).toContainText('matches');
  await page.getByLabel('Orbital class').selectOption('TNO');
  await expect(page.locator('[data-search-status]')).toContainText('500');
  mode = 'tamper';
  await page.getByRole('button', { name: 'Search catalog', exact: true }).click();
  await expect(page.locator('[data-search-status]')).toContainText('snapshot mismatch');
});
