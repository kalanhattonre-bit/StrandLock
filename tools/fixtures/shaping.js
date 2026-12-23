// tools/fixtures/shaping.js: Tests/fixtures/shaping/*.json (M8.6). The Shape settings are not in the prototype; their reference
// is tools/shaping/*-ref.js, written and checked before the C++ (docs/shaping/). Each part adds its own file here:
// shaping/filter.json (S1), then Drive's, the envelope's and Pan's.
//
// filter.json: 'settings' = the state-variable settings, the opening and the frequency at chosen Tone and Resonance values;
// 'render' = a script of ticks (type, Tone, Resonance, and sometimes a tick cut short) through ToneFilter on a plain saw. The
// saw is counted in whole numbers, so C++ makes the same one; the output is kept one sample in 13.
'use strict';
const path = require('path');
const C = require('./common.js');
const R = require(path.join(C.ROOT, 'tools', 'shaping', 'shape-ref.js'));

const EVERY = 13;
/** Sample i of the saw: 110 Hz, half scale, a little different on the right. */
const saw = (i, sr, right) => 0.5 * (2 * ((i * (right ? 165 : 110)) % sr) / sr - 1);

function settings() {
  const cases = [];
  for (const sr of [44100, 48000, 88200, 96000])
    for (const type of [R.LOW, R.BAND, R.HIGH])
      for (const v of [0, 0.1, 0.35, 0.5, 0.74, 0.76, 0.85, 0.9, 0.91, 0.95, 0.999, 1])
        for (const res of [0, 0.25, 1])
          cases.push([type, v, res, R.closed(type, v), R.toneHz(type, v), R.isPlain(type, v, res) ? 1 : 0].concat(R.svfSet([], type, sr, v, res)));
  return { kind: 'settings', rates: [44100, 48000, 88200, 96000], rows: cases };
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
  ];
}

module.exports = function () {
  return {
    'shaping/filter.json': {
      prototype: C.prototypeHashes(),
      tolerance: { settings: 'relative 1e-12', render: 'absolute 1e-9' },
      notes: ['made from tools/shaping/shape-ref.js, not from the prototype', 'settings rows: type, Tone, Resonance, closed, Hz, plain, g, k, m0, m1, m2; the four rates one after the other'],
      cases: [settings()].concat(renders()),
    },
  };
};
