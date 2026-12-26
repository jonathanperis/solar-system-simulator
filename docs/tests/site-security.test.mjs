import assert from 'node:assert/strict';
import test from 'node:test';
import { readFile } from 'node:fs/promises';
import vm from 'node:vm';
import { contentSecurityPolicy, isValidGaId } from '../src/lib/csp.ts';
import { withBase } from '../src/lib/site.ts';

const directives = policy => Object.fromEntries(policy.split(';').map(part => part.trim().split(/\s+/)).map(([name, ...sources]) => [name, sources]));

test('analytics-free builds enforce all 12 strict directives with no third-party origins', () => {
  const raw = contentSecurityPolicy(false);
  const policy = directives(raw);
  assert.deepEqual(policy, {
    'default-src': ["'self'"],
    'script-src': ["'self'", "'wasm-unsafe-eval'"],
    'style-src': ["'self'"],
    'img-src': ["'self'"],
    'font-src': ["'self'"],
    'connect-src': ["'self'"],
    'worker-src': ["'self'"],
    'frame-src': ["'none'"],
    'media-src': ["'none'"],
    'object-src': ["'none'"],
    'base-uri': ["'self'"],
    'form-action': ["'self'"]
  });
  assert.ok(!raw.includes('google'));
  assert.ok(!/unsafe-inline|unsafe-eval'|\*/.test(raw.replace("'wasm-unsafe-eval'", '')));
});

test('V17 analytics builds add only the literal documented Google Analytics hosts', () => {
  const policy = directives(contentSecurityPolicy(true));
  assert.deepEqual(policy['default-src'], ["'self'"]);
  assert.deepEqual(policy['script-src'], ["'self'", "'wasm-unsafe-eval'", 'https://www.googletagmanager.com']);
  assert.deepEqual(policy['connect-src'], [
    "'self'",
    'https://*.google-analytics.com',
    'https://*.analytics.google.com',
    'https://*.googletagmanager.com'
  ]);
  assert.deepEqual(policy['img-src'], [
    "'self'",
    'https://*.google-analytics.com',
    'https://*.googletagmanager.com'
  ]);
  assert.deepEqual(policy['style-src'], ["'self'"]);
  assert.deepEqual(policy['font-src'], ["'self'"]);
  assert.deepEqual(policy['worker-src'], ["'self'"]);
  assert.deepEqual(policy['frame-src'], ["'none'"]);
  assert.deepEqual(policy['media-src'], ["'none'"]);
  assert.deepEqual(policy['object-src'], ["'none'"]);
  assert.deepEqual(policy['base-uri'], ["'self'"]);
  assert.deepEqual(policy['form-action'], ["'self'"]);
});

test('isValidGaId and withBase validate inputs strictly', () => {
  for (const ok of ['G-TEST000000', 'G-1A2B3C4D5E', 'G-0']) assert.equal(isValidGaId(ok), true, ok);
  for (const bad of ['', '   ', ' G-ABC123 ', 'G-abc123', 'UA-12345-1', 'G-1&x=2', 'G-1<script>', undefined, null, 42]) {
    assert.equal(isValidGaId(bad), false, String(bad));
  }
  assert.equal(withBase('/solar-system-simulator/', 'learn/'), '/solar-system-simulator/learn/');
  assert.equal(withBase('/solar-system-simulator/', 'http-notes/'), '/solar-system-simulator/http-notes/');
  assert.equal(withBase('/solar-system-simulator/', '#model'), '#model');
  assert.equal(withBase('/solar-system-simulator/', 'https://example.test/x'), 'https://example.test/x');
  assert.equal(withBase('/solar-system-simulator/', 'HTTP://example.test/x'), 'HTTP://example.test/x');
});

test('analytics.js enforces Consent Mode v2 and rejects malformed GA IDs', async () => {
  const source = await readFile(new URL('../public/scripts/analytics.js', import.meta.url), 'utf8');
  class MockElement {
    constructor(attrs = {}) {
      this.attrs = attrs;
      this.hidden = true;
      this.listeners = {};
      this.focused = false;
    }
    getAttribute(name) { return this.attrs[name] ?? null; }
    closest() { return this.closestTarget ?? null; }
    addEventListener(type, fn) { (this.listeners[type] ||= []).push(fn); }
    dispatch(type, event = {}) { for (const fn of this.listeners[type] || []) fn(event); }
    focus() { this.focused = true; }
  }
  const run = (gaId, initialStorage = null, initialCookie = '') => {
    const appended = [];
    const storage = new Map();
    if (initialStorage !== null) storage.set('jonathanperis.analytics-consent', initialStorage);
    const banner = new MockElement();
    const firstBtn = new MockElement({ 'data-consent': 'granted' });
    banner.querySelector = () => firstBtn;
    const settingsBtn = new MockElement();
    const doc = {
      currentScript: gaId === null ? null : { dataset: { gaId } },
      cookie: initialCookie,
      createElement: tag => ({ tag, async: false, src: '' }),
      head: { append: node => appended.push(node) },
      getElementById: id => (id === 'analytics-consent' ? banner : null),
      querySelectorAll: sel => (sel === '[data-analytics-settings]' ? [settingsBtn] : []),
    };
    const win = { dataLayer: undefined, gtag: undefined };
    const context = vm.createContext({
      window: win,
      document: doc,
      Element: MockElement,
      HTMLElement: MockElement,
      Date,
      encodeURIComponent,
      location: { hostname: 'jonathanperis.dev' },
      localStorage: {
        getItem: key => (storage.has(key) ? storage.get(key) : null),
        setItem: (key, value) => storage.set(key, value),
      },
    });
    vm.runInContext(source, context);
    return { appended, win, banner, firstBtn, settingsBtn, storage, doc };
  };

  // First visit: default denied, banner shown, zero external scripts requested.
  const first = run('G-TEST000000');
  assert.equal(first.appended.length, 0);
  assert.equal(first.banner.hidden, false);
  assert.equal(first.win.gtag, undefined);
  assert.equal(first.settingsBtn.hidden, false);
  assert.equal(Array.isArray(first.win.dataLayer), true);
  assert.equal(first.win.dataLayer[0][0], 'consent');
  assert.equal(first.win.dataLayer[0][1], 'default');
  assert.equal(first.win.dataLayer[0][2].analytics_storage, 'denied');

  // Accepting stores 'granted', hides banner, defines window.gtag, and appends gtag.js.
  const acceptTarget = new MockElement({ 'data-consent': 'granted' });
  acceptTarget.closestTarget = acceptTarget;
  first.banner.dispatch('click', { target: acceptTarget });
  assert.equal(first.storage.get('jonathanperis.analytics-consent'), 'granted');
  assert.equal(first.banner.hidden, true);
  assert.equal(typeof first.win.gtag, 'function');
  assert.equal(first.appended.length, 1);
  assert.equal(first.appended[0].async, true);
  assert.equal(first.appended[0].src, 'https://www.googletagmanager.com/gtag/js?id=G-TEST000000');

  // Declining after accept removes window.gtag and expires _ga cookies.
  const declineTarget = new MockElement({ 'data-consent': 'denied' });
  declineTarget.closestTarget = declineTarget;
  first.doc.cookie = '_ga=GA1.1.123; _ga_TEST=GS1.1';
  first.banner.dispatch('click', { target: declineTarget });
  assert.equal(first.storage.get('jonathanperis.analytics-consent'), 'denied');
  assert.equal(first.win.gtag, undefined);
  assert.match(first.doc.cookie, /max-age=0/);

  // Re-accepting in the same page restores window.gtag without loading gtag.js twice.
  first.banner.dispatch('click', { target: acceptTarget });
  assert.equal(first.storage.get('jonathanperis.analytics-consent'), 'granted');
  assert.equal(typeof first.win.gtag, 'function');
  assert.equal(first.appended.length, 1);

  // Remembered 'denied' clears pre-existing _ga cookies without loading gtag.js.
  const deniedReturning = run('G-TEST000000', 'denied', '_ga=GA1.1.999');
  assert.equal(deniedReturning.appended.length, 0);
  assert.equal(deniedReturning.win.gtag, undefined);
  assert.equal(deniedReturning.banner.hidden, true);
  assert.match(deniedReturning.doc.cookie, /max-age=0/);

  // First-visit Decline clears pre-existing _ga cookies without loading gtag.js.
  const firstVisitDecline = run('G-TEST000000', null, '_ga=GA1.1.999');
  firstVisitDecline.banner.dispatch('click', { target: declineTarget });
  assert.equal(firstVisitDecline.appended.length, 0);
  assert.equal(firstVisitDecline.win.gtag, undefined);
  assert.match(firstVisitDecline.doc.cookie, /max-age=0/);

  // Opening via settings focuses Accept; Escape hides banner and returns focus.
  firstVisitDecline.settingsBtn.dispatch('click');
  assert.equal(firstVisitDecline.banner.hidden, false);
  assert.equal(firstVisitDecline.firstBtn.focused, true);
  firstVisitDecline.banner.dispatch('keydown', { key: 'Escape' });
  assert.equal(firstVisitDecline.banner.hidden, true);
  assert.equal(firstVisitDecline.settingsBtn.focused, true);

  // Late gtag.js onload after switching to 'denied' clears _ga cookies again.
  const race = run('G-TEST000000');
  race.banner.dispatch('click', { target: acceptTarget });
  assert.equal(race.appended.length, 1);
  assert.equal(typeof race.appended[0].onload, 'function');
  race.banner.dispatch('click', { target: declineTarget });
  race.doc.cookie = '_ga=GA1.1.late';
  race.appended[0].onload();
  assert.match(race.doc.cookie, /max-age=0/);

  // Returning visitor with saved 'granted' auto-loads gtag.js without showing banner.
  const returning = run('G-TEST000000', 'granted');
  assert.equal(returning.banner.hidden, true);
  assert.equal(returning.appended.length, 1);
  assert.equal(returning.appended[0].src, 'https://www.googletagmanager.com/gtag/js?id=G-TEST000000');

  // Malformed IDs are rejected before touching dataLayer or banner.
  for (const bad of [null, '', 'G-123&evil=1', 'javascript:alert(1)', 'G-123" onerror="x']) {
    const rejected = run(bad);
    assert.deepEqual(rejected.appended, [], `should reject ${bad}`);
    assert.equal(rejected.win.gtag, undefined);
    assert.equal(rejected.banner.hidden, true);
  }
});

test('forward.js preserves same-origin query/hash and blocks cross-origin redirects', async () => {
  const source = await readFile(new URL('../public/scripts/forward.js', import.meta.url), 'utf8');
  const run = (href, target) => {
    const u = new URL(href);
    const replaced = [];
    const context = vm.createContext({
      URL,
      location: {
        href: u.href,
        origin: u.origin,
        search: u.search,
        hash: u.hash,
        replace: next => replaced.push(next)
      },
      document: {
        currentScript: target === null ? null : { getAttribute: name => name === 'data-target' ? target : null }
      }
    });
    vm.runInContext(source, context);
    return replaced;
  };

  assert.deepEqual(
    run('https://site.test/solar-system-simulator/simulator/?body=titan#view', '/solar-system-simulator/'),
    ['https://site.test/solar-system-simulator/?body=titan#view']
  );
  assert.deepEqual(
    run('https://site.test/solar-system-simulator/physics/?x=1#old', '/solar-system-simulator/about/#model'),
    ['https://site.test/solar-system-simulator/about/?x=1#model']
  );
  assert.deepEqual(run('https://site.test/solar-system-simulator/simulator/', null), []);
  assert.deepEqual(run('https://site.test/solar-system-simulator/simulator/', 'https://evil.test/phish'), []);
  assert.deepEqual(run('https://site.test/solar-system-simulator/simulator/', '//evil.test/phish'), []);
  assert.deepEqual(run('https://site.test/solar-system-simulator/simulator/', 'javascript:alert(1)'), []);
});
