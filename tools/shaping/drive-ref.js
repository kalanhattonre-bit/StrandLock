'use strict';
/* StrandLock M8.6 - the Drive stage, reference for engine/Drive.{h,cpp}. Plain doubles, only + - * / sqrt floor and
   comparisons in the audio path (all exact IEEE operations), so every compiler gives the same bits.
   One stage per voice, right after the heads and before Hollow. See drive-spec.md. */

const CTRL = 32;                       // kCtrl
const SOFT = 0, TAPE = 1, HARMONIC = 2, HARD = 3, FOLD = 4;
const Q_OFF = 0, Q_2X = 1, Q_4X = 2;
const MAX_DB = 60;

/* ---- constants ---- */
const REF_FLOOR = 0.001;               // -60 dBFS: the quietest Region the drive is measured against
const FADE_IN_DB = 3;                  // the effect is fully there from 3 dB of total drive
const SLEW_DB_PER_S = 3000;            // total drive and the Region reference move at most this fast (2 dB a tick at 48 kHz)
const SLEW_SECONDS = 0.010;            // Mix, Harmonics and Auto Gain cross their whole range in this time
const FADE_SECONDS = 0.004;            // the crossfade when Character or Quality changes, or drive starts inside a note
const DC_HZ = 20;                      // the corner of the high-pass on the even part (Tape, Harmonic)
const SLOW_HZ = 5;                     // the corner of the high-pass on what the curve gives (a lopsided sound clips lopsidedly)
const TAPE_F1 = 3000, TAPE_F2 = 6000;  // the emphasis: +6 dB above, before the curve; undone after it
const TAPE_EVEN = 0.25;                // how lopsided Tape is
//                 Soft  Tape  Harm  Hard  Fold
const K =        [ 0.35, 0.35, 0,    0.25, 0.70 ];   // the curve's input for a signal at the Region's RMS, at 0 dB
const SLOPE =    [ 0.80, 0.80, 0,    1.00, 0.42 ];   // dB into the curve per dB of total drive
const FOLD_KNEE_DB = 36, FOLD_SLOPE2 = 0.10;         // Fold: gentler above 36 dB

/* half-band filters: elliptic, two all-pass branches (coefficients 0, 2, 4.. in branch A, 1, 3, 5.. in branch B) */
const HB_OUTER = [ 0.057517185398527154, 0.2059330315051795, 0.3922044347000687, 0.5693387832524198, 0.713911428354714, 0.8229583565036125, 0.9042701536745227, 0.9694581539359977 ]/*OUTER*/;
const HB_INNER = [ 0.07022405925320405, 0.2850862804444172, 0.6845413589235864 ]/*INNER*/;

/* Auto Gain tables, one entry per 3 dB of total drive, 0..60: Q = the curve's RMS, RHO = its correlation with the dry
   signal. Soft and Hard: averages over a Gaussian signal at the Region's RMS. Tape and Fold: measured on pink noise from 20 Hz at 48 kHz, 4x
   (Tape filters inside the curve; Fold makes much above the audible band, which 2x and 4x take out and Off folds back). Tape's
   RMS is entered 0.7 dB higher, towards the starter sounds, whose highs are weaker than pink noise's; Fold's half way (in dB)
   between that measure and the curve alone, so Off and 4x sit either side of the dry level. Harmonic uses the constants below. */
const AG_STEP = 3;
const AG = {
  0: { q:   [ 0.3052, 0.3751, 0.4502, 0.5269, 0.6014, 0.6705, 0.7322, 0.7854, 0.8301, 0.8667, 0.8962, 0.9197, 0.9381, 0.9525, 0.9636, 0.9722, 0.9788, 0.9839, 0.9877, 0.9907, 0.9929 ],
       rho: [ 0.9956, 0.9911, 0.9838, 0.9733, 0.9597, 0.9437, 0.9263, 0.9085, 0.8914, 0.8755, 0.8614, 0.8492, 0.8389, 0.8304, 0.8234, 0.8179, 0.8134, 0.8099, 0.8071, 0.8050, 0.8033 ] },
  1: { q:   [ 0.3090, 0.3711, 0.4338, 0.4938, 0.5479, 0.5943, 0.6325, 0.6626, 0.6857, 0.7029, 0.7154, 0.7242, 0.7304, 0.7347, 0.7375, 0.7395, 0.7408, 0.7416, 0.7422, 0.7425, 0.7427 ],
       rho: [ 0.9893, 0.9845, 0.9782, 0.9704, 0.9616, 0.9524, 0.9434, 0.9350, 0.9276, 0.9214, 0.9163, 0.9124, 0.9093, 0.9071, 0.9055, 0.9044, 0.9036, 0.9030, 0.9026, 0.9024, 0.9022 ] },
  3: { q:   [ 0.2500, 0.3516, 0.4788, 0.6079, 0.7171, 0.7999, 0.8595, 0.9015, 0.9309, 0.9515, 0.9658, 0.9759, 0.9830, 0.9880, 0.9915, 0.9940, 0.9958, 0.9970, 0.9979, 0.9985, 0.9989 ],
       rho: [ 1.0000, 0.9996, 0.9949, 0.9784, 0.9508, 0.9194, 0.8905, 0.8666, 0.8481, 0.8342, 0.8239, 0.8165, 0.8111, 0.8073, 0.8046, 0.8026, 0.8013, 0.8003, 0.7996, 0.7991, 0.7987 ] },
  4: { q:   [ 0.5578, 0.6029, 0.6409, 0.6696, 0.6876, 0.6959, 0.6969, 0.6935, 0.6874, 0.6784, 0.6665, 0.6524, 0.6356, 0.6313, 0.6269, 0.6225, 0.6181, 0.6137, 0.6094, 0.6050, 0.6005 ],
       rho: [ 0.9788, 0.9644, 0.9395, 0.8979, 0.8312, 0.7314, 0.5962, 0.4355, 0.2737, 0.1405, 0.0552, 0.0164, 0.0060, 0.0052, 0.0044, 0.0036, 0.0026, 0.0015, 0.0005, -0.0003, -0.0008 ] }
}/*AG*/;
const H_VE = 0.67365/*VE*/, H_VO = 0.80359/*VO*/, H_CO = 0.14967/*CO*/;   // Gaussian averages for Harmonic (n of RMS sqrt(1/2))

/* 2^x without the C library: a power series on -0.5..0.5 (error < 1e-13) and an exact power of two */
const P2 = [1, 0.6931471805599453, 0.24022650695910072, 0.05550410866482158, 0.009618129107628477, 0.0013333558146428443,
  0.00015403530393381608, 0.000015252733804059841, 0.0000013215486790144307, 1.0178086009239699e-7, 7.054911620801122e-9,
  4.445538271870811e-10];
function pow2(x) {
  const i = Math.floor(x + 0.5), f = x - i;
  let s = P2[11];
  for (let k = 10; k >= 0; --k) s = s * f + P2[k];
  return s * Math.pow(2, i);           // C++: std::ldexp (s, i), exact
}
const dbGain = db => pow2(db * 0.16609640474436813);   // 10^(db/20)

/* sin (u) without the C library, u held to +-1e6: one turn is taken out, then an odd series on a quarter turn (error < 1e-7) */
function sinT(u) {
  u = u < -1e6 ? -1e6 : u > 1e6 ? 1e6 : u;             // so the whole turns fit an int32 (SSE2 has no floor)
  const q = u * 0.15915494309189535;
  let r = q - Math.floor(q + 0.5);                      // turns, -0.5..0.5
  if (r > 0.25) r = 0.5 - r; else if (r < -0.25) r = -0.5 - r;
  const v = r * 6.283185307179586, v2 = v * v;
  return v * (1 + v2 * (-0.16666666666666666 + v2 * (0.008333333333333333 + v2 * (-0.0001984126984126984
    + v2 * (0.0000027557319223985893 + v2 * -2.505210838544172e-8)))));
}

const hardOf = u => u < -1 ? -1 : u > 1 ? 1 : u;

/* The mean of the hard clip over the straight line from a to b (its antiderivative's difference, over a - b): the length of
   the line above 1, minus the length below -1, plus the part between. Each difference is exact when a and b are close, so it
   is right for any a != b without a threshold. No branches: _mm_max_pd / _mm_min_pd and one division serve both channels. */
function hardMean(a, b) {
  const d = a - b;
  if (d === 0) return hardOf(a);                        // SSE2: divide by (d or 1), pick with a mask
  const ma = hardOf(a), mb = hardOf(b);
  const up = (a > 1 ? a : 1) - (b > 1 ? b : 1), dn = (a < -1 ? a : -1) - (b < -1 ? b : -1);
  return ((up - dn) + (ma - mb) * (ma + mb) * 0.5) / d;
}

/* ---- the per-tick numbers of one Character. t = tracked { d, ref, mix, harm, auto } ----
   out: gi (input gain), cx (dry), cw (curve), ce, co (Harmonic's even and odd parts) */
const curveDb = (ch, d) => ch === FOLD ? (d <= FOLD_KNEE_DB ? d * SLOPE[FOLD] : FOLD_KNEE_DB * SLOPE[FOLD] + (d - FOLD_KNEE_DB) * FOLD_SLOPE2)
                                       : d * SLOPE[ch];
function coefs(ch, t, out) {
  const s = t.d >= FADE_IN_DB ? 1 : t.d / FADE_IN_DB;
  const p = s * s * (3 - 2 * s) * t.mix;                // how much of the sound goes through the curve
  const ref = t.ref;
  if (ch === HARMONIC) {
    const a = 0.125 * pow2(t.d * 0.1);                  // the amount: doubles every 10 dB
    const we = Math.sqrt(1 - t.harm), wo = Math.sqrt(t.harm);
    const q2 = 1 + 2 * (2 * a * wo * H_CO + a * a * (we * we * H_VE + wo * wo * H_VO));   // (wet RMS / dry RMS) squared
    const q = Math.sqrt(q2), rho = (1 + 2 * a * wo * H_CO) / q;
    const gOff = 1 / (1 + 0.25 * a), g = gOff + t.auto * (1 / q - gOff);
    const nOn = 1 / Math.sqrt((1 - p) * (1 - p) + p * p + 2 * p * (1 - p) * rho);
    const N = 1 + t.auto * (nOn - 1);
    const r = ref * 1.4142135623730951;                 // a sine at the Region's RMS has peak 1
    out.gi = 1 / r;
    out.cx = N * ((1 - p) + p * g);
    out.cw = 0;
    out.ce = N * p * g * a * we * r;
    out.co = N * p * g * a * wo * r;
    return;
  }
  const x = t.d * (1 / AG_STEP), i = x >= MAX_DB / AG_STEP ? MAX_DB / AG_STEP - 1 : Math.floor(x), f = x - i;
  const T = AG[ch], q = T.q[i] + (T.q[i + 1] - T.q[i]) * f, rho = T.rho[i] + (T.rho[i + 1] - T.rho[i]) * f;
  const gOff = 1 / K[ch], g = gOff + t.auto * (1 / q - gOff);
  const nOn = 1 / Math.sqrt((1 - p) * (1 - p) + p * p + 2 * p * (1 - p) * rho);
  const N = 1 + t.auto * (nOn - 1);
  out.gi = K[ch] * dbGain(curveDb(ch, t.d)) / ref;
  out.cx = N * (1 - p);
  out.cw = N * p * g * ref;
  out.ce = 0;
  out.co = 0;
}

/* ---- one oversampled path of one channel ---- */
const N_OUT = HB_OUTER.length, N_IN = HB_INNER.length;
class Path {
  constructor() {
    this.u1 = new Float64Array(2 * N_OUT); this.u2 = new Float64Array(2 * N_IN);   // x1, y1 per section: up, outer and inner
    this.d1 = new Float64Array(2 * N_OUT); this.d2 = new Float64Array(2 * N_IN);   // down
    this.reset();
  }
  reset() {
    this.u1.fill(0); this.u2.fill(0); this.d1.fill(0); this.d2.fill(0);
    this.x1 = this.x2 = this.x3 = 0;                    // the last three oversampled inputs
    this.v1 = 0; this.s1 = 1;                           // the curve's last input, and sqrt (1 + v1^2) for Soft and Tape
    this.px = this.py = this.qx = this.qy = 0;          // Tape's emphasis and its inverse
    this.mean = 0; this.c = 0.5;                        // the even part's mean, and how fast it follows (starts fast)
    this.slow = 0;                                      // the slow average of what the curve gives
    this.fresh = true;                                  // nothing played yet: the first sample primes the state
  }
  ok() {
    let s = this.x1 + this.v1 + this.py + this.qy + this.mean + this.slow;
    for (const a of [this.u1, this.u2, this.d1, this.d2]) for (let i = 0; i < a.length; ++i) s += a[i];
    return s > -1e12 && s < 1e12;                       // false for NaN too
  }
}
let E0 = 0, E1 = 0;                                     // the two results of up2
function up2(c, st, x) {
  let a = x, b = x;
  for (let i = 0; i < c.length; ++i) {
    const k = i * 2;
    if (i & 1) { const y = c[i] * (b - st[k + 1]) + st[k]; st[k] = b; st[k + 1] = y; b = y; }
    else { const y = c[i] * (a - st[k + 1]) + st[k]; st[k] = a; st[k + 1] = y; a = y; }
  }
  E0 = a; E1 = b;
}
function down2(c, st, x0, x1) {
  let a = x1, b = x0;
  for (let i = 0; i < c.length; ++i) {
    const k = i * 2;
    if (i & 1) { const y = c[i] * (b - st[k + 1]) + st[k]; st[k] = b; st[k + 1] = y; b = y; }
    else { const y = c[i] * (a - st[k + 1]) + st[k]; st[k] = a; st[k + 1] = y; a = y; }
  }
  return 0.5 * (a + b);
}

/* one sample of the curve at the oversampled rate (os > 1: the dry signal and the curve both sit 1.5 samples late for
   Soft, Tape and Hard, and 0 samples late for Harmonic and Fold) */
function shape(S, P, ch, os, x, gi, cx, cw, ce, co) {
  if (ch === HARMONIC) {
    let n = x * gi;
    n = n < -1.5 ? -1.5 : n > 1.5 ? 1.5 : n;
    const b = n - 0.14814814814814814 * n * n * n, b2 = b * b;      // bends smoothly to +-1 at +-1.5
    const e = b2 * (6 - 4 * b2);                                     // T2 - T4/2 plus their constants: 0 at silence
    const o = b * (5.5 + b2 * (-14 + 8 * b2));                       // T5/2 - T3
    P.mean += P.c * (e - P.mean);
    P.c = P.c * (1 - P.c); if (P.c < S.dcMin) P.c = S.dcMin;
    P.slow += S.slowC * (o - P.slow);
    return x * cx + (e - P.mean) * ce + (o - P.slow) * co;
  }
  if (ch === FOLD) {
    const w = sinT(x * gi);
    P.slow += S.slowC * (w - P.slow);
    return x * cx + (w - P.slow) * cw;
  }

  let xd = x, w, vin = x;
  if (os > 1) {                                                      // the dry signal half a sample between x1 and x2
    xd = 0.5625 * (P.x1 + P.x2) - 0.0625 * (x + P.x3);
    vin = P.x1;
    P.x3 = P.x2; P.x2 = P.x1; P.x1 = x;
  }
  if (ch === TAPE) { const y = S.eb0 * vin + S.eb1 * P.px - S.ea1 * P.py; P.px = vin; P.py = y; vin = y; }
  const v = vin * gi;
  if (ch === HARD) {
    w = os > 1 ? hardMean(v, P.v1) : hardOf(v);
    P.v1 = v;
  } else {
    const s = Math.sqrt(1 + v * v);
    w = os > 1 ? (v + P.v1) / (s + P.s1) : v / s;                    // the exact mean of v / sqrt (1 + v^2) from v1 to v
    P.v1 = v; P.s1 = s;
  }
  if (ch === TAPE) {
    const e = w * w;
    P.mean += P.c * (e - P.mean);
    P.c = P.c * (1 - P.c); if (P.c < S.dcMin) P.c = S.dcMin;
    w += TAPE_EVEN * (e - P.mean);
    const y = (w + S.ea1 * P.qx - S.eb1 * P.qy) * S.eb0i; P.qx = w; P.qy = y; w = y;   // the emphasis undone
  }
  P.slow += S.slowC * (w - P.slow);
  return xd * cx + (w - P.slow) * cw;
}

/* A new path starts as if its first input had been held for ever: every all-pass section and the emphasis have a gain of 1 at
   0 Hz, so their states are simply that value. So a note that starts at a peak of its wave does not ring or fold on the way up. */
function prime(S, P, ch, x, c) {
  P.fresh = false;
  P.x1 = P.x2 = P.x3 = P.px = P.py = x;
  const v = x * c.gi;
  let y = x * c.cx;
  if (ch === HARMONIC) {
    let n = v < -1.5 ? -1.5 : v > 1.5 ? 1.5 : v;
    const b = n - 0.14814814814814814 * n * n * n, b2 = b * b;
    P.mean = b2 * (6 - 4 * b2);
    y += b * (5.5 + b2 * (-14 + 8 * b2)) * c.co;
  } else if (ch === FOLD) y += sinT(v) * c.cw;
  else {
    P.v1 = v; P.s1 = Math.sqrt(1 + v * v);
    const w = ch === HARD ? hardOf(v) : v / P.s1;
    P.mean = w * w;                                      // Tape's even part starts at 0
    P.qx = P.qy = w;
    y += w * c.cw;
  }
  P.u1.fill(x); P.u2.fill(x); P.d1.fill(y); P.d2.fill(y);
}

class Core {                                            // one Character at one Quality, both channels
  constructor() { this.L = new Path(); this.R = new Path(); this.c0 = {}; this.c1 = {}; this.ch = 0; this.q = 0; }
  begin(sr, ch, q) {
    this.ch = ch; this.q = q; this.L.reset(); this.R.reset();
    const os = q === Q_4X ? 4 : q === Q_2X ? 2 : 1, fs = sr * os;
    this.os = os;
    this.dcMin = 2 * Math.PI * DC_HZ / fs; this.slowC = 2 * Math.PI * SLOW_HZ / fs;
    const w1 = Math.PI * TAPE_F1 / fs, w2 = Math.PI * TAPE_F2 / fs;  // bilinear, no pre-warp: tan is not needed
    const g = w2 / (w1 * (1 + w2));
    this.eb0 = g * (1 + w1); this.eb1 = g * (w1 - 1); this.ea1 = (w2 - 1) / (1 + w2); this.eb0i = 1 / this.eb0;
  }
  /* run samples [ph, ph + n) of the tick: in -> out (one channel) */
  run(P, src, out, n, ph) {
    const a = this.c0, b = this.c1, os = this.os, ch = this.ch, k = 1 / (CTRL * os);
    const dg = (b.gi - a.gi) * k, dx = (b.cx - a.cx) * k, dw = (b.cw - a.cw) * k, de = (b.ce - a.ce) * k, dO = (b.co - a.co) * k;
    const f = (x, i) => shape(this, P, ch, os, x, a.gi + dg * i, a.cx + dx * i, a.cw + dw * i, a.ce + de * i, a.co + dO * i);
    if (P.fresh && n > 0) prime(this, P, ch, src[0], a);
    for (let j = 0; j < n; ++j) {
      const i = (ph + j) * os + 1;
      if (os === 1) out[j] = f(src[j], i);
      else if (os === 2) {
        up2(HB_OUTER, P.u1, src[j]);
        const e0 = E0, e1 = E1, y0 = f(e0, i), y1 = f(e1, i + 1);
        out[j] = down2(HB_OUTER, P.d1, y0, y1);
      } else {
        up2(HB_OUTER, P.u1, src[j]);
        const e0 = E0, e1 = E1;
        up2(HB_INNER, P.u2, e0);
        let g0 = E0, g1 = E1, y0 = f(g0, i), y1 = f(g1, i + 1);
        const z0 = down2(HB_INNER, P.d2, y0, y1);
        up2(HB_INNER, P.u2, e1);
        g0 = E0; g1 = E1; y0 = f(g0, i + 2); y1 = f(g1, i + 3);
        const z1 = down2(HB_INNER, P.d2, y0, y1);
        out[j] = down2(HB_OUTER, P.d1, z0, z1);
      }
    }
  }
}

function towards(v, to, step) { return to > v + step ? v + step : to < v - step ? v - step : to; }

/* tick: { ph: samples of this 32-sample tick already done (0 = a new tick), db0, db1: total drive in dB at its start and
   end, armed: the note's Drive lane is above 0 anywhere, character, harmonics, mix, autoGain, quality, ref: Region RMS } */
class DriveStage {
  constructor(sr) {
    this.sr = sr;
    this.cores = [new Core(), new Core()];
    this.tL = new Float64Array(CTRL); this.tR = new Float64Array(CTRL); this.oL = new Float64Array(CTRL); this.oR = new Float64Array(CTRL);
    this.stepDb = SLEW_DB_PER_S * CTRL / sr;
    this.stepRef = dbGain(this.stepDb);
    this.stepUnit = CTRL / (sr * SLEW_SECONDS);
    this.fadeTicks = Math.max(1, Math.floor(FADE_SECONDS * sr / CTRL + 0.5));
    this.resets = 0;
    this.reset();
  }
  reset() {                                             // a new voice, or a voice after a chase
    this.first = true; this.on = false; this.cur = 0; this.fade = 0; this.fromDry = false;
    this.t = { d: 0, ref: 1, mix: 1, harm: 0.5, auto: 1 };
  }
  beginTick(T) {
    const num = (v, a, b, d) => v >= a && v <= b ? v : v < a ? a : v > b ? b : d;    // d for NaN
    const d1 = num(T.db1, 0, MAX_DB, 0), ref = num(T.ref, REF_FLOOR, 1e6, REF_FLOOR), mix = num(T.mix, 0, 1, 1),
      harm = num(T.harmonics, 0, 1, 0.5), auto = T.autoGain ? 1 : 0, ch = T.character, q = T.quality, t = this.t;
    if (this.fade > 0) this.fade--;                     // fade: ticks still to go, this one included
    let start = false;
    if (this.first) {
      t.d = num(T.db0, 0, MAX_DB, 0); t.ref = ref; t.mix = mix; t.harm = harm; t.auto = auto;
      this.first = false;
      if (t.d > 0 || d1 > 0 || T.armed) { this.on = true; this.cores[0].begin(this.sr, ch, q); this.cur = 0; start = true; }
    } else if (!this.on && (d1 > 0 || T.armed)) {       // drive starts inside the note: fade over from the plain sound
      this.on = true; t.d = 0; t.ref = ref; t.mix = mix; t.harm = harm; t.auto = auto;
      this.cur = 0; this.cores[0].begin(this.sr, ch, q); this.fade = this.fadeTicks; this.fromDry = true; start = true;
    } else if (this.on && this.fade === 0) {
      const c = this.cores[this.cur];
      if (c.ch !== ch || c.q !== q) {                   // the other core starts empty and fades in; one change at a time
        this.cur ^= 1; this.cores[this.cur].begin(this.sr, ch, q); this.fade = this.fadeTicks; this.fromDry = false; start = true;
      }
    }
    if (!this.on) return;
    const old = this.fade > 0 && !this.fromDry ? this.cores[this.cur ^ 1] : null, c = this.cores[this.cur];
    if (start) coefs(c.ch, t, c.c1);
    for (const k of old ? [c, old] : [c]) { const s = k.c0; k.c0 = k.c1; k.c1 = s; }
    t.d = towards(t.d, d1, this.stepDb);
    t.ref = ref > t.ref * this.stepRef ? t.ref * this.stepRef : ref < t.ref / this.stepRef ? t.ref / this.stepRef : ref;
    t.mix = towards(t.mix, mix, this.stepUnit);
    t.harm = towards(t.harm, harm, this.stepUnit);
    t.auto = towards(t.auto, auto, this.stepUnit);
    coefs(c.ch, t, c.c1);                               // C++: skip when nothing tracked moved (c1 = c0)
    if (old) coefs(old.ch, t, old.c1);
  }
  process(bufL, bufR, n, T) {
    if (T.ph === 0) this.beginTick(T);
    if (!this.on) return;                               // total drive 0 from the note's start: nothing is touched
    const c = this.cores[this.cur];
    for (const [buf, old, neu, L] of [[bufL, this.tL, this.oL, true], [bufR, this.tR, this.oR, false]]) {
      const P = L ? c.L : c.R;
      if (this.fade > 0) {
        const o = this.cores[this.cur ^ 1];
        if (this.fromDry) for (let j = 0; j < n; ++j) old[j] = buf[j];
        else o.run(L ? o.L : o.R, buf, old, n, T.ph);
        c.run(P, buf, neu, n, T.ph);
        const len = this.fadeTicks * CTRL, at = (this.fadeTicks - this.fade) * CTRL + T.ph + 1;
        for (let j = 0; j < n; ++j) buf[j] = old[j] + (neu[j] - old[j]) * ((at + j) / len);
      } else c.run(P, buf, buf, n, T.ph);
      let bad = !P.ok();                                // as Biquad::run: a broken sample or state never spreads
      for (let j = 0; j < n; ++j) if (!(buf[j] > -1e9 && buf[j] < 1e9)) { buf[j] = 0; bad = true; }
      if (bad) { P.reset(); this.resets++; }
    }
  }
}

/* The Region's RMS, for D6 (message side builds the table, the audio thread asks): the running sum of (L^2 + R^2) / 2 at
   every 256th frame. A Region edge between two table points is read on the straight line between them, so dragging the
   Region moves the figure smoothly. rs, len in frames (RegionState::rs, L). */
const EN_STEP = 256;
function energyTable(L, R) {
  const n = L.length, m = Math.ceil(n / EN_STEP), sum = new Float64Array(m + 1);
  let s = 0;
  for (let i = 0; i < n; ++i) { s += 0.5 * (L[i] * L[i] + R[i] * R[i]); if (i % EN_STEP === EN_STEP - 1 || i === n - 1) sum[Math.floor(i / EN_STEP) + 1] = s; }
  return { n, sum };
}
function regionRms(tab, rs, len) {
  const at = x => {
    x = x < 0 ? 0 : x > tab.n ? tab.n : x;
    const i = Math.min(Math.floor(x / EN_STEP), tab.sum.length - 2), a = i * EN_STEP, b = Math.min(a + EN_STEP, tab.n);
    return tab.sum[i] + (tab.sum[i + 1] - tab.sum[i]) * ((x - a) / (b - a));
  };
  const e = (at(rs + len) - at(rs)) / len;
  return e > 0 ? Math.sqrt(e) : 0;
}

const api = { create: sr => new DriveStage(sr), energyTable, regionRms, SOFT, TAPE, HARMONIC, HARD, FOLD, Q_OFF, Q_2X, Q_4X, CTRL,
  internals: { HB_OUTER, HB_INNER, AG, K, SLOPE, curveDb, coefs, sinT, pow2, dbGain, hardMean, hardOf, shape, H: { VE: H_VE, VO: H_VO, CO: H_CO }, AG_STEP, MAX_DB, TAPE_EVEN } };
if (typeof module !== 'undefined') module.exports = api;
