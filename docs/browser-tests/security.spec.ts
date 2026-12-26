import type { Page } from '@playwright/test';
import { test, expect, analyticsUrl } from './fixtures';

const base = '/solar-system-simulator/';

/** Record CSP violations from both the DOM event and the console report. */
async function watchPolicy(page: Page): Promise<string[]> {
  const violations: string[] = [];
  page.on('console', message => {
    if (/Content Security Policy|Refused to/i.test(message.text())) violations.push(message.text());
  });
  await page.addInitScript(() => {
    document.addEventListener('securitypolicyviolation', event => {
      console.error(`Refused to load: CSP ${event.violatedDirective} blocked ${event.blockedURI}`);
    });
  });
  return violations;
}

test('every page runs under its CSP with self-hosted fonts and no third-party requests', async ({ page, analyticsRequests }) => {
  const violations = await watchPolicy(page);
  const external: string[] = [];
  page.on('request', request => {
    const url = new URL(request.url());
    // Analytics hosts are stubbed by the fixture and asserted separately below.
    if (!['127.0.0.1', 'localhost'].includes(url.hostname) && url.protocol.startsWith('http') && !analyticsUrl.test(request.url()))
      external.push(request.url());
  });
  for (const route of ['learn/', 'catalog/', 'about/']) {
    await page.goto(`${base}${route}`);
    await expect(page.locator('meta[http-equiv="Content-Security-Policy"]')).toHaveCount(1);
    await expect(page.locator('meta[name="generator"]')).toHaveAttribute('content', /^Astro v/);
  }
  // The notebook pages load both self-hosted fonts; the instrument only the mono.
  await page.goto(`${base}about/`);
  expect(await page.evaluate(async () => {
    await document.fonts.ready;
    return ['600 1rem "Cormorant Garamond"', '700 1rem "JetBrains Mono"'].map(font => document.fonts.check(font));
  })).toEqual([true, true]);
  await page.goto(base);
  await expect(page.locator('[data-runtime-status]')).toHaveText('Running');
  await page.goto(`${base}learn/compare/`);
  await expect(page.locator('[data-lab-status]')).toContainText('Comparison lab ready');
  await page.getByRole('button', { name: 'Start comparison', exact: true }).click();
  await expect(page.getByRole('status')).toHaveText('Comparison complete.');
  await page.getByText('Save, share, or download', { exact: true }).click();
  const download = page.waitForEvent('download');
  await page.getByRole('button', { name: 'Export both runs (CSV)' }).click();
  expect((await download).suggestedFilename()).toMatch(/\.csv$/);
  await page.goto(`${base}catalog/small-bodies/`);
  await page.getByRole('searchbox', { name: 'Name, designation, or SPK ID' }).fill('433');
  await page.getByRole('button', { name: 'Search catalog', exact: true }).click();
  await expect(page.getByRole('button', { name: '433 Eros (A898 PA)', exact: true })).toBeVisible({ timeout: 30000 });
  expect(violations).toEqual([]);
  expect(external).toEqual([]);
  // V17: only builds carrying a valid PUBLIC_GA_ID load the analytics bootstrap,
  // and even then Consent Mode v2 keeps gtag.js unloaded until the visitor accepts.
  const analyticsBuild = /^G-[A-Z0-9]+$/.test(process.env.PUBLIC_GA_ID ?? '');
  if (analyticsBuild) {
    await expect(page.locator('script[data-ga-id]')).toHaveCount(1);
    await expect(page.locator('#analytics-consent')).toBeVisible();
    expect(analyticsRequests).toEqual([]);
    await page.getByRole('button', { name: 'Accept', exact: true }).click();
    await expect(page.locator('#analytics-consent')).toBeHidden();
    expect(analyticsRequests.some(url => url.startsWith('https://www.googletagmanager.com/gtag/js?id='))).toBe(true);
  } else {
    await expect(page.locator('script[data-ga-id]')).toHaveCount(0);
    await expect(page.locator('#analytics-consent')).toHaveCount(0);
    expect(analyticsRequests).toEqual([]);
  }
});

test('the meta CSP actively blocks inline scripts, eval, and third-party fetches/scripts', async ({ page }) => {
  await page.addInitScript(() => {
    (window as unknown as { __cspEvents: { directive: string; uri: string }[] }).__cspEvents = [];
    document.addEventListener('securitypolicyviolation', event => {
      (window as unknown as { __cspEvents: { directive: string; uri: string }[] }).__cspEvents.push({
        directive: event.violatedDirective,
        uri: event.blockedURI
      });
    });
  });
  await page.goto(`${base}about/`);

  const result = await page.evaluate(async () => {
    const win = window as unknown as { __inlineRan?: boolean; __evalRan?: boolean; __cspEvents: { directive: string; uri: string }[] };
    const inline = document.createElement('script');
    inline.textContent = 'window.__inlineRan = true;';
    document.head.append(inline);

    // Run eval / new Function inside a page timer callback so Chromium applies
    // the document's real CSP rather than CDP Runtime.evaluate's unsafe-eval exemption.
    const evalChecks = await new Promise<{ evalBlocked: boolean; fnBlocked: boolean }>(resolve => {
      setTimeout(() => {
        let evalBlocked = false;
        try {
          (0, eval)('window.__evalRan = true;');
        } catch {
          evalBlocked = true;
        }

        let fnBlocked = false;
        try {
          new Function('window.__evalRan = true;')();
        } catch {
          fnBlocked = true;
        }
        resolve({ evalBlocked, fnBlocked });
      }, 0);
    });
    const { evalBlocked, fnBlocked } = evalChecks;

    let fetchBlocked = false;
    try {
      await fetch('https://evil.invalid/blocked.json');
    } catch {
      fetchBlocked = true;
    }

    const thirdPartyScript = new Promise<boolean>(resolve => {
      const s = document.createElement('script');
      s.src = 'https://evil.invalid/blocked.js';
      s.onload = () => resolve(false);
      s.onerror = () => resolve(true);
      document.head.append(s);
    });
    const scriptBlocked = await thirdPartyScript;
    await new Promise(resolve => setTimeout(resolve, 50));
    return {
      inlineRan: Boolean(win.__inlineRan),
      evalRan: Boolean(win.__evalRan),
      evalBlocked,
      fnBlocked,
      fetchBlocked,
      scriptBlocked,
      events: win.__cspEvents
    };
  });

  expect(result.inlineRan).toBe(false);
  expect(result.evalRan).toBe(false);
  expect(result.evalBlocked).toBe(true);
  expect(result.fnBlocked).toBe(true);
  expect(result.fetchBlocked).toBe(true);
  expect(result.scriptBlocked).toBe(true);
  expect(result.events.some(e => e.directive.startsWith('script-src') && e.uri === 'inline')).toBe(true);
  expect(result.events.some(e => e.directive.startsWith('script-src') && e.uri === 'eval')).toBe(true);
  expect(result.events.some(e => e.directive.startsWith('connect-src') && e.uri.includes('evil.invalid'))).toBe(true);
  expect(result.events.some(e => e.directive.startsWith('script-src') && e.uri.includes('evil.invalid'))).toBe(true);
});

test('untrusted XSS payloads in deep links, compare revision, sessionStorage, and redirects never execute', async ({ page }) => {
  const payload = '<img src=x onerror="window.__xss=1">';
  const encoded = encodeURIComponent(payload);

  await page.goto(`${base}?body=${encoded}&scene=${encoded}&lesson=${encoded}&at=${encoded}&from=${encoded}&fov=${encoded}`);
  await expect(page.locator('[data-runtime-status]')).toHaveText('Running');
  expect(await page.evaluate(() => Boolean((window as unknown as { __xss?: boolean }).__xss))).toBe(false);
  await expect(page.locator('img[src="x"]')).toHaveCount(0);

  await page.goto(`${base}learn/compare/?lab=${encodeURIComponent('SOLAR_LAB_V1 circular 1 verlet 300 none verlet 150 none 3600 86400')}&revision=${encoded}`);
  await expect(page.locator('[data-lab-status]')).toContainText('unrecognized revision');
  expect(await page.evaluate(() => Boolean((window as unknown as { __xss?: boolean }).__xss))).toBe(false);
  await expect(page.locator('img[src="x"]')).toHaveCount(0);

  // Untrusted experiment body name via sessionStorage stays text-only.
  await page.goto(base);
  await expect(page.locator('[data-runtime-status]')).toHaveText('Running');
  const manifestHash = await page.evaluate(async url => (await (await fetch(url)).json()).sourceSha256, `${base}catalog/manifest.json`);
  const xssExperiment = JSON.stringify({
    text: `SOLAR_EXPERIMENT_V1 2461200.5\n20000001\t${payload}\t2.55\t0.08\t10.6\t80\t73\t2461000\t9.38e20\t469730\t0\t0\n`,
    snapshot: manifestHash,
    count: 1
  });
  await page.evaluate(value => sessionStorage.setItem('solar-catalog-experiment', value), xssExperiment);
  await page.goto(`${base}?experiment=1`);
  await expect(page.locator('[data-runtime-status]')).toHaveText('Running');
  await page.getByRole('button', { name: 'Start prepared experiment', exact: true }).click();
  await expect(page.locator('[data-experiment-status]')).toContainText('Catalog experiment started');
  expect(await page.evaluate(() => Boolean((window as unknown as { __xss?: boolean }).__xss))).toBe(false);
  await expect(page.locator('img[src="x"]')).toHaveCount(0);

  // Retired redirect preserves query without executing payloads.
  await page.goto(`${base}simulator/?body=${encoded}#${encoded}`);
  await expect(page).toHaveURL(new RegExp(`${base}\\?body=`));
  expect(await page.evaluate(() => Boolean((window as unknown as { __xss?: boolean }).__xss))).toBe(false);
});

test('oversized or malformed session experiments are rejected visibly before reaching C', async ({ page }) => {
  await page.goto(base);
  await expect(page.locator('[data-runtime-status]')).toHaveText('Running');
  for (const [stored, message] of [
    [JSON.stringify({ text: `SOLAR_EXPERIMENT_V1 2461200.5\n${'x'.repeat(20000)}`, snapshot: 'abc', count: 1 }), 'too large'],
    ['{"text":', 'could not be read']
  ]) {
    await page.evaluate(value => sessionStorage.setItem('solar-catalog-experiment', value), stored);
    await page.goto(`${base}?experiment=1`);
    await expect(page.locator('[data-experiment-status]')).toContainText(message);
    await expect(page.locator('[data-experiment-status]')).not.toContainText('Error:');
    await page.getByRole('button', { name: 'Start prepared experiment' }).click();
    await expect(page.locator('[data-experiment-status]')).toContainText('Choose bodies in the small-body atlas first.');
    await expect(page.locator('[data-runtime-status]')).not.toContainText('Runtime error');
  }
});

test('without Web Crypto the catalog explains the HTTPS requirement instead of skipping integrity checks', async ({ page }) => {
  // Plain-HTTP LAN previews expose no crypto.subtle; emulate that here.
  await page.addInitScript(() => Object.defineProperty(Crypto.prototype, 'subtle', { get: () => undefined }));
  const shards: string[] = [];
  page.on('request', request => { if (request.url().includes('.json.gz')) shards.push(request.url()); });
  await page.goto(`${base}catalog/small-bodies/`);
  await expect(page.locator('[data-search-status]')).toContainText('HTTPS or http://localhost');
  await expect(page.getByRole('button', { name: 'Search catalog', exact: true })).toBeDisabled();
  expect(shards).toEqual([]);
});

test('the 404 page is an Astro page on the shared layout with working base-absolute links', async ({ page }) => {
  const violations = await watchPolicy(page);
  await page.goto(`${base}404.html`);
  await expect(page.locator('meta[name="generator"]')).toHaveAttribute('content', /^Astro v/);
  await expect(page.locator('meta[name="robots"]')).toHaveAttribute('content', 'noindex');
  await expect(page.locator('link[rel="canonical"]')).toHaveCount(0);
  await expect(page.getByRole('heading', { name: 'Not found.' })).toBeVisible();
  await page.getByRole('main').getByRole('link', { name: 'Catalog', exact: true }).click();
  await expect(page).toHaveURL(new RegExp(`${base}catalog/$`));
  expect(violations).toEqual([]);
});

test('the historic runtime URL is an Astro page that forwards to the simulator', async ({ page }) => {
  const violations = await watchPolicy(page);
  await page.goto(`${base}wasm/solar-system-simulator.html`);
  await expect(page).toHaveURL(new RegExp(`${base}$`));
  await expect(page.locator('[data-runtime-status]')).toHaveText('Running');
  expect(violations).toEqual([]);
});

// SPEC A99: retired URLs forward to their new home and keep the query and
// fragment, so shared ?body= links and section anchors still land.
test('retired URLs forward with their query and fragment intact', async ({ page }) => {
  const violations = await watchPolicy(page);
  await page.goto(`${base}simulator/?body=titan`);
  await expect(page).toHaveURL(new RegExp(`${base}\\?body=titan$`));
  await expect(page.locator('[data-runtime-controls]')).toContainText('Selected body: Titan;');
  await page.goto(`${base}body-catalog/#phobos`);
  await expect(page).toHaveURL(new RegExp(`${base}catalog/#phobos$`));
  await page.goto(`${base}physics/`);
  await expect(page).toHaveURL(new RegExp(`${base}about/#model$`));
  await expect(page.locator('#model')).toBeInViewport();
  await page.goto(`${base}docs/controls/`);
  await expect(page).toHaveURL(new RegExp(`${base}about/#controls$`));
  expect(violations).toEqual([]);
});
