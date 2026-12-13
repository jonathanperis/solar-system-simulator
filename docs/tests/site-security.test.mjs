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

test('analytics.js executes cleanly in an isolated mock and rejects malformed GA IDs', async () => {
  const source = await readFile(new URL('../public/scripts/analytics.js', import.meta.url), 'utf8');
  const run = gaId => {
    const appended = [];
    const win = {};
    const context = vm.createContext({
      window: win,
      Date,
      encodeURIComponent,
      document: {
        currentScript: gaId === null ? null : { dataset: { gaId } },
        createElement: tag => ({ tag, async: false, src: '' }),
        head: { append: node => appended.push(node) }
      }
    });
    vm.runInContext(source, context);
    return { appended, win };
  };

  const valid = run('G-TEST000000');
  assert.equal(valid.appended.length, 1);
  assert.equal(valid.appended[0].async, true);
  assert.equal(valid.appended[0].src, 'https://www.googletagmanager.com/gtag/js?id=G-TEST000000');
  assert.equal(Array.isArray(valid.win.dataLayer), true);
  assert.equal(valid.win.dataLayer.length, 2);

  for (const bad of [null, '', 'G-lower', 'G-123&evil=1', 'javascript:alert(1)', 'G-123" onerror="x']) {
    const rejected = run(bad);
    assert.deepEqual(rejected.appended, [], `should reject ${bad}`);
    assert.equal(rejected.win.gtag, undefined);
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
