'use strict';
// StrandLock M8.6: reference for engine/AmpEnvelope, the Tone filter's Resonance and types, and Pan.
// Plain doubles, written so that each line ports to C++ as it stands (Math.pow = std::pow, Math.exp = core::jsExp).
// Proven by shape-check.js. The rules for the engine around it are in shape-spec.md.

const kCtrl = 32, kSqrt1_2 = Math.SQRT1_2, kTau = 2 * Math.PI;
const clamp = (x, a, b) => (x < a ? a : x > b ? b : x);

//================================================================================================ Envelope
const kStealSeconds = 0.005, kChaseFadeSeconds = 0.010;
const kLineMs = 60, kBentMs = 600, kBend = 5;      // a straight line up to 60 ms, fully bent from 600 ms on
const kChaseSkipAttackMs = 10;                     // D3: a chase takes an attack this short as finished

/** How bent a fall of this many ms is: 0 = a line, 5 = e^-5 (-43 dB) of the exponential is left when it lands on 0. */
function bend(ms) {
  if (!(ms > kLineMs)) return 0;
  if (ms >= kBentMs) return kBend;
  const u = Math.log10(ms / kLineMs);
  const k = kBend * u * Math.sqrt(u);
  return k < 1e-6 ? 0 : k;                         // so close to a line that r would lose its digits
}

/** One fall from 1 to 0: y = y * r + c every sample. step = 1 / (length in samples). */
function makeFall(step, ms) {
  const k = bend(ms);
  if (k === 0) return { r: 1, c: -step, k, step, E: 0 };
  const r = Math.exp(-k * step), E = Math.exp(-k);
  return { r, c: (r - 1) * E / (1 - E), k, step, E };
}

/** The fall's value n samples after its start (the chase's closed form). */
function fallAt(f, n) {
  const x = n * f.step;
  if (x >= 1) return 0;
  return f.k === 0 ? 1 - x : (Math.exp(-f.k * x) - f.E) / (1 - f.E);
}

/** Voice::fadeStep with the knob's ms. ms / 1000.0, never ms * 0.001: 8 / 1000 is 0.008 and 60 / 1000 is 0.06 exactly.
    pieceSamples: M8.5's quarter piece (attackMax / releaseMax in beats / clock->db), 0 = none. */
function fadeStep(ms, sr, pieceSamples) {
  const own = 1 / ((ms / 1000.0) * sr);
  if (!(pieceSamples > 0)) return own;
  return Math.max(own, Math.min(1, 1 / pieceSamples));
}
/** The length the bend is taken from: the knob's own ms while the step is the knob's own, else what the piece allows. */
function effMs(ms, sr, step) { return step === 1 / ((ms / 1000.0) * sr) ? ms : 1000 / (step * sr); }

const ATTACK = 1, DECAY = 2, SUSTAIN = 3, RELEASE = 4, STEAL = 5;

class AmpEnvelope {
  /** Voice::initCommon + initClip. p = { attack, decay } in ms, read once here. */
  init(sr, p, attackPieceSamples) {
    this.sr = sr;
    this.aStep = fadeStep(p.attack, sr, attackPieceSamples || 0);
    this.attackMs = effMs(p.attack, sr, this.aStep);
    this.dec = makeFall(fadeStep(p.decay, sr, 0), p.decay);
    this.sStep = 1 / (kStealSeconds * sr);
    this.st = ATTACK;
    this.e = 0;          // the level before the chase fade; in release and steal: the level itself
    this.y = 1;          // how much of the decay is left, 1..0. Kept apart from Sustain, so Sustain may move at any time
    this.fade = 1; this.fStep = 0;   // the chase's 10 ms fade-in
    this.rr = 1; this.rc = 0;
    this.env = 0;        // what the planner and the display read (Voice::env)
    this.done = false;
  }

  /** Voice::chaseFinishState. age = kNow - envStartK in samples: O(1), whatever the note's length. */
  chase(age) {
    this.fade = 0; this.fStep = 1 / (kChaseFadeSeconds * this.sr);
    const na = Math.ceil(1 / this.aStep - 1e-9);   // samples the attack takes
    if (this.attackMs > kChaseSkipAttackMs && age < na) {
      this.st = ATTACK; this.e = Math.min(1, age * this.aStep);
      return;
    }
    const n = Math.max(0, age - na);
    this.y = fallAt(this.dec, n);
    this.st = this.y > 0 ? DECAY : SUSTAIN;
    this.e = 1;          // run () sets it from y and Sustain before it is read (release () below does too)
    this.fresh = true;
  }

  /** Voice::release (once). ms = the Release knob now; pieceSamples = releaseMax when the note's own end cuts it. */
  release(ms, pieceSamples, sustain) {
    if (this.st === STEAL || this.st === RELEASE) return;
    const level = this.st === ATTACK ? 1 : this.fresh ? sustain + (1 - sustain) * this.y : this.e;
    const step = fadeStep(ms, this.sr, pieceSamples || 0), f = makeFall(step, effMs(ms, this.sr, step));
    // level is what the curve starts from: a held or decaying note takes the whole Release from where it is; out of an
    // unfinished attack (or a chase fade) the note joins the curve that starts at the full level, at the height it has
    this.rr = f.r; this.rc = f.c * level;
    this.e = this.env;   // the fade is in it already
    this.fade = 1; this.fStep = 0;
    this.st = RELEASE;
  }
  steal() { this.e = this.env; this.fade = 1; this.fStep = 0; this.st = STEAL; }

  /** The envelope of n samples into out. s0, ds: Sustain at the tick's start and its step per sample (0 when it does not
      move); p0 = ph. In C++ this is the loop at the end of Voice::renderRun. */
  run(out, n, s0, ds, p0) {
    let e = this.e, y = this.y, st = this.st, f = this.fade, v = this.env;
    const fs = this.fStep, r = this.dec.r, c = this.dec.c;
    this.fresh = false;
    for (let j = 0; j < n; ++j) {
      if (st === ATTACK) {
        e += this.aStep;
        if (e >= 1) { e = 1; st = DECAY; y = 1; }
      } else if (st === RELEASE) {
        e = e * this.rr + this.rc;
        if (e <= 0) { e = 0; this.done = true; }
      } else if (st === STEAL) {
        e -= this.sStep;
        if (e <= 0) { e = 0; this.done = true; }
      } else {
        const S = ds === 0 ? s0 : s0 + ds * (p0 + j + 1);
        if (st === DECAY) {
          y = y * r + c;
          if (y <= 0) { y = 0; st = SUSTAIN; }
        }
        e = S + (1 - S) * y;
      }
      if (f < 1) { f += fs; if (f >= 1) f = 1; }
      v = f === 1 ? e : e * f;
      out[j] = v;
    }
    this.e = e; this.y = y; this.st = st; this.fade = f; this.env = v;
  }
}

//================================================================================================ Tone filter
const LOW = 0, BAND = 1, HIGH = 2;                 // the toneType choice: Low-pass, Band-pass, High-pass
const kResOctaves = 4;                             // Resonance 1: Q = 0.7071 x 2^4 = 11.3, a peak of 21 dB
const kOpenFrom = [0.9, 0.9, 0.75];                // from here up to Tone 1 the type opens and Resonance fades out. High-pass
                                                   // starts earlier: a sharp peak below 40 Hz would ring for seconds
const kHighBase = 7.5, kHighOct = 11.3;            // High-pass: 7.5 Hz at Tone 1 .. 18.9 kHz at Tone 0
const kLevelPow = [0.2, 0.4, 0.25];                // the level goes down as (0.7071 / Q) ^ this, by type (measured: the RMS
                                                   // stays put on average): -4.8, -9.6 and -6 dB at Resonance 1
const kTypeFadeSeconds = 0.02;

/** 1 up to kOpenFrom, down to exactly 0 at Tone 1 (smoothstep). */
function closed(type, v) {
  if (v <= kOpenFrom[type]) return 1;
  const x = clamp((1 - v) / (1 - kOpenFrom[type]), 0, 1);
  return x * x * (3 - 2 * x);
}
function resNow(type, v, res) { return res * closed(type, v); }
function resQ(rEff) { return kSqrt1_2 * Math.pow(2, kResOctaves * rEff); }   // pow (2, 0) is 1: Resonance 0 is kSqrt1_2
function toneHz(type, v) { return type === HIGH ? kHighBase * Math.pow(2, (1 - v) * kHighOct) : 60 * Math.pow(2, v * 8.3); }

function toneLevel(type, q) { return q === kSqrt1_2 ? 1 : Math.pow(kSqrt1_2 / q, kLevelPow[type]); }

/** Biquad::setLow's own expressions at Q = kSqrt1_2, into o = b0 b1 b2 a1 a2 (the builder calls setLow). */
function setLow(o, sr, f) {
  const w = kTau * clamp(f, 10, sr * 0.45) / sr, cs = Math.cos(w), al = Math.sin(w) / (2 * kSqrt1_2), a0 = 1 + al;
  o[0] = (1 - cs) / 2 / a0; o[1] = (1 - cs) / a0; o[2] = (1 - cs) / 2 / a0; o[3] = (-2 * cs) / a0; o[4] = (1 - al) / a0;
  return o;
}

/** The state-variable filter's settings into p = g, k, m0, m1, m2: y = m0 x + m1 v1 + m2 v2 (v1 the band, v2 the low-pass). With
    the same frequency and Q its response is the RBJ biquad's exactly; it stays calm when g and k move fast, the biquad does not. */
function svfSet(p, type, sr, v, res) {
  const q = resQ(resNow(type, v, res)), f = clamp(toneHz(type, v), type === HIGH ? 1 : 10, sr * 0.45), lev = toneLevel(type, q);
  p[0] = Math.tan(Math.PI * f / sr);
  p[1] = 1 / q;
  if (type === HIGH) { p[2] = lev; p[3] = -p[1] * lev; p[4] = -lev; }
  else if (type === BAND) {                // peak q / 0.7071, so 0 dB at Resonance 0; opens into the low-pass near Tone 1
    const m = closed(type, v);
    p[2] = 0; p[3] = m * Math.SQRT2 * lev; p[4] = (1 - m) * lev;
  } else { p[2] = 0; p[3] = 0; p[4] = lev; }
  return p;
}

/** The settings where the Tone filter must be today's: Low-pass with no Resonance, and the open Low-pass and Band-pass. */
function isPlain(type, v, res) { return type === HIGH ? false : type === BAND ? closed(type, v) === 0 : resNow(type, v, res) === 0; }

/** The two states carried from one form to the other (both are the same low-pass at that moment: same output to follow).
    A silent input would give y0, y1 next; each form's state is found from them. */
function svfToBiquad(c, p, z, o) {
  const d = 1 / (1 + p[0] * (p[0] + p[1])), a2 = p[0] * d, a3 = p[0] * a2, a = z[o], b = z[o + 1];
  const y0 = a2 * a + (1 - a3) * b, an = (2 * d - 1) * a - 2 * a2 * b, bn = 2 * a2 * a + (1 - 2 * a3) * b;
  const y1 = a2 * an + (1 - a3) * bn;
  z[o] = y0; z[o + 1] = y1 + c[3] * y0;
}
function biquadToSvf(c, p, z, o) {
  const d = 1 / (1 + p[0] * (p[0] + p[1])), a2 = p[0] * d, a3 = p[0] * a2;
  const y0 = z[o], y1 = z[o + 1] - c[3] * y0;
  const A = a2, B = 1 - a3;                                        // y0 = A a + B b
  const C = a2 * (2 * d - 1) + (1 - a3) * 2 * a2, D = -2 * a2 * a2 + (1 - a3) * (1 - 2 * a3);   // y1 = C a + D b
  const det = A * D - B * C;
  z[o] = (y0 * D - B * y1) / det; z[o + 1] = (A * y1 - C * y0) / det;
}

/** Two of these live in a voice: the one that plays and, for 20 ms after a change of type, the one before. z: L two, R two. */
class ToneCore {
  start(type, sr, v, res) {
    this.type = type; this.sr = sr; this.z = new Float64Array(4);
    this.c = setLow([], sr, toneHz(LOW, v));
    this.p0 = svfSet([], type, sr, v, res); this.p1 = this.p0.slice();
    this.biquad = isPlain(type, v, res);   // today's filter plays; else the state-variable one
  }
  tick(v, res) {
    const plain = isPlain(this.type, v, res);
    const t = this.p0; this.p0 = this.p1; this.p1 = svfSet(t, this.type, this.sr, v, res);
    if (plain && !this.biquad && this.landed) {   // one tick has glided to the plain settings: back to today's filter
      setLow(this.c, this.sr, this.hz);
      svfToBiquad(this.c, this.p0, this.z, 0); svfToBiquad(this.c, this.p0, this.z, 2);
      this.biquad = true;
    } else if (!plain && this.biquad) {
      biquadToSvf(this.c, this.p0, this.z, 0); biquadToSvf(this.c, this.p0, this.z, 2);
      this.biquad = false;
    }
    this.hz = toneHz(this.type, v); this.landed = plain;
    if (this.biquad) setLow(this.c, this.sr, this.hz);   // steps at the tick, as today
  }
  hold() { for (let i = 0; i < 5; ++i) this.p0[i] = this.p1[i]; }   // no glide: the old filter of a type change
  run(buf, o, n, ph) {
    const z = this.z;
    if (this.biquad) {                     // Biquad::run
      const c = this.c; let s1 = z[o], s2 = z[o + 1];
      for (let j = 0; j < n; ++j) {
        const x = buf[j], y = c[0] * x + s1;
        s1 = c[1] * x - c[3] * y + s2; s2 = c[2] * x - c[4] * y; buf[j] = y;
      }
      z[o] = s1; z[o + 1] = s2;
      return;
    }
    const a = this.p0, b = this.p1; let s1 = z[o], s2 = z[o + 1];
    for (let j = 0; j < n; ++j) {          // g, k and the mix on a straight line across the tick (C++: skip when p0 == p1)
      const t = (ph + j + 1) / kCtrl, g = a[0] + (b[0] - a[0]) * t, k = a[1] + (b[1] - a[1]) * t;
      const d = 1 / (1 + g * (g + k)), a2 = g * d, a3 = g * a2;
      const x = buf[j], v3 = x - s2, v1 = d * s1 + a2 * v3, v2 = s2 + a2 * s1 + a3 * v3;
      s1 = 2 * v1 - s1; s2 = 2 * v2 - s2;
      buf[j] = (a[2] + (b[2] - a[2]) * t) * x + (a[3] + (b[3] - a[3]) * t) * v1 + (a[4] + (b[4] - a[4]) * t) * v2;
    }
    z[o] = s1; z[o + 1] = s2;              // C++: Biquad::run's guard (reset beyond +-1e9 or NaN, counted) after either loop
  }
}

class ToneFilter {
  init(sr) { this.sr = sr; this.now = null; this.old = null; this.xLeft = 0; this.xLen = Math.round(kTypeFadeSeconds * sr); }
  /** Once per tick, where Voice::tick calls lL.setLow. The voice's first tick starts at its settings. */
  tick(type, v, res) {
    if (this.now === null) { this.now = new ToneCore(); this.now.start(type, this.sr, v, res); return; }
    if (this.xLeft > 0) this.old.hold();
    if (type !== this.now.type && this.xLeft === 0) {
      // a new type: the old filter stays where it is and fades out over 20 ms, the new one starts from silence and fades
      // in. A change during that fade waits for its end.
      this.old = this.now; this.old.hold(); this.xLeft = this.xLen;
      this.now = new ToneCore(); this.now.start(type, this.sr, v, res);
      return;
    }
    this.now.tick(v, res);
  }
  run(L, R, n, ph) {
    let oL = null, oR = null;
    if (this.xLeft > 0) { oL = L.slice(0, n); oR = R.slice(0, n); this.old.run(oL, 0, n, ph); this.old.run(oR, 2, n, ph); }
    this.now.run(L, 0, n, ph); this.now.run(R, 2, n, ph);
    if (this.xLeft > 0)
      for (let j = 0; j < n; ++j) {
        if (this.xLeft > 0) this.xLeft--;
        const w = this.xLeft / this.xLen;
        L[j] += (oL[j] - L[j]) * w; R[j] += (oR[j] - R[j]) * w;
      }
  }
}

//================================================================================================ Pan
const kPanSlewSeconds = 0.005;                     // a full move takes 5 ms at least
/** Equal-power balance: 1 and 1 in the middle, +3 dB and silence at a side. */
function panGains(v) {
  if (Math.abs(v - 0.5) <= 1e-6) return [1, 1];    // a drawn centre comes back from a Float32 table
  if (v <= 0) return [Math.SQRT2, 0];
  if (v >= 1) return [0, Math.SQRT2];
  return [Math.SQRT2 * Math.cos(v * Math.PI / 2), Math.SQRT2 * Math.sin(v * Math.PI / 2)];
}
class Pan {
  init(sr) { this.first = true; this.a = [1, 1]; this.b = [1, 1]; this.max = Math.SQRT2 * kCtrl / (kPanSlewSeconds * sr); this.on = false; }
  tick(v) {
    const g = panGains(v);
    if (this.first) { this.a = g; this.b = g.slice(); this.first = false; }
    else { this.a = this.b; this.b = [0, 1].map((i) => this.a[i] + clamp(g[i] - this.a[i], -this.max, this.max)); }
    this.on = !(this.a[0] === 1 && this.a[1] === 1 && this.b[0] === 1 && this.b[1] === 1);   // off: today's loop, untouched
  }
  run(L, R, n, ph) {
    if (!this.on) return;
    for (let j = 0; j < n; ++j) {
      const t = (ph + j + 1) / kCtrl;
      L[j] *= this.a[0] + (this.b[0] - this.a[0]) * t;
      R[j] *= this.a[1] + (this.b[1] - this.a[1]) * t;
    }
  }
}

module.exports = { kCtrl, bend, makeFall, fallAt, fadeStep, AmpEnvelope, ATTACK, DECAY, SUSTAIN, RELEASE, STEAL,
  LOW, BAND, HIGH, closed, resNow, resQ, toneHz, setLow, svfSet, isPlain, ToneCore, ToneFilter, panGains, Pan, clamp };
