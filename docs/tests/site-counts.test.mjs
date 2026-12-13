import assert from 'node:assert/strict';
import test from 'node:test';
import { readdir, readFile } from 'node:fs/promises';
import {
  coreBodyCount,
  didymosMoonCount,
  familyMoonCount,
  formatCount,
  jovianMoonCount,
  neptunianMoonCount,
  patroclusMoonCount,
  plutonianMoonCount,
  saturnianMoonCount,
  smallBodyCatalogCount,
  totalBodyCount,
  uranianMoonCount
} from '../src/lib/siteCounts.ts';
import { implementedBodies, mainSceneBodies } from '../src/lib/bodies.ts';
import manifest from '../public/catalog/manifest.json' with { type: 'json' };

// Literals such as "1,564,244" are matched verbatim, not as patterns.
const escapeRegExp = text => text.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');

test('page copy derives scene and all seven family counts from data instead of literals', async () => {
  assert.equal(coreBodyCount, mainSceneBodies.length);
  assert.equal(totalBodyCount, implementedBodies.length);
  assert.equal(familyMoonCount, implementedBodies.filter(body => body.kind === 'Moon' && body.scene !== 'core').length);
  const moonsOf = parent => implementedBodies.filter(body => body.parent === parent).length;
  assert.equal(jovianMoonCount, moonsOf('Jupiter'));
  assert.equal(saturnianMoonCount, moonsOf('Saturn'));
  assert.equal(uranianMoonCount, moonsOf('Uranus'));
  assert.equal(neptunianMoonCount, moonsOf('Neptune'));
  assert.equal(plutonianMoonCount, moonsOf('Pluto'));
  assert.equal(didymosMoonCount, moonsOf('Didymos'));
  assert.equal(patroclusMoonCount, moonsOf('Patroclus'));
  assert.equal(smallBodyCatalogCount, manifest.count);
  const familyCounts = [jovianMoonCount, saturnianMoonCount, uranianMoonCount, neptunianMoonCount, plutonianMoonCount];
  const literals = [
    String(totalBodyCount),
    String(familyMoonCount),
    formatCount(smallBodyCatalogCount),
    String(smallBodyCatalogCount),
    `${coreBodyCount}-body`,
    ...familyCounts.flatMap(count => [`${count}-moon`, `${count} moons`])
  ];
  const pages = (await readdir(new URL('../src/', import.meta.url), { recursive: true })).filter(file => file.endsWith('.astro'));
  assert.ok(pages.length > 10);
  for (const file of pages) {
    const source = await readFile(new URL(`../src/${file}`, import.meta.url), 'utf8');
    for (const literal of literals) assert.ok(!new RegExp(`(^|[^0-9.,A-Za-z])${escapeRegExp(literal)}([^0-9,A-Za-z]|$)`).test(source), `${file} hard-codes ${literal}`);
  }
});
