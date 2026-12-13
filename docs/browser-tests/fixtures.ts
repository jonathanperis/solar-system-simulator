import { test as base, expect, type Page } from '@playwright/test';

/**
 * Hosts the deployed analytics bootstrap may contact (see src/lib/csp.ts).
 * Canonical main builds embed PUBLIC_GA_ID, so their browser tests load the
 * gtag loader too. Every test stubs those requests: CI must never send real
 * page views, and the outcome must not depend on Google being reachable.
 */
export const analyticsUrl = /^https:\/\/([a-z0-9-]+\.)*(googletagmanager\.com|google-analytics\.com|analytics\.google\.com)\//;

export const test = base.extend<{
  analyticsRequests: string[];
  allowPageErrors: boolean;
  pageErrors: string[];
}>({
  allowPageErrors: [false, { option: true }],
  analyticsRequests: [async ({ context }, use) => {
    const requests: string[] = [];
    // The request only reaches this handler if the page CSP allowed it, so
    // recording it also proves the policy admits the analytics loader.
    await context.route(analyticsUrl, route => {
      requests.push(route.request().url());
      return route.fulfill({ status: 204, body: '' });
    });
    await use(requests);
  }, { auto: true }],
  pageErrors: [async ({ page, allowPageErrors }, use) => {
    const errors: string[] = [];
    page.on('pageerror', error => errors.push(error.message));
    await use(errors);
    if (!allowPageErrors) {
      expect(errors, `unexpected uncaught pageerror(s): ${errors.join(' | ')}`).toEqual([]);
    }
  }, { auto: true }]
});

/** Wait for `count` real browser animation frames instead of flaky wall-clock delays. */
export async function waitFrames(page: Page, count = 2): Promise<void> {
  await page.evaluate(n => new Promise<void>(resolve => {
    let remaining = Math.max(1, n);
    const step = () => {
      if (--remaining <= 0) resolve();
      else requestAnimationFrame(step);
    };
    requestAnimationFrame(step);
  }), count);
}

/** Verify at least one visible text node exists and all computed font sizes are >= minPx. */
export async function assertReadableFontSizes(page: Page, label: string, minPx = 12): Promise<void> {
  const sizes = await page.evaluate(() => [...document.querySelectorAll('body *')]
    .filter(element => element.checkVisibility() && [...element.childNodes].some(node => node.nodeType === 3 && node.textContent!.trim()))
    .map(element => parseFloat(getComputedStyle(element).fontSize)));
  expect(sizes.length, `visible text elements (${label})`).toBeGreaterThan(0);
  expect(Math.min(...sizes), `smallest visible text (${label})`).toBeGreaterThanOrEqual(minPx);
}

export { expect };
