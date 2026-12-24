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
const GAUSS = 1.2533141373155003;      // sqrt (pi / 2): RMS over mean |x| of Gaussian noise, so there the level reference is the RMS
const FADE_IN_DB = 12;                 // the driven part comes in over the first 12 dB, so a struck note keeps its attack at the low end of the knob
const SLEW_DB_PER_S = 3000;            // total drive and the Region reference move at most this fast (2 dB a tick at 48 kHz)
const SLEW_SECONDS = 0.010;            // Mix, Harmonics and Auto Gain cross their whole range in this time
const FADE_SECONDS = 0.004;            // the crossfade when Character or Quality changes, or drive starts or ends inside a note
const IDLE_SECONDS = 0.020;            // total drive 0 for this long on a note that is not armed: the stage goes out
const DC_HZ = 20;                      // the corner of the high-pass on the even part (Tape, Harmonic)
const SLOW_HZ = 10;                    // the corner of the high-pass on what the curve gives (a lopsided sound clips lopsidedly)
const TAPE_F1 = 3000, TAPE_F2 = 6000;  // the emphasis: +6 dB above, before the curve; undone after it
const TAPE_EVEN = 0.25;                // how lopsided Tape is
//                 Soft  Tape  Harm  Hard  Fold
const K =        [ 0.31, 0.31, 0,    0.38, 0.62 ];   // the curve's input for a signal at the level reference, at 0 dB
const SLOPE =    [ 0.80, 0.80, 0,    0.80, 0.35 ];   // dB into the curve per dB of total drive
const HARM_REF = 1.5957691216057308;                 // sqrt (8 / pi): a sine's peak over its level reference
const HARM_REF2 = 2.5464790894703255;                // 8 / pi
const FOLD_KNEE_DB = 24, FOLD_SLOPE2 = 0.07;         // Fold: gentler above 24 dB, so a plain square never reaches the point where folding cancels it

/* half-band filters: elliptic, two all-pass branches (coefficients 0, 2, 4.. in branch A, 1, 3, 5.. in branch B) */
const HB_OUTER = [ 0.057517185398527154, 0.2059330315051795, 0.3922044347000687, 0.5693387832524198, 0.713911428354714, 0.8229583565036125, 0.9042701536745227, 0.9694581539359977 ]/*OUTER*/;
const HB_INNER = [ 0.07022405925320405, 0.2850862804444172, 0.6845413589235864 ]/*INNER*/;

/* Auto Gain tables, one entry per 3 dB of total drive, 0..60: q = the curve's RMS, rho = its correlation with the dry signal, for a
   signal whose level reference is 1. Soft and Hard: averages over a Gaussian signal, q entered 0.3 dB higher. Tape and Fold: measured on
   pink noise from 20 Hz at 48 kHz, 4x (Tape filters inside the curve; Fold makes much above the audible band, which 2x and 4x take out and
   Off folds back, so Fold's is half way in dB between that measure and the curve alone). Tape's q is entered 0.7 dB higher at 0 dB, rising
   to 1.1 dB from 36 dB on, Fold's 0.4 dB. The lifts put noise a little under the dry level and hits, plucks and decays a little over it.
   Harmonic uses the constants below. */
const AG_STEP = 3;
const AG = {
  0: { q:   [ 0.2867, 0.3556, 0.4314, 0.5106, 0.5892, 0.6635, 0.7310, 0.7900, 0.8400, 0.8815, 0.9151, 0.9420, 0.9633, 0.9799, 0.9928, 1.0028, 1.0105, 1.0163, 1.0208, 1.0242, 1.0269 ],
       rho: [ 0.9968, 0.9934, 0.9874, 0.9783, 0.9661, 0.9510, 0.9340, 0.9163, 0.8988, 0.8823, 0.8674, 0.8544, 0.8432, 0.8339, 0.8263, 0.8202, 0.8152, 0.8113, 0.8083, 0.8059, 0.8040 ] },
  1: { q:   [ 0.2826, 0.3447, 0.4096, 0.4736, 0.5334, 0.5866, 0.6318, 0.6690, 0.6986, 0.7217, 0.7395, 0.7533, 0.7638, 0.7692, 0.7728, 0.7753, 0.7770, 0.7781, 0.7788, 0.7793, 0.7796 ],
       rho: [ 0.9911, 0.9870, 0.9814, 0.9743, 0.9659, 0.9568, 0.9477, 0.9389, 0.9311, 0.9244, 0.9188, 0.9144, 0.9109, 0.9084, 0.9065, 0.9051, 0.9042, 0.9035, 0.9030, 0.9027, 0.9025 ] },
  3: { q:   [ 0.3903, 0.4973, 0.6053, 0.7017, 0.7808, 0.8429, 0.8903, 0.9262, 0.9531, 0.9733, 0.9885, 0.9999, 1.0085, 1.0150, 1.0199, 1.0236, 1.0264, 1.0285, 1.0301, 1.0313, 1.0323 ],
       rho: [ 0.9993, 0.9948, 0.9825, 0.9624, 0.9378, 0.9129, 0.8902, 0.8707, 0.8547, 0.8418, 0.8317, 0.8238, 0.8177, 0.8130, 0.8094, 0.8066, 0.8045, 0.8029, 0.8017, 0.8008, 0.8001 ] },
  4: { q:   [ 0.5411, 0.5837, 0.6235, 0.6586, 0.6873, 0.7086, 0.7222, 0.7289, 0.7303, 0.7301, 0.7298, 0.7293, 0.7288, 0.7282, 0.7274, 0.7266, 0.7257, 0.7248, 0.7237, 0.7226, 0.7214 ],
       rho: [ 0.9869, 0.9796, 0.9679, 0.9495, 0.9211, 0.8781, 0.8155, 0.7290, 0.6176, 0.5926, 0.5670, 0.5406, 0.5138, 0.4865, 0.4589, 0.4311, 0.4033, 0.3756, 0.3482, 0.3212, 0.2948 ] }
}/*AG*/;
const H_VE = 0.64830/*VE*/, H_VO = 0.84775/*VO*/, H_CO = 0.20086/*CO*/;   // Gaussian averages for Harmonic (n of RMS 1 / HARM_REF)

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
    const q2 = 1 + HARM_REF2 * (2 * a * wo * H_CO + a * a * (we * we * H_VE + wo * wo * H_VO));   // (wet RMS / dry RMS) squared
    const q = Math.sqrt(q2), rho = (1 + HARM_REF2 * a * wo * H_CO) / q;
    const gOff = 1 / (1 + 0.25 * a), g = gOff + t.auto * (1 / q - gOff);
    const nOn = 1 / Math.sqrt((1 - p) * (1 - p) + p * p + 2 * p * (1 - p) * rho);
    const N = 1 + t.auto * (nOn - 1);
    const r = ref * HARM_REF;                           // a sine at the level reference has peak 1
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

const F_NONE = 0, F_FROM_DRY = 1, F_CORE = 2, F_TO_DRY = 3;   // what a running crossfade goes from and to

/* tick: { ph: samples of this 32-sample tick already done (0 = a new tick), db: total drive in dB (Drive knob + 24 x the lane)
   as the voice reads it at this tick, armed: some note of the slide chain has a Drive lane above 0 anywhere, character, harmonics, mix, autoGain,
   quality, ref: levelRef of the Region } */
class DriveStage {
  constructor(sr) {
    this.sr = sr;
    this.cores = [new Core(), new Core()];
    this.tL = new Float64Array(CTRL); this.tR = new Float64Array(CTRL); this.oL = new Float64Array(CTRL); this.oR = new Float64Array(CTRL);
    this.stepDb = SLEW_DB_PER_S * CTRL / sr;
    this.stepRef = dbGain(this.stepDb);
    this.stepUnit = CTRL / (sr * SLEW_SECONDS);
    this.fadeLen = Math.max(1, Math.floor(FADE_SECONDS * sr / CTRL + 0.5)) * CTRL;    // in samples, whole ticks
    this.idleTicks = Math.max(1, Math.floor(IDLE_SECONDS * sr / CTRL + 0.5));
    this.resets = 0;
    this.reset();
  }
  reset() {                                             // a new voice, or a voice after a chase
    this.first = true; this.on = false; this.cur = 0; this.fadeLeft = 0; this.kind = F_NONE; this.idle = 0;
    this.t = { d: 0, ref: 1, mix: 1, harm: 0.5, auto: 1 };      // the tracked values at the end of the tick
    this.t0 = { d: 0, ref: 1, mix: 1, harm: 0.5, auto: 1 };     // and at its start (only retake reads them)
  }
  startOn(ch, q, ref, mix, harm, auto, d) {
    const t = this.t;
    t.d = d; t.ref = ref; t.mix = mix; t.harm = harm; t.auto = auto;
    this.on = true; this.cur = 0; this.idle = 0; this.cores[0].begin(this.sr, ch, q);
  }
  beginTick(T) {
    const num = (v, a, b, d) => v >= a && v <= b ? v : v < a ? a : v > b ? b : d;    // d for NaN
    let d1 = num(T.db, 0, MAX_DB, 0);
    const ref = num(T.ref, REF_FLOOR, 1e6, REF_FLOOR), mix = num(T.mix, 0, 1, 1),
      harm = num(T.harmonics, 0, 1, 0.5), auto = T.autoGain ? 1 : 0, ch = T.character, q = T.quality, t = this.t;
    if (this.fadeLeft === 0 && this.kind !== F_NONE) {  // a crossfade has ended since the last tick
      if (this.kind === F_TO_DRY) this.on = false;      // from here on the plain sound again
      this.kind = F_NONE;
    }
    let start = false;
    if (this.first) {
      this.first = false;
      if (d1 > 0 || T.armed) { this.startOn(ch, q, ref, mix, harm, auto, d1); start = true; }    // no crossfade: at once
    } else if (!this.on) {
      if (d1 > 0 || T.armed) {                          // drive starts inside the note: fade over from the plain sound
        this.startOn(ch, q, ref, mix, harm, auto, 0); start = true;
        this.fadeLeft = this.fadeLen; this.kind = F_FROM_DRY;
      }
    } else {
      this.idle = t.d === 0 && d1 === 0 && !T.armed ? this.idle + 1 : 0;
      if (this.kind === F_NONE) {                       // one crossfade at a time: anything newer waits for its end
        const c = this.cores[this.cur];
        if (this.idle > this.idleTicks) { this.fadeLeft = this.fadeLen; this.kind = F_TO_DRY; }
        else if (c.ch !== ch || c.q !== q) {            // the other core starts empty and fades in
          this.cur ^= 1; this.cores[this.cur].begin(this.sr, ch, q); start = true;
          this.fadeLeft = this.fadeLen; this.kind = F_CORE;
        }
      }
    }
    if (!this.on) return;
    if (this.kind === F_TO_DRY) d1 = 0;                 // on its way out: a drive that comes back starts anew after it
    const c = this.cores[this.cur], old = this.kind === F_CORE ? this.cores[this.cur ^ 1] : null;
    if (start) coefs(c.ch, t, c.c1);
    for (const k of old ? [c, old] : [c]) { const s = k.c0; k.c0 = k.c1; k.c1 = s; }
    Object.assign(this.t0, t);
    t.d = towards(t.d, d1, this.stepDb);
    t.ref = ref > t.ref * this.stepRef ? t.ref * this.stepRef : ref < t.ref / this.stepRef ? t.ref / this.stepRef : ref;
    t.mix = towards(t.mix, mix, this.stepUnit);
    t.harm = towards(t.harm, harm, this.stepUnit);
    t.auto = towards(t.auto, auto, this.stepUnit);
    coefs(c.ch, t, c.c1);                               // C++ may skip this: see the spec, section 3
    if (old) coefs(old.ch, t, old.c1);
  }
  /* The voice takes its place again after ph samples of this tick (Voice::retakePlace): the tick ends here. Its end values
     become what they have got to, so the next tick goes on from there. Sound, states and crossfades go on. */
  retake(ph) {
    if (!this.on || !(ph > 0 && ph < CTRL)) return;
    const w = ph / CTRL, to = (a, b, keys) => { for (const k of keys) b[k] = a[k] + (b[k] - a[k]) * w; };
    to(this.t0, this.t, ['d', 'ref', 'mix', 'harm', 'auto']);
    for (const k of this.kind === F_CORE ? this.cores : [this.cores[this.cur]]) to(k.c0, k.c1, ['gi', 'cx', 'cw', 'ce', 'co']);
  }
  process(bufL, bufR, n, T) {
    if (T.ph === 0) this.beginTick(T);
    if (!this.on || (this.kind === F_TO_DRY && this.fadeLeft === 0)) return;    // the plain sound: nothing is touched
    const c = this.cores[this.cur], len = this.fadeLen, at = len - this.fadeLeft, fading = this.fadeLeft > 0;
    for (const [buf, old, neu, L] of [[bufL, this.tL, this.oL, true], [bufR, this.tR, this.oR, false]]) {
      const P = L ? c.L : c.R;
      if (fading) {
        const o = this.cores[this.cur ^ 1];
        if (this.kind === F_CORE) o.run(L ? o.L : o.R, buf, old, n, T.ph);
        else for (let j = 0; j < n; ++j) old[j] = buf[j];               // the plain sound
        c.run(P, buf, neu, n, T.ph);
        const a = this.kind === F_TO_DRY ? neu : old, b = this.kind === F_TO_DRY ? old : neu;
        for (let j = 0; j < n; ++j) { const w = at + j + 1; buf[j] = w >= len ? b[j] : a[j] + (b[j] - a[j]) * (w / len); }
      } else c.run(P, buf, buf, n, T.ph);
      let bad = !P.ok();                                // as Biquad::run: a broken sample or state never spreads
      for (let j = 0; j < n; ++j) if (!(buf[j] > -1e9 && buf[j] < 1e9)) { buf[j] = 0; bad = true; }
      if (bad) { P.reset(); this.resets++; }
    }
    if (fading) this.fadeLeft = this.fadeLeft > n ? this.fadeLeft - n : 0;
  }
}

/* The level reference (plan 7.12 decision 12): sum x^2 / (GAUSS x sum |x|) over the Region. Silence adds to neither sum and a
   decay hardly moves it. The message side builds two running sums, (L^2 + R^2) / 2 and (|L| + |R|) / 2, kept at every 256th
   frame; the audio thread reads four points. A Region edge between two points is read on the straight line between them, so
   dragging the Region moves the figure smoothly. */
const LV_STEP = 256;
const LV_SILENT = 1e-4;                                 // a sum of |x| under this is no sound (three 16-bit steps in all)
function levelTables(L, R) {                            // mono: R = L
  const n = L.length, m = Math.ceil(n / LV_STEP), sq = new Float64Array(m + 1), ab = new Float64Array(m + 1);
  let s = 0, a = 0;
  for (let i = 0; i < n; ++i) {
    let l = L[i], r = R[i];
    if (!(l > -1e6 && l < 1e6)) l = 0;                  // NaN and infinity count as silence
    if (!(r > -1e6 && r < 1e6)) r = 0;
    s += 0.5 * (l * l + r * r);
    a += 0.5 * (Math.abs(l) + Math.abs(r));
    if (i % LV_STEP === LV_STEP - 1 || i === n - 1) { const k = Math.floor(i / LV_STEP) + 1; sq[k] = s; ab[k] = a; }
  }
  return { n, sq, ab };
}
function levelRef(tab, rs, len) {                       // rs, len in frames: RegionState::rs, L
  const m = tab.sq.length - 1;
  if (m < 1) return 0;
  const at = (sum, x) => {
    x = x < 0 ? 0 : x > tab.n ? tab.n : x;
    const i = Math.min(Math.floor(x / LV_STEP), m - 1), a = i * LV_STEP, b = Math.min(a + LV_STEP, tab.n);
    return sum[i] + (sum[i + 1] - sum[i]) * ((x - a) / (b - a));
  };
  const e = at(tab.sq, rs + len) - at(tab.sq, rs), a = at(tab.ab, rs + len) - at(tab.ab, rs);
  return a > LV_SILENT ? e / (GAUSS * a) : 0;           // 0: the stage puts its floor in
}

const api = { create: sr => new DriveStage(sr), levelTables, levelRef, SOFT, TAPE, HARMONIC, HARD, FOLD, Q_OFF, Q_2X, Q_4X, CTRL,
  internals: { HB_OUTER, HB_INNER, AG, K, SLOPE, GAUSS, HARM_REF, LV_STEP, FOLD_KNEE_DB, FOLD_SLOPE2, curveDb, coefs, sinT, pow2, dbGain, hardMean, hardOf, shape, H: { VE: H_VE, VO: H_VO, CO: H_CO }, AG_STEP, MAX_DB, TAPE_EVEN } };
if (typeof module !== 'undefined') module.exports = api;
