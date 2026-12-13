import assert from 'node:assert/strict';
import test from 'node:test';
import { readFile } from 'node:fs/promises';
import { createSimulatorModule, firstWaveTextures, loadRuntimeBelt, loadRuntimeFaintStars, loadRuntimeTextures, filterRuntimeBodies, runtimeBodyFilterStatus, moveSelectByKey, routeSimulatorKeyboard, isEditableTarget, toggleHelpPanel, parseSceneLink, resolveStartupPlan, buildDateCopyUrl, parsePreparedExperiment, experimentTextLimitBytes, sceneDate, sceneSecondsAt, sceneSecondsAtDate, clampDateRunSeconds, dateRunMaxSeconds, dateRunNote, dateRunArrived, sceneSecondsAtLink, linkForSceneSeconds, skyFieldAtLink, linkForSkyField, skyReadout, clockNote, speedLabels, findMatches, formatSpacing, formatDistance, formatSpeed, formatMass, formatRadius, formatPeriod, formatFromEarth, runtimeCommands } from '../src/lib/simulator.ts';
import { cometExperimentText, curatedComets, formatCometProvenance, launchCometExperiment } from '../src/lib/comets.ts';
import { errorMessage, downloadText } from '../src/lib/browser.ts';
import { implementedBodies } from '../src/lib/bodies.ts';
import { findSkyEvent, skyEventHref, skyEvents } from '../src/lib/skyEvents.ts';

test('browser form keys and Tab bypass GLFW; canvas Space pauses without scrolling', () => {
  for (const [key, focused, reachesGlfw, cancelled] of [
    ['Tab', true, false, false], ['Tab', false, false, false],
    ['Backspace', false, false, false], ['Backspace', true, false, false], [' ', false, true, false],
    ['v', false, true, false], ['v', true, true, false], [' ', true, true, true]
  ]) {
    const target = new EventTarget();
    let received = false;
    target.addEventListener('keydown', event => routeSimulatorKeyboard(event, focused));
    target.addEventListener('keydown', () => { received = true; });
    const event = new Event('keydown', { cancelable: true });
    event.key = key;
    target.dispatchEvent(event);
    assert.equal(received, reachesGlfw, `${key}, focused=${focused}`);
    assert.equal(event.defaultPrevented, cancelled);
  }
});

test('select arrow and boundary keys use the same change path as pointer selection', () => {
  const changes = [];
  const select = { selectedIndex: 1, options: Array.from({ length: 3 }, () => ({ disabled: false })), dispatchEvent: event => changes.push(event.type) };
  assert.equal(moveSelectByKey(select, 'ArrowDown'), true);
  assert.equal(select.selectedIndex, 2);
  assert.equal(moveSelectByKey(select, 'ArrowDown'), true);
  assert.equal(select.selectedIndex, 2);
  assert.equal(moveSelectByKey(select, 'Home'), true);
  assert.equal(select.selectedIndex, 0);
  assert.equal(moveSelectByKey(select, 'ArrowUp'), true);
  assert.equal(select.selectedIndex, 0);
  assert.equal(moveSelectByKey(select, 'End'), true);
  assert.equal(select.selectedIndex, 2);
  assert.equal(moveSelectByKey(select, 'x'), false);
  assert.deepEqual(changes, ['change', 'change', 'change']);
  select.options[2].disabled = true;
  assert.equal(moveSelectByKey(select, 'End'), true);
  assert.equal(select.selectedIndex, 1);
});

test('C state drives playback, precise SI readouts, asset pairing, and permanent failure state', () => {
  const readouts = Object.fromEntries(['status', 'controls', 'elapsed', 'interval', 'parent', 'distance', 'speed', 'mass', 'radius', 'camera', 'achieved', 'pending']
    .map(key => [key, { textContent: '' }]));
  let modalClosed = false;
  const controls = { panels: [{ disabled: true, closest: () => null }, { disabled: true, closest: () => ({ close: () => { modalClosed = true; } }) }], filterStatus: { textContent: '' }, pause: { textContent: '' }, step: { disabled: true },
    rotate: { attrs: {}, setAttribute(name, value) { this.attrs[name] = value; }, getAttribute(name) { return this.attrs[name] ?? null; } }, body: { value: '', replaceChildren() {} }, speed: { value: '' }, search: { value: '' }, group: { value: '' } };
  const runtime = createSimulatorModule({}, readouts,
    new URL('https://example.test/solar-system-simulator/wasm/solar-system-simulator.js?revision=abc123'), controls);
  assert.equal(runtime.locateFile('solar-system-simulator.wasm'),
    'https://example.test/solar-system-simulator/wasm/solar-system-simulator.wasm?revision=abc123');
  const state = { body: 'Phobos', parent: 'Mars', view: 'Illustrative', cameraTarget: 'Mars', selected: 6,
    paused: true, speedPreset: 0, autoRotate: false, elapsedSeconds: 15, intervalSeconds: 300,
    trailsFailed: false, hasParent: true, distanceM: 9233000, speedMps: 2138, massKg: 1.061834e16,
    radiusM: 11266.7, zoom: 0.5, massQuality: 0, radiusQuality: 0, achievedTimeScale: 864000, pendingSeconds: 43200, shortTimescale: false };
  runtime.reportState(state);
  assert.equal(readouts.status.textContent, 'Paused');
  assert.equal(readouts.elapsed.textContent, '0.0002 d (15 s)');
  assert.equal(readouts.parent.textContent, 'Mars');
  assert.equal(readouts.distance.textContent, '9\u202f233.0\u00a0km');
  assert.equal(readouts.speed.textContent, '2.1380\u00a0km/s');
  assert.equal(readouts.mass.textContent, '1.0618\u00a0×\u00a010¹⁶\u00a0kg');
  assert.equal(readouts.radius.textContent, '11.267\u00a0km');
  assert.equal(controls.body.value, '6');
  assert.equal(controls.speed.value, '0');
  assert.ok(controls.panels.every(panel => !panel.disabled));
  assert.equal(controls.step.disabled, false);
  assert.equal(controls.pause.textContent, 'Resume');
  assert.equal(controls.rotate.getAttribute('aria-checked'), 'false');
  controls.body.value = '7';
  controls.speed.value = '2';
  runtime.reportState(state);
  assert.equal(controls.body.value, '7');
  assert.equal(controls.speed.value, '2');
  runtime.reportState({ ...state, selected: 5, speedPreset: 1 });
  assert.equal(controls.body.value, '5');
  assert.equal(controls.speed.value, '1');
  runtime.reportState({ ...state, paused: false, view: 'Real scale', hasParent: false, parent: 'None' });
  assert.equal(readouts.distance.textContent, 'N/A — no parent');
  assert.equal(readouts.speed.textContent, 'N/A — no parent');
  assert.equal(readouts.radius.textContent, '11.267\u00a0km');
  assert.equal(controls.step.disabled, true);
  runtime.reportState({ ...state, selected: 124, speedPreset: 4, paused: false,
    massKg: 0, radiusM: 0, massQuality: 2, radiusQuality: 2 });
  assert.equal(readouts.mass.textContent, 'Unknown (test particle)');
  assert.equal(readouts.radius.textContent, 'Unknown (marker only)');
  assert.equal(readouts.achieved.textContent, '10.00 days / second');
  assert.equal(readouts.pending.textContent, '0.500 days');
  assert.equal(controls.speed.value, '4');
  runtime.reportState({ ...state, massQuality: 1, radiusQuality: 1 });
  assert.equal(readouts.mass.textContent, '1.0618\u00a0×\u00a010¹⁶\u00a0kg (estimated)');
  assert.equal(readouts.radius.textContent, '11.267\u00a0km (estimated)');
  runtime.onAbort('Unable to load WebAssembly');
  runtime.setStatus('');
  runtime.reportState(state);
  assert.equal(readouts.status.textContent, 'Runtime error: Unable to load WebAssembly');
  assert.ok(controls.panels.every(panel => panel.disabled));
  assert.equal(modalClosed, true);
});

test('body filtering matches provisional names and retains the C selection without selecting a different body', () => {
  const bodies = [{ index: 10, name: 'Io', group: 'Galilean moons' },
    { index: 124, name: 'S/2021 J 8', group: 'Irregular moons' },
    { index: 125, name: 'Saturn', group: 'Planets' }];
  assert.deepEqual(filterRuntimeBodies(bodies, '2021 j', '', 10), bodies.slice(0, 2));
  assert.deepEqual(filterRuntimeBodies(bodies, '', 'Galilean moons', 10), [bodies[0]]);
  assert.deepEqual(filterRuntimeBodies(bodies, 'missing', '', 124), [bodies[1]]);
  assert.deepEqual(filterRuntimeBodies(bodies, 'saturn', 'Planets', 125), [bodies[2]]);
  assert.equal(runtimeBodyFilterStatus(bodies, 'missing', '', 124), 'No matching bodies. S/2021 J 8 remains selected.');
  assert.equal(runtimeBodyFilterStatus(bodies, 'saturn', '', 10), '1 matching body. Io remains selected.');
  assert.equal(runtimeBodyFilterStatus(bodies, '', 'Planets', 125), '1 matching body.');
});

test('lesson diagnostics distinguish physical units, normalized energy, and editable pending settings', () => {
  const keys = ['status', 'scene', 'acceleration', 'specificEnergy', 'energy', 'energyChange', 'momentum', 'angularMomentum',
    'integration', 'magnification', 'position', 'velocity'];
  const readouts = Object.fromEntries(keys.map(key => [key, { textContent: '' }]));
  const makeSegment = frame => ({
    dataset: { trailFrame: String(frame) },
    attrs: {},
    setAttribute(name, value) { this.attrs[name] = value; },
    getAttribute(name) { return this.attrs[name] ?? null; }
  });
  const trailFrames = [makeSegment(1), makeSegment(0), makeSegment(2)];
  const controls = { lesson: { value: '' }, scene: { value: '' }, method: { value: '' }, dt: { value: '' }, factor: { value: '' },
    trailFrames,
    step: { textContent: '' }, vectors: { attrs: {}, setAttribute(name, value) { this.attrs[name] = value; }, getAttribute(name) { return this.attrs[name] ?? null; } }, grid: { attrs: {}, setAttribute(name, value) { this.attrs[name] = value; }, getAttribute(name) { return this.attrs[name] ?? null; } }, labels: { attrs: {}, setAttribute(name, value) { this.attrs[name] = value; }, getAttribute(name) { return this.attrs[name] ?? null; } }, orbits: { attrs: {}, setAttribute(name, value) { this.attrs[name] = value; }, getAttribute(name) { return this.attrs[name] ?? null; } }, contact: { textContent: '', hidden: true }, panel: { disabled: false } };
  const runtime = createSimulatorModule({}, readouts, new URL('https://example.test/runtime.js'), controls);
  const state = { lesson: 4, method: 1, dt: 30, ticks: 2, factor: 1.1, acceleration: .002,
    specificEnergy: -1000, energy: -2e28, energyChange: .001, isolated: true, momentum: 0, angularMomentum: 4e34,
    magnification: 12, trailFrame: 1, vectors: true, position: [1, 2, 3], velocity: [4, 5, 6], contactMode: 0 };
  runtime.reportLabState(state);
  assert.match(readouts.integration.textContent, /Euler.*30 s.*2/);
  assert.deepEqual(trailFrames.map(b => b.getAttribute('aria-pressed')), ['true', 'false', 'false']);
  runtime.reportLabState({ ...state, method: 0, trailFrame: 0 });
  assert.match(readouts.integration.textContent, /Velocity-Verlet · 30 s · 2/);
  assert.deepEqual(trailFrames.map(b => b.getAttribute('aria-pressed')), ['false', 'true', 'false']);
  runtime.reportLabState({ ...state, method: 2, trailFrame: 2 });
  assert.match(readouts.integration.textContent, /Yoshida-4 \(4th-order symplectic\) · 30 s · 2/);
  assert.deepEqual(trailFrames.map(b => b.getAttribute('aria-pressed')), ['false', 'false', 'true']);
  assert.match(readouts.energyChange.textContent, /1.000e-3/);
  assert.match(readouts.momentum.textContent, /isolated/);
  assert.equal(controls.lesson.value, '4');
  assert.equal(controls.step.textContent, 'Step +30 s');
  // A128: on/off controls are switches; their names never change.
  assert.equal(controls.grid.getAttribute('aria-checked'), 'true');
  runtime.reportLabState({ ...state, grid: false });
  assert.equal(controls.grid.getAttribute('aria-checked'), 'false');
  assert.equal(controls.labels.getAttribute('aria-checked'), 'true');
  assert.equal(controls.orbits.getAttribute('aria-checked'), 'true');
  runtime.reportLabState({ ...state, orbits: false });
  assert.equal(controls.orbits.getAttribute('aria-checked'), 'false');
  assert.equal(controls.vectors.getAttribute('aria-checked'), 'true');
  controls.factor.value = '1.2';
  runtime.reportLabState(state);
  assert.equal(controls.factor.value, '1.2');
  runtime.reportLabState({ ...state, factor: 1.3, isolated: false });
  assert.equal(controls.factor.value, '1.3');
  assert.match(readouts.momentum.textContent, /fixed-body constraint/);
  // C reports the loaded lesson's lower speed bound and any contact.
  controls.lesson.value = '6';
  runtime.reportLabState({ ...state, lesson: 6, factor: 0.8, minFactor: 0.73, contactSeconds: 0 });
  assert.equal(controls.factor.min, '0.73');
  assert.doesNotMatch(readouts.scene.textContent, /Contact sphere/);
  runtime.reportLabState({ ...state, lesson: 6, factor: 0.8, minFactor: 0.73, contactSeconds: 5400 });
  assert.match(readouts.scene.textContent, /Contact sphere crossed at 5400 s.*coarse-step artifact/);
});

test('recoverable Emscripten stderr is logged without disabling the runtime; fatal paths still fail', () => {
  const readouts = Object.fromEntries(['status', 'controls', 'elapsed', 'interval', 'parent', 'distance', 'speed', 'mass', 'radius', 'camera', 'achieved', 'pending']
    .map(key => [key, { textContent: '' }]));
  const panels = [{ disabled: true, closest: () => null }];
  const controls = { panels, filterStatus: { textContent: '' }, pause: { textContent: '' }, step: { disabled: true },
    rotate: { attrs: {}, setAttribute(name, value) { this.attrs[name] = value; }, getAttribute(name) { return this.attrs[name] ?? null; } }, body: { value: '', replaceChildren() {} }, speed: { value: '' }, search: { value: '' }, group: { value: '' } };
  const runtime = createSimulatorModule({}, readouts, new URL('https://example.test/runtime.js'), controls);
  const logged = [], original = console.warn;
  console.warn = message => logged.push(message);
  try {
    runtime.printErr('wasm streaming compile failed: TypeError: Failed to execute \'compile\' on \'WebAssembly\': Incorrect response MIME type.');
    runtime.printErr('falling back to ArrayBuffer instantiation');
    runtime.printErr('WebGL: INVALID_ENUM: getParameter: invalid parameter name');
  } finally { console.warn = original; }
  assert.equal(logged.length, 3);
  runtime.setStatus('Running...');
  assert.equal(readouts.status.textContent, 'Running...');
  runtime.reportState({ body: 'Sun', parent: 'None', view: 'Illustrative', cameraTarget: 'Sun', selected: 0, paused: false, speedPreset: 1,
    autoRotate: false, elapsedSeconds: 0, intervalSeconds: 300, trailsFailed: false, hasParent: false, distanceM: 0, speedMps: 0,
    massKg: 1.989e30, radiusM: 6.957e8, zoom: 1, massQuality: 0, radiusQuality: 0, achievedTimeScale: 0, pendingSeconds: 0, shortTimescale: false });
  assert.equal(readouts.status.textContent, 'Running');
  assert.equal(panels[0].disabled, false);
  runtime.onExit(0);
  assert.equal(panels[0].disabled, false);
  runtime.onExit(1);
  assert.equal(panels[0].disabled, true);
  assert.equal(readouts.status.textContent, 'Runtime error: The simulator stopped (exit status 1). Reload to restart.');
});

test('prepared catalog experiments are untrusted session data bounded by the C parser limit', async () => {
  const header = await readFile(new URL('../../src/sim/experiment.h', import.meta.url), 'utf8');
  assert.equal(experimentTextLimitBytes, Number(header.match(/#define SOLAR_EXPERIMENT_TEXT_BYTES (\d+)/)[1]));
  const text = 'SOLAR_EXPERIMENT_V1 2461200.5\n20000001\tCeres\n';
  assert.deepEqual(parsePreparedExperiment(JSON.stringify({ text, snapshot: 'abc', count: 1 })), { text, snapshot: 'abc', count: 1 });
  for (const [stored, message] of [
    [null, /No prepared experiment/],
    ['{not json', /could not be read/],
    [JSON.stringify({ text, snapshot: 'abc', count: 17 }), /Invalid prepared experiment/],
    [JSON.stringify({ text, snapshot: 7, count: 1 }), /Invalid prepared experiment/],
    [JSON.stringify({ text: 'SOLAR_LAB_V1 circular', snapshot: 'abc', count: 1 }), /Invalid prepared experiment/],
    [JSON.stringify({ text: text + 'x'.repeat(experimentTextLimitBytes), snapshot: 'abc', count: 1 }), /too large/],
    // Multi-byte UTF-8 counts toward the C byte limit, not JavaScript string length.
    [JSON.stringify({ text: text + 'é'.repeat(experimentTextLimitBytes / 2), snapshot: 'abc', count: 1 }), /too large/]
  ]) assert.throws(() => parsePreparedExperiment(stored), message);
});

test('user-facing messages omit raw error prefixes and downloads revoke their URL later', () => {
  assert.equal(errorMessage(new Error('Catalog snapshot mismatch.')), 'Catalog snapshot mismatch.');
  assert.equal(errorMessage(new TypeError('Failed to fetch')), 'Failed to fetch');
  assert.equal(errorMessage('plain text'), 'plain text');
  const revoked = [], clicked = [], scheduled = [];
  const env = {
    createObjectURL: () => 'blob:fixture', revokeObjectURL: url => revoked.push(url),
    createAnchor: () => ({ href: '', download: '', click() { clicked.push([this.href, this.download]); } }),
    schedule: (callback, delay) => scheduled.push([callback, delay])
  };
  downloadText('a,b\n', 'run.csv', 'text/csv', env);
  assert.deepEqual(clicked, [['blob:fixture', 'run.csv']]);
  assert.deepEqual(revoked, []);
  assert.ok(scheduled[0][1] >= 1000);
  scheduled[0][0]();
  assert.deepEqual(revoked, ['blob:fixture']);
});

test('texture loader keeps fallbacks for failed downloads, bad names and exhausted memory', async t => {
  const files = ['sun.jpg', 'mars.jpg', '../evil.jpg', 'moon.jpg'];
  const writes = [], loads = [];
  let nextPointer = 1024, mallocs = 0;
  const runtime = {
    _solar_web_texture_count: () => files.length,
    ccall: (name, result, types, [slot]) => files[slot],
    // moon.jpg makes the second allocation: simulate exhaustion (malloc returns 0).
    _malloc: bytes => (++mallocs === 2 ? 0 : (nextPointer += bytes)),
    _free: () => {},
    HEAPU8: { set: (bytes, pointer) => writes.push(pointer) },
    _solar_web_load_texture: (slot, pointer, length) => { loads.push([slot, length]); return 1; }
  };
  const realFetch = globalThis.fetch, realWarn = console.warn;
  t.after(() => { globalThis.fetch = realFetch; console.warn = realWarn; });
  const warnings = [];
  globalThis.fetch = async url => String(url).endsWith('mars.jpg')
    ? new Response('', { status: 404 }) : new Response(new Uint8Array([1, 2, 3]));
  console.warn = message => warnings.push(message);
  const canvas = { dataset: {} };
  await loadRuntimeTextures(runtime, canvas, new URL('https://example.test/solar/wasm/runtime.js'));
  assert.equal(canvas.dataset.textures, '1/4');
  assert.deepEqual(loads.map(([slot]) => slot), [0]);
  assert.ok(!writes.includes(0), 'never writes texture bytes at address 0');
  assert.ok(warnings.some(w => w.includes('mars.jpg') && w.includes('404')));
  assert.ok(warnings.some(w => w.includes('unexpected texture name')));
  assert.ok(warnings.some(w => w.includes('moon.jpg') && w.includes('out of WebAssembly memory')));
});

test('the belt loads once whether texture setup succeeds or gives up early (SPEC A131)', async t => {
  const canvas = { dataset: {} };
  let calls = 0;
  const belt = async () => { calls++; };
  // No texture helpers at all: setup gives up, the belt still starts.
  await loadRuntimeTextures({}, canvas, new URL('https://example.test/wasm/runtime.js'), belt);
  assert.equal(calls, 1);
  // A normal run starts it exactly once, between the waves; a failing
  // callback never breaks the loader.
  const realFetch = globalThis.fetch;
  t.after(() => { globalThis.fetch = realFetch; });
  globalThis.fetch = async () => new Response(new Uint8Array([1, 2, 3]));
  const runtime = {
    _solar_web_texture_count: () => 2, ccall: (name, result, types, [slot]) => ['sun.jpg', 'mercury.jpg'][slot],
    _malloc: bytes => bytes, _free: () => {}, HEAPU8: { set: () => {} }, _solar_web_load_texture: () => 1,
  };
  calls = 0;
  await loadRuntimeTextures(runtime, canvas, new URL('https://example.test/wasm/runtime.js'), belt);
  assert.equal(calls, 1);
  await loadRuntimeTextures(runtime, canvas, new URL('https://example.test/wasm/runtime.js'), async () => { throw new Error('belt failed'); });
  assert.equal(canvas.dataset.textures, '2/2');
});

test('faint-star loader fetches ../sky/stars_faint.bin after Wave 2 and handles load, invalid, 404, and OOM fallbacks', async t => {
  const realFetch = globalThis.fetch;
  const realWarn = console.warn;
  t.after(() => {
    globalThis.fetch = realFetch;
    console.warn = realWarn;
  });

  const artifactUrl = new URL('https://example.test/solar/wasm/solar-system-simulator.js');
  const warnings = [];
  console.warn = message => warnings.push(message);

  // 1. Valid binary load: verifies URL, _malloc/_free lifecycle, HEAPU8 write after growth, and dataset.faintStars = 'loaded'.
  {
    const freed = [];
    const writes = [];
    const loadedCalls = [];
    const fetchedUrls = [];
    const payload = new Uint8Array([0x53, 0x53, 0x54, 0x46, 1, 0, 0, 0, 0, 0, 0, 0, 0x59, 0x02, 0x8a, 0x02]);
    const grownHeap = { set: (bytes, pointer) => writes.push([pointer, Array.from(bytes)]) };
    const runtime = {
      HEAPU8: new Uint8Array(16),
      _malloc: bytes => {
        // Simulate WebAssembly memory growth replacing HEAPU8 during _malloc.
        runtime.HEAPU8 = grownHeap;
        return 4096 + bytes;
      },
      _free: pointer => freed.push(pointer),
      _solar_web_load_faint_stars: (pointer, length) => { loadedCalls.push([pointer, length]); return 1; }
    };
    globalThis.fetch = async url => {
      fetchedUrls.push(String(url));
      return new Response(payload);
    };
    const canvas = { dataset: {} };
    await loadRuntimeFaintStars(runtime, canvas, artifactUrl);
    assert.deepEqual(fetchedUrls, ['https://example.test/solar/sky/stars_faint.bin']);
    assert.equal(canvas.dataset.faintStars, 'loaded');
    assert.deepEqual(writes, [[4096 + payload.length, Array.from(payload)]]);
    assert.deepEqual(loadedCalls, [[4096 + payload.length, payload.length]]);
    assert.deepEqual(freed, [4096 + payload.length]);
  }

  // 2. Invalid binary rejected by C: _free still runs and dataset.faintStars = 'invalid'.
  {
    const freed = [];
    const runtime = {
      HEAPU8: new Uint8Array(64),
      _malloc: () => 32,
      _free: pointer => freed.push(pointer),
      _solar_web_load_faint_stars: () => 0
    };
    globalThis.fetch = async () => new Response(new Uint8Array([1, 2, 3, 4]));
    const canvas = { dataset: {} };
    await loadRuntimeFaintStars(runtime, canvas, artifactUrl);
    assert.equal(canvas.dataset.faintStars, 'invalid');
    assert.deepEqual(freed, [32]);
  }

  // 3. HTTP 404: dataset.faintStars = 'unavailable' without throwing.
  {
    const runtime = {
      HEAPU8: new Uint8Array(64),
      _malloc: () => 32,
      _free: () => {},
      _solar_web_load_faint_stars: () => 1
    };
    globalThis.fetch = async () => new Response('', { status: 404 });
    const canvas = { dataset: {} };
    await loadRuntimeFaintStars(runtime, canvas, artifactUrl);
    assert.equal(canvas.dataset.faintStars, 'unavailable');
    assert.ok(warnings.some(w => w.includes('Telescopic faint stars unavailable') && w.includes('404')));
  }

  // 4. Null pointer from _malloc (B51): never writes at 0, never invokes C loader, sets 'unavailable'.
  {
    const writes = [];
    let cCalls = 0;
    const runtime = {
      HEAPU8: { set: (_bytes, pointer) => writes.push(pointer) },
      _malloc: () => 0,
      _free: () => {},
      _solar_web_load_faint_stars: () => { cCalls++; return 1; }
    };
    globalThis.fetch = async () => new Response(new Uint8Array([0x53, 0x53, 0x54, 0x46]));
    const canvas = { dataset: {} };
    await loadRuntimeFaintStars(runtime, canvas, artifactUrl);
    assert.equal(canvas.dataset.faintStars, 'unavailable');
    assert.deepEqual(writes, []);
    assert.equal(cCalls, 0);
    assert.ok(warnings.some(w => w.includes('out of WebAssembly memory')));
  }

  // 5. Wave sequencing across 32 textures: Wave 1 -> belt -> Wave 2 (ending with vesta_relief.jpg) -> faint stars.
  {
    const events = [];
    const tag = slot => String.fromCharCode(97 + Math.floor(slot / 26)) + String.fromCharCode(97 + (slot % 26));
    const files = Array.from({ length: 32 }, (_, slot) => slot === 31 ? 'vesta_relief.jpg' : `map_${tag(slot)}.jpg`);
    globalThis.fetch = async url => {
      const text = String(url);
      if (text.includes('/textures/')) events.push(`fetch:${text.split('/').pop()}`);
      else if (text.endsWith('/belt/small_bodies.bin')) events.push('fetch:belt');
      else if (text.endsWith('/sky/stars_faint.bin')) events.push('fetch:faint');
      return new Response(new Uint8Array([0x53, 0x53, 0x54, 0x46, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]));
    };
    const runtime = {
      _solar_web_texture_count: () => files.length,
      ccall: (_name, _res, _types, [slot]) => files[slot],
      _malloc: bytes => 100 + bytes,
      _free: () => {},
      HEAPU8: { set: () => {} },
      _solar_web_load_texture: slot => { events.push(`tex:${slot}`); return 1; },
      _solar_web_load_belt: () => { events.push('c:belt'); return 1; },
      _solar_web_load_faint_stars: () => { events.push('c:faint'); return 1; }
    };
    const canvas = { dataset: {} };
    await loadRuntimeTextures(
      runtime,
      canvas,
      artifactUrl,
      () => loadRuntimeBelt(runtime, canvas, artifactUrl),
      () => loadRuntimeFaintStars(runtime, canvas, artifactUrl)
    );
    assert.equal(canvas.dataset.textures, '32/32');
    assert.equal(canvas.dataset.belt, 'loaded');
    assert.equal(canvas.dataset.faintStars, 'loaded');
    assert.ok(events.indexOf('fetch:belt') > events.indexOf(`fetch:${files[firstWaveTextures - 1]}`));
    assert.ok(events.indexOf(`fetch:${files[firstWaveTextures]}`) > events.indexOf('c:belt'));
    assert.ok(events.indexOf('fetch:faint') > events.indexOf('tex:31'));
    assert.equal(events.at(-1), 'c:faint');

    // Early bailout still runs faint-star callback once and ignores callback errors.
    let secondCalls = 0;
    await loadRuntimeTextures({}, { dataset: {} }, artifactUrl, async () => {}, async () => {
      secondCalls++;
      throw new Error('faint failed');
    });
    assert.equal(secondCalls, 1);
  }
});

test('the sky clock reads the scene date and how far the run has come', () => {
  assert.equal(sceneDate(0), '2026-06-09 00:00 TDB');
  assert.equal(sceneDate(38.84 * 86400), '2026-07-17 20:09 TDB');
  assert.equal(clockNote(38.84 * 86400, true), '+38.84 days since 2026-06-09');
  assert.equal(clockNote(0, true), '+0.00 days since 2026-06-09');
  // Lessons are not dated: their clock counts from the lesson start.
  assert.equal(clockNote(140970, false), 'since the lesson started');
  // A Today or Date run names its destination (A142): to the minute unless
  // it is midnight, and not once it has arrived.
  assert.equal(clockNote(10 * 86400, true, 135 * 86400), '+10.00 days since 2026-06-09 →\u00a02026\u2060-\u206010\u2060-\u206022');
  assert.equal(clockNote(10 * 86400, true, 135 * 86400 + 3660), '+10.00 days since 2026-06-09 →\u00a02026\u2060-\u206010\u2060-\u206022\u00a001:01');
  assert.equal(clockNote(10 * 86400, true, null), '+10.00 days since 2026-06-09');
  assert.equal(clockNote(10 * 86400, true, 10 * 86400), '+10.00 days since 2026-06-09');
});

test('Today runs to the present in TDB, as the C helper does (SPEC A133)', () => {
  const epochMs = Date.UTC(2026, 5, 9);
  assert.ok(Math.abs(sceneSecondsAt(epochMs) - 69.184) < 1e-6);
  // At 2026-10-21 12:00 UTC the clock reads 12:01 TDB.
  const seconds = sceneSecondsAt(Date.UTC(2026, 9, 21, 12));
  assert.equal(sceneDate(seconds), '2026-10-21 12:01 TDB');
});

test('inspector readouts group digits and carry readable units (SPEC A113)', () => {
  const nb = '\u202f';
  assert.equal(formatDistance(1.41648818261e12), `1${nb}416${nb}488${nb}183\u00a0km · 9.4686\u00a0AU`);
  assert.equal(formatDistance(384399.5e3), `384${nb}399.5\u00a0km`);
  assert.equal(formatDistance(9233e3), `9${nb}233.0\u00a0km`);
  assert.equal(formatDistance(1189.4), '1.189\u00a0km');
  assert.equal(formatSpeed(9716.28), '9.7163\u00a0km/s');
  assert.equal(formatSpeed(213.8), '213.80\u00a0m/s');
  assert.equal(formatSpeed(0.17), '0.170\u00a0m/s');
  assert.equal(formatMass(5.683174e26), '5.6832\u00a0×\u00a010²⁶\u00a0kg');
  assert.equal(formatMass(1.061834e16), '1.0618\u00a0×\u00a010¹⁶\u00a0kg');
  assert.equal(formatMass(4.2e9), '4.2000\u00a0×\u00a010⁹\u00a0kg');
  assert.equal(formatRadius(58232e3), `58${nb}232.0\u00a0km`);
  assert.equal(formatRadius(11267), '11.267\u00a0km');
  assert.equal(formatPeriod(10765.1427 * 86400), `10${nb}765.14\u00a0d · 29.47\u00a0yr`);
  assert.equal(formatPeriod(27.3217 * 86400), '27.322\u00a0d');
  assert.equal(formatPeriod(13.942 * 3600), '13.942\u00a0h');
});

test('arrow keys reach the simulator without scrolling, and the speed slider reads its preset (SPEC A120)', () => {
  for (const [key, focused, prevented] of [['ArrowLeft', true, true], ['ArrowDown', true, true], ['ArrowLeft', false, false], ['a', true, false]]) {
    let cancelled = false, stopped = false;
    routeSimulatorKeyboard({ key, preventDefault() { cancelled = true; }, stopImmediatePropagation() { stopped = true; } }, focused);
    assert.equal(cancelled, prevented, `${key}, focused=${focused}`);
    assert.equal(stopped, false);
  }
  assert.deepEqual(speedLabels(false).short, ['1 h/s', '1 d/s', '5 d/s', '10 d/s', '15 d/s']);
  assert.equal(speedLabels(true).spoken[4], '50 seconds / second');
});

test('Find lists names that start with the query first, then ones containing it (SPEC A130)', () => {
  const bodies = [
    { index: 0, name: 'Sun', group: 'Star' }, { index: 21, name: 'Titan', group: 'Major moons' },
    { index: 24, name: 'Titania', group: 'Major moons' }, { index: 40, name: 'Metis', group: 'Inner small moons' },
    { index: 41, name: 'Mimas', group: 'Major moons' },
  ];
  assert.deepEqual(findMatches(bodies, 'ti', '').map(body => body.name), ['Titan', 'Titania', 'Metis']);
  assert.deepEqual(findMatches(bodies, 'ti', 'Inner small moons').map(body => body.name), ['Metis']);
  assert.deepEqual(findMatches(bodies, '   ', ''), []);
  assert.equal(findMatches(Array.from({ length: 20 }, (_, i) => ({ index: i, name: `Moon ${i}`, group: 'g' })), 'moon', '').length, 8);
  assert.equal(formatSpacing(300), '300\u00a0s between trail samples');
  assert.equal(formatSpacing(0.1), '0.1\u00a0s between trail samples');
  assert.equal(formatSpacing(12.345), '12.3\u00a0s between trail samples');
  assert.equal(formatSpacing(7200), '2.00\u00a0h between trail samples');
});

test('Go to date reads a TDB instant and says how the run will go (SPEC A134)', () => {
  assert.equal(sceneSecondsAtDate('2026-06-09', '00:00'), 0);
  assert.equal(sceneSecondsAtDate('2026-06-10', '06:30'), 86400 + 6.5 * 3600);
  assert.equal(sceneDate(sceneSecondsAtDate('2031-02-28', '23:59')), '2031-02-28 23:59 TDB');
  // Before the epoch, past the runnable range, or malformed: not a target.
  assert.ok(Number.isNaN(sceneSecondsAtDate('2026-06-08', '23:59')));
  assert.ok(Number.isNaN(sceneSecondsAtDate('2077-01-01', '00:00')));
  // The whole last day is runnable; the next one is not (Bugbot).
  assert.ok(Number.isFinite(sceneSecondsAtDate('2076-06-08', '23:59')));
  assert.ok(Number.isNaN(sceneSecondsAtDate('2076-06-09', '00:00')));
  assert.ok(sceneSecondsAtDate('2076-06-08', '23:59') < 2 ** 31);
  assert.ok(Number.isNaN(sceneSecondsAtDate('', '00:00')));
  // Calendar rollover and trailing time garbage must be rejected, not silently shifted.
  assert.ok(Number.isFinite(sceneSecondsAtDate('2028-02-29', '12:00')), '2028 is a leap year');
  for (const [date, time] of [
    ['2026-06-31', '00:00'],
    ['2026-02-29', '00:00'],
    ['2026-02-31', '00:00'],
    ['2026-13-01', '00:00'],
    ['2026-00-10', '00:00'],
    ['2026-06-10', '25:99'],
    ['2026-06-10', '24:00'],
    ['2026-06-10', '12:60'],
    ['2026-06-10', '12:00junk'],
    ['2026-06-10', '12:00:00']
  ]) {
    assert.ok(Number.isNaN(sceneSecondsAtDate(date, time)), `should reject ${date} ${time}`);
  }
  assert.equal(clampDateRunSeconds(-500), 0);
  assert.equal(clampDateRunSeconds(NaN), 0);
  assert.equal(clampDateRunSeconds(Infinity), 0);
  assert.equal(clampDateRunSeconds(12345), 12345);
  assert.equal(clampDateRunSeconds(dateRunMaxSeconds + 999999), dateRunMaxSeconds);
  assert.equal(dateRunNote(135 * 86400, 0), 'Plays forward about 9 s at 15 d/s.');
  assert.equal(dateRunNote(10 * 365.25 * 86400, 0), 'Plays forward about 4 min at 15 d/s.');
  assert.equal(dateRunNote(86400, 2 * 86400), 'Restarts at 2026-06-09, then plays under a second.');
  assert.equal(dateRunNote(NaN, 0), 'Choose a date from 2026-06-09 to 2076-06-08.');
  // Date opened right after Today shows the clock's own minute, a few
  // seconds behind it: that is arrival, not a restart (Bugbot).
  assert.ok(dateRunArrived(86400, 86400 + 45));
  assert.ok(!dateRunArrived(86400, 86400 + 60));
  assert.ok(!dateRunArrived(86400 + 15, 86400));
  assert.equal(dateRunNote(86400, 86400 + 45), 'The clock is already there.');
});

test('From Earth gives the distance and the light time (SPEC A136)', () => {
  const nb = '\u00a0', nn = '\u202f';
  assert.equal(formatFromEarth(384400e3), `384${nn}400${nb}km ·${nb}light${nb}1.28${nb}s`);
  // 1 AU is 499.005 light-seconds: 8 min 19 s.
  assert.equal(formatFromEarth(149597870700), `1.0000${nb}AU ·${nb}light${nb}8${nb}min${nb}19${nb}s`);
  assert.equal(formatFromEarth(5 * 149597870700), `5.0000${nb}AU ·${nb}light${nb}41${nb}min${nb}35${nb}s`);
  assert.equal(formatFromEarth(30 * 149597870700), `30.0000${nb}AU ·${nb}light${nb}4${nb}h${nb}10${nb}min`);
  // Totals are rounded before splitting: 3599.7 s is 1 h 0 min, never 59 min 60 s.
  assert.equal(formatFromEarth(3599.7 * 299792458), `7.2138${nb}AU ·${nb}light${nb}1${nb}h${nb}0${nb}min`);
  assert.equal(formatFromEarth(59.999 * 299792458), `0.1202${nb}AU ·${nb}light${nb}1${nb}min${nb}0${nb}s`);
});

test('a linked instant reads ?at= in TDB and writes it back to the minute (SPEC A141)', () => {
  assert.equal(sceneSecondsAtLink('2026-06-10'), 86400);
  assert.equal(sceneSecondsAtLink('2026-06-10T06:30'), 86400 + 6.5 * 3600);
  for (const bad of [null, '', '2026-6-10', '2026-06-10T6:30', '2026-06-10 06:30', '2026-06-08', '2080-01-01', '2026-06-10T06:30Z'])
    assert.ok(Number.isNaN(sceneSecondsAtLink(bad)), String(bad));
  assert.equal(linkForSceneSeconds(86400 + 6.5 * 3600 + 42), '2026-06-10T06:30');
  assert.equal(sceneSecondsAtLink(linkForSceneSeconds(123456789)), Math.floor(123456789 / 60) * 60);
});

test('a linked view from Earth reads from=earth and a field in degrees (SPEC A147)', () => {
  assert.equal(skyFieldAtLink('earth', '0.05'), 180);
  assert.equal(skyFieldAtLink('earth', '40'), 144000);
  // Clamped to the telescope's range; a missing or broken field opens wide.
  assert.equal(skyFieldAtLink('earth', '0.001'), 72);
  assert.equal(skyFieldAtLink('earth', '120'), 70 * 3600);
  assert.equal(skyFieldAtLink('earth', null), 40 * 3600);
  assert.equal(skyFieldAtLink('earth', 'wide'), 40 * 3600);
  // Only Earth is an observing site.
  assert.ok(Number.isNaN(skyFieldAtLink(null, '1')));
  assert.ok(Number.isNaN(skyFieldAtLink('mars', '1')));
  assert.equal(linkForSkyField(0.0523456), '0.0523');
  assert.equal(linkForSkyField(40), '40');
});

test('the view from Earth reads its captions out as one sentence (SPEC A154)', () => {
  assert.equal(skyReadout({ sky: false, skyTarget: 'Jupiter' }), '');
  assert.equal(skyReadout({ sky: true, skyFov: 0.15, skyTarget: 'Jupiter', skyDisc: 38.42, skyElongation: 102.91, skyLit: 0.993 }),
    'From Earth: Jupiter, disc 38.4 arcseconds, 102.9 degrees from the Sun, 99% lit; field 9 arcminutes.');
  assert.equal(skyReadout({ sky: true, skyFov: 40, skyTarget: 'Moon', skyDisc: 1906, skyElongation: 69.3, skyLit: 0.32 }),
    'From Earth: Moon, disc 31.8 arcminutes, 69.3 degrees from the Sun, 32% lit; field 40 degrees.');
  // The Sun has no elongation or phase from Earth.
  assert.equal(skyReadout({ sky: true, skyFov: 0.02, skyTarget: 'Sun', skyDisc: 1891, skyElongation: NaN, skyLit: NaN }),
    'From Earth: Sun, disc 31.5 arcminutes; field 72 arcseconds.');
});

test('? toggles #keys-panel outside editable fields and respects other open modals', () => {
  assert.equal(isEditableTarget({ tagName: 'input' }), true);
  assert.equal(isEditableTarget({ tagName: 'TEXTAREA' }), true);
  assert.equal(isEditableTarget({ tagName: 'SELECT' }), true);
  assert.equal(isEditableTarget({ tagName: 'DIV', isContentEditable: true }), true);
  assert.equal(isEditableTarget({ tagName: 'CANVAS' }), false);
  assert.equal(isEditableTarget({ tagName: 'BODY' }), false);

  const panel = { open: false, showModal() { this.open = true; }, close() { this.open = false; } };
  const makeEvent = (overrides = {}) => {
    const state = { prevented: false, stopped: false };
    return {
      state,
      event: {
        key: '?', ctrlKey: false, metaKey: false, altKey: false,
        target: { tagName: 'CANVAS' },
        preventDefault() { state.prevented = true; },
        stopImmediatePropagation() { state.stopped = true; },
        ...overrides
      }
    };
  };

  let beforeOpens = 0;
  const first = makeEvent();
  assert.equal(toggleHelpPanel(panel, first.event, false, () => { beforeOpens++; }, { tagName: 'CANVAS' }), true);
  assert.equal(panel.open, true);
  assert.equal(beforeOpens, 1);
  assert.deepEqual(first.state, { prevented: true, stopped: true });

  // Pressing ? again toggles it closed even when focus is inside the dialog.
  const second = makeEvent({ target: { tagName: 'BUTTON' } });
  assert.equal(toggleHelpPanel(panel, second.event, false, () => { beforeOpens++; }, { tagName: 'BUTTON' }), true);
  assert.equal(panel.open, false);
  assert.equal(beforeOpens, 1);

  // Ignored inside inputs/selects, with modifier keys, for unshifted '/', or over another modal.
  for (const [overrides, otherModal, active] of [
    [{ target: { tagName: 'INPUT' } }, false, { tagName: 'INPUT' }],
    [{ target: { tagName: 'BUTTON' } }, false, { tagName: 'SELECT' }],
    [{ key: '/' }, false, { tagName: 'CANVAS' }],
    [{ ctrlKey: true }, false, { tagName: 'CANVAS' }],
    [{ metaKey: true }, false, { tagName: 'CANVAS' }],
    [{ altKey: true }, false, { tagName: 'CANVAS' }],
    [{}, true, { tagName: 'BUTTON' }]
  ]) {
    const ignored = makeEvent(overrides);
    assert.equal(toggleHelpPanel(panel, ignored.event, otherModal, () => { beforeOpens++; }, active), false);
    assert.equal(panel.open, false);
    assert.deepEqual(ignored.state, { prevented: false, stopped: false });
  }
});

test('?scene= resolves before ?body= and ?at= on startup, and Date Copy link preserves non-core scenes', t => {
  const originalOption = globalThis.Option;
  t.after(() => { globalThis.Option = originalOption; });
  globalThis.Option = function(text, value) { return { text, value }; };
  const saturnIndex = parseSceneLink('saturn-system');
  assert.ok(saturnIndex && saturnIndex > 0);
  assert.equal(parseSceneLink('core'), 0);
  assert.equal(parseSceneLink('collision'), undefined);
  assert.equal(parseSceneLink('not-a-scene'), undefined);

  const plan = resolveStartupPlan('?scene=saturn-system&body=titan&at=2026-06-12T06:30');
  assert.equal(plan.requestedScene, saturnIndex);
  assert.deepEqual(plan.requestedBody, { name: 'Titan', scene: 0 });
  assert.equal(plan.requestedLesson, undefined);

  // Build Copy link with and without a non-core scene and telescope view.
  assert.equal(
    buildDateCopyUrl('https://site.test/solar-system-simulator/?body=titan', 86400, 'saturn-system'),
    'https://site.test/solar-system-simulator/?body=titan&at=2026-06-10T00%3A00&scene=saturn-system'
  );
  assert.equal(
    buildDateCopyUrl('https://site.test/solar-system-simulator/?body=earth&scene=saturn-system', 86400, 'core', { checked: true, fov: '0.05' }),
    'https://site.test/solar-system-simulator/?body=earth&at=2026-06-10T00%3A00&from=earth&fov=0.05'
  );

  // Startup sequence: ?scene=saturn-system loads before selecting ?body=titan or running onState (?at=).
  const readouts = Object.fromEntries(['status', 'controls', 'elapsed', 'interval', 'parent', 'distance', 'speed', 'mass', 'radius', 'camera', 'achieved', 'pending', 'scene', 'acceleration', 'specificEnergy', 'energy', 'energyChange', 'momentum', 'angularMomentum', 'integration', 'magnification', 'position', 'velocity']
    .map(key => [key, { textContent: '' }]));
  const events = [];
  const controls = {
    panels: [{ disabled: true, closest: () => null }],
    filterStatus: { textContent: '' }, pause: { textContent: '' }, step: { disabled: true },
    rotate: { attrs: {}, setAttribute(n, v) { this.attrs[n] = v; }, getAttribute(n) { return this.attrs[n] ?? null; } },
    body: { value: '', replaceChildren() {}, add() {} },
    speed: { value: '' }, search: { value: '' },
    group: { value: '', replaceChildren() {}, add() {} },
    lesson: { value: '' }, scene: { value: '' }, method: { value: '' }, dt: { value: '' }, factor: { value: '' },
    vectors: { attrs: {}, setAttribute() {}, getAttribute() { return null; } },
    grid: { attrs: {}, setAttribute() {}, getAttribute() { return null; } },
    labels: { attrs: {}, setAttribute() {}, getAttribute() { return null; } },
    orbits: { attrs: {}, setAttribute() {}, getAttribute() { return null; } },
    contact: { textContent: '', hidden: true },
    onState: state => events.push(`onState:${state.body}`)
  };
  const runtime = createSimulatorModule({ closest: () => null }, readouts, new URL('https://example.test/runtime.js'), controls, plan.requestedBody, plan.requestedLesson, plan.requestedScene);
  const baseState = {
    body: 'Sun', parent: 'None', view: 'Illustrative', cameraTarget: 'Sun', selected: 0,
    paused: false, speedPreset: 1, autoRotate: false, elapsedSeconds: 0, intervalSeconds: 300,
    trailsFailed: false, hasParent: false, distanceM: 0, speedMps: 0, massKg: 1.989e30, radiusM: 6.957e8,
    zoom: 1, massQuality: 0, radiusQuality: 0, achievedTimeScale: 86400, pendingSeconds: 0, shortTimescale: false, dated: true
  };
  runtime.ccall = (name, _res, _types, args) => {
    events.push(`${name}:${args.join(',')}`);
    if (name === 'solar_web_lesson') {
      runtime.clearBodies(false, 300);
      runtime.addBody(6, 'Saturn', 'Planets');
      runtime.addBody(12, 'Titan', 'Major moons');
      runtime.reportState({ ...baseState, body: 'Saturn', selected: 6 });
      runtime.reportLabState({
        lesson: args[0], method: 0, dt: 15, ticks: 0, factor: 1, acceleration: 0, specificEnergy: 0,
        energy: 0, energyChange: 0, isolated: false, momentum: 0, angularMomentum: 0, magnification: 1,
        trailFrame: 1, vectors: false, position: [0, 0, 0], velocity: [0, 0, 0], contactMode: 0
      });
      return 1;
    }
    return 0;
  };
  runtime._solar_web_command = (cmd, val) => {
    events.push(`cmd:${cmd}:${val}`);
    if (cmd === 4 && val === 12) runtime.reportState({ ...baseState, body: 'Titan', selected: 12 });
  };
  runtime.reportState(baseState);
  assert.deepEqual(events, [`solar_web_lesson:${saturnIndex},1,0,15`, 'cmd:4:12', 'onState:Titan', 'cmd:8:0']);
  assert.equal(runtime.activeScene(), 'saturn-system');
});

test('curated 2026-2030 sky event bookmarks carry valid core bodies, TDB timestamps, and telescope fields', () => {
  assert.ok(skyEvents.length >= 6 && skyEvents.length <= 8);
  assert.equal(new Set(skyEvents.map(event => event.id)).size, skyEvents.length);
  const coreSlugs = new Set(implementedBodies.filter(body => body.scene === 'core').map(body => body.slug));
  for (const event of skyEvents) {
    assert.ok(coreSlugs.has(event.body), `${event.id} body ${event.body} must belong to core scene`);
    assert.ok(event.label.length > 0 && event.label.length <= 28, `${event.id} label "${event.label}" fits compact date popover`);
    assert.ok(Number.isFinite(sceneSecondsAtLink(event.at)), `${event.id} timestamp ${event.at} must parse in TDB range`);
    assert.ok(event.summary.length > 0);
    if (event.fov !== undefined) {
      const arcsec = skyFieldAtLink('earth', event.fov);
      assert.ok(Number.isFinite(arcsec) && arcsec >= 72 && arcsec <= 70 * 3600, `${event.id} fov ${event.fov}`);
    }
    assert.equal(findSkyEvent(event.id), event);
  }
  assert.equal(findSkyEvent('nonexistent'), undefined);
  assert.equal(findSkyEvent(''), undefined);

  const shadow = findSkyEvent('ganymede-shadow');
  assert.ok(shadow);
  assert.equal(
    skyEventHref('/solar-system-simulator/', shadow),
    '/solar-system-simulator/?body=jupiter&at=2027-01-07T14%3A20&from=earth&fov=0.035'
  );
  assert.equal(
    buildDateCopyUrl('https://site.test/solar-system-simulator/?body=sun&scene=saturn-system', sceneSecondsAtLink(shadow.at), 'core', {
      checked: true,
      fov: shadow.fov,
      body: shadow.body
    }),
    'https://site.test/solar-system-simulator/?body=jupiter&at=2027-01-07T14%3A20&from=earth&fov=0.035'
  );
});

test('curated comets & interstellar visitors format SOLAR_EXPERIMENT_V1 TSV matching C bounds', () => {
  assert.equal(curatedComets.length, 6);
  const text = cometExperimentText(curatedComets);
  const lines = text.trimEnd().split('\n');
  assert.equal(lines[0], 'SOLAR_EXPERIMENT_V1 2461200.5');
  assert.equal(lines.length, 7);

  const bySpkid = new Map(lines.slice(1).map(line => {
    const fields = line.split('\t');
    assert.equal(fields.length, 12, line);
    return [Number(fields[0]), fields];
  }));

  // 1P/Halley: null mass -> 0 & quality 2; estimated radius -> positive & quality 1.
  const halley = bySpkid.get(1000036);
  assert.equal(halley[1], '1P/Halley');
  assert.equal(halley[8], '0');
  assert.equal(halley[10], '2');
  assert.ok(Number(halley[9]) > 0 && halley[11] === '1');

  // 67P/Churyumov-Gerasimenko: measured mass and radius -> positive & quality 0.
  const churyumov = bySpkid.get(1000012);
  assert.ok(Number(churyumov[8]) > 0 && churyumov[10] === '0');
  assert.ok(Number(churyumov[9]) > 0 && churyumov[11] === '0');

  // Interstellar visitors: hyperbolic e > 1 and null mass/radius -> 0 & quality 2.
  for (const spkid of [50788063, 1003639, 1004083]) {
    const fields = bySpkid.get(spkid);
    assert.ok(Number(fields[3]) > 1, `${fields[1]} must be hyperbolic (e > 1)`);
    assert.equal(fields[8], '0');
    assert.equal(fields[9], '0');
    assert.equal(fields[10], '2');
    assert.equal(fields[11], '2');
  }

  assert.match(formatCometProvenance(curatedComets.find(b => b.spkid === 50788063)), /Mass: unknown.*Radius: unknown/);
  assert.match(formatCometProvenance(curatedComets.find(b => b.spkid === 1000012)), /Mass: measured.*measured/);

  const stored = new Map();
  let navigated = '';
  const snapshotHash = 'd8072f9732df61cb21da525be3380acf2f5c54a094b2a7cc6785d39902bcdcb5';
  const prepared = launchCometExperiment([curatedComets[3]], snapshotHash, '/solar-system-simulator/', {
    storage: { setItem: (key, value) => stored.set(key, value) },
    navigate: url => { navigated = url; }
  });
  assert.equal(navigated, '/solar-system-simulator/?experiment=1');
  assert.deepEqual(parsePreparedExperiment(stored.get('solar-catalog-experiment')), prepared);
  assert.throws(() => cometExperimentText([]), /1 and 16/);
  assert.throws(() => cometExperimentText([curatedComets[0], curatedComets[0]]), /Duplicate/);
  assert.throws(() => launchCometExperiment([curatedComets[0]], 'bad-hash!', '/'), /snapshot/i);
  assert.equal(runtimeCommands.trails, 10);
});

test('runtime module defers #advanced-panel diagnostics while closed, flushes on open, and aborts cleanly on failure', async t => {
  const keys = ['status', 'controls', 'elapsed', 'interval', 'parent', 'distance', 'speed', 'period', 'mass', 'radius',
    'camera', 'achieved', 'pending', 'scene', 'acceleration', 'specificEnergy', 'energy', 'energyChange',
    'momentum', 'angularMomentum', 'integration', 'magnification', 'position', 'velocity'];
  const readouts = Object.fromEntries(keys.map(key => [key, { textContent: '' }]));
  let closedExtra = false, failNotified = false;
  const forceTimeEl = { textContent: '' };
  const forceBodyEl = { children: [], replaceChildren(...nodes) { this.children = nodes; }, append(node) { this.children.push(node); } };
  const origDoc = globalThis.document;
  t.after(() => { globalThis.document = origDoc; });
  globalThis.document = {
    createElement: tag => ({ tag, textContent: '', colSpan: 1, children: [], append(node) { this.children.push(node); } })
  };
  const fakeRoot = {
    querySelector: sel => sel === '[data-forces-time]' ? forceTimeEl : sel === '[data-runtime-forces]' ? forceBodyEl : null,
    querySelectorAll: sel => sel === 'dialog[open]' ? [{ close: () => { closedExtra = true; } }] : []
  };
  const advancedPanel = { open: false };
  const controls = {
    panels: [{ disabled: true, closest: () => null }],
    advancedPanel,
    onFail: () => { failNotified = true; },
    onState: () => {},
    filterStatus: { textContent: '' }, pause: { textContent: '' }, step: { disabled: true, textContent: '' },
    rotate: { attrs: {}, setAttribute(n, v) { this.attrs[n] = v; }, getAttribute(n) { return this.attrs[n] ?? null; } },
    body: { value: '', replaceChildren() {} }, speed: { value: '' }, search: { value: '' }, group: { value: '' },
    lesson: { value: '' }, scene: { value: '' }, method: { value: '' }, dt: { value: '' }, factor: { value: '', min: '' },
    vectors: { attrs: {}, setAttribute() {}, getAttribute() { return null; } },
    grid: { attrs: {}, setAttribute() {}, getAttribute() { return null; } },
    labels: { attrs: {}, setAttribute() {}, getAttribute() { return null; } },
    orbits: { attrs: {}, setAttribute() {}, getAttribute() { return null; } },
    contact: { textContent: '', hidden: true }
  };
  const runtime = createSimulatorModule({ closest: () => fakeRoot }, readouts, new URL('https://example.test/runtime.js'), controls);
  const state = {
    body: 'Comet', parent: 'Sun', view: 'Illustrative', cameraTarget: 'Comet', selected: 1,
    paused: false, speedPreset: 1, autoRotate: false, elapsedSeconds: 30, intervalSeconds: 300,
    trailsFailed: true, hasParent: true, distanceM: 1e11, speedMps: 50000, massKg: 1e14,
    radiusM: 5000, zoom: 2, massQuality: 3, radiusQuality: 3, achievedTimeScale: 25,
    pendingSeconds: 0, shortTimescale: true, periodS: NaN
  };
  runtime.reportState(state);
  assert.equal(readouts.status.textContent, 'Trail recording paused: memory unavailable.');
  assert.equal(readouts.period.textContent, 'Unbound (no closed orbit)');
  assert.match(readouts.mass.textContent, /published; quality unclassified/);
  assert.match(readouts.radius.textContent, /published; quality unclassified/);
  assert.equal(readouts.achieved.textContent, '25.00 seconds / second');

  const labState = {
    lesson: 1, method: 2, dt: 15, ticks: 10, factor: 1, acceleration: 0.006,
    specificEnergy: -4e8, energy: -1e33, energyChange: 1e-12, isolated: false,
    momentum: 1e29, angularMomentum: 2e40, magnification: 5, trailFrame: 1,
    vectors: false, position: [1, 2, 3], velocity: [4, 5, 6], contactMode: 0
  };
  runtime.reportLabState(labState);
  runtime.reportForces({ time: 30, rows: [{ name: 'Sun', magnitude: 0.006, fraction: 1, vector: [-0.006, 0, 0] }] });
  // While #advanced-panel is closed, diagnostic DOM text and force rows stay untouched.
  assert.equal(readouts.energy.textContent, '');
  assert.equal(forceBodyEl.children.length, 0);

  // Opening #advanced-panel flushes cached lab diagnostics and force table immediately.
  advancedPanel.open = true;
  runtime.flushAdvancedPanel();
  assert.match(readouts.energy.textContent, /-1\.000000e\+33 J/);
  assert.equal(forceTimeEl.textContent, '30 simulated seconds');
  assert.equal(forceBodyEl.children.length, 1);

  // Failure aborts signal, clears onState, runs onFail, and closes all open dialogs.
  assert.equal(runtime.isFailed(), false);
  runtime.onAbort('WebGL context lost');
  assert.equal(runtime.isFailed(), true);
  assert.equal(runtime.abortSignal.aborted, true);
  assert.equal(controls.onState, undefined);
  assert.equal(failNotified, true);
  assert.equal(closedExtra, true);
});

test('asset loaders stop cleanly when runtime fails or signal aborts, and handle decode=0 / inventory throws', async t => {
  const realFetch = globalThis.fetch, realWarn = console.warn;
  t.after(() => { globalThis.fetch = realFetch; console.warn = realWarn; });
  const warnings = [];
  console.warn = message => warnings.push(message);

  // Aborted controller skips fetches, malloc, and warnings completely.
  const controller = new AbortController();
  controller.abort();
  let mallocCalls = 0, fetchCalls = 0;
  globalThis.fetch = async () => { fetchCalls++; return new Response(new Uint8Array([1, 2])); };
  const abortedRuntime = {
    _solar_web_texture_count: () => 2,
    ccall: () => 'sun.jpg',
    _malloc: () => { mallocCalls++; return 64; },
    _free: () => {},
    HEAPU8: new Uint8Array(128),
    _solar_web_load_texture: () => 1,
    _solar_web_load_belt: () => 1,
    isFailed: () => true
  };
  const canvas = { dataset: {} };
  await loadRuntimeTextures(abortedRuntime, canvas, new URL('https://example.test/wasm/app.js'),
    () => loadRuntimeBelt(abortedRuntime, canvas, new URL('https://example.test/wasm/app.js'), controller.signal),
    undefined, controller.signal);
  assert.equal(fetchCalls, 0);
  assert.equal(mallocCalls, 0);
  assert.deepEqual(warnings, []);

  // Texture decode returning 0 warns and does not increment loaded count; inventory throw warns cleanly.
  globalThis.fetch = async () => new Response(new Uint8Array([9, 8, 7]));
  const decodeZeroRuntime = {
    _solar_web_texture_count: () => 1,
    ccall: () => 'sun.jpg',
    _malloc: () => 16,
    _free: () => {},
    HEAPU8: new Uint8Array(64),
    _solar_web_load_texture: () => 0
  };
  await loadRuntimeTextures(decodeZeroRuntime, canvas, new URL('https://example.test/wasm/app.js'));
  assert.equal(canvas.dataset.textures, '0/1');
  assert.ok(warnings.some(w => w.includes('could not be decoded')));

  const throwingInventory = { _solar_web_texture_count: () => { throw new Error('boom'); } };
  await loadRuntimeTextures(throwingInventory, canvas, new URL('https://example.test/wasm/app.js'));
  assert.ok(warnings.some(w => w.includes('Texture inventory unavailable')));

  // Invalid / conflicting resolveStartupPlan queries.
  assert.deepEqual(resolveStartupPlan('?scene=invalid&body=unknown&lesson=nope'), {
    requestedBody: undefined,
    requestedLesson: undefined,
    requestedScene: undefined
  });
  assert.equal(resolveStartupPlan('?lesson=saturn-system').requestedLesson, undefined);
  assert.equal(resolveStartupPlan('?lesson=collision').requestedLesson?.dt, 0.1);
});
