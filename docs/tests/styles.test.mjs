import assert from 'node:assert/strict';
import { readFileSync, readdirSync, statSync } from 'node:fs';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import test from 'node:test';

const root = fileURLToPath(new URL('..', import.meta.url));
const stripCssComments = css => css.replace(/\/\*[\s\S]*?\*\//g, '');

function files(dir) {
  return readdirSync(dir).flatMap(name => {
    const path = join(dir, name);
    return statSync(path).isDirectory() ? files(path) : [path];
  });
}

// An undefined custom property silently computes to its initial value: the
// redesign once left page styles pointing at retired tokens, which made text
// cream-on-cream and removed keyboard focus outlines.
test('every CSS custom property the site uses is defined in global.css', () => {
  const global = stripCssComments(readFileSync(join(root, 'public/styles/global.css'), 'utf8'));
  const defined = new Set([...global.matchAll(/(--[a-z0-9-]+)\s*:/g)].map(match => match[1]));
  const sources = [join(root, 'public/styles/global.css'), ...files(join(root, 'src')).filter(path => /\.(astro|css|ts)$/.test(path))];
  const missing = sources.flatMap(path => [...stripCssComments(readFileSync(path, 'utf8')).matchAll(/var\((--[a-z0-9-]+)\s*[,)]/g)]
    .filter(match => !defined.has(match[1]))
    .map(match => `${path.slice(root.length)}: ${match[1]}`));
  assert.deepEqual(missing, []);
});

test('instrument styles preserve readable labels, WCAG control borders, reduced-motion pseudo-elements, and touch targets', () => {
  const global = stripCssComments(readFileSync(join(root, 'public/styles/global.css'), 'utf8'));
  assert.doesNotMatch(global, /0\.6875rem/);
  assert.match(global, /--control-line\s*:/);
  assert.match(global, /cormorant-garamond-italic-latin\.woff2/);
  assert.match(global, /@media\s*\(prefers-reduced-motion:\s*reduce\)\s*\{\s*\*,\s*\*::before,\s*\*::after\b/);
  assert.match(global, /@media\s*\(pointer:\s*coarse\)\s*\{[\s\S]*?\.site-header\s+nav\s+a[\s\S]*?min-height:\s*2\.75rem/);
  assert.match(global, /\.date-form label\s*\{[^}]*0\.75rem/);
  assert.match(global, /\.group-label\s*\{[^}]*0\.75rem/);
  assert.match(global, /\.hud\s*\{[^}]*text-shadow:/);
  assert.doesNotMatch(global, /\[data-open-panel="keys-panel"\]\s*\{[^}]*display:\s*none/);
});
