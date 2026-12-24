'use strict';
// StrandLock M8.6: runs shape-ref.js and prints every figure of shape-spec.md. Exit code 1 when a criterion fails.
//   node shape-check.js [path to sl-sounds.js]
const X = require('./shape-ref.js');
const Sounds = require(process.argv[2] || require('path').join(__dirname, '../../prototype-v4/src/sl-sounds.js'));
const RATES = [44100, 48000, 88200, 96000], dB = (x) => 20 * Math.log10(Math.max(x, 1e-300));
let fails = 0, seed = 7;
const rnd = () => { seed = (Math.imul(seed, 1664525) + 1013904223) >>> 0; return seed / 4294967296; };
function row(name, ok, text) { if (!ok) ++fails; console.log((ok ? 'ok    ' : 'FAIL  ') + name + ': ' + text); }
const note = (name, text) => console.log('      ' + name + ': ' + text);

//======================================================================== today's envelope (Voice.cpp, VoiceRender.cpp)
class Today {
  constructor(sr) { this.sr = sr; this.env = 0; this.st = 1; this.a = 1 / (0.008 * sr); this.r = 1 / (0.06 * sr); this.s = 1 / (0.005 * sr); this.done = false; this.rel = false; }
  static fade(sec, sr, n) { const own = 1 / (sec * sr); return n > 0 ? Math.max(own, Math.min(1, 1 / n)) : own; }
  release(piece) { if (this.rel) return; if (piece) this.r = Today.fade(0.06, this.sr, piece); this.rel = true; if (this.st !== 4) this.st = 3; }
  steal() { this.rel = true; this.st = 4; }
  run(out, n) {
    let e = this.env, s = this.st;
    for (let j = 0; j < n; ++j) {
      if (s === 1) { e += this.a; if (e >= 1) { e = 1; s = 2; } }
      else if (s === 3) { e -= this.r; if (e <= 0) { e = 0; this.done = true; } }
      else if (s === 4) { e -= this.s; if (e <= 0) { e = 0; this.done = true; } }
      out[j] = e;
    }
    this.env = e; this.st = s;
  }
}
const DEF = { attack: 8, decay: 300 };
{ // the defaults, bit for bit: every way a note can start and end, cut into random runs as Voice::render cuts them
  const kinds = ['held then released', 'released in its attack', 'stolen', 'stolen in its release', 'chased', 'chased, released in the fade', 'short pieces'];
  for (const sr of RATES) {
    let samples = 0, bad = 0;
    for (let q = 0; q < 700; ++q) {
      const k = q % 7, piece = k === 6 ? 1 + rnd() * 3000 : 0;
      const t = new Today(sr), v = new X.AmpEnvelope(); v.init(sr, DEF, piece);
      if (piece) t.a = Today.fade(0.008, sr, piece);
      if (k === 4 || k === 5) { t.a = 1 / (0.010 * sr); v.chase(Math.floor(rnd() * sr)); }
      const endAt = k === 1 ? 1 + Math.floor(rnd() * 0.008 * sr) : k === 5 ? Math.floor(rnd() * 0.01 * sr) : Math.floor((0.02 + rnd() * 0.5) * sr);
      const stealAt = k === 2 ? Math.floor(rnd() * 0.03 * sr) : k === 3 ? endAt + Math.floor(rnd() * 0.05 * sr) : -1;
      const a = new Float64Array(32), b = new Float64Array(32);
      for (let i = 0; !t.done && i < sr;) {
        if (i === stealAt) { t.steal(); v.steal(); }
        if (i === endAt && k !== 2) { t.release(piece / 2); v.release(60, piece / 2, 1); }
        let n = 1 + Math.floor(rnd() * 32);
        for (const e of [endAt, stealAt]) if (i < e) n = Math.min(n, e - i);
        t.run(a, n); v.run(b, n, 1, 0, 0);
        for (let j = 0; j < n; ++j) { ++samples; if (!Object.is(a[j], b[j])) ++bad; }
        if (t.done !== v.done) ++bad;
        i += n;
      }
    }
    row('defaults = today, ' + sr, bad === 0, `${bad} of ${samples} samples differ (700 notes: ${sr === 44100 ? kinds.join('; ') : 'the same 7 kinds'})`);
  }
}
/** Renders one envelope: ev = [{ at, ms, piece }] releases; returns the samples until it is done or max. */
function play(sr, p, S, releaseAt, relMs, max, piece) {
  const v = new X.AmpEnvelope(); v.init(sr, p, 0);
  const out = new Float64Array(max), b = new Float64Array(32);
  let i = 0;
  while (i < max && !v.done) {
    if (i === releaseAt) v.release(relMs, piece || 0, S);
    let n = Math.min(32, max - i); if (i < releaseAt) n = Math.min(n, releaseAt - i);
    v.run(b, n, S, 0, 0); out.set(b.subarray(0, n), i); i += n;
  }
  return { out, len: i, doneAt: v.done ? out.indexOf(0, Math.max(1, releaseAt)) : -1 };
}
{ // the plan's rows
  for (const sr of [44100, 96000]) {
    const a = play(sr, { attack: 100, decay: 300 }, 1, -1, 0, sr).out.findIndex((x) => x >= 0.99) + 1;
    row('Attack 100 ms, ' + sr, Math.abs(a / sr * 1000 - 100) <= 1.0001, `0.99 after ${(a / sr * 1000).toFixed(3)} ms, 1.0 after ${((play(sr, { attack: 100, decay: 300 }, 1, -1, 0, sr).out.findIndex((x) => x >= 1) + 1) / sr * 1000).toFixed(3)} ms`);
    const d = play(sr, { attack: 8, decay: 300 }, 0.5, -1, 0, 5 * sr).out;
    let w = 0; for (let i = Math.ceil(0.309 * sr); i < d.length; ++i) w = Math.max(w, Math.abs(d[i] - 0.5));
    row('Sustain 0.5, ' + sr, w <= 1e-3, `worst error from 309 ms to 5 s ${w.toExponential(1)}`);
    const r = play(sr, DEF, 1, sr, 2000, 4 * sr);
    const at = r.out[sr + Math.round(1.9 * sr)];
    row('Release 2 s, ' + sr, dB(at) > -60 && r.doneAt > 0 && r.doneAt <= sr + 2.1 * sr, `${dB(at).toFixed(1)} dB at 1.9 s, exactly 0 after ${((r.doneAt - sr + 1) / sr).toFixed(5)} s`);
    let worst = 0;
    for (const ms of [1, 61, 125, 600, 2000, 20000]) { const N = ms / 1000 * sr, q = play(sr, DEF, 1, sr, ms, sr + Math.ceil(N) + 99); worst = Math.max(worst, Math.abs(q.doneAt - sr + 1 - N)); }
    row('a Release ends at its set time, ' + sr, worst <= 2, `at most ${worst.toFixed(2)} samples off, 1 ms to 20 s`);
  }
}
{ // the family of curves
  const sr = 48000;
  const yt = (ms, t) => X.fallAt(X.makeFall(1 / (ms / 1000 * sr), ms), t / 1000 * sr);
  let shorter = 0, worst = 0;
  for (let ms = 40; ms < 1000; ms *= 1.001) for (let q = 1; q < 60; ++q) {
    const t = ms * q / 60, d = yt(ms * 1.001, t) - yt(ms, t);
    if (d < -1e-12) ++shorter; worst = Math.min(worst, d);
  }
  row('a longer Release is never quieter at any moment', shorter === 0, `40 to 1000 ms in steps of 0.1 %, 59 moments each: ${shorter} fall (worst ${worst.toExponential(1)})`);
  let jump = 0; for (const T of [60, 600]) for (let q = 1; q < 60; ++q) jump = Math.max(jump, Math.abs(yt(T * (1 + 1e-6), T * q / 60) - yt(T * (1 - 1e-6), T * q / 60)));
  row('no step in the family at 60 and 600 ms', jump < 1e-4, `largest difference 1e-6 either side ${jump.toExponential(1)}`);
  const tAt = (ms, lev) => { let a = 0, b = ms; for (let i = 0; i < 60; ++i) { const m = (a + b) / 2; if (yt(ms, m) > lev) a = m; else b = m; } return a; };
  note('ms to -6 / -20 / -40 dB', [40, 60, 80, 100, 150, 200, 300, 400, 600, 1000, 2000].map((m) => `${m}: ${[0.5, 0.1, 0.01].map((l) => tAt(m, l).toFixed(0)).join('/')} (bend ${X.bend(m).toFixed(2)})`).join('   '));
}
{ // Sustain automated while a note holds; note ends inside the attack and the decay
  const sr = 48000, v = new X.AmpEnvelope(); v.init(sr, { attack: 8, decay: 300 }, 0);
  const b = new Float64Array(32); let S = 1, last = 1, step = 0, back = 0;
  for (let t = 0; t < 3000; ++t) {
    const goal = t < 600 ? 1 : t < 1500 ? 0.2 : 1, S1 = S + X.clamp(goal - S, -0.8 / 30, 0.8 / 30);   // InstSmoother's 20 ms
    v.run(b, 32, S, (S1 - S) / 32, 0); S = Math.abs(S1 - goal) < 1e-12 ? goal : S1;
    if (t > 20) for (const x of b) { step = Math.max(step, Math.abs(x - last)); last = x; }
    if (t === 2999) back = b[31];
  }
  row('Sustain moved 1 -> 0.2 -> 1 under a held note', step <= 1.01 * 0.8 / 960 && back === 1, `largest step ${step.toExponential(2)} (a 20 ms line: ${(0.8 / 960).toExponential(2)}), back at exactly ${back}`);
  let worst = 0; const t = [];
  for (const [nm, p, S2, at] of [['in the attack at 25 %', { attack: 2000, decay: 300 }, 1, 0.5], ['in the attack at 90 %', { attack: 2000, decay: 300 }, 1, 1.8], ['in the decay', { attack: 8, decay: 1000 }, 0.3, 0.2], ['held at 0.3', { attack: 8, decay: 300 }, 0.3, 1]]) {
    const r = play(sr, p, S2, at * sr, 2000, 5 * sr), i = at * sr, e0 = r.out[i - 1];
    worst = Math.max(worst, Math.abs(r.out[i] - e0));
    t.push(`${nm}: from ${e0.toFixed(3)}, rings ${((r.doneAt - i + 1) / sr).toFixed(3)} s`);
  }
  row('note end inside attack or decay: no jump', worst < 1e-3, `largest step at the end ${worst.toExponential(1)}. Release 2 s: ${t.join('; ')}`);
}
{ // the chase
  let worst = 0, stage = 0, count = 0;
  for (const sr of [44100, 96000]) for (const [p, S] of [[{ attack: 5000, decay: 10000 }, 0.4], [{ attack: 100, decay: 300 }, 0.5], [{ attack: 11, decay: 40 }, 0.2], [{ attack: 8, decay: 5000 }, 0]]) {
    const run = new X.AmpEnvelope(); run.init(sr, p, 0); const b = new Float64Array(32), c = new Float64Array(1);
    let i = 0; const marks = new Set(); for (let q = 0; q < 400; ++q) marks.add(32 * Math.floor(rnd() * (p.attack + p.decay) * 1.2 / 1000 * sr / 32));
    while (i < 16.5 * sr && marks.size) {
      if (marks.delete(i)) { const h = new X.AmpEnvelope(); h.init(sr, p, 0); h.chase(i); h.fade = 1; h.run(c, 1, S, 0, 0); const g = Object.assign(Object.create(X.AmpEnvelope.prototype), run); g.run(b, 1, S, 0, 0); worst = Math.max(worst, p.attack <= 10 && i < p.attack / 1000 * sr + 1 ? 0 : Math.abs(c[0] - b[0])); ++count; }
      run.run(b, 32, S, 0, 0); i += 32;
    }
    stage = Math.max(stage, i);
  }
  row('chase: closed form against the running envelope', worst < 1e-5, `largest error ${worst.toExponential(1)} (the running one may finish its attack a sample later) over ${count} places up to 18 s into a note (before the 10 ms fade-in)`);
  const v = new X.AmpEnvelope(); v.init(48000, { attack: 5000, decay: 10000 }, 0);
  const cost = (age) => { const t0 = process.hrtime.bigint(); for (let i = 0; i < 1e6; ++i) v.chase(age + (i & 7)); return Number(process.hrtime.bigint() - t0) / 1e6; };
  cost(5); note('cost of the envelope part of a chase', `${cost(48000 * 60).toFixed(0)} ns into a 60 s note, ${cost(48000 * 8).toFixed(0)} ns in the decay (Node); no ticks are added`);
}
{ // pieces of a divided note
  const sr = 48000, r = play(sr, DEF, 1, 12000, 2000, 30000, 1500);
  row('Release 2 s cut by a piece whose quarter is 1500 samples', Math.abs(r.doneAt - 12000 + 1 - 1500) <= 2, `silent after ${r.doneAt - 12000 + 1} samples`);
  const v = new X.AmpEnvelope(); v.init(sr, { attack: 500, decay: 300 }, 1500); const o = new Float64Array(4000); v.run(o, 4000, 1, 0, 0);
  row('Attack 500 ms on a restarted piece, the same quarter', Math.abs(o.findIndex((x) => x >= 1) + 1 - 1500) <= 1, `full after ${o.findIndex((x) => x >= 1) + 1} samples`);
}
{ // the first piece of a divided note
  const sr = 48000, db = 2 / sr, out = [];
  let bad = 0;
  for (const [ms, l, am, rm, want] of [[500, 0.125, 0, 0.03125, 15.625], [500, 0.0078125, 0, 0.001953125, 8], [500, 1, 0, 0.03, 500], [500, 0.125, 0, 0, 500], [500, 0.125, 0.03125, 0.03125, 500], [8, 0.125, 0, 0.03125, 8], [12, 1, 0, 0.25, 12]]) {
    const got = X.firstPieceAttack(ms, l, am, rm, db, sr); if (Math.abs(got - want) > 1e-9) ++bad; out.push(got);
  }
  const level = (first) => { const v = new X.AmpEnvelope(), o = new Float64Array(3000); v.init(sr, { attack: first ? X.firstPieceAttack(500, 0.125, 0, 0.03125, db, sr) : 500, decay: 300 }, first ? 0 : 0.03125 / db); v.run(o, 3000, 1, 0, 0); return o; };
  const a = level(true), b = level(false); let d = 0; for (let i = 0; i < 3000; ++i) d = Math.max(d, Math.abs(a[i] - b[i]));
  row('the first piece of a divided note rises like the others', bad === 0 && d < 1e-9, 'attacks ' + out.map((x) => +x.toFixed(4)).join(', ') + ' ms in the 7 cases of the spec; Attack 500 ms, 62.5 ms pieces: first and second piece differ by at most ' + d.toExponential(1));
}
//======================================================================== a chain that closes on itself (R2)
const kOfClock = (db) => (U) => Math.ceil(U / db - 1e-7);
/** Plays one: the envelope from bar 1, retake () at each closing step, cut into random runs; calls at (k, env) before sample k. */
function playClosing(sr, p, S, Lb, db, until, split, at, noRetake, marks) {
  const kOf = kOfClock(db), v = new X.AmpEnvelope(), out = new Float64Array(until), b = new Float64Array(32);
  v.init(sr, p, 0);
  let pass = 1, next = kOf(Lb), mi = 0;
  for (let k = 0; k < until;) {
    if (k === next) { if (!noRetake) v.retake(p, S); next = kOf(++pass * Lb); }
    if (at) at(k, v);
    while (marks && marks[mi] <= k) ++mi;
    const n = Math.min(split ? 1 + Math.floor(rnd() * 32) : 32, until - k, next - k, marks && mi < marks.length ? marks[mi] - k : 32);
    v.run(b, n, S, 0, 0); out.set(b.subarray(0, n), k); k += n;
  }
  return out;
}
/** Engine::doChase for it: a new envelope chased to kNow. */
function chaseClosing(sr, p, S, Lb, db, kNow) {
  const kOf = kOfClock(db), v = new X.AmpEnvelope(); v.init(sr, p, 0);
  let mF = Math.floor(kNow * db / Lb); while (kOf((mF + 1) * Lb) <= kNow) ++mF; while (kOf(mF * Lb) > kNow) --mF;
  const c = X.closingChase(mF, v.na, Lb / db), kE = kOf((mF - c.back) * Lb);
  v.chase(kNow - kE, c.again ? { len: kE - kOf((mF - c.back - c.N) * Lb), s: S } : undefined);
  return v;
}
{
  let bad = 0, n = 0;
  for (const sr of RATES) for (let q = 0; q < 60; ++q) {   // Sustain 1: nothing changes, also with a chase fade, a release, any times
    const p = q % 3 ? { attack: 0.5 * Math.pow(6000, rnd()), decay: Math.pow(10000, rnd()) } : DEF;
    const run = (on) => { const v = new X.AmpEnvelope(); v.init(sr, p, 0); const o = new Float64Array(sr), b = new Float64Array(32); if (q % 4 === 1) v.chase(q * 100); const rel = Math.floor(sr * 0.8 / 32) * 32; for (let i = 0; i + 32 <= sr; i += 32) { if (on && i && i % (32 * (20 + q)) === 0) v.retake(p, 1); if (i === rel) v.release(q % 3 ? 300 : 60, 0, 1); v.run(b, 32, 1, 0, 0); o.set(b, i); } return o; };
    const a = run(true), b = run(false); for (let i = 0; i < a.length; ++i) { ++n; if (!Object.is(a[i], b[i])) ++bad; }
  }
  row('closing steps at Sustain 1 change nothing', bad === 0, bad + ' of ' + n + ' samples differ (4 rates, 60 notes each: the defaults and random times; chased and not; released)');
}
{
  const sr = 48000, text = [];
  let same = 0, step = 0;
  for (const [A, D, S] of [[8, 300, 0], [8, 300, 0.5], [100, 500, 0.3], [500, 2000, 0], [1500, 10000, 0.2]]) {
    const T = 96000, o = playClosing(sr, { attack: A, decay: D }, S, 4, 2 / sr, 5 * T, true);
    for (let i = 0; i < T; ++i) for (const q of [2, 3, 4]) same = Math.max(same, Math.abs(o[i + q * T] - o[i + T]));
    let atStep = 0; for (let q = 1; q < 5; ++q) atStep = Math.max(atStep, Math.abs(o[q * T] - o[q * T - 1]));
    const fast = Math.max(1 / (A / 1000 * sr), (1 - S) * X.bend(D) / (1 - Math.exp(-X.bend(D))) / (D / 1000 * sr)); step = Math.max(step, atStep / fast);
    const none = playClosing(sr, { attack: A, decay: D }, S, 4, 2 / sr, 2 * T, false, null, true);
    const mean = (x, a) => { let m = 0; for (let i = a; i < a + T; ++i) m += x[i]; return m / T; };
    text.push(A + '/' + D + '/' + S + ': ' + o[T - 1].toFixed(4) + ' at the step, mean of pass 2 ' + mean(o, T).toFixed(4) + ' (one envelope over all: ' + mean(none, T).toFixed(4) + ')');
  }
  row('every pass from the second on is the same', same < 1e-5, 'largest difference ' + same.toExponential(1) + ' (rounding ends the first attack a sample later). Attack/Decay/Sustain, a 2 s loop: ' + text.join('; '));
  row('no jump at a closing step', step <= 1.0001, 'the step there is at most ' + step.toFixed(3) + ' x the steepest slope of the attack or the decay');
}
{ // played from bar 1 against chased, places at random
  let worst = 0, places = 0, wide = 0, big = 0, off = 0;
  const cmp = (sr, p, S, Lb, bpm, until, count) => {
    const db = bpm / 60 / sr, list = []; for (let q = 0; q < count; ++q) list.push(1 + Math.floor(rnd() * (until - 2)));
    for (let U = Lb; list.length < count * 1.5 && kOfClock(db)(U) < until; U += Lb) list.push(kOfClock(db)(U) + 1);   // and one sample after closing steps
    list.sort((a, b) => a - b); const marks = new Set(list);
    let w = 0; const c = new Float64Array(1), d = new Float64Array(1);
    playClosing(sr, p, S, Lb, db, until, false, (k, v) => {
      if (!marks.has(k)) return;
      const h = chaseClosing(sr, p, S, Lb, db, k); if (p.attack <= 10 && v.st === X.ATTACK) return;   // an attack of 10 ms or less counts as over
      h.fade = 1; h.run(c, 1, S, 0, 0); const g = Object.assign(Object.create(X.AmpEnvelope.prototype), v); g.run(d, 1, S, 0, 0);
      const e = Math.abs(c[0] - d[0]); w = Math.max(w, e); ++places;
    }, false, list);
    return w;
  };
  for (const sr of [44100, 96000]) for (const [p, S, Lb, bpm] of [[{ attack: 8, decay: 300 }, 0, 4, 120], [{ attack: 100, decay: 500 }, 0.3, 4, 127.3], [{ attack: 500, decay: 5000 }, 0.2, 4, 120], [{ attack: 11, decay: 40 }, 0, 1, 171],
    [{ attack: 2000, decay: 500 }, 0.4, 4, 120], [{ attack: 1999, decay: 500 }, 0, 4, 120], [{ attack: 3000, decay: 900 }, 0.1, 4, 120], [{ attack: 10000, decay: 300 }, 0, 4, 133]])
    worst = Math.max(worst, cmp(sr, p, S, Lb, bpm, Math.round(17 * sr), 400));
  row('closing chain: chased = played', worst < 1e-4, 'largest error ' + worst.toExponential(1) + ' over ' + places + ' places in 17 s: Attack shorter than the pass, exactly the pass (2000 ms), and 1.5 and 5.5 passes long');
  places = 0;
  for (let q = 0; q < 300; ++q) { const sr = q % 2 ? 48000 : 44100, p = { attack: 0.5 * Math.pow(20000, rnd()), decay: Math.pow(10000, rnd()) }; const e = cmp(sr, p, rnd(), 1 + Math.floor(rnd() * 8), 60 + rnd() * 140, 6 * sr, 60); const k = X.bend(p.decay), slope = Math.max(1 / (p.attack / 1000 * sr), (k ? k / (1 - Math.exp(-k)) : 1) / (p.decay / 1000 * sr)); wide = Math.max(wide, e / Math.min(1, slope)); big = Math.max(big, e); if (e > 1e-3) ++off; }
  row('the same, 300 random settings', wide < 2.1, 'at most ' + wide.toFixed(2) + ' samples off at the steepest slope of its own curves (largest difference ' + big.toExponential(1) + '), over ' + places + ' places; ' + off + ' settings above 1e-3');
}
//======================================================================== values from the host (R9): the logarithmic range, exact defaults
{
  const f = Math.fround, LOG = { Attack: [0.5, 10000, 8], Decay: [1, 10000, 300], Release: [1, 20000, 60] };
  // JUCE 8: RangedAudioParameter / FloatParameter clamp the 0..1 value, call the function, clamp the plain value
  const conv = {};
  for (const [n, [a, b, d]] of Object.entries(LOG)) conv[n] = { to: (v) => X.logTo0to1(a, b, f(v)), from: (p) => X.logFrom0to1(a, b, f(p)), d };
  for (const [n, a, b, d] of [['Sustain', 0, 1, 1], ['Drive', 0, 36, 0], ['Harmonics', 0, 1, 0.5], ['Drive Mix', 0, 1, 1], ['Resonance', 0, 1, 0]])   // JUCE's own straight range
    conv[n] = { to: (v) => Math.min(1, Math.max(0, f(f(v - a) / f(b - a)))), from: (p) => Math.min(b, Math.max(a, f(a + f(f(b - a) * p)))), d };
  for (const [n, top, d] of [['Character', 4, 0], ['Auto Gain', 1, 1], ['Quality', 2, 1], ['Filter Type', 2, 0]])        // choices and the switch: JUCE rounds to a whole number
    conv[n] = { to: (v) => f(v / top), from: (p) => Math.round(Math.min(top, Math.max(0, f(p * top)))), d, whole: true };
  let bad = 0; const raw = [], names = Object.keys(conv);
  for (const [n, c] of Object.entries(conv)) {
    const d01 = c.to(c.d), host = (x) => (c.whole ? c.from(x) : X.plainFromHost(x, d01, c.d, c.from));
    for (const x of [d01, X.nextFloat(d01, true), X.nextFloat(d01, false)]) { const y = Math.min(1, Math.max(0, x)); if (!Object.is(host(y), c.d)) ++bad; if (!Object.is(host(f(Number(f(y).toPrecision(9)))), c.d)) ++bad; }
    if (LOG[n]) raw.push(n + ' ' + [X.nextFloat(d01, false), d01, X.nextFloat(d01, true)].map((x) => c.from(x)).join(' / '));
  }
  row('the 12 defaults survive the host', bad === 0 && names.length === 12, bad + ' wrong; each back exactly from its own 0..1 value, from one float step either side, and through 9 printed digits. Without the rule: ' + raw.join('; '));
  let w = 0, down = 0, ends = 0; const at = [];
  for (const [n, [a, b]] of Object.entries(LOG)) {
    const c = conv[n]; let last = -1;
    for (let q = 0; q <= 20000; ++q) { const v = c.from(f(q / 20000)); if (v < last) ++down; last = v; const y = f(a + (b - a) * rnd() * rnd() * rnd()); w = Math.max(w, Math.abs(c.from(c.to(y)) / y - 1)); }
    if (c.from(0) !== a || c.from(1) !== b || c.to(a) !== 0 || c.to(b) !== 1) ++ends;
    at.push(n + ' ' + [1, 8, 50, 300, 1000].map((v) => v + ' ms ' + c.to(v).toFixed(6)).join(', ') + '; the middle ' + c.from(0.5).toFixed(3) + ' ms');
  }
  row('the logarithmic range', w < 1e-6 && down === 0 && ends === 0, 'ends exact, never falls, a value comes back within ' + w.toExponential(1) + ' of itself. ' + at.join('. '));
}
//======================================================================== the Tone filter
function setLowToday(sr, f, q) {
  const w = 2 * Math.PI * X.clamp(f, 10, sr * 0.45) / sr, cs = Math.cos(w), al = Math.sin(w) / (2 * q), a0 = 1 + al;
  return [(1 - cs) / 2 / a0, (1 - cs) / a0, (1 - cs) / 2 / a0, (-2 * cs) / a0, (1 - al) / a0];
}
/** |H| of the state-variable settings p at f: with s = j tan (pi f / sr) / g, H = (m0 (s^2 + k s + 1) + m1 s + m2) / (s^2 + k s + 1). */
const magS = (p, f, sr) => { const s = Math.tan(Math.PI * f / sr) / p[0], re = 1 - s * s, im = p[1] * s;
  return Math.hypot(p[2] * re + p[4], p[2] * im + p[3] * s) / Math.hypot(re, im); };
const still = (buf, type, sr, v, res) => { const F = new X.ToneCore(); F.start(type, sr, v, res); F.run(buf, 0, buf.length, 0); return buf; };
const magOld = (c, f, sr) => { const w = 2 * Math.PI * f / sr, C = Math.cos(w), S = Math.sin(w), C2 = Math.cos(2 * w), S2 = Math.sin(2 * w);
  return Math.hypot(c[0] + c[1] * C + c[2] * C2, c[1] * S + c[2] * S2) / Math.hypot(1 + c[3] * C + c[4] * C2, c[3] * S + c[4] * S2); };
const biquad = (c, z, buf) => { let s1 = z[0], s2 = z[1]; for (let j = 0; j < buf.length; ++j) { const x = buf[j], y = c[0] * x + s1; s1 = c[1] * x - c[3] * y + s2; s2 = c[2] * x - c[4] * y; buf[j] = y; } z[0] = s1; z[1] = s2; return buf; };
/** buf (mono) through the filter: v (t), res (t), type (t) read at each tick; mode 'step' and 'ideal' for comparison. */
function filt(src, sr, v, res, type, mode, split) {
  const F = new X.ToneFilter(); F.init(sr); const out = Float64Array.from(src);
  if (mode === 'ideal') {   // settings that move every sample, no fades
    const F = new X.ToneCore(); F.start(type(0), sr, v(0), res(0)); F.biquad = false;
    for (let i = 0; i < out.length; ++i) { F.type = type(i); X.svfSet(F.p1, type(i), sr, v(i), res(i)); F.hold(); F.run(out.subarray(i, i + 1), 0, 1, 0); }
    return out;
  }
  for (let i = 0; i < out.length; i += 32) {
    F.tick(type(i), v(i), res(i)); if (mode === 'step') F.now.hold();
    for (let ph = 0, n; ph < 32 && i + ph < out.length; ph += n) {
      n = Math.min(split ? 1 + Math.floor(rnd() * 32) : 32, 32 - ph, out.length - i - ph);
      F.run(out.subarray(i + ph, i + ph + n), new Float64Array(n), n, ph);
    }
  }
  return out;
}
const K = (x) => () => x, sine = (hz, n, sr, a) => Float64Array.from({ length: n }, (_, i) => (a || 1) * Math.sin(2 * Math.PI * hz * i / sr));
const peak = (x, a) => { let m = 0; for (let i = a || 0; i < x.length; ++i) m = Math.max(m, Math.abs(x[i])); return m; };
const rms = (x, a) => { let m = 0; for (let i = a || 0; i < x.length; ++i) m += x[i] * x[i]; return Math.sqrt(m / (x.length - (a || 0))); };
function pink(n) { const b = [0, 0, 0, 0, 0, 0, 0], o = new Float64Array(n); for (let i = 0; i < n; ++i) { const w = rnd() * 2 - 1; b[0] = 0.99886 * b[0] + w * 0.0555179; b[1] = 0.99332 * b[1] + w * 0.0750759; b[2] = 0.969 * b[2] + w * 0.153852; b[3] = 0.8665 * b[3] + w * 0.3104856; b[4] = 0.55 * b[4] + w * 0.5329522; b[5] = -0.7616 * b[5] - w * 0.016898; o[i] = (b[0] + b[1] + b[2] + b[3] + b[4] + b[5] + b[6] + w * 0.5362) * 0.11; b[6] = w * 0.115926; } return o; }
const SRC = { pink: pink(96000) }; for (const s of Sounds.list) SRC[s.id] = Float64Array.from(Sounds.make(s.id).channels[0].subarray(0, 96000));
{
  let bad = 0, n = 0;
  for (const sr of RATES) for (let q = 0; q <= 2000; ++q) { const v = q / 2000, a = setLowToday(sr, 60 * Math.pow(2, v * 8.3), Math.SQRT1_2), b = X.setLow([], sr, X.toneHz(X.LOW, v)); for (let i = 0; i < 5; ++i) { ++n; if (!Object.is(a[i], b[i])) ++bad; } }
  row('Low-pass, Resonance 0: today\'s coefficients', bad === 0, `${bad} of ${n} differ`);
  const v = (i) => 0.5 + 0.5 * Math.sin(i / 7000), out = filt(SRC.saw, 48000, v, K(0), K(X.LOW), '', true), y = Float64Array.from(SRC.saw), z = new Float64Array(2);
  for (let i = 0; i < y.length; i += 32) biquad(setLowToday(48000, 60 * Math.pow(2, v(i) * 8.3), Math.SQRT1_2), z, y.subarray(i, i + 32));
  bad = 0; for (let i = 0; i < y.length; ++i) if (!Object.is(y[i], out[i])) ++bad;
  row('Low-pass, Resonance 0, Tone moving: today\'s samples', bad === 0, `${bad} of ${y.length} differ, random run lengths`);
  const m = (i) => (Math.floor(i / 3000) % 2 ? 0.9 : 0.35), ty = (i) => Math.floor(i / 20000) % 3, p = filt(SRC.saw, 48000, m, K(1), ty, '', false), r = filt(SRC.saw, 48000, m, K(1), ty, '', true);
  bad = 0; for (let i = 0; i < p.length; ++i) if (!Object.is(p[i], r[i])) ++bad;
  row('any type, Resonance 1: the block size never matters', bad === 0, `${bad} of ${p.length} differ`);
}
for (const [nm, t] of [['Low-pass', X.LOW], ['Band-pass', X.BAND], ['High-pass', X.HIGH]]) {
  let w = 0, at = 0, same = 0;
  for (const sr of RATES) for (const res of [0, 0.5, 1]) {
    const c = X.svfSet([], t, sr, 1, res), ref = setLowToday(sr, 60 * Math.pow(2, 8.3), Math.SQRT1_2);
    const y = still(SRC.saw.slice(0, 4800), t, sr, 1, res), y0 = biquad(ref, [0, 0], SRC.saw.slice(0, 4800));
    if (y.every((x, i) => Object.is(x, y0[i]))) ++same;
    for (let f = 20; f <= 20000; f *= 1.01) { const g = dB(magS(c, f, sr)); if (Math.abs(g) > Math.abs(w)) { w = g; at = f; } }
  }
  if (t === X.HIGH) row('open: High-pass at Tone 1', Math.abs(w) <= 0.1, `at most ${w.toFixed(3)} dB off flat from 20 Hz to 20 kHz (at ${at.toFixed(0)} Hz), any Resonance, 4 rates`);
  else row('open: ' + nm + ' at Tone 1', same === 12, 'today\'s Tone 1.0 bit for bit at any Resonance, 4 rates');
  let top = 0; for (let v = 0; v <= 1; v += 0.01) for (let f = 20; f < 21000; f *= 1.005) top = Math.max(top, magS(X.svfSet([], t, 48000, v, 1), f, 48000));
  const lv = [0.25, 0.5, 0.75, 1].map((res) => { let s = 0, k = 0, pk = -99; for (const id in SRC) for (let v = 0.3; v < 0.86; v += 0.05) { const run = (r) => { return still(SRC[id].slice(0, 48000), t, 48000, v, r); }; const a = run(0), b = run(res); if (rms(a, 4800) < 1e-4) continue; s += dB(rms(b, 4800) / rms(a, 4800)); ++k; pk = Math.max(pk, dB(peak(b, 4800) / peak(a, 4800))); } return `${res}: RMS ${(s / k).toFixed(1)}, highest peak ${pk.toFixed(1)}`; });
  note(nm + ' level with Resonance (dB over Resonance 0; 8 starter sounds and pink noise, Tone 0.3 to 0.85)', lv.join('; ') + `. Highest gain anywhere ${dB(top).toFixed(1)} dB`);
  let left = 0, lv0 = 0; for (const sr of RATES) for (let v = 0; v <= 1.0001; v += 0.05) for (const res of [0, 1]) { const b = new Float64Array(2 * sr); for (let i = 0; i < sr; ++i) b[i] = 0.9 * Math.sign(Math.sin(2 * Math.PI * Math.min(X.toneHz(t, v), sr / 5) * i / sr)); still(b, t, sr, Math.min(1, v), res); lv0 = Math.max(lv0, peak(b)); left = Math.max(left, peak(b, 2 * sr - 480)); }
  row('rings out: ' + nm, dB(left) < -90 && lv0 < 30, `a square tuned to the resonance stops: ${dB(left).toFixed(0)} dB after 1 s (worst of Tone 0..1, Resonance 0 and 1, 4 rates; the loudest it got ${dB(lv0).toFixed(1)} dB)`);
}
/** The largest and the 99.9 % step of what differs from a filter whose coefficients move every sample, over the peak. */
{
  const sr = 48000, n = 48000, tri = (T) => (i) => 1 - Math.abs(((i / (T * sr)) % 2) - 1) * 0.9 - 0.05, jump = (i) => (Math.floor(i / 6000) % 2 ? 0.75 : 0.25);
  const rows = [];
  let worst = -999, stay = -999;
  for (const [nm, v] of [['Tone up and down in 100 ms each', tri(0.1)], ['in 400 ms each', tri(0.4)]]) for (const [tn, t] of [['Low', 0], ['Band', 1], ['High', 2]]) for (const [sn, s] of [['220 Hz sine', sine(220, n, sr, 0.8)], ['Saw', SRC.saw.slice(0, n)]]) {
    const lin = (i) => { const a = i - i % 32 - 32, f = (i % 32 + 1) / 32; return a < 0 ? v(0) : v(a) + (v(a + 32) - v(a)) * f; };
    const id = filt(s, sr, lin, K(1), K(t), 'ideal'), st = filt(s, sr, v, K(1), K(t), 'step'), gl = filt(s, sr, v, K(1), K(t), '');
    const d2 = (x) => { let m = 0; for (let i = 64; i < n; ++i) m = Math.max(m, Math.abs((x[i] - id[i]) - (x[i - 1] - id[i - 1]))); return dB(m / peak(id, 64)); };
    const a = d2(st), b = d2(gl); worst = Math.max(worst, b); stay = Math.max(stay, a);
    if (sn[0] === '2') rows.push(`${tn}, ${nm}: ${a.toFixed(0)} stepped, ${b.toFixed(0)} gliding`);
  }
  row('Tone swept at Resonance 1', worst < stay - 6, `largest false sample step against coefficients that move every sample, dB under the peak (220 Hz sine): ${rows.join('; ')}. Worst with the Saw too: ${stay.toFixed(0)} stepped, ${worst.toFixed(0)} gliding`);
  const g = []; let over = -99;
  for (const [tn, t] of [['Low', 0], ['Band', 1], ['High', 2]]) { let p = 0, q = 0; for (const id in SRC) { const s = SRC[id].slice(0, n); p = Math.max(p, peak(filt(s, sr, jump, K(1), K(t), ''))); q = Math.max(q, peak(filt(s, sr, K(0.25), K(1), K(t), '')), peak(filt(s, sr, K(0.75), K(1), K(t), ''))); } over = Math.max(over, dB(p / q)); g.push(`${tn} ${dB(p).toFixed(1)} dB (held ${dB(q).toFixed(1)})`); }
  row('Tone jumping 0.25 to 0.75 and back 8 times a second, Resonance 1', over < 3, `peaks: ${g.join('; ')}`);
}
{ // the two forms of the filter are one filter, and the change between them is silent
  let w = 0, h = 0;
  for (const sr of RATES) for (let v = 0; v <= 1; v += 0.05) {
    const p = X.svfSet([], X.LOW, sr, v, 0), c = setLowToday(sr, 60 * Math.pow(2, v * 8.3), Math.SQRT1_2);
    for (let f = 20; f < 0.45 * sr; f *= 1.05) if (magOld(c, f, sr) > 1e-6) w = Math.max(w, Math.abs(magS(p, f, sr) / magOld(c, f, sr) - 1));
    const s = SRC.saw.slice(0, 9600), F = new X.ToneFilter(); F.init(sr); const G = new X.ToneFilter(); G.init(sr); const t = s.slice();
    for (let i = 0; i < 9600; i += 32) { const r = Math.floor(i / 960) % 2 ? 1e-12 : 0; F.tick(0, v, r); G.tick(0, v, 0); F.run(s.subarray(i, i + 32), new Float64Array(32), 32, 0); G.run(t.subarray(i, i + 32), new Float64Array(32), 32, 0); }
    for (let i = 0; i < 9600; ++i) h = Math.max(h, Math.abs(s[i] - t[i]));
  }
  row('the state-variable form is today\'s filter', w < 1e-6 && h < 1e-7, `response within ${w.toExponential(1)}; changing form 9 times under a Saw moves no sample by more than ${h.toExponential(1)}`);
}
{ // the type switched under a note
  const sr = 48000, n = 24000, d3 = (x, a, b) => { let m = 0; for (let i = a; i < b; ++i) m = Math.max(m, Math.abs(x[i] - 3 * x[i - 1] + 3 * x[i - 2] - x[i - 3])); return m; };
  let w = 0, hard = 0;
  for (const res of [0, 1]) for (const v of [0.3, 0.6, 1]) for (const [a, b] of [[0, 1], [1, 2], [2, 0], [0, 2], [2, 1], [1, 0]]) {
    const s = sine(220, n, sr, 0.8), ty = (i) => (i < 12000 ? a : b), out = filt(s, sr, K(v), K(res), ty, '');
    const ref = d3(sine(220, n, sr, Math.max(peak(out.subarray(9000, 12000)), peak(out.subarray(20000)))), 100, 9000) + 1e-9;
    const cut = filt(s, sr, K(v), K(res), ty, 'ideal');
    w = Math.max(w, d3(out, 11990, 14000) / Math.max(ref, 1e-4)); hard = Math.max(hard, d3(cut, 11990, 14000) / Math.max(ref, 1e-4));
  }
  row('the type switched under a 220 Hz sine', w < 60 && w < hard / 5, `sharpest corner (third difference) ${w.toFixed(1)} x the sine's own over 36 switches; with no fade ${hard.toFixed(0)} x`);
}

//======================================================================== pan
{
  let p = 0, far = -999; for (let q = 0; q <= 1000; ++q) { const [a, b] = X.panGains(q / 1000); p = Math.max(p, Math.abs(a * a + b * b - 2)); }
  const l = X.panGains(0), r = X.panGains(1), c = X.panGains(0.5); far = Math.max(dB(l[1] / l[0]), dB(r[0] / r[1]));
  row('pan law', p < 1e-12 && c[0] === 1 && c[1] === 1 && far < -60, `power error ${p.toExponential(1)}; ${c.join(' and ')} in the middle; sides +${dB(l[0]).toFixed(2)} dB and ${l[1]} (exactly silent)`);
  const pad = Sounds.make('pad').channels.map((ch) => Float64Array.from(ch.subarray(0, 48000)));
  const corr = (a, b) => { let x = 0, y = 0, z = 0; for (let i = 0; i < a.length; ++i) { x += a[i] * b[i]; y += a[i] * a[i]; z += b[i] * b[i]; } return x / Math.sqrt(y * z); };
  const c0 = corr(...pad); let cd = 0;
  for (const mv of [K(0.1), K(0.35), K(0.8), (i) => 0.5 + 0.4 * Math.sin(i / 8000)]) { const P = new X.Pan(); P.init(48000); const L = pad[0].slice(), R = pad[1].slice(); for (let i = 0; i < 48000; i += 32) { P.tick(mv(i)); P.run(L.subarray(i, i + 32), R.subarray(i, i + 32), 32, 0); } if (mv(0) !== 0.5) cd = Math.max(cd, Math.abs(corr(L, R) - c0)); else note('pan sweeping 0.1 to 0.9: correlation over the whole second', `${corr(L, R).toFixed(4)}, source ${c0.toFixed(4)}`); }
  row('pan: the stereo picture stays', cd < 0.01, `correlation of the Pad moves by ${cd.toExponential(1)} at a fixed place`);
  let st = 0, one = 0; const sr = 48000; const P = new X.Pan(); P.init(sr); const L = new Float64Array(9600).fill(1), R = L.slice(); for (let i = 0; i < 9600; i += 32) { P.tick(i < 4800 ? 0 : 1); P.run(L.subarray(i, i + 32), R.subarray(i, i + 32), 32, 0); } for (let i = 1; i < 9600; ++i) st = Math.max(st, Math.abs(L[i] - L[i - 1]), Math.abs(R[i] - R[i - 1])); one = Math.SQRT2 / 32;
  row('pan jumping side to side', st <= Math.SQRT2 / (0.005 * sr) * 1.0001, `largest gain step ${st.toExponential(2)} a sample over 5 ms; across one tick it would be ${one.toExponential(2)}`);
}
{ // the wheel on Pan (R11)
  let last = -1, fall = 0; for (let cc = 0; cc < 128; ++cc) { const v = X.wheelPan(cc / 127); if (v <= last) ++fall; last = v; }
  const f = X.wheelPan(Math.fround(64 / 127)), c = [0, 32, 64, 96, 127].map((x) => X.wheelPan(x / 127)), g = X.panGains(c[2]);
  row('a mod wheel on Pan', fall === 0 && c[0] === 0 && c[2] === 0.5 && c[4] === 1 && g[0] === 1 && g[1] === 1 && X.panGains(f)[0] === 1, 'CC 0, 32, 64, 96, 127 give ' + c.map((x) => +x.toFixed(6)).join(', ') + '; every step rises; CC 64 has gains 1 and 1, also through a float');
}
{ // retakePlace in the middle of a tick (R3): Pan and Tone
  const sr = 48000, slew = Math.SQRT2 / (0.005 * sr); let w = 0, w0 = 0, gw = 0, gw0 = 0;
  for (const use of [true, false]) for (let q = 0; q < 400; ++q) {
    const ph = 1 + Math.floor(rnd() * 31), P = new X.Pan(); P.init(sr); P.tick(rnd() < 0.5 ? 0 : rnd());
    const go = rnd() < 0.5 ? 1 : rnd(), t = q % 9; for (let i = 0; i <= t; ++i) P.tick(go);
    const L = new Float64Array(ph + 32).fill(1), R = L.slice(); P.run(L, R, ph, 0); if (use) P.cut(ph); P.tick(go);
    P.run(L.subarray(ph), R.subarray(ph), 32, 0); let m = 0; for (let i = 1; i < L.length; ++i) m = Math.max(m, Math.abs(L[i] - L[i - 1]), Math.abs(R[i] - R[i - 1]));
    if (use) w = Math.max(w, m); else w0 = Math.max(w0, m);
    const C = new X.ToneCore(); C.start(q % 3, sr, 0.2 + 0.2 * rnd(), 1); C.tick(0.8, 1); const g = (n) => C.p0[0] + (C.p1[0] - C.p0[0]) * n / 32, before = g(ph), slope = Math.abs(C.p1[0] - C.p0[0]) / 32, goal = C.p1[0];
    if (use) C.cut(ph); C.tick(0.8, 1); const st = Math.abs(g(1) - before) / slope; if (use) gw = Math.max(gw, st, Math.abs(C.p1[0] - goal) > 1e-15 ? 99 : 0); else gw0 = Math.max(gw0, st);
  }
  row('Pan cut in the middle of a tick', w <= slew * 1.0001, 'largest gain step ' + w.toExponential(2) + ' a sample, the 5 ms line is ' + slew.toExponential(2) + ' (without the rule ' + w0.toExponential(2) + '; 400 cuts)');
  row('Tone cut in the middle of a tick', gw <= 1.0001, 'g goes on within ' + gw.toFixed(3) + ' x its own slope and still lands on the new tick\'s value (without the rule ' + gw0.toFixed(1) + ' x)');
  // a change of form carries the filter's state over at the settings of the tick before: both forms must stand on them
  let cv = 0, forms = 0;
  for (let q = 0; q < 300; ++q) {
    const C = new X.ToneCore(), type = q % 2; let v = rnd(), res = rnd() < 0.5 ? 0 : 1; C.start(type, sr, v, res);
    for (let i = 0; i < 40; ++i) {
      if (rnd() < 0.3) C.cut(1 + Math.floor(rnd() * 31));
      const v1 = rnd() < 0.5 ? v : rnd() < 0.3 ? 1 : rnd(), r1 = rnd() < 0.6 ? res : 1 - res, was = C.biquad, st = X.svfSet([], type, sr, v, res);
      C.tick(v1, r1); if (C.biquad !== was) { ++forms; for (let j = 0; j < 5; ++j) cv = Math.max(cv, Math.abs(C.p0[j] - st[j])); }
      v = v1; res = r1;
    }
  }
  row('Tone cut: a change of form always meets its settings', cv < 1e-12, forms + ' changes of form with cuts at random, off by at most ' + cv.toExponential(1));
  // the plain form does not glide: cut () must change nothing, and out of a glide to the plain settings the change of form stays silent
  let bad = 0, h = 0;
  for (const res of [0, 1]) for (const [a, b] of [[0.5, 0.5], [0.3, 1]]) {
    const run = (cuts) => { const F = new X.ToneFilter(); F.init(sr); const s = SRC.saw.slice(0, 19200), z = new Float64Array(32); let i = 0, q = 0; while (i < s.length) { const v = Math.floor(i / 2400) % 2 ? b : a, n = Math.min(s.length - i, cuts && ++q % 5 === 0 ? 7 : 32); F.tick(X.LOW, v, res); F.run(s.subarray(i, i + n), z.subarray(0, n).fill(0), n, 0); if (n < 32) F.cut(n); i += n; } return s; };
    const y = run(true); if (res === 0) { const c = setLowToday(sr, 60 * Math.pow(2, 0.5 * 8.3), Math.SQRT1_2); if (a === b) { const t = biquad(c, [0, 0], SRC.saw.slice(0, 19200)); for (let i = 0; i < t.length; ++i) if (!Object.is(t[i], y[i])) ++bad; } }
    else h = Math.max(h, peak(y) / Math.max(peak(run(false)), 1e-9));
  }
  row('Tone cut: the plain form is untouched, the change of form is calm', bad === 0 && h < 1.05, bad + ' samples differ at a still Tone with a cut every fifth tick; into and out of the open filter at Resonance 1 the peak is ' + h.toFixed(3) + ' x the one without cuts');
}
{ // the output limiter behind everything
  const sr = 48000, rel = 1 - Math.exp(-1 / (0.08 * sr));
  const lim = (L, R) => { let g = 1, pre = 0, out = 0, low = 1; for (let i = 0; i < L.length; ++i) { const pk = Math.max(Math.abs(L[i]), Math.abs(R[i])); pre = Math.max(pre, pk); const t = pk > 0.9 ? 0.9 / pk : 1; g = t < g ? t : g + (t - g) * rel; low = Math.min(low, g); out = Math.max(out, X.clamp(pk * g, 0, 0.98)); } return { pre, out, low }; };
  const base = 0.8 * 0.8 * 1.3, t = [];   // the Volume lane's default
  let out = 0, pre = 0;
  for (const s of Sounds.list) { const ch = Sounds.make(s.id).channels.map((c) => Float64Array.from(c.subarray(0, 96000), (x) => x * base)); const a = lim(...ch), b = lim(ch[0].map((x) => x * Math.SQRT2), new Float64Array(96000)); t.push(`${s.id} ${a.pre.toFixed(2)} -> ${b.pre.toFixed(2)} (${dB(b.low).toFixed(1)} dB)`); out = Math.max(out, b.out);
    for (const ty of [0, 1, 2]) { const q = filt(ch[0], sr, (i) => 0.5 + 0.45 * Math.sin(i / 5000), K(1), K(ty), ''), w = lim(q.map((x) => x * Math.SQRT2), new Float64Array(q.length)); out = Math.max(out, w.out); pre = Math.max(pre, w.pre); } }
  note('one note hard left: peak before the limiter in the middle -> at the side (the limiter\'s deepest cut)', t.join(', '));
  row('the 0.98 guard', out <= 0.98, `highest output ${out.toFixed(3)} with Resonance 1 in every type, Tone sweeping, hard left (before the limiter up to ${pre.toFixed(2)})`);
}
{ // Play inside a short attack: the level is 1 at once, and the decay starts where the played note's does
  const sr = 48000, buf = new Float64Array(32); let far = 0, tag = '', bad = 0, cnt = 0;
  const later = (b, sus, y, k0) => { let d = 0; for (let k = 0; k < 9600; k += 32) { b.run(buf, 32, sus, 0, 0); for (let j = 0; j < 32; ++j) if (k + j >= 528) d = Math.max(d, Math.abs(buf[j] - y[k0 + k + j])); } return d; };
  for (const att of [0.5, 3, 8, 10]) for (const [dec, sus] of [[40, 0], [100, 0.3], [300, 0.3]]) {
    const p = { attack: att, decay: dec }, a = new X.AmpEnvelope(), y = new Float64Array(14400), na = X.attackSamples(X.fadeStep(att, sr, 0)); a.init(sr, p, 0);
    for (let k = 0; k < y.length; k += 32) { a.run(buf, 32, sus, 0, 0); y.set(buf, k); }
    for (let age = 0; age < na; age += 5) { const b = new X.AmpEnvelope(); b.init(sr, p, 0); b.chase(age, null); const d = later(b, sus, y, age); if (d > far) { far = d; tag = `Attack ${att}, Decay ${dec}, Sustain ${sus}, ${(age / 48).toFixed(1)} ms in`; } }
  }
  for (const bpm of [120, 127.3]) for (const [att, dec, sus] of [[8, 300, 0.3], [10, 40, 0]]) {   // the same just after a closing step
    const pass = 240 / bpm * sr, n = Math.floor(pass * 3.3), p = { attack: att, decay: dec }, at = (m) => Math.round(m * pass), a = new X.AmpEnvelope(), y = new Float64Array(n), na = X.attackSamples(X.fadeStep(att, sr, 0)); a.init(sr, p, 0);
    for (let k = 0, m = 1; k < n;) { let len = Math.min(32, n - k); const e = at(m); if (e === k) { a.retake(p, sus); ++m; continue; } if (e > k && e < k + len) len = e - k; a.run(buf, len, sus, 0, 0); y.set(buf.subarray(0, len), k); k += len; }
    for (const off of [1, 96, 240, 380]) { const q = X.closingChase(3, na, pass), kE = at(3 - q.back), b = new X.AmpEnvelope(); b.init(sr, p, 0); b.chase(at(3) + off - kE, q.again ? { len: kE - at(3 - q.back - q.N), s: sus } : null);
      const d = later(b, sus, y, at(3) + off); if (d > far) { far = d; tag = `${bpm} bpm, Attack ${att}, Decay ${dec}, ${(off / 48).toFixed(1)} ms after a closing step`; } }
  }
  for (const att of [0.5, 8, 10]) for (let age = 0; age < 600; age += 7) { const b = new X.AmpEnvelope(); b.init(sr, { attack: att, decay: 300 }, 0); b.chase(age, null); let f = 0; for (let k = 0; k < 1024; k += 32) { b.run(buf, 32, 1, 0, 0); for (let j = 0; j < 32; ++j) { f = Math.min(1, f + 1 / (0.010 * sr)); ++cnt; if (buf[j] !== f) ++bad; } } }
  row('Play inside an attack of 10 ms or less', far < 1e-3 && bad === 0, `from 11 ms on the chased and the played note are at most ${far.toExponential(1)} apart (${tag}; the decay from the play point gives 2.5e-1); at Sustain 1 ${bad} of ${cnt} samples differ from today's fade`);
}
{ // a voice's two filter cores are used again: start () sets every field, so they play what new ones would
  const sr = 48000, n = 24000, play = (how) => { const out = new Float64Array(n), buf = new Float64Array(32), pool = [new X.ToneCore(), new X.ToneCore()]; let i = 0, now = pool[0]; now.start(0, sr, 0.5, 0);
    for (let k = 0, t = 0; k < n; k += 32, ++t) { const type = t < 200 ? 0 : t < 400 ? 2 : 0, res = t < 200 ? 0 : 1, v = t < 401 ? 0.5 : 1;   // Tone goes to the top one tick after the low-pass is back
      if (type !== now.type) { now = how === 'new' ? new X.ToneCore() : pool[i ^= 1]; const was = now.landed; now.start(type, sr, v, res); if (how === 'stale') now.landed = was; } else now.tick(v, res);
      for (let j = 0; j < 32; ++j) buf[j] = 0.5 * Math.sin(2 * Math.PI * 220 * (k + j) / sr); now.run(buf, 0, 32, 0); out.set(buf, k); }
    return out; };
  const far = (x, y) => { let d = 0; for (let k = 0; k < n; ++k) d = Math.max(d, Math.abs(x[k] - y[k])); return d; }, fresh = play('new'), again = far(play('again'), fresh), stale = far(play('stale'), fresh);
  row('a filter core used again', again === 0 && stale > 1e-2, `the largest difference from new cores is ${again} (0 wanted); with landed left from the last use it is ${stale.toExponential(1)}`);
}
console.log(fails ? `\n${fails} FAILED` : '\nall criteria met');
process.exit(fails ? 1 : 0);
