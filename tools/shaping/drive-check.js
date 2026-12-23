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
const BASE = { armed: false, character: D.HARD, harmonics: 0.5, mix: 1, autoGain: true, quality: D.Q_4X };
/* run x through a stage; o: fixed tick values (db for both ends), at (tick number) -> changes, splits: run sizes */
function run(sr, x, o = {}, at = null, splits = null, xr = null, give = null) {
  const st = D.create(sr), L = Float64Array.from(x), R = Float64Array.from(xr || x), n = x.length, b = { ...BASE, ref: rms(x), ...o };
  if (o.db !== undefined) b.db0 = b.db1 = o.db;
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
  const x = pink(9600, 3, 0.2), y = pink(9600, 4, 0.1);
  const g = {}; const z = run(48000, x, { db: 0 }, null, null, y, g);
  check(same(z, x) && same(g.R, y), 'drive 0 with a flat lane: both channels bit for bit the input');
  let bad = 0, n = 0;
  for (const ch of ALL) for (const q of [0, 1, 2]) {
    const at = t => ({ db0: t < 60 ? 0 : 20, db1: t < 59 ? 0 : t < 150 ? 20 : 6, character: t > 200 ? (ch + 1) % 5 : ch, quality: t > 230 ? (q + 1) % 3 : q, mix: t > 100 ? 0.6 : 1, ref: t > 120 ? 0.1 : 0.2 });
    const A = {}, B = {}, a = run(48000, x, {}, at, null, y, A);
    for (const s of [[1], [7, 3, 11], [31, 1], [5, 32, 13, 2]]) { n++; const b = run(48000, x, {}, at, s, y, B); if (!same(a, b) || !same(A.R, B.R)) bad++; }
  }
  check(bad === 0, `${n} cases (5 characters, 3 qualities, 4 split patterns, everything changing on the way): ${bad} differ`);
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
  let g = 0; for (const h of [0, 0.5, 1]) for (const db of [24, 60]) { const y = run(sr, x.map(v => v * 100), { character: 2, harmonics: h, db, ref: rms(x) }); g = Math.max(g, peak(y) / peak(x) / 100); }
  check(g < 1.01, `Harmonic with a signal 40 dB above the Region's RMS: the peak is at most ${g.toFixed(2)}x the input's (no blow-up)`);
});

part('gain', 'Auto Gain on pink noise: within 1.5 dB of the dry RMS', () => {
  const sr = 48000, n = 1 << 16; let worst = 0, scale = 0;
  for (const ch of ALL) {
    const row = [], at = {};
    for (const lev of [-30, -18, -6]) { const x = pink(n, 11, Math.pow(10, lev / 20)); for (const db of [0, 1, 12, 24, 36, 60]) { const y = run(sr, x, { character: ch, db }), d = dB(rms(y, 4800) / rms(x, 4800)); worst = Math.max(worst, Math.abs(d)); row.push(d); at[lev + '/' + db] = y; } }
    note(NAMES[ch].padEnd(9) + ' at -30 / -18 / -6 dBFS, drive 0 1 12 24 36 60:  ' + [0, 6, 12].map(k => row.slice(k, k + 6).map(v => v.toFixed(2)).join(' ')).join('  |  '));
    for (const db of [12, 60]) { const a = at['-30/' + db], b = at['-6/' + db], k = Math.pow(10, 24 / 20); for (let i = 0; i < n; i++) scale = Math.max(scale, Math.abs(a[i] * k - b[i])); }
  }
  check(worst <= 1.5, `worst of 90 cases ${worst.toFixed(2)} dB (at most 1.5)`);
  note(`the same noise 24 dB louder gives the same sound 24 dB louder: largest difference ${scale.toExponential(1)}`);
  let w2 = 0, w3 = 0; const x = pink(n, 12, 0.125);
  for (const ch of ALL) for (const mix of [0.25, 0.5, 0.75]) for (const db of [2, 12, 24, 36, 60]) w2 = Math.max(w2, Math.abs(dB(rms(run(sr, x, { character: ch, db, mix }), 4800) / rms(x, 4800))));
  for (const h of [0, 0.25, 0.75, 1]) for (const db of [12, 36, 60]) w3 = Math.max(w3, Math.abs(dB(rms(run(sr, x, { character: 2, db, harmonics: h }), 4800) / rms(x, 4800))));
  check(w2 <= 1.5 && w3 <= 1.5, `also at Mix 25, 50 and 75 % (${w2.toFixed(2)} dB) and Harmonic at every Harmonics (${w3.toFixed(2)} dB)`);
  let w4 = 0; for (const s of [44100, 96000]) for (const q of [0, 1, 2]) for (const ch of ALL) for (const db of [12, 36]) w4 = Math.max(w4, Math.abs(dB(rms(run(s, x, { character: ch, db, quality: q }), 4800) / rms(x, 4800))));
  check(w4 <= 1.5, `also at 44.1 and 96 kHz at every Quality (${w4.toFixed(2)} dB)`);
  let up = -99, pk = 0;
  for (const ch of ALL) { const r = []; for (const db of [3, 12, 24, 36, 60]) { const y = run(sr, x, { character: ch, db, autoGain: false }), d = dB(rms(y, 4800) / rms(x, 4800)); up = Math.max(up, d); pk = Math.max(pk, peak(y) / rms(x)); r.push(d.toFixed(1)); } note(`Auto Gain off, ${NAMES[ch]}: louder by ${r.join(', ')} dB at drive 3, 12, 24, 36, 60`); }
  check(up <= 13, `Auto Gain off is bounded: at most ${up.toFixed(1)} dB louder, peak ${dB(pk).toFixed(1)} dB above the Region's RMS`);
});

part('level', 'the Region RMS as the reference, against a level follower', () => {
  const sr = 44100, n = sr * 2, ids = ['sawopen', 'saw', 'square', 'pad', 'vowel', 'pluck', 'beat', 'noise'], rowsA = [], rowsB = [];
  const followed = x => { const a = 1 - Math.exp(-32 / (0.05 * sr)); let e = 0; const r = []; for (let k = 0; k < x.length; k += 32) { let s = 0, m = 0; for (let i = k; i < Math.min(k + 32, x.length); i++) { s += x[i] * x[i]; m++; } e += a * (s / m - e); r.push(Math.sqrt(e)); } return t => ({ ref: r[t] }); };
  note('starter sounds, Region = the whole sound, Auto Gain on: loudness change in dB at 24 dB of drive, Region RMS (level follower)');
  let worst = 0;
  for (const id of ids) {
    const s = S.make(id), L = Float64Array.from(s.channels[0]).subarray(0, n), R = Float64Array.from(s.channels[1]).subarray(0, n), tab = D.energyTable(s.channels[0], s.channels[1]), ref = D.regionRms(tab, 0, s.channels[0].length);
    const r = ALL.map(ch => { const a = dB(rms(run(sr, L, { character: ch, db: 24, ref, quality: 1 }, null, null, R)) / rms(L)), b = dB(rms(run(sr, L, { character: ch, db: 24, quality: 1 }, followed(L), null, R)) / rms(L)); worst = Math.max(worst, Math.abs(a)); return `${NAMES[ch]} ${a.toFixed(1)} (${b.toFixed(1)})`; });
    note(`${id.padEnd(8)} RMS ${dB(ref).toFixed(1)} dBFS: ${r.join('  ')}`);
  }
  note(`largest change with the Region RMS ${worst.toFixed(1)} dB (no criterion: a quiet stretch of a sound comes up, as with any drive)`);
  const m = sr, x = sine(sr, 220, 3 * sr, 0.8).map((v, i) => v * Math.exp(-i / (0.5 * sr))), ref = rms(x, 0, m), f = followed(x);
  const lev = (y, t) => dB(rms(y, Math.floor(t * sr), Math.floor((t + 0.05) * sr))), H3 = (y, t) => { const h = harmonics(y, sr, 220, 3, Math.floor(t * sr), 14); return h[2] - h[0]; };
  for (const [name, y] of [['dry', x], ['Region RMS', run(sr, x, { character: 0, db: 24, ref })], ['follower', run(sr, x, { character: 0, db: 24 }, f)]])
    note(`decaying 220 Hz note, Soft 24 dB, ${name.padEnd(10)}: level at 0 .5 1 1.5 2 s ${[0, 0.5, 1, 1.5, 2].map(t => lev(y, t).toFixed(1)).join(' ')} dB; 3rd harmonic ${[0, 0.5, 1, 1.5, 2].map(t => H3(y, t).toFixed(0)).join(' ')} dB`);
  const from = 32 * 690, cut = x.subarray(from), whole = run(sr, x, { character: 0, db: 24, ref }), chased = run(sr, cut, { character: 0, db: 24, ref }), fw = run(sr, x, { character: 0, db: 24 }, f), fc = run(sr, cut, { character: 0, db: 24 }, followed(cut));
  const diff = (a, b, t) => { let s = 0; for (let i = Math.floor(t * sr); i < (t + 0.02) * sr; i++) s = Math.max(s, Math.abs(a[from + i] - b[i])); return dB(s / rms(a, from, from + 4410)); };
  const d1 = diff(whole, chased, 0.005), d3 = diff(whole, chased, 0.3), d2 = diff(fw, fc, 0.005);
  check(d1 < -30 && d3 < -60, `Play pressed inside the note (0.5 s in): the uninterrupted sound within ${d1.toFixed(0)} dB after 5 ms (a slow offset, not a different tone) and ${d3.toFixed(0)} dB after 0.3 s with the Region RMS; after 5 ms with the follower ${d2.toFixed(0)} dB`);
  const z = pink(sr, 9, 0.1), floor = run(sr, z, { character: 3, db: 60, ref: 0, autoGain: false }); check(peak(floor) <= 0.001 / 0.25 * 3, `a silent Region (reference 0), Hard at 60 dB, Auto Gain off, noise at -20 dBFS: held by the -60 dBFS floor, peak ${dB(peak(floor)).toFixed(0)} dBFS`);
  const t = D.energyTable(z, z), exact = rms(z, 1000, 9000); check(Math.abs(dB(D.regionRms(t, 1000, 8000) / exact)) < 0.1, `the energy table: ${dB(D.regionRms(t, 1000, 8000) / exact).toFixed(4)} dB from the exact RMS of 8000 frames`);
});

part('alias', 'aliasing: energy off the harmonic lines, dB (test_aliasing.cpp offLinesDb)', () => {
  // the same stage with the curve read plainly at each oversampled point (no antiderivative), for comparison
  const M = { exports: {} }; new Function('module', require('fs').readFileSync(path.join(__dirname, 'drive-ref.js'), 'utf8').replace('os > 1 ? hardMean(v, P.v1)', 'false ? 0').replace('os > 1 ? (v + P.v1) / (s + P.s1)', 'false ? 0'))(M);
  const plain = (sr, x, o) => { const st = M.exports.create(sr), L = Float64Array.from(x), R = new Float64Array(x.length), ref = rms(x); for (let k = 0; k < x.length; k += 32) st.process(L.subarray(k, k + 32), R.subarray(k, k + 32), Math.min(32, x.length - k), { ...BASE, ref, db0: o.db, db1: o.db, ph: 0, ...o }); return L; };
  for (const sr of [44100, 48000, 96000]) {
    const st = Math.floor(0.5 * sr), n = st + 65536, x = sine(sr, 5000, n), y = saw(sr, 1987, n);
    for (const [name, z, f0] of [['5 kHz sine', x, 5000], ['1987 Hz saw', y, 1987]]) {
      const fig = (q, ch = 3, db = 24) => offLinesDb(run(sr, z, { character: ch, quality: q, db }), sr, f0, st, 16), pl = q => offLinesDb(plain(sr, z, { character: 3, quality: q, db: 24 }), sr, f0, st, 16);
      const f4 = fig(2), line = `${sr / 1000} kHz, ${name}, Hard 24 dB: 4x ${f4.toFixed(1)} (without the antiderivative ${pl(2).toFixed(1)}), 2x ${fig(1).toFixed(1)} (${pl(1).toFixed(1)}), Off ${fig(0).toFixed(1)}`;
      if (f0 === 5000) check(f4 <= -63, line + '; 4x at most -60, with 3 to spare'); else note(line);
      note('  4x / 2x at 24 dB: ' + ALL.filter(c => c !== 3).map(c => `${NAMES[c]} ${fig(2, c).toFixed(0)} / ${fig(1, c).toFixed(0)}`).join(', ') + `; Hard 4x at 12, 36 dB: ${fig(2, 3, 12).toFixed(0)}, ${fig(2, 3, 36).toFixed(0)}`);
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
        test('drive starts inside the note', id + ' 0 -> ' + db, run(sr, x, b, t => ({ db0: t <= at ? 0 : db, db1: t < at ? 0 : db })));
        test('the lane leaves 0', id + ' lane 0 -> ' + db, run(sr, x, { ...b, armed: true }, t => ({ db0: t <= at ? 0 : db, db1: t < at ? 0 : db })));
        test('the lane reaches 0', id + ' lane ' + db + ' -> 0', run(sr, x, b, t => ({ db0: t <= at ? db : 0, db1: t < at ? db : 0 })));
      }
      if (auto) for (const c2 of ALL) if (c2 !== ch) test('Character', id + ' -> ' + NAMES[c2], run(sr, x, { ...b, db: 18 }, t => ({ character: t < at ? ch : c2 })));
      if (auto) for (const q2 of [0, 1, 2]) if (q2 !== q) test('Quality', id + ' -> ' + QN[q2], run(sr, x, { ...b, db: 18 }, t => ({ quality: t < at ? q : q2 })));
      if (auto) { test('Auto Gain', id + ' Auto Gain', run(sr, x, { ...b, db: 24 }, t => ({ autoGain: t < at }))); test('Mix', id + ' Mix', run(sr, x, { ...b, db: 24 }, t => ({ mix: t < at ? 0 : 1 }))); }
      if (ch === 2 && auto) test('Harmonics', id + ' Harmonics', run(sr, x, { ...b, db: 24 }, t => ({ harmonics: t < at ? 0 : 1 })));
      test('the Region reference', id + ' Region RMS / 10', run(sr, x, { ...b, db: 18 }, t => ({ ref: t < at ? 0.35 : 0.035 })));
      test('the Region reference', id + ' Region RMS x 10', run(sr, x, { ...b, db: 18 }, t => ({ ref: t < at ? 0.035 : 0.35 })));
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
  let worst = 0; for (const ch of [0, 3]) for (let i = 0; i <= 20; i++) { const g = I.K[ch] * I.dbGain(I.curveDb(ch, 3 * i)), r = gauss(z => ch === 0 ? g * z / Math.sqrt(1 + g * g * z * z) : I.hardOf(g * z)); worst = Math.max(worst, Math.abs(r.q - I.AG[ch].q[i]), Math.abs(r.rho - I.AG[ch].rho[i])); }
  check(worst < 1e-4, `Soft, Hard: RMS and correlation of the curve for a Gaussian signal, all 42 points within ${worst.toExponential(1)}`);
  const B = z => { const n = Math.max(-1.5, Math.min(1.5, z * Math.SQRT1_2)); return n - 4 / 27 * n * n * n; }, e = gauss(z => { const b = B(z) ** 2; return b * (6 - 4 * b); }), o = gauss(z => { const b = B(z), c = b * b; return b * (5.5 + c * (-14 + 8 * c)); });
  check(Math.abs(e.v - I.H.VE) + Math.abs(o.v - I.H.VO) + Math.abs(o.c * Math.SQRT1_2 - I.H.CO) < 1e-4, `Harmonic: even ${e.v.toFixed(5)}, odd ${o.v.toFixed(5)}, odd with dry ${(o.c * Math.SQRT1_2).toFixed(5)}`);
});

part('cost', 'time (this reference in Node, one core; the C++ is faster)', () => {
  const sr = 96000, x = pink(sr, 2, 0.2);
  for (const q of [0, 1, 2]) note(`${QN[q].padEnd(3)} ` + ALL.map(ch => { let best = 1e9; for (let r = 0; r < 3; r++) { const t = process.hrtime.bigint(); run(sr, x, { character: ch, quality: q, db: 24 }); best = Math.min(best, Number(process.hrtime.bigint() - t) / 1e9); } return `${NAMES[ch]} ${(best / sr * 1e9).toFixed(0)} ns (16 voices at 96 kHz: ${(1 / (16 * best)).toFixed(1)}x)`; }).join('  '));
});

console.log(`\n${checks} checks, ${fails} failed`);
process.exit(fails ? 1 : 0);
