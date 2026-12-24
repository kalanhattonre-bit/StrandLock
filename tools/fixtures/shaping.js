// tools/fixtures/shaping.js: Tests/fixtures/shaping/*.json (M8.6). The Shape settings are not in the prototype; their reference
// is tools/shaping/*-ref.js, written and checked before the C++ (docs/shaping/). Each part adds its own file here:
// shaping/filter.json (S1), then Drive's, the envelope's and Pan's.
//
// filter.json: 'settings' = the state-variable settings, the opening and the frequency at chosen Tone and Resonance values;
// 'render' = a script of ticks (type, Tone, Resonance, and sometimes a tick cut short) through ToneFilter on a plain saw. The
// saw is counted in whole numbers, so C++ makes the same one; the output is kept one sample in 13.
//
// envelope.json (S2): 'values' = the bend, the falls and their closed form, the fade steps, the first piece's attack and where a
// chase into a closing chain counts from; 'script' = calls on one AmpEnvelope in order, the level kept one sample in 13.
//
// pan.json (S4): 'values' = the gains of places and what a mod wheel gives; 'script' = a Pan told a place every tick, sometimes
// with a tick cut short, both gains kept one sample in 13.
'use strict';
const path = require('path');
const C = require('./common.js');
const R = require(path.join(C.ROOT, 'tools', 'shaping', 'shape-ref.js'));

const EVERY = 13;
/** Sample i of the saw: 110 Hz, half scale, a little different on the right. */
const saw = (i, sr, right) => 0.5 * (2 * ((i * (right ? 165 : 110)) % sr) / sr - 1);

function settings() {
  const cases = [], rates = [44100, 48000, 88200, 96000, 176400, 192000];
  for (const sr of rates)
    for (const type of [R.LOW, R.BAND, R.HIGH])
      for (const v of [0, 0.1, 0.35, 0.5, 0.74, 0.76, 0.85, 0.9, 0.91, 0.95, 0.999, 1])
        for (const res of [0, 0.25, 1])
          cases.push([type, v, res, R.closed(type, v), R.toneHz(type, v), R.isPlain(type, v, res) ? 1 : 0].concat(R.svfSet([], type, sr, v, res)));
  return { kind: 'settings', rates, rows: cases };
}

/** ticks: [type, v, res, cut]; cut > 0 = the tick is cut short after that many samples and the filter told so. */
function render(name, sr, ticks) {
  const F = new R.ToneFilter(); F.init(sr);
  const out = [];
  let i = 0;
  for (const [type, v, res, cut] of ticks) {
    F.tick(type, v, res);
    const n = cut > 0 ? cut : R.kCtrl, L = new Float64Array(n), S = new Float64Array(n);
    for (let j = 0; j < n; ++j) { L[j] = saw(i + j, sr, false); S[j] = saw(i + j, sr, true); }
    F.run(L, S, n, 0);
    if (cut > 0) F.cut(cut);
    for (let j = 0; j < n; ++j) if ((i + j) % EVERY === 0) out.push(L[j], S[j]);
    i += n;
  }
  return { kind: 'render', name, sr, every: EVERY, samples: i, ticks: ticks.map((t) => t.slice()), out };
}

function renders() {
  const N = 160, up = (k, a, b) => a + (b - a) * k / (N - 1), all = (f) => Array.from({ length: N }, (_, k) => f(k));
  const wave = (k, len) => 0.5 + 0.5 * Math.round(1000 * Math.sin(2 * Math.PI * k / len)) / 1000;
  return [
    render('Low-pass with no Resonance, Tone swept', 48000, all((k) => [0, up(k, 0.1, 1), 0, 0])),
    render('Low-pass, Resonance on and off (the two forms)', 48000, all((k) => [0, 0.45, k % 40 < 20 ? 0 : 0.6, 0])),
    render('Low-pass, Resonance 1, Tone jumping', 44100, all((k) => [0, k % 32 < 16 ? 0.25 : 0.75, 1, 0])),
    render('Band-pass, Tone up to fully open and back', 96000, all((k) => [1, Math.min(1, 1.15 * wave(k, 80)), 0.8, 0])),
    render('High-pass, Resonance 1, Tone up and down', 48000, all((k) => [2, wave(k, 50), 1, 0])),
    render('the type changed, twice inside one fade', 48000, all((k) => [k < 40 ? 0 : k < 50 ? 1 : k < 100 ? 2 : 0, wave(k, 90), 0.5, 0])),
    render('ticks cut short (retakePlace)', 48000, all((k) => [k < 80 ? 2 : 0, wave(k, 30), k < 130 ? 1 : 0, k % 9 === 4 ? 7 : k % 11 === 5 ? 31 : 0])),
    render('Low-pass, Resonance 1, Tone jumping, at 192 kHz', 192000, all((k) => [0, k % 32 < 16 ? 0.25 : 0.75, 1, 0])),
    render('High-pass, Resonance 1, Tone up and down, at 176.4 kHz', 176400, all((k) => [2, wave(k, 50), 1, 0])),
  ];
}

//====================================================================================================== the amp envelope (S2)

function envelopeValues() {
  const rates = [44100, 48000, 88200, 96000], bends = [], falls = [], steps = [], pieces = [], chases = [];
  for (const ms of [0.5, 1, 8, 40, 59.9, 60, 60.001, 60.1, 61, 65, 80, 100, 150, 200, 300, 400, 599.9, 600, 601, 1000, 2000, 10000, 20000]) {
    bends.push([ms, R.bend(ms)]);
    for (const sr of rates) {
      const f = R.makeFall(R.fadeStep(ms, sr, 0), ms), len = ms / 1000 * sr;
      falls.push([ms, sr, f.r, f.c].concat([0, 1, len * 0.1, len * 0.5, len * 0.95, len, len * 2].map((n) => R.fallAt(f, n))));
    }
  }
  for (const sr of rates)
    for (const ms of [0.5, 8, 60, 500, 2000])
      for (const piece of [0, 0.5, 47, 750, 1500, 1e6]) {
        const st = R.fadeStep(ms, sr, piece);
        steps.push([ms, sr, piece, st, R.effMs(ms, sr, st), R.attackSamples(st)]);
      }
  const db = 1 / 24000;   // 120 bpm at 48 kHz
  for (const [ms, l, a, r] of [[500, 1 / 8, 0, 1 / 32], [500, 1 / 128, 0, 1 / 512], [500, 1, 0, 0.03], [500, 1 / 8, 0, 0], [500, 1 / 8, 1 / 32, 1 / 32], [8, 1 / 8, 0, 1 / 32],
    [12, 1, 0, 1 / 4], [8.001, 1 / 8, 0, 1 / 32], [10000, 4, 0, 1], [10, 1 / 8, 0, 1 / 32]])
    pieces.push([ms, l, a, r, R.firstPieceAttack(ms, l, a, r, db, 48000)]);
  for (const na of [1, 24, 384, 95999, 96000, 96001, 144000, 480000])
    for (const pass of [90494.9, 96000])
      for (const mF of [0, 1, 2, 3, 7, 1000]) {
        const q = R.closingChase(mF, na, pass);
        chases.push([mF, na, pass, q.N, q.back, q.again ? 1 : 0]);
      }
  return { kind: 'values', bends, falls, steps, pieces, chases };
}

/** calls: ['init', attack, decay, piece], ['run', samples, sustain, its step], ['release', ms, piece, sustain], ['steal'],
    ['retake', attack, decay, sustain], ['chase', age], ['closing', age, len, sustain]. A run is cut into ticks of 32. */
function envelopeScript(name, sr, calls) {
  const v = new R.AmpEnvelope(), out = [], b = new Float64Array(R.kCtrl);
  let i = 0;
  for (const [what, a1, a2, a3] of calls) {
    if (what === 'init') v.init(sr, { attack: a1, decay: a2 }, a3);
    else if (what === 'release') v.release(a1, a2, a3);
    else if (what === 'steal') v.steal();
    else if (what === 'retake') v.retake({ attack: a1, decay: a2 }, a3);
    else if (what === 'chase') v.chase(a1, null);
    else if (what === 'closing') v.chase(a1, { len: a2, s: a3 });
    else for (let k = 0, s = a2; k < a1; k += R.kCtrl, s += a3 * R.kCtrl) {
      const n = Math.min(R.kCtrl, a1 - k);
      v.run(b, n, s, a3, 0);
      for (let j = 0; j < n; ++j) if ((i + j) % EVERY === 0) out.push(b[j]);
      i += n;
    }
  }
  return { kind: 'script', name, sr, every: EVERY, samples: i, done: v.done ? 1 : 0, calls, out };
}

function envelopeScripts() {
  return [
    envelopeScript('the defaults, held and let go', 48000, [['init', 8, 300, 0], ['run', 20000, 1, 0], ['release', 60, 0, 1], ['run', 3200, 1, 0]]),
    envelopeScript('Attack 100, Decay 200, Sustain 0.5, Release 300', 44100, [['init', 100, 200, 0], ['run', 22000, 0.5, 0], ['release', 300, 0, 0.5], ['run', 14000, 0.5, 0]]),
    envelopeScript('released in the attack', 48000, [['init', 200, 300, 0], ['run', 3000, 0.4, 0], ['release', 700, 0, 0.4], ['run', 34000, 0.4, 0]]),
    envelopeScript('released in the decay, then stolen', 96000, [['init', 1, 400, 0], ['run', 9000, 0.2, 0], ['release', 2000, 0, 0.2], ['run', 6000, 0.2, 0], ['steal'], ['run', 600, 0.2, 0]]),
    envelopeScript('a short piece', 48000, [['init', 500, 300, 1500], ['run', 6000, 1, 0], ['release', 2000, 1500, 1], ['run', 1600, 1, 0]]),
    envelopeScript('Sustain moving', 48000, [['init', 8, 300, 0], ['run', 9600, 1, 0], ['run', 960, 1, -0.8 / 960], ['run', 3200, 0.2, 0], ['run', 960, 0.2, 0.8 / 960], ['run', 640, 1, 0]]),
    envelopeScript('chased into the decay, let go in the fade', 48000, [['init', 50, 1000, 0], ['chase', 12345], ['run', 200, 0.3, 0], ['release', 500, 0, 0.3], ['run', 24100, 0.3, 0]]),
    envelopeScript('chased into a slow attack, let go in the fade', 88200, [['init', 500, 1000, 0], ['chase', 20000], ['run', 100, 0.3, 0], ['release', 100, 0, 0.3], ['run', 9000, 0.3, 0]]),
    envelopeScript('chased into an attack of 10 ms', 48000, [['init', 10, 300, 0], ['chase', 100], ['run', 9000, 0.5, 0]]),
    envelopeScript('closing steps, one on an unfinished attack', 48000, [['init', 100, 200, 0], ['run', 9600, 0.3, 0], ['retake', 100, 200, 0.3], ['run', 1600, 0.3, 0], ['retake', 20, 50, 0.3],
      ['run', 8000, 0.3, 0], ['retake', 20, 50, 0.3], ['run', 7000, 0.3, 0]]),
    envelopeScript('chased into a closing chain', 48000, [['init', 100, 500, 0], ['closing', 2400, 96000, 0.3], ['run', 20000, 0.3, 0], ['retake', 100, 500, 0.3], ['run', 6000, 0.3, 0]]),
    envelopeScript('chased to the very sample of a closing step', 48000, [['init', 100, 500, 0], ['chase', 12000], ['retake', 100, 500, 0.3], ['run', 9600, 0.3, 0]]),
  ];
}

//====================================================================================================== Pan (S4)

function panValues() {
  const gains = [], wheel = [];
  for (const v of [-0.5, 0, 1e-9, 0.1, 0.25, 0.35, 0.499, 0.4999985, 0.4999995, 0.5, 0.5000005, 0.5000015, 0.501, 0.65, 0.75, 0.9, 1 - 1e-9, 1, 1.5]) gains.push([v].concat(R.panGains(v)));
  for (let cc = 0; cc < 128; ++cc) wheel.push(R.wheelPan(cc / 127));
  return { kind: 'values', gains, wheel };
}

/** ticks: [place, cut]; cut > 0 = the tick is cut short after that many samples and the stage told so. */
function panScript(name, sr, ticks) {
  const P = new R.Pan(); P.init(sr);
  const out = [], on = [];
  let i = 0;
  for (const [v, cut] of ticks) {
    P.tick(v);
    on.push(P.on ? 1 : 0);
    const n = cut > 0 ? cut : R.kCtrl, L = new Float64Array(n).fill(1), S = new Float64Array(n).fill(1);
    P.run(L, S, n, 0);
    if (cut > 0) P.cut(cut);
    for (let j = 0; j < n; ++j) if ((i + j) % EVERY === 0) out.push(L[j], S[j]);
    i += n;
  }
  return { kind: 'script', name, sr, every: EVERY, samples: i, ticks: ticks.map((t) => t.slice()), on, out };
}

function panScripts() {
  const all = (N, f) => Array.from({ length: N }, (_, k) => f(k));
  const wave = (k, len) => 0.5 + 0.5 * Math.round(1000 * Math.sin(2 * Math.PI * k / len)) / 1000;
  return [
    panScript('from side to side and to the centre', 48000, all(100, (k) => [k < 20 ? 0 : k < 45 ? 1 : k < 70 ? 0.5 : 0.2, 0])),
    panScript('a slow wave', 44100, all(120, (k) => [wave(k, 60), 0])),
    panScript('a wave too fast to follow', 96000, all(120, (k) => [wave(k, 14), 0])),
    panScript('ticks cut short (retakePlace)', 48000, all(120, (k) => [k % 10 < 5 ? 0 : 1, k % 7 === 3 ? 7 : k % 11 === 5 ? 31 : 0])),
  ];
}

module.exports = function () {
  return {
    'shaping/filter.json': {
      prototype: C.prototypeHashes(),
      tolerance: { settings: 'relative 1e-12', render: 'absolute 1e-9' },
      notes: ['made from tools/shaping/shape-ref.js, not from the prototype', 'settings rows: type, Tone, Resonance, closed, Hz, plain, g, k, m0, m1, m2; the six rates one after the other'],
      cases: [settings()].concat(renders()),
    },
    'shaping/envelope.json': {
      prototype: C.prototypeHashes(),
      tolerance: { values: 'relative 1e-12, or 1e-15 for the falls\' r and c', script: 'absolute 1e-9' },
      notes: ['made from tools/shaping/shape-ref.js, not from the prototype', 'values: bends = ms, bend; falls = ms, rate, r, c, then the closed form at 0, 1, 10 %, 50 %, 95 %, 100 % and 200 % of the length',
        'steps = ms, rate, piece in samples, step, the length the bend is taken from, attack samples; pieces = Attack ms, l, attackMax, releaseMax, the ms that plays (120 bpm, 48 kHz); chases = pass, attack samples, samples a pass, N, back, again'],
      cases: [envelopeValues()].concat(envelopeScripts()),
    },
    'shaping/pan.json': {
      prototype: C.prototypeHashes(),
      tolerance: { values: 'absolute 1e-12, exact at the centre and the sides', script: 'absolute 1e-12' },
      notes: ['made from tools/shaping/shape-ref.js, not from the prototype', 'values: gains = place, left, right; wheel = what CC 0 to 127 gives (w = cc / 127)', 'script: on = whether the stage runs in that tick'],
      cases: [panValues()].concat(panScripts()),
    },
  };
};
