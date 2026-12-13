import assert from 'node:assert/strict';
import test from 'node:test';

import { familySceneBodies, implementedBodies, mainSceneBodies, plannedBodies } from '../src/lib/bodies.ts';

test('the catalog lists the main scene, then each system’s small moons', () => {
  assert.equal(mainSceneBodies.length, 36);
  // Main scene, then each system's small moons, plus the Didymos and
  // Patroclus binaries.
  assert.equal(implementedBodies.length, 36 + 111 + 284 + 24 + 15 + 4 + 2 + 2);
  const jupiter = implementedBodies[9];
  assert.equal(jupiter.slug, 'jupiter');
  assert.equal(jupiter.name, 'Jupiter');
  assert.equal(jupiter.kind, 'Planet');
  assert.equal(jupiter.parent, 'Sun');
  assert.equal(jupiter.scene, 'core');
  assert.deepEqual(mainSceneBodies.slice(32).map(body => body.name), ['Ceres', 'Eris', 'Haumea', 'Makemake']);
  assert.ok(mainSceneBodies.slice(32).every(body => body.kind === 'Dwarf planet' && body.parent === 'Sun' && body.scene === 'core' && body.group === 'Dwarf planets'));
  assert.equal(new Set(implementedBodies.map(body => body.slug)).size, implementedBodies.length);
  assert.deepEqual(plannedBodies, []);
});

test('the main scene keeps the large bodies and family scenes hold every moon', () => {
  assert.equal(mainSceneBodies[14].name, 'Saturn');
  assert.deepEqual(mainSceneBodies.filter(body => body.kind === 'Moon' && !['Earth', 'Mars'].includes(body.parent)).map(body => body.name),
    ['Io', 'Europa', 'Ganymede', 'Callisto', 'Mimas', 'Enceladus', 'Tethys', 'Dione', 'Rhea', 'Titan', 'Iapetus',
      'Ariel', 'Umbriel', 'Titania', 'Oberon', 'Miranda', 'Triton', 'Charon']);
  assert.equal(mainSceneBodies[30].kind, 'Dwarf planet');
  assert.ok(mainSceneBodies.every(body => body.scene === 'core'));
  const counts = { Jupiter: 115, Saturn: 291, Uranus: 29, Neptune: 16, Pluto: 5, Didymos: 1, Patroclus: 1 };
  for (const [planet, count] of Object.entries(counts)) {
    const scene = familySceneBodies(planet);
    // Pluto, Didymos and Patroclus are not planets: they sit at index 9 before their moons.
    const first = ['Pluto', 'Didymos', 'Patroclus'].includes(planet) ? 10 : 9;
    assert.equal(scene.length, first + count);
    assert.deepEqual(scene.slice(0, 9).map(body => body.name),
      ['Sun', 'Mercury', 'Venus', 'Earth', 'Mars', 'Jupiter', 'Saturn', 'Uranus', 'Neptune']);
    if (first === 10) assert.equal(scene[9].name, planet);
    // Every small moon is reachable: it lives only in its family scene.
    assert.ok(scene.slice(first).every(body => body.parent === planet && (body.scene === 'core' || body.scene === `${planet.toLowerCase()}-system`)));
  }
});

test('every moon across all seven satellite systems has a unique anchor, group, and explicit data quality', () => {
  const expected = {
    Jupiter: { total: 115, major: 4 },
    Saturn: { total: 291, major: 7 },
    Uranus: { total: 29, major: 5 },
    Neptune: { total: 16, major: 1 },
    Pluto: { total: 5, major: 1 },
    Didymos: { total: 1, major: 0 },
    Patroclus: { total: 1, major: 0 }
  };
  for (const [parent, { total, major }] of Object.entries(expected)) {
    const moons = implementedBodies.filter(body => body.parent === parent);
    assert.equal(moons.length, total, `${parent} moon count`);
    assert.equal(new Set(moons.map(body => body.slug)).size, total, `${parent} unique slugs`);
    assert.equal(moons.filter(body => body.scene === 'core').length, major, `${parent} major moons in core`);
    assert.ok(moons.every(body => Boolean(body.group) && body.summary.includes('Mass:') && body.summary.includes('Radius:')), `${parent} provenance`);
  }
  const jovian = implementedBodies.filter(body => body.parent === 'Jupiter');
  assert.equal(jovian.filter(body => body.group === 'Galilean moons').length, 4);
  assert.equal(jovian.filter(body => body.group === 'Inner small moons').length, 4);
  assert.equal(jovian.filter(body => body.group === 'Irregular moons').length, 107);
  assert.equal(jovian.at(-1).name, 'S/2021 J 8');
});
