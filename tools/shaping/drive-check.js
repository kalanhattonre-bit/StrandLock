'use strict';
/* Proves drive-ref.js. node drive-check.js [part ...]: prints every figure, exits 1 when a criterion fails. */
const path = require('path');
const D = require(path.join(__dirname, 'drive-ref.js')), I = D.internals;
const S = require(path.join(__dirname, '../../prototype-v4/src/sl-sounds.js'));
const NAMES = ['Soft', 'Tape', 'Harmonic', 'Hard', 'Fold'], QN = ['Off', '2x', '4x'], ALL = [0, 1, 2, 3, 4];
let fails = 0, checks = 0;
const only = process.argv.slice(2);
const part = (id, title, f) => { if (only.length && !only.includes(id)) return; console.log('\n[' + id + '] ' + title); f(); };
const check = (ok, text) => { checks++; if (!ok) fails++; console.log((ok ? '  ok    ' : '  FAIL  ') + text); };
const note = t => console.log('        ' + t);
const dB = x => 20 * Math.log10(Math.abs(x) + 1e-30), pad = (v, n) => String(v).padStart(n);

/* ---- measures ---- */
function fft(re, im) {
  const n = re.length;
  for (let i = 1, j = 0; i < n; i++) { let b = n >> 1; for (; j & b; b >>= 1) j ^= b; j ^= b; if (i < j) { let t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; } }
  for (let l = 2; l <= n; l <<= 1) {
    const h = l >> 1, c = new Float64Array(h), s = new Float64Array(h);
    for (let k = 0; k < h; k++) { c[k] = Math.cos(2 * Math.PI * k / l); s[k] = -Math.sin(2 * Math.PI * k / l); }
    for (let i = 0; i < n; i += l) for (let k = 0; k < h; k++) { const a = i + k, b = a + h, x = re[b] * c[k] - im[b] * s[k], y = re[b] * s[k] + im[b] * c[k]; re[b] = re[a] - x; im[b] = im[a] - y; re[a] += x; im[a] += y; }
  }
}
function spectrum(x, start, order) {                       // the 4-term window of GrainRig.cpp grains::spectrum
  const n = 1 << order, re = new Float64Array(n), im = new Float64Array(n);
  for (let i = 0; i < n; i++) { const t = 2 * Math.PI * i / (n - 1); re[i] = (x[start + i] || 0) * (0.35875 - 0.48829 * Math.cos(t) + 0.14128 * Math.cos(2 * t) - 0.01168 * Math.cos(3 * t)); }
  fft(re, im); const m = new Float64Array(n / 2); for (let i = 0; i < n / 2; i++) m[i] = Math.hypot(re[i], im[i]); return m;
}
function offLinesDb(x, sr, f0, start, order) {             // test_aliasing.cpp offLinesDb
  const m = spectrum(x, start, order), bin = sr / (1 << order); let total = 0, off = 0;
  for (let i = Math.ceil(20 / bin); i < m.length; i++) { const hz = i * bin, k = Math.max(1, Math.floor(hz / f0 + 0.5)), p = m[i] * m[i]; total += p; if (Math.abs(hz - k * f0) > 10) off += p; }
  return 10 * Math.log10(off / total + 1e-30);
}
function harmonics(x, sr, f0, N, start, order = 16) {      // level of each harmonic, dB, from the energy within 6 Hz
  const m = spectrum(x, start, order), bin = sr / (1 << order), r = [];
  for (let k = 1; k <= N; k++) { let e = 0; for (let i = Math.floor((k * f0 - 6) / bin); i <= (k * f0 + 6) / bin; i++) e += m[i] * m[i]; r.push(10 * Math.log10(e + 1e-30)); }
  return r;
}
const rms = (x, a = 0, b = x.length) => { let s = 0; for (let i = a; i < b; i++) s += x[i] * x[i]; return Math.sqrt(s / (b - a)); };
const mean = (x, a = 0, b = x.length) => { let s = 0; for (let i = a; i < b; i++) s += x[i]; return s / (b - a); };
const peak = (x, a = 0, b = x.length) => { let s = 0; for (let i = a; i < b; i++) s = Math.max(s, Math.abs(x[i])); return s; };
const maxStep = (x, a, b) => { let s = 0; for (let i = Math.max(1, a); i < Math.min(b, x.length); i++) s = Math.max(s, Math.abs(x[i] - x[i - 1])); return s; };

/* ---- signals ---- */
const sine = (sr, f, n, a = 0.5, ph = 0) => Float64Array.from({ length: n }, (_, i) => a * Math.sin(2 * Math.PI * f * i / sr + ph));
function saw(sr, f, n, r = 0.25) { const o = new Float64Array(n); for (let k = 1; k * f < Math.min(19000, sr * 0.45); k++) { const w = 2 * Math.PI * f * k / sr; for (let i = 0; i < n; i++) o[i] += Math.sin(w * i) / k; } const g = r / rms(o); return o.map(v => v * g); }
function pink(n, seed, r) {
  let h = seed >>> 0; const u = () => { h = (Math.imul(h, 1664525) + 1013904223) >>> 0; return h / 4294967296; };
  const g = () => Math.sqrt(-2 * Math.log(u() + 1e-12)) * Math.cos(2 * Math.PI * u()), b = new Float64Array(7), o = new Float64Array(n);
  for (let i = -20000; i < n; i++) {
    const w = g(); b[0] = 0.99886 * b[0] + w * 0.0555179; b[1] = 0.99332 * b[1] + w * 0.0750759; b[2] = 0.969 * b[2] + w * 0.153852; b[3] = 0.8665 * b[3] + w * 0.3104856;
    b[4] = 0.55 * b[4] + w * 0.5329522; b[5] = -0.7616 * b[5] - w * 0.016898; const v = b[0] + b[1] + b[2] + b[3] + b[4] + b[5] + b[6] + w * 0.5362; b[6] = w * 0.115926; if (i >= 0) o[i] = v;
  }
  const k = r / rms(o); return o.map(v => v * k);
}
const lref = (x, y = x) => D.levelRef(D.levelTables(x, y), 0, x.length);
const BASE = { armed: false, character: D.HARD, harmonics: 0.5, mix: 1, autoGain: true, quality: D.Q_4X };
/* run x through a stage; o: fixed tick values, at (tick number) -> changes, splits: run sizes. ref: the level reference of x unless o gives one */
function run(sr, x, o = {}, at = null, splits = null, xr = null, give = null) {
  const st = D.create(sr), L = Float64Array.from(x), R = Float64Array.from(xr || x), n = x.length, b = { ...BASE, ref: lref(x), ...o };
  let q = 0;
  for (let k = 0; k < n; k += 32) {
    const T = { ...b, ...(at ? at(k / 32) : {}) }, e = Math.min(32, n - k);
    for (let p = 0; p < e;) { const m = splits ? Math.min(e - p, splits[q++ % splits.length]) : e; T.ph = p; st.process(L.subarray(k + p, k + p + m), R.subarray(k + p, k + p + m), m, T); p += m; }
  }
  if (give) { give.R = R; give.st = st; }
  return L;
}
const same = (a, b) => { for (let i = 0; i < a.length; i++) if (!Object.is(a[i], b[i])) return false; return true; };

part('bits', 'total drive 0 touches nothing; a tick split into any runs gives the same bits', () => {
  const x = pink(12800, 3, 0.2), y = pink(12800, 4, 0.1);
  const g = {}; const z = run(48000, x, { db: 0 }, null, null, y, g);
  check(same(z, x) && same(g.R, y), 'drive 0 with a flat lane: both channels bit for bit the input');
  let bad = 0, n = 0;
  for (const ch of ALL) for (const q of [0, 1, 2]) {
    const at = t => ({ db: t < 60 ? 0 : t < 150 ? 20 : t < 260 ? 6 : t < 340 ? 0 : 9, character: t > 200 ? (ch + 1) % 5 : ch, quality: t > 230 ? (q + 1) % 3 : q, mix: t > 100 ? 0.6 : 1, ref: t > 120 ? 0.1 : 0.2 });
    const A = {}, B = {}, a = run(48000, x, {}, at, null, y, A);
    for (const s of [[1], [7, 3, 11], [31, 1], [5, 32, 13, 2]]) { n++; const b = run(48000, x, {}, at, s, y, B); if (!same(a, b) || !same(A.R, B.R)) bad++; }
  }
  check(bad === 0, `${n} cases (5 characters, 3 qualities, 4 split patterns, everything changing on the way, the stage coming in, going out and coming in again): ${bad} differ`);
});

const cmul = (a, b) => [a[0] * b[0] - a[1] * b[1], a[0] * b[1] + a[1] * b[0]];
function hbResponse(c, f) {
  const e = [Math.cos(4 * Math.PI * f), -Math.sin(4 * Math.PI * f)], r = [[1, 0], [1, 0]];
  c.forEach((a, i) => { const d = [1 + a * e[0], a * e[1]], m = d[0] * d[0] + d[1] * d[1]; r[i % 2] = cmul(r[i % 2], cmul([a + e[0], e[1]], [d[0] / m, -d[1] / m])); });
  const o = cmul(r[1], [Math.cos(2 * Math.PI * f), -Math.sin(2 * Math.PI * f)]); return Math.hypot(r[0][0] + o[0], r[0][1] + o[1]) / 2;
}
part('filters', 'the half-band filters, and the response just above drive 0', () => {
  for (const [name, c, lo, hi, want] of [['outer (8 coefficients)', I.HB_OUTER, 0.24, 0.26, -80], ['inner (3 coefficients)', I.HB_INNER, 0.125, 0.375, -85]]) {
    let s = 0, p = 1; for (let f = hi; f <= 0.5; f += 1e-4) s = Math.max(s, hbResponse(c, f)); for (let f = 0; f <= lo; f += 1e-4) p = Math.min(p, hbResponse(c, f));
    check(dB(s) < want, `${name}: ${dB(s).toFixed(1)} dB from ${hi} of its rate (at most ${want}), pass-band ripple ${(-dB(p)).toExponential(1)} dB up to ${lo}`);
    note('coefficients ' + Array.from(c).join(', '));
  }
  for (const sr of [44100, 48000, 96000]) for (const q of [1, 2]) {
    let worst = 0; const gd = [], droop = [];
    for (const ch of ALL) for (const db of [0.05, 6]) {
      const n = 16384, x = new Float64Array(n); x[64] = 1e-3;
      const y = run(sr, x, { character: ch, quality: q, db, ref: 0.25 }), re = Float64Array.from(y), im = new Float64Array(n); fft(re, im);
      const mag = f => { const i = Math.round(f * n / sr); return Math.hypot(re[i], im[i]); }, k0 = mag(1000);
      if (db > 1) { droop.push(NAMES[ch] + ' ' + dB(mag(16000) / k0).toFixed(2)); continue; }
      for (let f = 20; f <= 16000; f += 20) worst = Math.max(worst, Math.abs(dB(mag(f) / 1e-3)));
      const i = Math.round(1000 * n / sr), ph = j => Math.atan2(im[j], re[j]); gd.push(-(ph(i + 1) - ph(i - 1)) / (2 * 2 * Math.PI / n) - 64);
    }
    check(worst <= 0.5, `${sr / 1000} kHz ${QN[q]}, drive 0.05 dB: within ${worst.toFixed(3)} dB from 20 Hz to 16 kHz (at most 0.5); delay at 1 kHz ${Math.min(...gd).toFixed(2)} to ${Math.max(...gd).toFixed(2)} samples`);
    note('at 6 dB of drive a very quiet signal at 16 kHz against 1 kHz, dB: ' + droop.join(', '));
  }
});

part('harmonics', 'the five characters: first 9 harmonics in dB, 110 Hz, 48 kHz, 4x', () => {
  const sr = 48000, n = 80000, si = sine(sr, 110, n), sa = saw(sr, 110, n), base = harmonics(sa, sr, 110, 9, 9000);
  const seen = {};
  for (const db of [12, 24]) {
    note(`sine, ${db} dB (against the 1st)           then: saw, ${db} dB (against the same saw undriven, 1st = 0)`);
    for (const [ch, h] of [[0, 0.5], [1, 0.5], [2, 0], [2, 0.5], [2, 1], [3, 0.5], [4, 0.5]]) {
      const a = harmonics(run(sr, si, { character: ch, harmonics: h, db }), sr, 110, 9, 9000), b = harmonics(run(sr, sa, { character: ch, harmonics: h, db }), sr, 110, 9, 9000);
      const A = a.map(v => Math.max(-120, v - a[0])), B = b.map((v, i) => v - base[i] - (b[0] - base[0]));
      note((NAMES[ch] + (ch === 2 ? ' ' + h : '')).padEnd(13) + A.map(v => pad(v.toFixed(0), 5)).join('') + '   |' + B.map(v => pad(v.toFixed(0), 5)).join(''));
      if (h === 0.5) seen[ch + '/' + db] = A.map(v => Math.max(-60, v));
    }
  }
  let least = 1e9, who = '';
  for (const db of [12, 24]) for (const a of ALL) for (const b of ALL) if (a < b) { const d = Math.max(...seen[a + '/' + db].map((v, i) => Math.abs(v - seen[b + '/' + db][i]))); if (d < least) { least = d; who = `${NAMES[a]} and ${NAMES[b]} at ${db} dB`; } }
  check(least >= 6, `every pair of characters differs by at least 6 dB in some harmonic of the sine; the closest pair: ${who}, ${least.toFixed(1)} dB`);
  const x = sine(sr, 200, n);
  for (const h of [0, 1]) for (const db of [6, 12, 24, 36, 60]) {
    const a = harmonics(run(sr, x, { character: 2, harmonics: h, db }), sr, 200, 5, 9000).map(v => Math.pow(10, v / 10)), r = 10 * Math.log10((a[1] + a[3]) / (a[2] + a[4]));
    check(h ? r <= -20 : r >= 20, `Harmonic, 200 Hz sine, ${db} dB, Harmonics ${h * 100} %: 2nd + 4th against 3rd + 5th ${r.toFixed(0)} dB (20 the right way)`);
  }
  let dc = -999; const pulse = saw(sr, 110, n).map((v, i) => (i * 110 / sr) % 1 < 0.15 ? 0.6 : -0.6 * 0.15 / 0.85); for (const ch of ALL) for (const h of [0, 1]) for (const db of [12, 36, 60]) for (const s of [x, pulse, saw(sr, 110, n), saw(sr, 110, n).map((v, i) => v * (1 + 0.5 * Math.sin(2 * Math.PI * 3 * i / sr)))]) { const y = run(sr, s, { character: ch, harmonics: h, db }); dc = Math.max(dc, dB((mean(y, 24000, 72000) - mean(s, 24000, 72000)) / rms(y))); }
  check(dc < -50, `no DC left after 0.5 s (all five, 12 to 60 dB, sine, saw, a lopsided 15 % pulse, a saw in 3 Hz tremolo): at most ${dc.toFixed(0)} dB against the RMS`);
  let g = 0; for (const h of [0, 0.5, 1]) for (const db of [24, 60]) { const y = run(sr, x.map(v => v * 100), { character: 2, harmonics: h, db, ref: lref(x) }); g = Math.max(g, peak(y) / peak(x) / 100); }
  check(g < 1.01, `Harmonic with a signal 40 dB above the level reference: the peak is at most ${g.toFixed(2)}x the input's (no blow-up)`);
});

part('gain', 'Auto Gain on pink noise: within 1.5 dB of the dry RMS', () => {
  const sr = 48000, n = 1 << 16, x = pink(n, 12, 0.125), of = (y, z = x) => dB(rms(y, 4800) / rms(z, 4800)); let worst = 0, scale = 0;
  for (const ch of ALL) {
    const row = [], at = {};
    for (const lev of [-30, -18, -6]) { const z = pink(n, 11, Math.pow(10, lev / 20)); for (const db of [0, 1, 3, 12, 24, 36, 60]) { const y = run(sr, z, { character: ch, db }), d = of(y, z); worst = Math.max(worst, Math.abs(d)); row.push(d); at[lev + '/' + db] = y; } }
    note(NAMES[ch].padEnd(9) + ' at -30 / -18 / -6 dBFS, drive 0 1 3 12 24 36 60:  ' + [0, 7, 14].map(k => row.slice(k, k + 7).map(v => v.toFixed(2)).join(' ')).join('  |  '));
    for (const db of [12, 60]) { const a = at['-30/' + db], b = at['-6/' + db], k = Math.pow(10, 24 / 20); for (let i = 0; i < n; i++) scale = Math.max(scale, Math.abs(a[i] * k - b[i])); }
  }
  check(worst <= 1.5, `worst of 105 cases ${worst.toFixed(2)} dB (at most 1.5)`);
  note(`the same noise 24 dB louder gives the same sound 24 dB louder: largest difference ${scale.toExponential(1)}`);
  let w2 = 0, w3 = 0, w4 = 0, who = '';
  for (const s of [44100, 48000, 96000]) for (const q of [0, 1, 2]) for (const ch of ALL) for (const mix of [0.5, 1]) for (const db of [12, 24, 36, 60]) { const d = Math.abs(of(run(s, x, { character: ch, db, mix, quality: q }))); if (d > w4) { w4 = d; who = `${s / 1000} kHz ${QN[q]} ${NAMES[ch]} ${db} dB Mix ${mix * 100}`; } }
  check(w4 <= 1.5, `also at 44.1, 48 and 96 kHz, every Quality, Mix 50 and 100 %: ${w4.toFixed(2)} dB (${who})`);
  for (const ch of ALL) for (const mix of [0.25, 0.75]) for (const db of [2, 12, 36]) w2 = Math.max(w2, Math.abs(of(run(sr, x, { character: ch, db, mix }))));
  for (const h of [0, 0.25, 0.75, 1]) for (const db of [12, 36, 60]) w3 = Math.max(w3, Math.abs(of(run(sr, x, { character: 2, db, harmonics: h }))));
  check(w2 <= 1.5 && w3 <= 1.5, `also at Mix 25 and 75 % (${w2.toFixed(2)} dB) and Harmonic at every Harmonics (${w3.toFixed(2)} dB)`);
  let up = -99, pk = 0;
  for (const ch of ALL) { const r = []; for (const db of [3, 12, 24, 36, 60]) { const y = run(sr, x, { character: ch, db, autoGain: false }), d = of(y); up = Math.max(up, d); pk = Math.max(pk, peak(y) / lref(x)); r.push(d.toFixed(1)); } note(`Auto Gain off, ${NAMES[ch]}: louder by ${r.join(', ')} dB at drive 3, 12, 24, 36, 60`); }
  check(up <= 14, `Auto Gain off is bounded: at most ${up.toFixed(1)} dB louder, peak ${dB(pk).toFixed(1)} dB above the level reference`);
});

/* the test sounds of drive-spec.md section 9: 2 s at 48 kHz, no library noise, so the C++ test makes the same ones */
function testSounds() {
  const sr = 48000, n = 2 * sr, make = f => Float64Array.from({ length: n }, (_, i) => f(i)); let h = 5;
  const nz = make(() => { h = (Math.imul(h, 1664525) + 1013904223) >>> 0; return h / 4294967296 * 2 - 1; });
  const hit = (t, i) => 0.9 * Math.exp(-t / 0.03) * (0.6 * Math.sin(2 * Math.PI * 90 * t) + 0.4 * nz[i]);
  return { 'one hit in 2 s': make(i => hit(i / sr, i)), 'drum loop': make(i => hit((i % 12000) / sr, i)),
    pluck: make(i => { let s = 0; for (let k = 1; k * 196 < 16000; k++) s += Math.sin(2 * Math.PI * k * 196 * i / sr) / k; return 0.8 * Math.exp(-i / sr / 0.15) * s * 2 / Math.PI; }) };
}
part('feel', 'gentle below 6 dB on struck notes; the first moments of a lopsided wave; bright and dark noise (Auto Gain on, 2x)', () => {
  const sr = 48000, n = 96000, m = 9600, T = testSounds(), piano = new Float64Array(n);
  for (let k = 1; k <= 24; k++) { const f = 130.8 * k * Math.sqrt(1 + 0.0004 * k * k), a = 0.5 / k, tau = 1.2 / (1 + 0.15 * k); for (let i = 0; i < n; i++) { const t = i / sr; piano[i] += a * Math.exp(-t / tau) * Math.sin(2 * Math.PI * f * t); } }
  const worst = { 3: 0, 6: 0, 6.1: 0 };
  for (const [name, x] of [['piano-like note', piano], ['pluck', T.pluck], ['one hit', T['one hit in 2 s']]]) {
    const ref = lref(x), top = peak(x, 0, m), head = x.subarray(0, m);
    note(name + ', first peak against dry at 1 / 3 / 6 / 9 / 12 dB: ' + ALL.map(ch => NAMES[ch] + ' ' + [1, 3, 6, 9, 12].map(db => { const d = dB(peak(run(sr, head, { character: ch, db, quality: 1, ref })) / top);
      if (db === 3) worst[3] = Math.min(worst[3], d); if (db === 6) worst[ch === D.FOLD ? 6.1 : 6] = Math.min(worst[ch === D.FOLD ? 6.1 : 6], d); return d.toFixed(1); }).join(' ')).join(' | ')); }
  check(worst[3] > -2, `a struck note keeps its attack at 3 dB: the first peak is at most ${(-worst[3]).toFixed(1)} dB down (limit 2)`);
  check(worst[6] > -4 && worst[6.1] > -8, `and at 6 dB: at most ${(-worst[6]).toFixed(1)} dB down (limit 4), Fold ${(-worst[6.1]).toFixed(1)} (limit 8)`);
  const pulse = Float64Array.from({ length: 14400 }, (_, i) => 0.3 * ((i * 137 / sr) % 1 < 0.15 ? 0.85 : -0.15)), w = Math.round(10 * sr / 137);
  const voice = Float64Array.from({ length: 14400 }, (_, i) => { const p = 2 * Math.PI * 150 * i / sr; return 0.2 * (Math.sin(p) + 0.6 * Math.sin(2 * p + 1.2) + 0.4 * Math.sin(3 * p + 2)); });
  const push = (x, ch, len) => { const y = run(sr, x, { character: ch, db: 24, quality: 1 }); return [0, 960, 2400].map(a => dB(mean(y, a, a + len) / rms(y, a, a + len))); };
  let pu = -999, fo = -999, vo = -999; const lines = [];
  for (const ch of ALL) { const a = push(pulse, ch, w), b = push(voice, ch, 3200); if (ch === D.FOLD) fo = a[1]; else pu = Math.max(pu, a[1]); vo = Math.max(vo, b[1]); lines.push(NAMES[ch] + ' ' + a.map(v => v.toFixed(0)).join(' ') + ', ' + b.map(v => v.toFixed(0)).join(' ')); }
  note('24 dB, mean over 73 / 67 ms against the RMS, from 0 / 20 / 50 ms after the start, a 15 % pulse, then a voice-like wave: ' + lines.join(' | '));
  check(pu < -18 && fo < -12 && vo < -26, `the push of a lopsided wave has died away after 20 ms: pulse ${pu.toFixed(0)} dB (limit -18), on Fold ${fo.toFixed(0)} (limit -12), voice-like ${vo.toFixed(0)} (limit -26)`);
  let h = 9; const u = () => { h = (Math.imul(h, 1664525) + 1013904223) >>> 0; return h / 2147483648 - 1; }, white = Float64Array.from({ length: 48000 }, () => 0.2 * u()), brown = new Float64Array(48000);
  for (let i = 0, s = 0; i < 48000; i++) { s = 0.9975 * s + u(); brown[i] = 0.01 * s; }
  for (const [name, x] of [['white noise', white], ['brown noise', brown]]) note(name + ', RMS against dry at 6 / 12 / 24 / 36 dB: ' + ALL.map(ch => NAMES[ch] + ' ' + [6, 12, 24, 36].map(db => dB(rms(run(sr, x, { character: ch, db, quality: 1 })) / rms(x)).toFixed(1)).join(' ')).join(' | '));
});
part('level', 'the level reference: hits, loops and the starter sounds, Auto Gain on, 2x', () => {
  const dbs = [3, 12, 24, 36, 60], w = {}, seen = (k, v, name) => { if (!w[k] || Math.abs(v) > Math.abs(w[k].v)) w[k] = { v, name }; };
  note('change of the RMS / of the loudest peak, dB, at drive 3, 12, 24, 36, 60');
  const line = (group, name, sr, L, R, ref) => {
    const pk = Math.max(peak(L), peak(R)), en = Math.hypot(rms(L), rms(R));
    note(`${name.padEnd(14)} reference ${dB(ref).toFixed(1)} dBFS, RMS ${dB(en / Math.SQRT2).toFixed(1)}: ` + ALL.map(ch => NAMES[ch] + ' ' + dbs.map(db => { const g = {}, y = run(sr, L, { character: ch, db, ref, quality: 1 }, null, null, R, g), a = dB(Math.hypot(rms(y), rms(g.R)) / en), b = dB(Math.max(peak(y), peak(g.R)) / pk), id = `${name}, ${NAMES[ch]} ${db} dB`; seen(group + (db > 36 ? '60' : '36'), a, id); seen(group + 'peak', Math.min(b, 0), id); return a.toFixed(1) + '/' + b.toFixed(0); }).join(' ')).join('  '));
  };
  const T = testSounds(); for (const k in T) line(k === 'pluck' ? 'p' : 'h', k, 48000, T[k], T[k], lref(T[k]));
  for (const id of ['sawopen', 'saw', 'square', 'pad', 'vowel', 'pluck', 'beat', 'noise']) { const c = S.make(id).channels, n = 88200; line(id === 'square' ? 'q' : 's', '*' + id, 44100, Float64Array.from(c[0]).subarray(0, n), Float64Array.from(c[1]).subarray(0, n), lref(c[0], c[1])); }
  const say = (k, lim, text) => check(Math.abs(w[k].v) <= lim, `${text}: at most ${w[k].v.toFixed(1)} dB (${w[k].name}; limit ${lim})`);
  say('h36', 2, 'one hit and the drum loop, 3 to 36 dB, RMS'); say('h60', 3.5, 'the same at 60 dB (knob and lane both full), RMS'); say('hpeak', 8, 'the same, how far the loudest peak comes down');
  say('p36', 3, 'the pluck, 3 to 36 dB, RMS'); say('p60', 5.5, 'the pluck at 60 dB, RMS');
  say('s36', 4, 'the starter sounds without Square, 3 to 36 dB, RMS'); say('s60', 4.5, 'the same at 60 dB, RMS'); say('q36', 3.5, 'Square, 3 to 36 dB, RMS'); say('q60', 6.5, 'Square at 60 dB, RMS');
  const sr = 44100, x = sine(sr, 220, 3 * sr, 0.8).map((v, i) => v * Math.exp(-i / (0.5 * sr))), ref = lref(x.subarray(0, sr)), y = run(sr, x, { character: 0, db: 24, ref }), ts = [0, 0.5, 1, 1.5, 2];
  note(`decaying 220 Hz note, Soft 24 dB: 3rd harmonic at 0 .5 1 1.5 2 s ${ts.map(t => { const h = harmonics(y, sr, 220, 3, Math.floor(t * sr), 14); return (h[2] - h[0]).toFixed(0); }).join(' ')} dB: the tail cleans up`);
  const from = 32 * 690, chased = run(sr, x.subarray(from), { character: 0, db: 24, ref });
  const diff = t => { let s = 0; for (let i = Math.floor(t * sr); i < (t + 0.02) * sr; i++) s = Math.max(s, Math.abs(y[from + i] - chased[i])); return dB(s / rms(y, from, from + 4410)); }, d1 = diff(0.005), d3 = diff(0.3);
  check(d1 < -30 && d3 < -60, `Play pressed inside the note (0.5 s in): the uninterrupted sound within ${d1.toFixed(0)} dB after 5 ms (a slow offset, not a different tone) and ${d3.toFixed(0)} dB after 0.3 s`);
  const z = pink(sr, 9, 0.1), floor = run(sr, z, { character: 3, db: 60, ref: 0, autoGain: false }); check(peak(floor) <= 0.001 / I.K[3] * 3, `a silent Region (reference 0), Hard at 60 dB, Auto Gain off, noise at -20 dBFS: held by the -60 dBFS floor, peak ${dB(peak(floor)).toFixed(0)} dBFS`);
  const tl = [[0, 24, 1], [0, 36, 1], [3, 36, 1], [3, 60, 1]].map(([ch, db]) => { const p = T.pluck, o = run(48000, p, { character: ch, db, quality: 1 }); return `${NAMES[ch]} ${db} dB +${dB(rms(o, 48000, 72000) / rms(p, 48000, 72000)).toFixed(1)}`; }); note(`the pluck's tail, 1 to 1.5 s in (${dB(rms(T.pluck, 48000, 72000) / lref(T.pluck)).toFixed(0)} dB under the reference): ` + tl.join(', '));
  // the tables
  const a = pink(10000, 5, 0.1), b = pink(10000, 6, 0.2), t = D.levelTables(a, b), exact = (f, e) => { let s = 0, m = 0; for (let i = f; i < e; i++) { s += (a[i] ** 2 + b[i] ** 2) / 2; m += (Math.abs(a[i]) + Math.abs(b[i])) / 2; } return s / (1.2533141373155003 * m); };
  const e1 = Math.abs(D.levelRef(t, 1024, 8192) / exact(1024, 9216) - 1), e2 = Math.abs(D.levelRef(t, 9000, 5000) / D.levelRef(t, 9000, 1000) - 1), e3 = Math.abs(dB(D.levelRef(t, 1000, 6000) / exact(1000, 7000)));
  check(t.sq.length === 41 && e1 < 1e-12 && e2 < 1e-12 && e3 < 0.1, `the level tables: at table points exact (${e1.toExponential(1)}), between them ${e3.toFixed(4)} dB off, past the sound's end nothing is added (${e2.toExponential(1)})`);
  const long = new Float64Array(80000); long.set(a, 5000); const q = pink(1000, 7, 0.1); q[500] = NaN; q[600] = Infinity;
  const e4 = Math.abs(dB(lref(long) / lref(a))), one = Math.abs(dB(lref(a, new Float64Array(10000)) / lref(a)));
  check(e4 < 1e-9 && one < 1e-9 && lref(q) > 0.05 && lref(new Float64Array(5000)) === 0 && D.levelRef(D.levelTables([], []), 0, 64) === 0, `eight times as much Region, the rest silent: ${e4.toExponential(1)} dB; one channel silent: ${one.toExponential(1)} dB; NaN and infinity in the sound: ${lref(q).toFixed(3)}; silence and an empty sound: 0`);
});
part('idle', 'the stage goes out again, a cut tick, the peaks at total 0', () => {
  const sr = 48000, x = saw(sr, 196, 96000); let late = 0, stays = 0, again = -999;
  for (const ch of ALL) for (const q of [0, 1, 2]) {
    const y = run(sr, x, { character: ch, quality: q }, t => ({ db: t < 300 ? 6 : 0 })), z = run(sr, x, { character: ch, quality: q, armed: true }, t => ({ db: t < 300 ? 6 : 0 })), u = run(sr, x, { character: ch, quality: q }, t => ({ db: t < 300 || t >= 335 ? 6 : 0 }));
    let e = x.length; while (e > 0 && Object.is(y[e - 1], x[e - 1])) e--; late = Math.max(late, e - 300 * 32); if (q > 0 && same(z.subarray(40000), x.subarray(40000))) stays++;
    const v = run(sr, x, { character: ch, quality: q, db: 6 }), k = 335 * 32 + 9600; again = Math.max(again, dB(peak(u.map((a, i) => a - v[i]), k + 24000) / peak(x)));
  }
  check(late <= 27 * 48, `the knob goes 6 dB -> 0 under a held note: from ${(late / 48).toFixed(1)} ms later on the output is bit for bit the plain sound, as a voice chased there`);
  check(stays === 0 && again < -60, `an armed note keeps the stage at 0; a knob that comes back while the stage goes out plays the driven sound again (${again.toFixed(0)} dB apart after 0.7 s)`);
  // Voice::retakePlace: the tick is cut and a new one begins
  const lane = t => ({ db: t % 40 < 20 ? 0 : 24, mix: t % 90 < 45 ? 1 : 0.3, ref: t % 120 < 60 ? 0.2 : 0.4 }); let jump = 0, without = 0, step = 0;
  const cutRun = (ch, rule, cuts) => { const st = D.create(sr), L = Float64Array.from(sine(sr, 220, 38400)), Z = new Float64Array(38400); let k = 0, t = 0, last = null, seed = 9; while (k < 38400) { seed = (Math.imul(seed, 1664525) + 1013904223) >>> 0; const cut = cuts && t % 3 === 1 ? 1 + seed % 31 : 32, n = Math.min(cut, 38400 - k); st.process(L.subarray(k, k + n), Z.subarray(k, k + n), n, { ...BASE, character: ch, armed: true, ref: 0.3, ...lane(t), ph: 0 }); const c = st.cores[st.cur]; if (last !== null) { const j = Math.abs(dB(c.c0.gi / last)); if (rule) jump = Math.max(jump, j); else without = Math.max(without, j); } last = c.c0.gi + (c.c1.gi - c.c0.gi) * n / 32; if (n < 32 && rule) st.retake(n); k += n; t++; } return L; };
  for (const ch of [0, 1, 3, 4]) { const a = cutRun(ch, true, true), b = cutRun(ch, true, false); step = Math.max(step, maxStep(a, 4800, 38400) / maxStep(b, 4800, 38400)); cutRun(ch, false, true); }
  check(jump < 1e-9 && step <= 1.5, `a tick cut at any sample while drive, Mix and the reference move (3,200 cuts): the input gain goes on with ${jump.toExponential(1)} dB of a step (without the rule ${without.toFixed(1)} dB); largest sample step ${step.toFixed(2)} x that of the uncut sound`);
  // total 0 with the stage on: flat in level, not in peaks
  const T = { saw: x, 'drum loop': testSounds()['drum loop'], 'pink noise': pink(96000, 8, 0.1) }, top = []; let most = 0; for (const k in T) for (const q of [1, 2]) { const y = run(sr, T[k], { character: 0, db: 0, armed: true, quality: q }), p = dB(peak(y, 4800) / peak(T[k], 4800)); most = Math.max(most, p); top.push(`${k} ${QN[q]} ${p.toFixed(2)} (RMS ${dB(rms(y, 4800) / rms(T[k], 4800)).toFixed(2)})`); }
  check(most <= 2.5, 'a note with a Drive lane, where the lane is 0: peaks over the plain sound, dB: ' + top.join(', '));
  // the limiter behind one note, as in shape-check.js (0.8 x 0.8 x 1.3: the Volume lane's default)
  const rel = 1 - Math.exp(-1 / (0.08 * sr)), base = 0.8 * 0.8 * 1.3, lim = (L, R) => { let g = 1, pre = 0, out = 0, low = 1; for (let i = 0; i < L.length; ++i) { const p = Math.max(Math.abs(L[i]), Math.abs(R[i])), t = p > 0.9 ? 0.9 / p : 1; pre = Math.max(pre, p); g = t < g ? t : g + (t - g) * rel; low = Math.min(low, g); out = Math.max(out, Math.min(0.98, p * g)); } return { pre, out, low }; };
  const X = require(path.join(__dirname, 'shape-ref.js')), zero = new Float64Array(96000), res = (x, ty) => { const F = new X.ToneFilter(), o = Float64Array.from(x), z = new Float64Array(32); F.init(sr); for (let i = 0; i < o.length; i += 32) { F.tick(ty, 0.5 + 0.45 * Math.sin(i / 5000), 1); F.run(o.subarray(i, i + 32), z, 32, 0); } return o; };
  let out = 0, pre = 0, deep = 0; const t = [];
  for (const id of ['sawopen', 'saw', 'square', 'pad', 'vowel', 'pluck', 'beat', 'noise']) {
    const c = S.make(id).channels, ref = lref(c[0], c[1]), src = Float64Array.from(c[0].subarray(0, 96000)), at = o => run(sr, src, { ref, quality: 1, character: 0, ...o }).map(v => v * base * Math.SQRT2);
    const r = [src.map(v => v * base * Math.SQRT2), at({ db: 0, armed: true }), at({ db: 24 }), at({ db: 24, character: 3 }), at({ db: 24, character: 1 })].map(v => lim(v, zero)); t.push(`${id} ${r.map(v => v.pre.toFixed(2)).join(' ')} (${dB(r[0].low).toFixed(1)}, ${dB(r[1].low).toFixed(1)})`); deep = Math.min(deep, dB(r[1].low));
    for (const v of r) out = Math.max(out, v.out);
    for (const ty of [X.LOW, X.BAND, X.HIGH]) for (const o of [{ db: 0, armed: true }, { db: 24, character: 3 }]) { const v = lim(res(at(o), ty), zero); out = Math.max(out, v.out); pre = Math.max(pre, v.pre); }
  }
  note('one note hard left, peak before the limiter: plain, stage on at total 0, Soft / Hard / Tape at 24 dB (the limiter\'s deepest cut plain, at total 0, dB): ' + t.join('; '));
  check(out <= 0.98 && deep > -3, `the 0.98 guard holds with a Drive lane drawn: highest output ${out.toFixed(3)}, Resonance 1 in every type, Tone sweeping, hard left (before the limiter up to ${pre.toFixed(2)}); at total 0 without Resonance the limiter cuts at most ${(-deep).toFixed(1)} dB`);
});

part('alias', 'aliasing of the stage alone, the reference at the test tone\'s level: energy off the harmonic lines, dB (test_aliasing.cpp offLinesDb)', () => {
  // the same stage with the curve read plainly at each oversampled point (no antiderivative), for comparison
  const M = { exports: {} }; new Function('module', require('fs').readFileSync(path.join(__dirname, 'drive-ref.js'), 'utf8').replace('os > 1 ? hardMean(v, P.v1)', 'false ? 0').replace('os > 1 ? (v + P.v1) / (s + P.s1)', 'false ? 0'))(M);
  const plain = (sr, x, o) => { const st = M.exports.create(sr), L = Float64Array.from(x), R = new Float64Array(x.length), ref = lref(x); for (let k = 0; k < x.length; k += 32) st.process(L.subarray(k, k + 32), R.subarray(k, k + 32), Math.min(32, x.length - k), { ...BASE, ref, ph: 0, ...o }); return L; };
  for (const sr of [44100, 48000, 96000]) {
    const st = Math.floor(0.5 * sr), n = st + 65536, x = sine(sr, 5000, n), y = saw(sr, 1987, n);
    for (const [name, z, f0] of [['5 kHz sine', x, 5000], ['1987 Hz saw', y, 1987]]) {
      const fig = (q, ch = 3, db = 24) => offLinesDb(run(sr, z, { character: ch, quality: q, db }), sr, f0, st, 16), pl = q => offLinesDb(plain(sr, z, { character: 3, quality: q, db: 24 }), sr, f0, st, 16);
      const f4 = fig(2), line = `${sr / 1000} kHz, ${name}, Hard 24 dB: 4x ${f4.toFixed(1)} (without the antiderivative ${pl(2).toFixed(1)}), 2x ${fig(1).toFixed(1)} (${pl(1).toFixed(1)}), Off ${fig(0).toFixed(1)}`;
      if (f0 === 5000) check(f4 <= -63, line + '; 4x at most -60, with 3 to spare'); else note(line);
      note('  4x / 2x at 24 dB: ' + ALL.filter(c => c !== 3).map(c => `${NAMES[c]} ${fig(2, c).toFixed(0)} / ${fig(1, c).toFixed(0)}`).join(', ') + `; Hard 4x at 12, 36, 60 dB: ${[12, 36, 60].map(d => fig(2, 3, d).toFixed(0)).join(', ')}`);
    }
    const near = [3000, 3500, 4000, 4500, 5500, 6000, 7000].map(f => { const g = f + 0.37; return `${f}: ${offLinesDb(run(sr, sine(sr, g, n), { db: 24 }), sr, g, st, 16).toFixed(0)}`; }); note('  Hard 4x 24 dB, other sines: ' + near.join(', '));
  }
});

part('steps', 'no step larger than 1.5 x the largest step around it', () => {
  const sr = 48000, at = 300, n = 32 * 700, k0 = at * 32; let worst = 0, what = '', cnt = 0; const groups = {};
  const test = (group, name, y) => { const s = maxStep(y, k0 - 8, k0 + 32 * 25), a = Math.max(maxStep(y, k0 - 4800, k0 - 8), maxStep(y, k0 + 32 * 60, k0 + 32 * 60 + 4800)), r = s / a; cnt++; if (r > (groups[group] || 0)) groups[group] = r; if (r > worst) { worst = r; what = name; } };
  for (const f of [110, 440, 1000]) for (const ph of [0, 1.2]) {
    const x = sine(sr, f, n, 0.5, ph);
    for (const ch of ALL) for (const q of [0, 1, 2]) for (const auto of [true, false]) {
      const b = { character: ch, quality: q, autoGain: auto }, id = `${f} Hz ${NAMES[ch]} ${QN[q]} auto ${auto ? 'on' : 'off'}`;
      for (const db of [3, 24, 60]) {
        test('drive starts inside the note', id + ' 0 -> ' + db, run(sr, x, b, t => ({ db: t < at ? 0 : db })));
        test('the lane leaves 0', id + ' lane 0 -> ' + db, run(sr, x, { ...b, armed: true }, t => ({ db: t < at ? 0 : db })));
        test('the lane reaches 0', id + ' lane ' + db + ' -> 0', run(sr, x, { ...b, armed: true }, t => ({ db: t < at ? db : 0 })));
        test('the stage goes out', id + ' knob ' + db + ' -> 0', run(sr, x, b, t => ({ db: t < at - 28 - Math.ceil(db / 2) ? db : 0 })));
      }
      if (auto) for (const c2 of ALL) if (c2 !== ch) test('Character', id + ' -> ' + NAMES[c2], run(sr, x, { ...b, db: 18 }, t => ({ character: t < at ? ch : c2 })));
      if (auto) for (const q2 of [0, 1, 2]) if (q2 !== q) test('Quality', id + ' -> ' + QN[q2], run(sr, x, { ...b, db: 18 }, t => ({ quality: t < at ? q : q2 })));
      if (auto) { test('Auto Gain', id + ' Auto Gain', run(sr, x, { ...b, db: 24 }, t => ({ autoGain: t < at }))); test('Mix', id + ' Mix', run(sr, x, { ...b, db: 24 }, t => ({ mix: t < at ? 0 : 1 }))); }
      if (ch === 2 && auto) test('Harmonics', id + ' Harmonics', run(sr, x, { ...b, db: 24 }, t => ({ harmonics: t < at ? 0 : 1 })));
      test('the level reference', id + ' reference / 10', run(sr, x, { ...b, db: 18 }, t => ({ ref: t < at ? 0.35 : 0.035 })));
      test('the level reference', id + ' reference x 10', run(sr, x, { ...b, db: 18 }, t => ({ ref: t < at ? 0.035 : 0.35 })));
    }
  }
  for (const g in groups) note(`${g}: largest ${groups[g].toFixed(2)}`);
  check(worst <= 1.5, `${cnt} changes: largest step ${worst.toFixed(2)} x the largest around it (${what})`);
  let ws = 0, wd = 0, wn = '';
  for (const attack of [0.5, 8]) for (const f of [110, 440, 1000]) for (const ph of [0, 0.8, Math.PI / 2]) for (const ch of ALL) for (const q of [0, 1, 2]) for (const db of [12, 36]) {
    const x = sine(sr, f, 9600, 0.5, ph), env = y => y.map((v, i) => v * Math.min(1, (i + 1) / (attack * 48))), y = env(run(sr, x, { character: ch, quality: q, db })), d = env(x);
    const r = maxStep(y, 1, 600) / Math.max(maxStep(y, 4800, 9600), peak(y, 4800, 9600) / (attack * 48)); if (r > ws) { ws = r; wn = `${NAMES[ch]} ${QN[q]} ${f} Hz, attack ${attack} ms, drive ${db}`; }
  }
  check(ws <= 1.5, `the start of a note, also cut in at a peak of the wave, attack 0.5 and 8 ms: ${ws.toFixed(2)} x (${wn}), against the settled sound, or the step that the attack itself makes at full level`);
  const lf = []; for (const ch of [1, 2]) for (const h of [0, 1]) { const x = sine(sr, 220, 24000, 0.5, 1), y = run(sr, x, { character: ch, harmonics: h, db: 24 }).map((v, i) => v * Math.min(1, i / 384)), m = []; for (let k = 0; k < 9600; k += 218) m.push(Math.abs(mean(y, Math.round(k), Math.round(k) + 218))); lf.push(`${NAMES[ch]} ${h}: ${dB(Math.max(...m) / rms(y, 9600)).toFixed(0)}`); } note('the largest one-period average (a thump) in the first 0.2 s with the 8 ms attack, dB against the RMS: ' + lf.join(', '));
});

part('safe', 'silence, broken input, ringing out', () => {
  const sr = 48000; let q0 = 0, len = 0, bad = 0, r = 0;
  for (const ch of ALL) for (const q of [0, 1, 2]) {
    q0 = Math.max(q0, peak(run(sr, new Float64Array(4800), { character: ch, quality: q, db: 60, ref: 0 })));
    const x = sine(sr, 1000, 9600); for (let i = 4800; i < 9600; i++) x[i] = 0; const y = run(sr, x, { character: ch, quality: q, db: 24, ref: 0.35 }); let e = 9599; while (e > 4800 && Math.abs(y[e]) < 1e-4) e--; len = Math.max(len, e - 4800);
    const z = sine(sr, 1000, 9600); z[4000] = NaN; z[4100] = 1e300; z[4200] = -Infinity; const g = {}, w = run(sr, z, { character: ch, quality: q, db: 24, ref: 0.35 }, null, null, null, g); r += g.st.resets; for (const v of w) if (!(Math.abs(v) < 1e9)) bad++;
    if (!(peak(w, 6000) > 0.1)) bad++;
  }
  check(q0 === 0, `silence in, silence out at 60 dB with a silent Region (peak ${q0})`);
  check(bad === 0, `NaN, 1e300 and infinity in the input: the stage resets (${r} times) and plays on, ${bad} bad samples`);
  note(`after a loud 1 kHz note stops dead the output is under -80 dBFS within ${(len / 48).toFixed(0)} ms (the slowest: the even part's average dying away)`);
  let w = 0; for (const o of ['sqrt']) for (let u = -400; u <= 400; u += 0.0173) w = Math.max(w, Math.abs(I.sinT(u) - Math.sin(u))); let p = 0; for (let v = -20; v < 20; v += 0.0137) p = Math.max(p, Math.abs(I.pow2(v) / Math.pow(2, v) - 1));
  check(w < 1e-6 && p < 1e-12, `the own sine is within ${w.toExponential(1)} of Math.sin, the own 2^x within ${p.toExponential(1)}`);
});

part('tables', 'the Auto Gain tables come from these averages', () => {
  const gauss = f => { let a = 0, c = 0, m = 0; for (let z = -8; z <= 8; z += 5e-4) { const w = Math.exp(-z * z / 2) / Math.sqrt(2 * Math.PI) * 5e-4, y = f(z); m += w * y; a += w * y * y; c += w * y * z; } return { q: Math.sqrt(a), rho: c / Math.sqrt(a), v: a - m * m, c }; };
  let worst = 0; for (const ch of [0, 3]) for (let i = 0; i <= 20; i++) { const g = I.K[ch] * I.dbGain(I.curveDb(ch, 3 * i)), r = gauss(z => ch === 0 ? g * z / Math.sqrt(1 + g * g * z * z) : I.hardOf(g * z)); worst = Math.max(worst, Math.abs(r.q * Math.pow(10, 0.3 / 20) - I.AG[ch].q[i]), Math.abs(r.rho - I.AG[ch].rho[i])); }
  check(worst < 1e-4, `Soft, Hard: RMS (+0.3 dB) and correlation of the curve for a Gaussian signal, all 42 points within ${worst.toExponential(1)}`);
  const B = z => { const n = Math.max(-1.5, Math.min(1.5, z / I.HARM_REF)); return n - 4 / 27 * n * n * n; }, e = gauss(z => { const b = B(z) ** 2; return b * (6 - 4 * b); }), o = gauss(z => { const b = B(z), c = b * b; return b * (5.5 + c * (-14 + 8 * c)); });
  check(Math.abs(e.v - I.H.VE) + Math.abs(o.v - I.H.VO) + Math.abs(o.c / I.HARM_REF - I.H.CO) < 1e-4, `Harmonic: even ${e.v.toFixed(5)}, odd ${o.v.toFixed(5)}, odd with dry ${(o.c / I.HARM_REF).toFixed(5)}`);
});

part('golden', 'the figures the C++ prints: bit for bit where the numbers have 17 digits', () => {
  // no library function anywhere: noise from a 32-bit generator, so every compiler has the same input
  let h = 1; const n = 4800, x = new Float64Array(n), y = new Float64Array(n), next = () => { h = (Math.imul(h, 1664525) + 1013904223) >>> 0; return h / 4294967296 - 0.5; };
  for (let i = 0; i < n; i++) { x[i] = next(); y[i] = 0.5 * next(); }
  const ref = lref(x, y), at = t => ({ db: t < 40 ? 12 : t < 80 ? 30 : t < 120 ? 0 : 6, mix: t < 60 ? 1 : 0.7, harmonics: 0.3 });
  note('level reference of the input ' + ref); let ok = 0;
  for (const ch of ALL) for (const q of [0, 1, 2]) { const g = {}, a = run(48000, x, { character: ch, quality: q, ref }, at, null, y, g); let s = 0; for (let i = 0; i < n; i++) s += a[i] * a[i] + g.R[i] * g.R[i]; if (s > 0 && s < 1e6) ok++; note(`${(NAMES[ch] + ' ' + QN[q]).padEnd(12)} left[1000] ${a[1000]}  right[4799] ${g.R[4799]}  sum of squares ${s}`); }
  let two = true, p = 1, m = 1; for (let i = 0; i <= 40; i++) { if (I.pow2(i) !== p || I.pow2(-i) !== m) two = false; p *= 2; m /= 2; }
  check(ok === 15 && two, '15 renders finite; pow2 is exact at whole numbers');
  for (const db of [0, 3, 24, 60]) for (const ch of ALL) { const o = {}; I.coefs(ch, { d: db, ref: 0.1, mix: 0.7, harm: 0.3, auto: 1 }, o); note(`coefs d ${db} ${NAMES[ch]}: gi ${o.gi} cx ${o.cx} cw ${o.cw} ce ${o.ce} co ${o.co}`); }
});

part('cost', 'time (this reference in Node, one core; the C++ is faster)', () => {
  const sr = 96000, x = pink(sr, 2, 0.2);
  for (const q of [0, 1, 2]) note(`${QN[q].padEnd(3)} ` + ALL.map(ch => { let best = 1e9; for (let r = 0; r < 3; r++) { const t = process.hrtime.bigint(); run(sr, x, { character: ch, quality: q, db: 24 }); best = Math.min(best, Number(process.hrtime.bigint() - t) / 1e9); } return `${NAMES[ch]} ${(best / sr * 1e9).toFixed(0)} ns (16 voices at 96 kHz: ${(1 / (16 * best)).toFixed(1)}x)`; }).join('  '));
});

console.log(`\n${checks} checks, ${fails} failed`);
process.exit(fails ? 1 : 0);
