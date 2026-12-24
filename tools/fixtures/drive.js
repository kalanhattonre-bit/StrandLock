// tools/fixtures/drive.js: Tests/fixtures/drive/drive.json (M8.6 part D, docs/shaping/drive-spec.md): the Drive stage of
// tools/shaping/drive-ref.js, bit for bit. Every input comes from a 32-bit generator and the reference uses only
// + - * / sqrt floor and compares, so the C++ gives the same doubles on every machine.
'use strict';
const path = require('path');
const C = require('./common.js');
const FILE = path.join(C.ROOT, 'tools', 'shaping', 'drive-ref.js');

// h = h x 1664525 + 1013904223; 0 <= value < 1
function lcg(seed) { let h = seed >>> 0; return () => { h = (Math.imul(h, 1664525) + 1013904223) >>> 0; return h / 4294967296; }; }

// n frames: left = next - 0.5, then right = 0.5 x (next - 0.5), both times gain
function noise(seed, n, gain) {
  const next = lcg(seed), L = new Float64Array(n), R = new Float64Array(n);
  for (let i = 0; i < n; i++) { L[i] = (next() - 0.5) * gain; R[i] = 0.5 * (next() - 0.5) * gain; }
  return { L, R };
}
// FNV-1a 32 over the 8 little-endian bytes of every double
function fnvF64(arrs) {
  let h = 0x811c9dc5;
  for (const a of arrs) { const u = new Uint8Array(a.buffer, a.byteOffset, a.byteLength); for (let i = 0; i < u.length; i++) { h ^= u[i]; h = Math.imul(h, 0x01000193); } }
  return (h >>> 0).toString(16).padStart(8, '0');
}

// Plays a case exactly as the C++ test does. script: the first entry holds every value of the tick, each later one [tick, changes];
// "reset": true resets the stage before that tick. splits: run sizes, taken in turn inside a tick. cuts: tick t with t % 3 = 1 ends
// after the next of these numbers of samples and the voice takes its place again (retake). spoil: [frame, channel, value].
function play(D, c) {
  const { L, R } = noise(c.seed, c.n, c.gain), st = D.create(c.sr);
  for (const [i, ch, v] of c.spoil || []) (ch ? R : L)[i] = Number(v);
  const T = {}; let e = 0, q = 0, z = 0;
  for (let k = 0, t = 0; k < c.n; t++) {
    while (e < c.script.length && c.script[e][0] === t) { const { reset, ...o } = c.script[e++][1]; if (reset) st.reset(); for (const key in o) T[key] = typeof o[key] === 'string' ? Number(o[key]) : o[key]; }
    const cut = c.cuts && t % 3 === 1 ? c.cuts[z++ % c.cuts.length] : 32, len = Math.min(cut, c.n - k);
    for (let p = 0; p < len;) { const m = c.splits ? Math.min(len - p, c.splits[q++ % c.splits.length]) : len; T.ph = p; st.process(L.subarray(k + p, k + p + m), R.subarray(k + p, k + p + m), m, T); p += m; }
    if (len < 32 && cut < 32) st.retake(len);
    k += len;
  }
  let sum = 0; for (let i = 0; i < c.n; i++) sum += L[i] * L[i] + R[i] * R[i];
  const points = []; for (let i = 0; i < 12; i++) { const f = Math.floor((i + 0.5) * c.n / 12); points.push([f, L[f], R[f]]); }
  return { hash: fnvF64([L, R]), sum, resets: st.resets, points };
}

module.exports = function drive() {
  const D = require(FILE), I = D.internals, cases = [];
  const { L: gL, R: gR } = noise(1, 4800, 1), goldRef = D.levelRef(D.levelTables(gL, gR), 0, 4800);

  // the small functions
  const u = lcg(77), xs = [0, 0.5, -0.5, 1, -1, 20, -20]; for (let i = 0; i < 40; i++) xs.push((u() - 0.5) * 24);
  cases.push({ kind: 'math', fn: 'pow2', args: xs.map(x => [x]), values: xs.map(x => I.pow2(x)) });
  const ss = [0, 1e-9, 1.5707963267948966, -1.5707963267948966, 3.2, -3.2, 1e6, 1e7, -1e7]; for (let i = 0; i < 60; i++) ss.push((u() - 0.5) * (i < 30 ? 14 : 4000));
  cases.push({ kind: 'math', fn: 'sin', args: ss.map(x => [x]), values: ss.map(x => I.sinT(x)) });
  const hs = [[0, 0], [2, 2], [-3, -3], [1, 1], [0.5, 0.5000000000000001], [1.5, 1.5000000000000002], [-1, 1], [5, -5]]; for (let i = 0; i < 60; i++) hs.push([(u() - 0.5) * 6, (u() - 0.5) * 6]);
  cases.push({ kind: 'math', fn: 'hardMean', args: hs, values: hs.map(a => I.hardMean(a[0], a[1])) });

  // the numbers of a tick: [d, ref, mix, harm, auto, gi, cx, cw, ce, co]
  for (let ch = 0; ch < 5; ch++) {
    const rows = [], add = (d, ref, mix, harm, auto) => { const o = {}; I.coefs(ch, { d, ref, mix, harm, auto }, o); rows.push([d, ref, mix, harm, auto, o.gi, o.cx, o.cw, o.ce, o.co]); };
    for (const d of [0, 0.05, 3, 11.999, 12, 24, 24.5, 36, 57.1, 59.99, 60]) { add(d, 0.1, 0.7, 0.3, 1); add(d, 0.1, 1, 0.5, 0); }
    for (let i = 0; i < 30; i++) add(u() * 60, 0.001 + u() * u(), u(), u(), i % 3 ? 1 : u());
    cases.push({ kind: 'coefs', character: ch, rows });
  }

  // the level reference
  for (const [seed, n, gain, spoil] of [[3, 10000, 0.4, []], [4, 9999, 1, [[500, 0, 'NaN'], [600, 1, 'Infinity'], [700, 0, 2e6]]], [5, 256, 1, []], [6, 8, 0.1, []], [7, 5000, 0, []], [8, 0, 1, []]]) {
    const { L, R } = noise(seed, n, gain); for (const [i, ch, v] of spoil) (ch ? R : L)[i] = Number(v);
    const tab = D.levelTables(L, R), w = lcg(seed + 100), refs = [];
    for (const [rs, len] of [[0, n], [0, 64], [256, 512], [n - 1, 1], [n, 100], [-50, 300], [n / 3, n / 3], [n - 5.5, 5000]]) refs.push([rs, len, D.levelRef(tab, rs, len)]);
    for (let i = 0; i < 12; i++) { const rs = w() * n, len = 1 + w() * n; refs.push([rs, len, D.levelRef(tab, rs, len)]); }
    const m = tab.sq.length; cases.push({ kind: 'levels', seed, n, gain, spoil, entries: m, last: [tab.sq[m - 1], tab.ab[m - 1]], middle: [tab.sq[m >> 1], tab.ab[m >> 1]], refs });
  }

  const BASE = { db: 12, armed: false, character: 0, harmonics: 0.5, mix: 1, autoGain: true, quality: 1, ref: goldRef };
  const render = (name, c) => cases.push({ kind: 'render', name, ...c, ...play(D, c) });
  // the spec's own 15 (section 11, 1)
  for (let ch = 0; ch < 5; ch++) for (let q = 0; q < 3; q++) render('golden', { sr: 48000, n: 4800, seed: 1, gain: 1, script: [[0, { ...BASE, character: ch, quality: q, harmonics: 0.3 }], [40, { db: 30 }], [60, { mix: 0.7 }], [80, { db: 0 }], [120, { db: 6 }]] });
  // each Character and Quality at the other rates: on inside the note, out again, on again, and to the next Character and Quality
  for (const sr of [44100, 96000]) for (let ch = 0; ch < 5; ch++) for (let q = 0; q < 3; q++)
    render('comes and goes', { sr, n: 9600, seed: 20 + ch, gain: 0.5, script: [[0, { ...BASE, character: ch, quality: q, db: 0, ref: 0.1 }], [10, { db: 24 }], [60, { db: 0 }], [160, { db: 9 }], [200, { character: (ch + 1) % 5 }], [205, { quality: (q + 1) % 3 }], [240, { ref: 0.4, autoGain: false }]] });
  // everything at random: values, Characters, Qualities, resets, run sizes, cut ticks
  const r = lcg(4242), pickOf = a => a[Math.floor(r() * a.length)];
  for (let i = 0; i < 48; i++) {
    const script = [[0, { ...BASE, db: pickOf([0, 0, 6, 60]), armed: r() < 0.3, character: i % 5, quality: Math.floor(i / 5) % 3, ref: 0.05 + 0.3 * r() }]];
    for (let t = 1 + Math.floor(r() * 6); t < 195; t += 1 + Math.floor(r() * 14)) {
      const o = {}, w = r();
      if (w < 0.45) o.db = pickOf([0, 0, r() * 12, r() * 60, 72, -3, 'NaN']);
      else if (w < 0.55) o.character = Math.floor(r() * 5);
      else if (w < 0.63) o.quality = Math.floor(r() * 3);
      else if (w < 0.72) o.mix = pickOf([0, 1, r(), 'NaN']);
      else if (w < 0.8) o.harmonics = pickOf([0, 1, r(), 'NaN']);
      else if (w < 0.85) o.autoGain = r() < 0.5;
      else if (w < 0.89) o.armed = r() < 0.5;
      else if (w < 0.97) o.ref = pickOf([0, 0.02 + r(), 0.2, 'NaN']);
      else o.reset = true;
      script.push([t, o]);
    }
    const c = { sr: pickOf([44100, 48000, 88200, 96000, 192000]), n: 6000, seed: 100 + i, gain: pickOf([0.02, 0.5, 1, 4]), script };
    if (i % 3 === 1) c.splits = pickOf([[1], [7, 3, 11], [31, 1], [5, 32, 13, 2]]);
    if (i % 4 === 2) c.cuts = Array.from({ length: 9 }, () => 1 + Math.floor(r() * 31));
    render('random ' + i, c);
  }
  // broken input: the stage starts again and plays on
  for (let ch = 0; ch < 5; ch++) for (let q = 0; q < 3; q++) render('broken input', { sr: 48000, n: 4800, seed: 60 + ch, gain: 1, spoil: [[1000, 0, 'NaN'], [1500, 1, 1e300], [2000, 0, '-Infinity'], [2001, 1, 'NaN']], script: [[0, { ...BASE, character: ch, quality: q, db: 24 }]] });

  return { 'drive/drive.json': {
    prototype: { 'tools/shaping/drive-ref.js': C.sha256OfFile(FILE) },
    tolerance: { text: 'exact: every double bit for bit' },
    notes: ['the reference is tools/shaping/drive-ref.js, not the prototype, which has no Drive (docs/shaping/drive-spec.md)',
      'the input of a render or a level table: h = seed (uint32), each value h = h x 1664525 + 1013904223, h / 4294967296; frame by frame left = (value - 0.5) x gain, then right = 0.5 x (value - 0.5) x gain; spoil = [frame, channel, value] written over it',
      'script = [tick, changes]: the first entry sets every value; reset: true resets the stage before that tick',
      'splits = the run sizes inside a tick, in turn; cuts = every tick t with t % 3 = 1 ends after the next of these numbers of samples, then retake',
      'hash = FNV-1a 32 over the 8 little-endian bytes of every output double, left then right; sum = the sum of left^2 + right^2 in order; points = [frame, left, right]',
      'coefs rows = [d, ref, mix, harm, auto, gi, cx, cw, ce, co]; levels refs = [rs, len, levelRef]'],
    cases,
  } };
};
