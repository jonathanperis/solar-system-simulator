import assert from 'node:assert/strict';
import test from 'node:test';
import { createHash } from 'node:crypto';
import { gzipSync } from 'node:zlib';
import { Worker } from 'node:worker_threads';
import manifest from '../public/catalog/manifest.json' with { type: 'json' };
import { columnarRowLimit, routeShards } from '../src/lib/catalog.ts';

const base = 'https://catalog.test/solar-system-simulator/catalog/';

function packAsset(file, value) {
  const raw = Buffer.from(JSON.stringify(value));
  const gz = gzipSync(raw, { mtime: 0 });
  return {
    asset: {
      file,
      bytes: gz.length,
      sha256: createHash('sha256').update(gz).digest('hex'),
      contentSha256: createHash('sha256').update(raw).digest('hex')
    },
    body: gz
  };
}

/** Build a tiny, integrity-valid multi-shard catalog fixture so state-machine,
 * cancel, abort, race, error, and security tests finish in milliseconds. */
function makeSyntheticCatalog() {
  const snapshot = 'ab'.repeat(32);
  const files = {};
  const addShard = (cls, num, indexRows, dataRows) => {
    const idxFile = `${cls}-${String(num).padStart(4, '0')}-index.json.gz`;
    const datFile = `${cls}-${String(num).padStart(4, '0')}.json.gz`;
    const idx = packAsset(idxFile, indexRows);
    const dat = packAsset(datFile, dataRows);
    files[idxFile] = { body: idx.body };
    files[datFile] = { body: dat.body };
    const ids = indexRows.map(r => r[0]);
    return { class: cls, count: indexRows.length, minId: Math.min(...ids), maxId: Math.max(...ids), index: idx.asset, data: dat.asset };
  };
  const overview = packAsset('overview.json.gz', { AMO: [[1, 1, 1]], MBA: [[2, 2, 1]] });
  files['overview.json.gz'] = { body: overview.body };

  const shards = [
    addShard('AMO', 1,
      [[20000433, '433 Eros (A898 PA)', '433', 1.13, 16.84, true]],
      [[20000433, '433 Eros (A898 PA)', '433', 'AMO', 2461200.5, 1.13, 0.22, 10.8, 304, 178, 2461000, null, 16.84, '0']]),
    addShard('MBA', 1,
      [[20000001, '1 Ceres (A801 AA)', '1', 2.55, 939.4, true], [20000002, '2 Pallas (A802 FA)', '2', 2.13, 513, true]],
      [[20000001, '1 Ceres (A801 AA)', '1', 'MBA', 2461200.5, 2.55, 0.08, 10.6, 80, 73, 2461000, 62.6284, 939.4, '0'],
       [20000002, '2 Pallas (A802 FA)', '2', 'MBA', 2461200.5, 2.13, 0.23, 34.8, 173, 310, 2461000, 13.6, 513, '0']]),
    addShard('MBA', 2,
      [[20000004, '4 Vesta (A807 FA)', '4', 2.15, 525.4, true]],
      [[20000004, '4 Vesta (A807 FA)', '4', 'MBA', 2461200.5, 2.15, 0.09, 7.1, 103, 151, 2461000, 17.288, 525.4, '0']]),
    addShard('TNO', 1,
      [[20134340, '134340 Pluto (1930 BM)', '134340', 29.6, null, true]],
      [[20134340, '134340 Pluto (1930 BM)', '134340', 'TNO', 2461200.5, 29.6, 0.25, 17, 110, 113, 2447812, null, null, '0']])
  ];
  const syntheticManifest = {
    schema: 2, count: 5, mappable: 5, unavailableOrbits: 0, epoch: 2461200.5, checked: '2026-06-09',
    source: 'https://ssd-api.jpl.nasa.gov/sbdb_query.api', sourceSha256: snapshot,
    classes: { AMO: 1, MBA: 3, TNO: 1 }, classNames: { AMO: 'Amor', MBA: 'Main-belt Asteroid', TNO: 'TransNeptunian Object' },
    shards, overview: overview.asset
  };
  return { manifest: syntheticManifest, files };
}

function startWorker(targetManifest = manifest) {
  const worker = new Worker(new URL('./catalog-worker-harness.mjs', import.meta.url));
  const messages = [];
  const waiters = new Set();
  let fatalError = null;
  const pageLimitViolations = [];
  worker.on('error', error => {
    fatalError = error;
    for (const waiter of waiters) waiter.reject(error);
    waiters.clear();
  });
  worker.on('message', m => {
    messages.push(m);
    if (m.hits && m.hits.length > 50) pageLimitViolations.push(m.hits.length);
    for (const waiter of [...waiters]) {
      if (waiter.predicate(m)) {
        waiters.delete(waiter);
        waiter.resolve(m);
      }
    }
  });
  const reply = predicate => {
    if (fatalError) return Promise.reject(fatalError);
    return new Promise((resolve, reject) => { waiters.add({ predicate, resolve, reject }); });
  };
  const ready = reply(m => m.ready === true);
  const search = (request, overrides = {}) => ({
    type: 'search', base, manifest: targetManifest, query: '', group: '', qmax: Infinity, size: '', page: 0, request, ...overrides
  });
  const done = request => reply(m => m.type === 'search' && m.request === request && m.done).then(m => {
    if (m.error) throw new Error(m.error);
    return m;
  });
  const fetched = async () => { const pending = reply(m => m.harness === 'fetches'); worker.postMessage({ harness: 'fetches' }); return (await pending).files; };
  const aborted = async () => { const pending = reply(m => m.harness === 'aborted'); worker.postMessage({ harness: 'aborted' }); return (await pending).files; };
  const setFixtures = async files => { const pending = reply(m => m.harness === 'fixtures'); worker.postMessage({ harness: 'fixtures', files }); await pending; };
  return { worker, messages, pageLimitViolations, ready, search, reply, done, fetched, aborted, setFixtures };
}

test('real production manifest smoke: browse, identity route, record lookup, and consent gate', async () => {
  const { worker, pageLimitViolations, ready, search, reply, done, fetched } = startWorker(manifest);
  try {
    await ready;
    let pending = done(1); worker.postMessage(search(1)); let result = await pending;
    assert.equal(result.total, manifest.count); assert.equal(result.hits.length, 50);
    assert.deepEqual(await fetched(), [manifest.shards[0].index.file]);

    pending = done(2); worker.postMessage(search(2, { query: '433' })); result = await pending;
    assert.deepEqual(result.hits.map(hit => [hit.id, hit.name, hit.group]), [[20000433, '433 Eros (A898 PA)', 'AMO']]);
    const routed = routeShards(manifest, [20000433], '').map(s => s.index.file);
    assert.deepEqual(await fetched(), routed.filter(file => file !== manifest.shards[0].index.file));
    assert(routed.length <= 13);

    pending = done(3); worker.postMessage(search(3, { query: 'Vesta' })); result = await pending;
    assert.deepEqual(result.needsFullScan, { bytes: manifest.shards.reduce((n, s) => n + s.index.bytes, 0), files: manifest.shards.length });
    assert.deepEqual(await fetched(), [], 'no download before the user accepts the full scan');

    const recordAns = reply(m => m.type === 'record' && m.request === 4);
    worker.postMessage({ type: 'record', base, manifest, id: 20000001, group: 'MBA', request: 4 });
    const ceres = await recordAns;
    assert.equal(ceres.record[1], '1 Ceres (A801 AA)');
    assert.deepEqual(pageLimitViolations, []);
  } finally { await worker.terminate(); }
});

test('synthetic multi-shard: consent, superseding search, full build reuse, and LRU record cache', async () => {
  const syn = makeSyntheticCatalog();
  const { worker, messages, ready, search, reply, done, fetched, setFixtures } = startWorker(syn.manifest);
  try {
    await ready;
    await setFixtures(syn.files);

    let pending = done(1); worker.postMessage(search(1, { query: 'Vesta' })); let result = await pending;
    assert.deepEqual(result.needsFullScan, {
      bytes: syn.manifest.shards.reduce((n, s) => n + s.index.bytes, 0),
      files: syn.manifest.shards.length
    });
    assert.deepEqual(await fetched(), []);

    pending = done(3);
    worker.postMessage(search(2, { query: 'Vesta', allowFullScan: true }));
    worker.postMessage(search(3, { query: 'Pallas' }));
    result = await pending;
    assert.deepEqual(result.hits.map(h => h.id), [20000002]);
    assert(!messages.some(m => m.request === 2 && m.done), 'superseded request published final results');

    const builds = messages.filter(m => m.type === 'build');
    assert(builds.some(m => m.state === 'progress' && m.totalFiles === syn.manifest.shards.length && m.files > 0));
    assert.equal(builds.at(-1).state, 'done');
    assert.equal(builds.at(-1).files, syn.manifest.shards.length);
    assert.equal((await fetched()).length, syn.manifest.shards.length);

    for (const [req, overrides, expectIds] of [
      [4, { query: 'Pluto', group: 'TNO', size: 'known' }, [20134340]],
      [5, { query: 'vesta' }, [20000004]],
      [6, { query: '433', qmax: 1.2 }, [20000433]]
    ]) {
      pending = done(req); worker.postMessage(search(req, overrides)); result = await pending;
      assert.equal(result.source, 'memory');
      assert.deepEqual(result.hits.map(h => h.id), expectIds);
    }
    assert.deepEqual(await fetched(), [], 'in-memory searches refetch nothing');

    const record = (req, id, group) => {
      const answer = reply(m => m.type === 'record' && m.request === req);
      worker.postMessage({ type: 'record', base, manifest: syn.manifest, id, group, request: req });
      return answer;
    };
    assert.equal((await record(7, 20000001, 'MBA')).record[1], '1 Ceres (A801 AA)');
    assert.equal((await fetched()).length, 1);
    assert.equal((await record(8, 20000002, 'MBA')).record[1], '2 Pallas (A802 FA)');
    assert.deepEqual(await fetched(), [], 'same data shard served from LRU');
    assert.match((await record(9, 99999999, 'MBA')).error, /not present/);
  } finally { await worker.terminate(); }
});

test('synthetic multi-shard: explicit cancel, last-file Stop race, and identity search during build', async () => {
  const syn = makeSyntheticCatalog();
  const { worker, messages, ready, search, reply, done, setFixtures } = startWorker(syn.manifest);
  try {
    await ready;
    await setFixtures(syn.files);

    // Hold last shard after abort check to test the last-file Stop race.
    const lastFile = syn.manifest.shards.at(-1).index.file;
    worker.postMessage({ harness: 'hold', file: lastFile, afterCheck: true });
    const cancelledSearch = done(1);
    worker.postMessage(search(1, { query: 'Vesta', allowFullScan: true }));
    await reply(m => m.harness === 'holding' && m.file === lastFile);
    worker.postMessage({ type: 'cancel' });
    worker.postMessage({ harness: 'release' });
    assert.equal((await cancelledSearch).cancelled, true);
    assert.equal(messages.filter(m => m.type === 'build').at(-1).state, 'cancelled');
    assert(!messages.some(m => m.type === 'build' && m.state === 'done'));

    // After Stop, text search still requires full-scan consent (cancelled build never published).
    const afterCancel = done(2);
    worker.postMessage(search(2, { query: 'Vesta' }));
    assert.ok((await afterCancel).needsFullScan);

    // Identity search during an accepted download leaves the build running and reported.
    const secondFile = syn.manifest.shards[1].index.file;
    worker.postMessage({ harness: 'hold', file: secondFile, afterCheck: true });
    const finished = reply(m => m.type === 'build' && m.state === 'done');
    worker.postMessage(search(3, { query: 'Vesta', allowFullScan: true }));
    await reply(m => m.harness === 'holding' && m.file === secondFile);
    const identity = done(4);
    worker.postMessage(search(4, { query: '433' }));
    assert.deepEqual((await identity).hits.map(hit => hit.id), [20000433]);
    worker.postMessage({ harness: 'release' });
    const buildDone = await finished;
    assert.equal(buildDone.files, syn.manifest.shards.length);
    assert(!messages.some(m => m.request === 3 && m.done));
  } finally { await worker.terminate(); }
});

test('superseded browse and record shard fetches abort when no waiters remain', async () => {
  const syn = makeSyntheticCatalog();
  const { worker, ready, search, reply, done, aborted, setFixtures } = startWorker(syn.manifest);
  try {
    await ready;
    await setFixtures(syn.files);

    // Hold AMO browse shard before response, then supersede with TNO browse.
    const amoFile = syn.manifest.shards[0].index.file;
    worker.postMessage({ harness: 'hold', file: amoFile, afterCheck: false });
    worker.postMessage(search(1, { group: 'AMO' }));
    await reply(m => m.harness === 'holding' && m.file === amoFile);
    const secondBrowse = done(2);
    worker.postMessage(search(2, { group: 'TNO' }));
    worker.postMessage({ harness: 'release' });
    const browseRes = await secondBrowse;
    assert.deepEqual(browseRes.hits.map(h => h.id), [20134340]);
    assert.ok((await aborted()).includes(amoFile), 'superseded browse shard fetch should abort');

    // Hold MBA data shard, then supersede with TNO record lookup.
    const mbaData = syn.manifest.shards[1].data.file;
    worker.postMessage({ harness: 'hold', file: mbaData, afterCheck: false });
    worker.postMessage({ type: 'record', base, manifest: syn.manifest, id: 20000001, group: 'MBA', request: 3 });
    await reply(m => m.harness === 'holding' && m.file === mbaData);
    const secondRecord = reply(m => m.type === 'record' && m.request === 4);
    worker.postMessage({ type: 'record', base, manifest: syn.manifest, id: 20134340, group: 'TNO', request: 4 });
    worker.postMessage({ harness: 'release' });
    assert.equal((await secondRecord).record[0], 20134340);
    assert.ok((await aborted()).includes(mbaData), 'superseded record shard fetch should abort');
  } finally { await worker.terminate(); }
});

test('worker handles HTTP 500 + failed-promise LRU eviction, tampered SHA-256, row-count mismatch, and row-limit overflow', async () => {
  const syn = makeSyntheticCatalog();
  const { worker, ready, search, reply, done, setFixtures } = startWorker(syn.manifest);
  try {
    await ready;

    // 1. HTTP 500 evicts failed promise from ShardCache so retry succeeds.
    const brokenFiles = { ...syn.files, 'AMO-0001-index.json.gz': { body: '', status: 500 } };
    await setFixtures(brokenFiles);
    const failBrowse = reply(m => m.type === 'search' && m.request === 1 && m.done);
    worker.postMessage(search(1, { group: 'AMO' }));
    assert.match((await failBrowse).error, /500/);
    await setFixtures(syn.files);
    const retryBrowse = done(2);
    worker.postMessage(search(2, { group: 'AMO' }));
    assert.deepEqual((await retryBrowse).hits.map(h => h.id), [20000433]);

    // 2. Tampered gzipped shard fails SHA-256 check.
    const tampered = { ...syn.files, 'TNO-0001-index.json.gz': { body: gzipSync(Buffer.from('[]'), { mtime: 0 }) } };
    await setFixtures(tampered);
    const badHash = reply(m => m.type === 'search' && m.request === 3 && m.done);
    worker.postMessage(search(3, { group: 'TNO' }));
    assert.match((await badHash).error, /snapshot mismatch/i);
    await setFixtures(syn.files);

    // 3. Shard row-count mismatch against manifest during full scan.
    const wrongCountManifest = {
      ...syn.manifest,
      shards: syn.manifest.shards.map((s, i) => i === 0 ? { ...s, count: s.count + 5 } : s)
    };
    const countMismatch = reply(m => m.type === 'search' && m.request === 4 && m.done);
    worker.postMessage(search(4, { manifest: wrongCountManifest, query: 'Vesta', allowFullScan: true }));
    assert.match((await countMismatch).error, /does not match its manifest/i);

    // 4. Declared rows above columnarRowLimit are refused cleanly.
    const hugeManifest = {
      ...syn.manifest,
      shards: [{ ...syn.manifest.shards[0], count: columnarRowLimit + 1 }]
    };
    const tooBig = reply(m => m.type === 'search' && m.request === 5 && m.done);
    worker.postMessage(search(5, { manifest: hugeManifest, query: 'Vesta', allowFullScan: true }));
    assert.match((await tooBig).error, /cache bound/i);
  } finally { await worker.terminate(); }
});

test('worker rejects hostile paths, invalid record requests, and cross-origin messages', async () => {
  const syn = makeSyntheticCatalog();
  const { worker, messages, ready, search, reply, fetched, setFixtures } = startWorker(syn.manifest);
  try {
    await ready;
    await setFixtures(syn.files);

    // Cross-origin message must be silently ignored (zero replies, zero fetches).
    const before = messages.length;
    worker.postMessage({ harness: 'dispatch', origin: 'https://evil.test', payload: search(99) });
    // Send a valid invalid-message sentinel right after so we know the queue drained.
    const sentinel = reply(m => m.request === 100);
    worker.postMessage({ type: 'record', base, manifest: syn.manifest, id: 'x', group: 'MBA', request: 100 });
    const sentinelReply = await sentinel;
    assert.equal(sentinelReply.type, 'record');
    assert.match(sentinelReply.error, /Invalid catalog request/);
    assert(!messages.slice(before).some(m => m.request === 99), 'cross-origin message must not be answered');

    const hostileShard = { ...syn.manifest.shards[0], index: { ...syn.manifest.shards[0].index, file: '../../secrets.json' } };
    for (const [request, overrides] of [
      [1, { base: 'https://evil.test/catalog/' }],
      [2, { base: 'https://catalog.test/solar-system-simulator/' }],
      [3, { manifest: { ...syn.manifest, shards: [hostileShard] } }],
      [4, { page: -1 }],
      [5, { qmax: 0 }],
      [6, { query: 'x'.repeat(201) }]
    ]) {
      const answer = reply(m => m.request === request && m.done);
      worker.postMessage(search(request, overrides));
      assert.match((await answer).error, /Invalid catalog request/);
    }
    assert.deepEqual(await fetched(), []);
  } finally { await worker.terminate(); }
});
