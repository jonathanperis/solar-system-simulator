import assert from 'node:assert/strict';
import test from 'node:test';
import { createHash } from 'node:crypto';
import { gzipSync } from 'node:zlib';
import { readFileSync } from 'node:fs';
import { matchesIndex, experimentText, fetchPacked, physicalValues, numericIdentityCandidates, routeShards, ColumnarIndex, columnarRowLimit, integrityUnavailableMessage, catalogAssetUrl, parseWorkerMessage, createProgressAnnouncer, dwarfPlanetSpkIds } from '../src/lib/catalog.ts';
import { computeRingLabels, desktopDetailsBreakpoint, detailsPresentationMode, formatMapStatus, shouldAutoOpenMapOnInspect } from '../src/lib/catalogExplorer.ts';

test('catalog filters retain provisional designations, missing size, and explicit physical supplements', () => {
  const row = [20134340,'134340 Pluto (1930 BM)','134340',29.6,null,true];
  assert(matchesIndex(row,'1930 bm',100,'known'));
  assert(!matchesIndex(row,'pluto',20,''));
  assert(!matchesIndex(row,'pluto',100,'unknown'));
  const record = [20134340,row[1],row[2],'TNO',2457588.5,29.6,.25,17,110,113,2447812,null,null,null];
  assert.equal(physicalValues(record).radiusM,1188300);
  const text = experimentText([record],2461200.5);
  assert.match(text,/^SOLAR_EXPERIMENT_V1 2461200.5\n20134340\t/);
  assert.throws(() => experimentText([record,record],2461200.5),/duplicate/i);
  assert.throws(() => experimentText(Array(17).fill(record),2461200.5),/16/);
  const missing = [...record]; missing[5]=null;
  assert.throws(() => experimentText([missing],2461200.5),/orbit/i);
  const dirty = [...record]; dirty[1] = '134340\tPluto\n\r\x00(1930 BM)';
  const cleaned = experimentText([dirty], 2461200.5).split('\n')[1].split('\t')[1];
  assert.equal(cleaned, '134340 Pluto   (1930 BM)');
  for (const id of [20000001, 20134340, 20136199, 20136472, 20136108]) {
    assert.equal(dwarfPlanetSpkIds.has(id), true, String(id));
  }
  assert.equal(dwarfPlanetSpkIds.has(20000004), false);
});

test('digits-only queries are identity lookups routed by manifest ID ranges', () => {
  assert.deepEqual(numericIdentityCandidates(' 433 '), [20000433]);
  assert.deepEqual(numericIdentityCandidates('20134340'), [20134340]);
  assert.deepEqual(numericIdentityCandidates('54000000'), [54000000]);
  for (const text of ['', '1930 BM', '433 Eros', '12a', '0']) assert.equal(numericIdentityCandidates(text)?.length ? 1 : 0, 0, text);
  const manifest = { shards: [
    { class: 'AMO', minId: 20000433, maxId: 50986795 }, { class: 'MBA', minId: 20000001, maxId: 20000300 },
    { class: 'MBA', minId: 20000301, maxId: 20001000 }, { class: 'TNO', minId: 20015760, maxId: 54000000 }] };
  assert.deepEqual(routeShards(manifest, [20000433], '').map(s => s.class), ['AMO', 'MBA']);
  assert.deepEqual(routeShards(manifest, [20000433], 'MBA'), [manifest.shards[2]]);
  assert.deepEqual(routeShards(manifest, [10], ''), []);
});

test('the columnar index searches case-insensitively, filters, paginates and restores display names', () => {
  const index = new ColumnarIndex(6);
  index.append([[20000433,'433 Eros (A898 PA)','433',1.13,16.84,true], [20000719,'719 Albert (A911 TB)','719',1.19,null,true],
    [54000001,'(2020 AB)','2020 AB',null,null,false]], 'AMO');
  index.append([[20001934,'1934 Jeffers (1972 XB)','1934',2.1,null,true], [20002367,'2367 Praha (1981 AK)','2367',2.0,9,true],
    [20007796,'7796 Járacimrman (1996 BG)','7796',2.2,null,true]], 'MBA');
  index.finish();
  assert.equal(index.count, 6);
  const all = { query: '', qmax: Infinity, size: '', group: '' };
  assert.deepEqual(index.search({ ...all, query: 'EROS' }, 0, 50).hits, [{ id: 20000433, name: '433 Eros (A898 PA)', perihelion: 1.13, orbit: true, group: 'AMO' }]);
  assert.deepEqual(index.search({ ...all, query: 'járacim' }, 0, 50).hits.map(h => h.name), ['7796 Járacimrman (1996 BG)']);
  assert.deepEqual(index.search({ ...all, query: '19' }, 0, 50).hits.map(h => h.id), [20000719, 20001934, 20002367, 20007796]);
  assert.deepEqual(index.search({ ...all, query: '19', group: 'MBA' }, 0, 50).hits.map(h => h.id), [20001934, 20002367, 20007796]);
  assert.deepEqual(index.search({ ...all, qmax: 1.15 }, 0, 50).hits.map(h => h.id), [20000433]);
  assert.deepEqual(index.search({ ...all, size: 'known' }, 0, 50).hits.map(h => h.id), [20000433, 20002367]);
  assert.equal(index.search({ ...all, size: 'unknown' }, 0, 50).total, 4);
  const page = index.search({ ...all, query: '(' }, 1, 4);
  assert.equal(page.total, 6); assert.deepEqual(page.hits.map(h => h.id), [20002367, 20007796]);
  assert.deepEqual(index.search({ ...all, query: 'ignored' }, 0, 50, [20002367]).hits.map(h => h.name), ['2367 Praha (1981 AK)']);
  assert.equal(index.search({ ...all, query: 'pa)\n719' }, 0, 50).total, 0);
  assert.deepEqual(index.search(all, 0, 50).hits.find(h => h.id === 54000001), { id: 54000001, name: '(2020 AB)', perihelion: null, orbit: false, group: 'AMO' });
  assert.throws(() => new ColumnarIndex(columnarRowLimit + 1), /bound/);
  assert.throws(() => index.append([[1,'x','x',1,null,true]], 'MBA'), /more rows/);

  // Extra designation search merge and ensureCaseBits buffer growth for long ASCII names.
  const longName = 'A'.repeat(40) + ' LongBodyName ' + 'Z'.repeat(40);
  const extraIdx = new ColumnarIndex(2);
  extraIdx.append([
    [1, longName, '1', 2.0, 10, true],
    [2, 'Nameless Rock', '2026 ZZ99', 1.5, null, true]
  ], 'MBA');
  extraIdx.finish();
  assert.equal(extraIdx.displayName(0), longName);
  assert.deepEqual(extraIdx.search({ ...all, query: 'zz99' }, 0, 50).hits.map(h => h.id), [2]);
});

test('download progress reaches the live region at most every 10% or 5 s', () => {
  let clock = 0;
  const announce = createProgressAnnouncer(() => clock, 5000);
  const spoken = [];
  for (let files = 0; files <= 203; ++files) { clock += 10; if (announce(files, 203)) spoken.push(files); }
  assert.deepEqual(spoken, [0, 21, 41, 61, 82, 102, 122, 143, 163, 183, 203]);
  const slow = createProgressAnnouncer(() => clock, 5000);
  assert.equal(slow(0, 203), true); clock += 4999; assert.equal(slow(1, 203), false); clock += 1; assert.equal(slow(2, 203), true);
});

test('catalog integrity checks fail clearly without Web Crypto instead of skipping verification', async t => {
  const descriptor = Object.getOwnPropertyDescriptor(globalThis, 'crypto');
  t.after(() => Object.defineProperty(globalThis, 'crypto', descriptor));
  Object.defineProperty(globalThis, 'crypto', { value: {}, configurable: true });
  await assert.rejects(fetchPacked('/', { file: 'x', bytes: 0, sha256: '', contentSha256: '' }, 'fixture'), /HTTPS or localhost/);
  assert.match(integrityUnavailableMessage, /SHA-256/);
});

test('catalog requests resolve only pinned shard file names under the catalog directory', () => {
  const asset = file => ({ file, bytes: 1, sha256: '', contentSha256: '' });
  const snapshot = 'ab'.repeat(32);
  assert.equal(catalogAssetUrl('https://site.test/solar-system-simulator/catalog/', asset('MBA-0009-index.json.gz'), snapshot),
    `https://site.test/solar-system-simulator/catalog/MBA-0009-index.json.gz?snapshot=${snapshot}`);
  assert.match(catalogAssetUrl('/solar-system-simulator/catalog/', asset('overview.json.gz'), snapshot), /\/solar-system-simulator\/catalog\/overview\.json\.gz\?snapshot=/);
  for (const file of ['../manifest.json', 'https://evil.test/x.json.gz', '//evil.test/MBA-0001.json.gz', 'MBA-0001.json.gz?x=1', 'mba-0001.json.gz', 'MBA-0001-index.json', '%2e%2e/MBA-0001.json.gz'])
    assert.throws(() => catalogAssetUrl('https://site.test/catalog/', asset(file), snapshot), /catalog file/i, file);
  assert.throws(() => catalogAssetUrl('https://site.test/catalog/', asset('MBA-0001.json.gz'), 'x&y'), /snapshot/i);
  assert.throws(() => catalogAssetUrl('https://evil.test/catalog/', asset('MBA-0001.json.gz'), snapshot, 'https://site.test/'), /origin/i);
});

test('worker messages are validated strictly before any request is built', () => {
  const manifest = { schema: 2, sourceSha256: 'ab'.repeat(32), epoch: 2461200.5, count: 1, classNames: {}, classes: {},
    overview: { file: 'overview.json.gz', bytes: 1, sha256: 'a', contentSha256: 'b' },
    shards: [{ class: 'MBA', count: 1, minId: 1, maxId: 2, index: { file: 'MBA-0001-index.json.gz', bytes: 1, sha256: 'a', contentSha256: 'b' },
      data: { file: 'MBA-0001.json.gz', bytes: 1, sha256: 'a', contentSha256: 'b' } }] };
  const origin = 'https://site.test';
  const search = { type: 'search', base: `${origin}/catalog/`, manifest, query: 'ceres', group: '', qmax: Infinity, size: '', page: 0, request: 1, allowFullScan: false };
  assert.equal(parseWorkerMessage(search, origin)?.type, 'search');
  assert.equal(parseWorkerMessage({ type: 'record', base: `${origin}/catalog/`, manifest, id: 1, group: 'MBA', request: 2 }, origin)?.type, 'record');
  assert.deepEqual(parseWorkerMessage({ type: 'cancel' }, origin), { type: 'cancel' });
  assert.equal(parseWorkerMessage({ ...search, query: 'x'.repeat(200) }, origin)?.type, 'search');
  for (const bad of [null, 'search', { type: 'other' }, { ...search, base: 'https://evil.test/catalog/' }, { ...search, page: -1 }, { ...search, request: 1.5 },
    { ...search, query: 7 }, { ...search, size: 'huge' }, { ...search, qmax: 'x' }, { ...search, qmax: 0 }, { ...search, qmax: -1 }, { ...search, qmax: NaN }, { ...search, query: 'x'.repeat(201) },
    { ...search, manifest: { ...manifest, schema: 1 } }, { ...search, manifest: { ...manifest, sourceSha256: '../x' } },
    { ...search, manifest: { ...manifest, shards: [{ ...manifest.shards[0], index: { ...manifest.shards[0].index, file: '../secret' } }] } },
    { type: 'record', base: `${origin}/catalog/`, manifest, id: 'x', group: 'MBA', request: 2 }])
    assert.equal(parseWorkerMessage(bad, origin), undefined, JSON.stringify(bad)?.slice(0, 120));
});

test('packed assets verify before decoding with or without transparent HTTP decompression', async t => {
  const raw=Buffer.from(JSON.stringify({bodies:1564244})), compressed=gzipSync(raw,{mtime:0});
  const asset={file:'overview.json.gz',bytes:compressed.length,
    sha256:createHash('sha256').update(compressed).digest('hex'),
    contentSha256:createHash('sha256').update(raw).digest('hex')};
  const original=globalThis.fetch;
  t.after(()=>{globalThis.fetch=original;});
  globalThis.fetch=async()=>new Response(compressed);
  assert.deepEqual(await fetchPacked('https://site.test/catalog/',asset,'ab'.repeat(32)),{bodies:1564244});
  globalThis.fetch=async()=>new Response(raw);
  assert.deepEqual(await fetchPacked('https://site.test/catalog/',asset,'ab'.repeat(32)),{bodies:1564244});
  globalThis.fetch=async()=>new Response(Buffer.from('{"bodies":0}'));
  await assert.rejects(fetchPacked('https://site.test/catalog/',asset,'ab'.repeat(32)),/snapshot mismatch/);
  // Tampered gzipped payload also fails SHA-256 verification before decompression.
  globalThis.fetch=async()=>new Response(gzipSync(Buffer.from('{"bodies":0}'),{mtime:0}));
  await assert.rejects(fetchPacked('https://site.test/catalog/',asset,'ab'.repeat(32)),/snapshot mismatch/);
  // Non-200 HTTP status fails cleanly with status code.
  globalThis.fetch=async()=>new Response('',{status:503});
  await assert.rejects(fetchPacked('https://site.test/catalog/',asset,'ab'.repeat(32)),/503/);
  // AbortSignal propagates to fetch.
  const controller=new AbortController();
  controller.abort();
  globalThis.fetch=async(_url,{signal})=>{signal?.throwIfAborted();return new Response(compressed);};
  await assert.rejects(fetchPacked('https://site.test/catalog/',asset,'ab'.repeat(32),controller.signal),{name:'AbortError'});
});

test('density map AU ring labels stagger cleanly so 1 AU and 3 AU never overlap', () => {
  for (const bound of [100, 180, 250, 400]) {
    const labels = computeRingLabels(250 / bound, label => label.length * 8.5);
    assert.ok(labels.some(l => l.au === 1) && labels.some(l => l.au === 3), `bound=${bound}`);
    for (let i = 0; i < labels.length; i++) {
      for (let j = i + 1; j < labels.length; j++) {
        const a = labels[i], b = labels[j];
        const xOverlap = a.x < b.x + b.width + 4 && b.x < a.x + a.width + 4;
        const yOverlap = Math.abs(a.y - b.y) < 14;
        assert.equal(xOverlap && yOverlap, false, `overlap at bound=${bound}: ${a.label} (${a.x},${a.y}) vs ${b.label} (${b.x},${b.y})`);
      }
    }
  }
});

test('small-body details use inline presentation beside the map at 900px+ and modal dialog below 900px', () => {
  assert.equal(desktopDetailsBreakpoint, 900);
  assert.equal(detailsPresentationMode(320), 'modal');
  assert.equal(detailsPresentationMode(899), 'modal');
  assert.equal(detailsPresentationMode(900), 'inline');
  assert.equal(detailsPresentationMode(1440), 'inline');
  assert.equal(shouldAutoOpenMapOnInspect(899), false);
  assert.equal(shouldAutoOpenMapOnInspect(900), true);
  assert.equal(formatMapStatus(1564244, 30808), '1,564,244 mapped records in 30,808 displayed density cells.');
  assert.equal(formatMapStatus(1564244, 30808, '4 Vesta (A807 FA)'), '1,564,244 mapped records in 30,808 displayed density cells. 4 Vesta (A807 FA) highlighted.');
});

test('catalog pages document undated moons and align small-bodies styling with DESIGN.md', () => {
  const catalogIndex = readFileSync(new URL('../src/pages/catalog/index.astro', import.meta.url), 'utf8');
  assert.match(catalogIndex, /2026-06-09/);
  assert.match(catalogIndex, /Daphnis/);
  assert.match(catalogIndex, /S\/2025 U 1/);
  assert.match(catalogIndex, /mean-element/i);

  const smallBodies = readFileSync(new URL('../src/pages/catalog/small-bodies.astro', import.meta.url), 'utf8');
  assert.doesNotMatch(smallBodies, /border-radius\s*:/i);
  assert.doesNotMatch(smallBodies, /font-family:\s*monospace\b/i);
  assert.match(smallBodies, /var\(--mono\)/);
  assert.match(smallBodies, /about\/#data/);
  assert.match(smallBodies, /about\/#model/);
});

test('columnar galloping search locates boundary, dense, and far-end rows accurately', () => {
  const total = 10_000;
  const index = new ColumnarIndex(total);
  const rows = [];
  for (let i = 0; i < total; i++) {
    const label = i === 0 ? 'AlphaFirst'
      : i === 1 ? 'BetaSecond'
      : (i >= 5000 && i <= 5003) ? `DenseCluster-${i}`
      : i === total - 2 ? 'NearEndNeedle'
      : i === total - 1 ? 'VeryLastNeedle'
      : `FillerBody-${i}`;
    rows.push([20_000_000 + i, label, String(i), 2.1, 10, true]);
  }
  index.append(rows, 'MBA');
  index.finish();

  const first = index.search({ query: 'alphafirst', qmax: Infinity, size: '', group: '' }, 0, 10);
  assert.deepEqual(first.hits.map(h => h.id), [20_000_000]);
  const second = index.search({ query: 'betasecond', qmax: Infinity, size: '', group: '' }, 0, 10);
  assert.deepEqual(second.hits.map(h => h.id), [20_000_001]);
  const dense = index.search({ query: 'densecluster', qmax: Infinity, size: '', group: '' }, 0, 10);
  assert.deepEqual(dense.hits.map(h => h.id), [20_005_000, 20_005_001, 20_005_002, 20_005_003]);
  const tail = index.search({ query: 'needle', qmax: Infinity, size: '', group: '' }, 0, 10);
  assert.deepEqual(tail.hits.map(h => h.id), [20_009_998, 20_009_999]);
  assert.equal(tail.total, 2);

  // Direct scalar ID fast paths (0, 1, 2, >2 IDs) and defensive pagination bounds.
  assert.equal(index.search({ query: '', qmax: Infinity, size: '', group: '' }, 0, 10, []).total, 0);
  assert.deepEqual(index.search({ query: '', qmax: Infinity, size: '', group: '' }, 0, 10, [20_009_999]).hits.map(h => h.name), ['VeryLastNeedle']);
  assert.deepEqual(index.search({ query: '', qmax: Infinity, size: '', group: '' }, 0, 10, [20_000_000, 20_009_998]).hits.map(h => h.id), [20_000_000, 20_009_998]);
  assert.deepEqual(index.search({ query: '', qmax: Infinity, size: '', group: '' }, 0, 10, [20_000_000, 20_000_001, 20_009_999]).hits.map(h => h.id), [20_000_000, 20_000_001, 20_009_999]);
  assert.equal(index.search({ query: 'needle', qmax: Infinity, size: '', group: '' }, -5, 10).hits.length, 2);
  const zeroPage = index.search({ query: 'needle', qmax: Infinity, size: '', group: '' }, 0, 0);
  assert.equal(zeroPage.hits.length, 0);
  assert.equal(zeroPage.total, 2);
});

test('columnar displayName preserves all-lowercase, mixed-case, and non-ASCII names', () => {
  const index = new ColumnarIndex(3);
  index.append([
    [1, '2026 aa1', '2026 aa1', 1.1, null, true],
    [2, '1 Ceres (A801 AA)', 'A801 AA', 2.55, 939.4, true],
    [3, '12345 Ōumuamua', '12345', 0.25, null, true],
  ], 'MBA');
  index.finish();
  assert.equal(index.displayName(0), '2026 aa1');
  assert.equal(index.displayName(1), '1 Ceres (A801 AA)');
  assert.equal(index.displayName(2), '12345 Ōumuamua');
});
