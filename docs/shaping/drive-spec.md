# M8.6 Drive stage: the builder's spec

Reference: `drive-ref.js` (port it line by line). Proof: `node drive-check.js` (59 checks, all pass, about 9 minutes; `node drive-check.js alias gain` runs single parts).
All arithmetic is double, with only + - * /, sqrt, floor, min/max and compares. No std::tanh, exp, log, sin or pow anywhere, so Windows and Linux give the same bits (the repo already builds with /fp:precise and -ffp-contract=off).

## 1. Where it sits, and who calls what
heads (bufL, bufR) -> **Drive** -> hollow -> formant -> Tone -> gain x envelope -> pan. One `DriveStage` per voice.

| In the voice | call |
|---|---|
| `Voice::initClip`, `initLive`, `chaseFinishState` | `drive.reset()` |
| `Voice::tick`, last, only when not `ff` | `drive.beginTick (T)` (JS `process` calls it itself when `ph === 0`; C++ must not call it twice) |
| `Voice::renderRun`, after the heads loop, before `hL.run` | `if (drive.on()) drive.process (bL, bR, run, ph)`; `ph` = samples of the tick already done |
| `Voice::retakePlace`, inside its `if (ph > 0)`, before `ph = 0` | `drive.retake (ph)` |

T: `db` = Drive knob + 24 x the lane, one value per tick, read where the tick reads every lane (at its start; the stage reaches it at the tick's end, as the gains do); armed; character 0..4 (Soft, Tape, Harmonic, Hard, Fold); harmonics; mix; autoGain; quality (0 Off, 1 2x, 2 4x); ref = `levelRef (tables, reg.rs, reg.L)`.
**armed** = some note of the whole slide chain has a Drive lane above 0 anywhere (OR over the chain, once, at compile time in the Snapshot); for a live voice the same of the template. A mod wheel on Drive does not arm: the stage comes and goes by the rules below.
driveAmount, driveHarm and driveMix are `ramp20ms` in InstSmoother; section 3's limits work on top of that.

## 2. On and off
| when | what happens |
|---|---|
| off | the stage is not called; the output is bit for bit the input |
| a note's first tick (after `reset`) | db > 0 or armed: on, with every value at its target, no crossfade. Else off |
| off, later db > 0 or armed | on: core 0 begins, d starts at 0, everything else at its target; 4 ms from the plain sound |
| on, not armed, d and db both 0 | `idle` counts these ticks (any other tick sets it to 0). Above `idleTicks` (20 ms): 4 ms back to the plain sound, then off |
| on, armed | never off. At total 0 it is a flat all-pass: 0 dB, 2.6 to 3.8 samples late, but peaks up to 1.8 dB higher (section 9) |
| Character or Quality changes | the other core begins, and fades in over 4 ms while the old one runs on |
| hand-over in a slide chain | nothing. Same voice, same state; the new note's lane is just a new target |
| a chase ends | `reset`: the next tick is a first tick, and starts at once at the lane's value |
| the voice takes its place again in a tick (closing chain) | `retake (ph)`: every end value (c1 of the running cores, and t) becomes start + (end - start) x ph / 32. States, idle and crossfade go on. Then `tick` begins the next one from there |

- One crossfade at a time. `beginTick` closes a finished one first, then looks at idle, then at Character and Quality. What is newer waits.
- While the stage goes out d is held at 0. A drive that comes back in those 4 ms starts anew when they are over.
- A crossfade is counted in samples (`fadeLeft`), so a cut tick does not make it jump. Weight of the new sound at sample j of a run: w = (fadeLen - fadeLeft + j + 1) / fadeLen; from w >= 1 take the new sound itself, not the sum. When going out ends inside a tick, leave the rest of it untouched.
- fadeLen = 32 x max (1, floor (0.004 sr / 32 + 0.5)); idleTicks = max (1, floor (0.020 sr / 32 + 0.5)).

## 3. What is tracked (each tick: old c1 becomes c0, then the values move, then c1 = coefs)
| value (t) | how it moves |
|---|---|
| d (total dB, 0..60) | to db, at most stepDb = 3000 x 32 / sr (2 dB per tick at 48 kHz) |
| ref (held to 0.001 .. 1e6) | to the target, by at most the factor stepRef = dbGain (stepDb) |
| mix, harm, auto (0 or 1) | at most stepUnit = 32 / (sr x 0.010): the whole range in 10 ms |

NaN gives the default (d 0, ref the floor, mix 1, harm 0.5). `t0` keeps t from the tick's start, for `retake` only. Inside the tick every number is c0 + ((c1 - c0) x k) x i, k = 1 / (32 os), i = (ph + j) os + s + 1 (s = 0..os-1; computed from i, never added up).
C++ may skip `coefs` and set c1 = c0 only when nothing moved in this tick and no `retake` came since the last `coefs`.

## 4. Oversampling
Two-branch all-pass half-bands (elliptic). Section: y = c (x - y1) + x1. Coefficients 0, 2, 4.. form branch A, 1, 3, 5.. branch B.
- up (one in, two out): first = A(x), second = B(x). down (two in, one out): 0.5 x (A(second) + B(first)). Up then down is exactly all-pass, so flat.
- outer, 1x <-> 2x, 8 coefficients, -81.7 dB from 0.26 of the 2x rate, ripple 3e-8 dB to 0.24:
  0.057517185398527154, 0.2059330315051795, 0.39220443470006872, 0.56933878325241982, 0.71391142835471399, 0.82295835650361249, 0.90427015367452268, 0.96945815393599766
- inner, 2x <-> 4x, 3 coefficients, -89.5 dB from 0.375, ripple 5e-9 dB to 0.125:
  0.070224059253204046, 0.28508628044441719, 0.68454135892358636
- 4x: up outer (e0, e1); up inner e0, shape both, down inner; the same for e1; down outer. Quality Off runs the plain curve at 1x: no filter, no delay.

## 5. Per tick: gi, cx, cw, ce, co (function `coefs`)
s = min (1, d / 12), m = s s (3 - 2 s), **p = m x mix**. a = auto. The driven part comes in over the first 12 dB: over 3 dB a struck note lost 4 to 8 dB of its attack at 2 dB of drive already.

| | Soft | Tape | Hard | Fold |
|---|---|---|---|---|
| K | 0.31 | 0.31 | 0.38 | 0.62 |
| dB into the curve, cdb | 0.8 d | 0.8 d | 0.8 d | 0.35 d up to 24 dB, then 0.35 x 24 + (d - 24) x 0.07 |

- gi = K x dbGain (cdb) / ref. q, rho: the tables at x = d x (1 / 3), entry i = floor (x) (19 at 60 dB), straight line to i + 1.
- g = 1/K + a (1/q - 1/K); N = 1 + a (1 / sqrt ((1-p)(1-p) + p p + 2 p (1-p) rho) - 1), which keeps the level at any Mix.
- cx = N (1 - p), cw = N p g ref, ce = co = 0.
- Harmonic: A = 0.125 x pow2 (d x 0.1), we = sqrt (1 - harm), wo = sqrt (harm), r = ref x 1.5957691216057308 (sqrt (8/pi): a sine then peaks at 1), H2 = 2.5464790894703255 (8/pi), gi = 1 / r.
  Q = sqrt (1 + H2 (2 A wo CO + A A (we we VE + wo wo VO))), rho = (1 + H2 A wo CO) / Q, VE 0.6483, VO 0.84775, CO 0.20086.
  gOff = 1 / (1 + 0.25 A), g = gOff + a (1/Q - gOff), N as above, cx = N ((1-p) + p g), ce = N p g A we r, co = N p g A wo r, cw = 0.
- pow2 (x): i = floor (x + 0.5), f = x - i, a series of 12 terms by Horner, then std::ldexp (s, i). dbGain (x) = pow2 (x x 0.16609640474436813). Series, from f^0:
  1, 0.69314718055994529, 0.24022650695910072, 0.055504108664821580, 0.0096181291076284770, 0.0013333558146428443, 0.00015403530393381608, 1.5252733804059841e-5, 1.3215486790144307e-6, 1.0178086009239699e-7, 7.0549116208011220e-9, 4.4455382718708110e-10

Tables, 0 to 60 dB in steps of 3 dB. The four digits are the constants themselves, not roundings of something longer:
```
Soft q 0.2867 0.3556 0.4314 0.5106 0.5892 0.6635 0.7310 0.7900 0.8400 0.8815 0.9151 0.9420 0.9633 0.9799 0.9928 1.0028 1.0105 1.0163 1.0208 1.0242 1.0269
Soft rho 0.9968 0.9934 0.9874 0.9783 0.9661 0.9510 0.9340 0.9163 0.8988 0.8823 0.8674 0.8544 0.8432 0.8339 0.8263 0.8202 0.8152 0.8113 0.8083 0.8059 0.8040
Tape q 0.2826 0.3447 0.4096 0.4736 0.5334 0.5866 0.6318 0.6690 0.6986 0.7217 0.7395 0.7533 0.7638 0.7692 0.7728 0.7753 0.7770 0.7781 0.7788 0.7793 0.7796
Tape rho 0.9911 0.9870 0.9814 0.9743 0.9659 0.9568 0.9477 0.9389 0.9311 0.9244 0.9188 0.9144 0.9109 0.9084 0.9065 0.9051 0.9042 0.9035 0.9030 0.9027 0.9025
Hard q 0.3903 0.4973 0.6053 0.7017 0.7808 0.8429 0.8903 0.9262 0.9531 0.9733 0.9885 0.9999 1.0085 1.0150 1.0199 1.0236 1.0264 1.0285 1.0301 1.0313 1.0323
Hard rho 0.9993 0.9948 0.9825 0.9624 0.9378 0.9129 0.8902 0.8707 0.8547 0.8418 0.8317 0.8238 0.8177 0.8130 0.8094 0.8066 0.8045 0.8029 0.8017 0.8008 0.8001
Fold q 0.5411 0.5837 0.6235 0.6586 0.6873 0.7086 0.7222 0.7289 0.7303 0.7301 0.7298 0.7293 0.7288 0.7282 0.7274 0.7266 0.7257 0.7248 0.7237 0.7226 0.7214
Fold rho 0.9869 0.9796 0.9679 0.9495 0.9211 0.8781 0.8155 0.7290 0.6176 0.5926 0.5670 0.5406 0.5138 0.4865 0.4589 0.4311 0.4033 0.3756 0.3482 0.3212 0.2948
```

## 6. Per oversampled sample (function `shape`); x is the input
| Character | curve | in words |
|---|---|---|
| Soft | v / sqrt (1 + v v); mean over a step = (v + v1) / (s + s1), s = sqrt (1 + v v) | round, warm push; stays soft even at 36 dB |
| Tape | emphasis +6 dB above 3 to 6 kHz -> Soft's curve = w -> w + 0.25 (w w - its mean) -> emphasis undone | like Soft with a little even warmth; the highs give way first |
| Harmonic | b = c - 0.14814814814814814 c c c, c = x gi held to +-1.5; even = b2 (6 - 4 b2), odd = b (5.5 + b2 (-14 + 8 b2)), b2 = b b | adds chosen overtones; nothing clips |
| Hard | clip at +-1; mean over a step = `hardMean` | buzzy, square, loud edge |
| Fold | sin (x gi) = `sinT` | glassy, metallic, FM-like; sweep Drive to hear it move |

- Order for Soft, Tape, Hard at 2x and 4x: dry xd = 0.5625 (x1 + x2) - 0.0625 (x + x3); the curve's input is x1; shift x3 = x2, x2 = x1, x1 = x; Tape's emphasis; v = input x gi; the mean from v1 to v; v1 = v, s1 = s. Dry and curve are both centred 1.5 oversampled samples late, so Mix does not comb.
- Harmonic and Fold use x directly for both. Quality Off uses the plain curves and xd = x.
- `hardMean` divides by a - b, but every term is exact when they are close; only a == b needs the plain clip. No threshold anywhere.
- `slow += slowC (w - slow)`, slowC = 2 pi 10 / fs, fs = sr os; the output uses w - slow (Harmonic: the odd part). It takes out the DC of lopsided sounds. At 10 Hz the push at a note's start is gone twice as fast as at 5 Hz and a 41 Hz bass loses 0.2 dB more; 20 Hz would cost it 0.9.
- even part's mean (Tape's w w, Harmonic's even), in this order: `mean += c (e - mean); c = c (1 - c); if (c < dcMin) c = dcMin;`, dcMin = 2 pi 20 / fs, c = 0.5 at first.
- Tape's emphasis: w1 = pi 3000 / fs, w2 = pi 6000 / fs, G = w2 / (w1 (1 + w2)), eb0 = G (1 + w1), eb1 = G (w1 - 1), ea1 = (w2 - 1) / (1 + w2), eb0i = 1 / eb0. In: y = eb0 in + eb1 px - ea1 py. Undone: y = (w + ea1 qx - eb1 qy) eb0i.
- output y = xd cx + (w - slow) cw, or for Harmonic x cx + (even - mean) ce + (odd - slow) co.

## 7. Starts and broken input
- `prime`: a path's first sample x fills its state as if x had been held for ever, with c0's numbers: every all-pass state = x going up, = the output y going down; x1..x3, px, py = x; v1, s1; qx, qy = w; mean = the even part. `slow` starts at 0, c at 0.5. Without it a note that starts at a wave's peak steps 6.7 x too far.
- Guard, after each run and channel: a state sum not within +-1e12, or an output not within +-1e9, zeroes the bad samples, resets that path (it primes itself again) and counts one in `filterResets`.

## 8. The level reference
**ref = sum x x / (1.2533141373155003 x sum |x|)** over the Region (the constant is sqrt (pi / 2)). On noise it is the RMS; a sine reads 1.0 dB and a square 2.0 dB lower. Silence adds to neither sum, so a hit reads the same with 0.3 s or with 2 s of Region round it.
- `levelTables (L, R)`: two running sums from frame 0, s += 0.5 (l l + r r) and a += 0.5 (|l| + |r|), l and r as the engine reads them (`SampleData::at`), a value not within +-1e6 counted as 0. Entry 0 is 0; entry k holds the sums after frame min (256 k, n) - 1; ceil (n / 256) + 1 entries of doubles each. Mono: R = L.
- Built once beside the decode, never on the audio thread, in all four makers of SampleData. 16 bytes per 256 frames: 1.6 % of a 16-bit stereo sound, 0.8 % of a float one.
- `levelRef (tab, rs, L)`, each tick: hold rs and rs + L to 0..n; i = min (floor (x / 256), last - 1); value = straight line between entries i and i + 1 at (x - 256 i) / (min (256 i + 256, n) - 256 i). Same fraction for both tables. Then e and a are end minus start.
- Silent Region: a <= 1e-4 gives 0, and the stage puts its floor in: **0.001** (-60 dBFS). So silence at 60 dB stays silence, and Hard stays near -43 dBFS peak if sound comes.
- One figure for both channels, so the stereo image stays. A Region that moves is followed by the slew of section 3.
- Heads add up as 1 / sqrt (heads), so one voice's level is right for any number of heads that are not in step.

## 9. Figures (Node, this reference)
| row | figure | criterion |
|---|---|---|
| Auto Gain, pink -30, -18, -6 dBFS, drive 0 1 3 12 24 36 60, 4x | worst 1.24 dB | 1.5 |
| Auto Gain, pink, 44.1 / 48 / 96 kHz, every Quality, Mix 50 and 100 % | 1.49 dB (96 kHz, 4x, Tape 36; use the check's own noise, seed and all: 0.1 dB of it is energy under 20 Hz) | 1.5 |
| one hit in 2 s, and a drum loop: RMS at 3 to 36 dB / at 60 dB | -1.5 (Fold 12) / +3.4 (Tape 60) | 2 / 3.5 |
| the same: the loudest peak comes down by | 7.0 dB (Tape 24) | 8 |
| a pluck: RMS at 3 to 36 / at 60 | +2.5 / +5.0 (Tape) | 3 / 5.5 |
| starter sounds but Square: 3 to 36 / 60 | +3.6 / +3.9 (Noise on Tape) | 4 / 4.5 |
| Square: 3 to 36 / 60 | -1.7 (Hard) / -5.4 (Fold) | 3.5 / 6.5 |
| Auto Gain off | at most +11.2 dB RMS, peak 20.7 dB over the reference | 14 |
| 5 kHz, Hard 24 dB, 4x, reference at the tone's level: 44.1 / 48 / 96 kHz | -66.4 / -67.8 / -80.6 dB | -60, 3 to spare |
| same: 2x; Off | -55.0 / -51.6 / -55.2; -13.7 / -13.9 / -26.2 | printed |
| same at 36 dB, 4x | -52 / -58 / -66 | printed |
| 1987 Hz saw, Hard 24 dB, 48 kHz: 4x / 2x / Off; 36 dB 4x | -68.6 / -45.0 / -18.6; -56 | printed |
| 1987 Hz saw, 24 dB, 48 kHz, 4x / 2x | Soft -74 / -50, Tape -62 / -48, Harmonic -93 / -39, Fold -92 / -55 | printed |
| Harmonic, 200 Hz, 6 to 60 dB | even or odd over the other by 115 dB or more | 20 |
| flatness just above 0, to 16 kHz: 2x at 44.1 / 48; 4x | 0.31 / 0.23; 0.02 dB | 0.5 |
| changes of every setting, on, off (3,258 cases); note starts | 1.15 x; 1.35 x the largest step around | 1.5 |
| tick cut anywhere while drive, Mix and reference move | no step in gi (without the rule 1.6 dB) | 1e-9 dB |
| knob back to 0 on a note that is not armed | bit for bit the plain sound from 26.0 ms on | 27 ms |
| peaks at total 0, stage on: saw 2x / 4x; drum loop; pink | +1.7 / +1.8; +1.3 / +1.2; -0.5 / +0.3 dB (RMS within 0.05) | 2.5 |
| DC after 0.5 s, all five, also a 15 % pulse | -70 dB of the RMS | -50 |
| a struck note's first peak (piano-like note, pluck, hit), all five: at 3 dB; at 6 dB; Fold at 6 dB | 1.6; 3.4; 6.9 dB down | 2; 4; 8 |
| the push of a lopsided wave at 24 dB, mean over about 70 ms from 20 ms after the start: 15 % pulse; the same on Fold; a voice-like wave | -24; -14; -28 dB of the RMS | -18; -12; -26 |
| white noise, then brown noise, RMS at 6 12 24 36 dB | Tape -1.4 -3.3 -4.0 -4.4, -1.3 -1.3 -0.4 +0.1; Soft -0.6 -1.2 -1.5 -1.9, -1.5 -2.2 -2.0 -1.8 | printed |

**How a hit's snap is measured.** The loudest single sample of a noisy hit is no steady measure: read the same sound a quarter to three quarters of a sample off and the stage alone takes 7.0 to 7.6 dB from the hit and 6.6 to 8.0 dB from the loop. Over the loudest millisecond (the RMS of 48 samples at 48 kHz) the hit loses 6.7 to 7.0 dB at every shift. In a voice the Tone filter comes after Drive, and at Tone 1 it is still M8.5's low-pass at 18.9 kHz. That alone moves the single sample's figure from 7.0 to 9.1 dB (Tape 36). So the engine's test measures the snap over the millisecond, with the same limit of 8 dB, and only prints the single sample.

**The low end of the knob.** The driven part comes in over 12 dB, so a struck note keeps its attack: a piano-like note's first peak on Soft is 0.1, 0.7, 2.8, 6.2 and 8.9 dB down at 1, 3, 6, 9 and 12 dB (Harmonic 1.9 at 12).
**What a musician hears at the worst.** A hit in a long Region, Tape or Hard: up to 36 dB it is as loud as before within 1.5 dB, with less snap (its first peak 5 to 7 dB lower) and more body. With knob and lane both full it is about 3 dB louder, because its tail is held up and rings on: squashed and long, not quiet. (With the Region's RMS as the reference it lost 13.6 dB.) A plain square on Fold gets quieter as it folds, 5 dB at the very top: a square has one level, and folding brings that level down. Fold stops short of the point where it would vanish.
**Limiter** (one note hard left, Volume lane at its default): peaks before it with the stage on at total 0 are 0.43 to 0.99, plain 0.41 to 0.94. Only Saw and Vowel reach it: Saw is cut by 0.9 dB (plain 0.4), Vowel by 0.4. At 24 dB of drive with Auto Gain the peaks are lower (0.24 to 0.70). With Resonance 1 in every type, Tone sweeping: 2.75 before, 0.900 after. The 0.98 guard holds.
Quiet tails: a pluck's tail 59 dB under the reference comes up by 10.5 dB (Soft 24), 18.9 (Soft 36), 20.3 (Hard 36), 39.3 (Hard 60).

Harmonics 2 to 9 of a 110 Hz sine, dB against the 1st (a dash is below -100):
| | 12 dB | 24 dB |
|---|---|---|
| Soft | - -18 - -31 - -44 - -56 | - -12 - -19 - -24 - -30 |
| Tape | -21 -18 -32 -31 -43 -44 -54 -56 | -25 -12 -29 -19 -32 -25 -36 -30 |
| Harmonic 50 % | -14 -14 -23 -23 -40 -39 -64 -61 | -7 -8 -17 -17 -34 -33 -58 -55 |
| Hard | - -14 - -32 - -32 - -35 | - -10 - -15 - -19 - -23 |
| Fold | - -18 - -47 - -83 - - | - -6 - -26 - -53 - -86 |

Known limits: a harmonic less than 1 kHz above Nyquist folds to less than 1 kHz below it (4.5 kHz at 44.1 kHz: -46 dB), so do not test there. Soft, Tape and Hard lose 1.2 dB at 16 kHz at 2x in the driven part (0.3 at 4x). Tape's and Harmonic's average takes up to 100 ms to die away after a note stops dead, and their first wave carries a push of -18 to -24 dB of the RMS (8 ms attack). A lopsided wave gets a push in every Character while the slow average finds it: over the first 70 ms at 24 dB a voice-like wave -17 (Fold) to -25 dB of the RMS, a 15 % pulse -6 (Fold) to -17; under -28 from 50 ms on. Tape drives bright sounds harder (the emphasis comes before the curve, and the level reference does not see it): with Auto Gain white noise is 4 dB quieter at 24 dB, bass, kick and piano 1 to 1.5 dB louder; no table can follow the voice's pitch. A change of Quality, and the stage coming in or going out, dips the highs for about 1 ms (at most 16 dB at 6 kHz, Off to 4x), because the two sounds are 2.6 to 3.8 samples apart; accepted, Quality is a set-up choice.

## 10. State, cost, SSE2
Per path (one channel of one core): all-pass 2 x (8 + 3) x 2 = 44 doubles, x1 x2 x3, v1 s1, px py qx qy, mean, c, slow, and fresh. Per core: ch, os, its constants, c0, c1. Per voice: 2 cores, t, t0, first, on, cur, kind, fadeLeft, idle: about 2 KB. Work buffers: 4 x 32 doubles, shared by all voices. No allocation.
**One `__m128d` per state double: low lane = left, high lane = right** (`_mm_set_pd (right, left)`). Both channels run every step together, in the scalar order, so each lane has the scalar bits. Keep the scalar path; test one against the other. gi, cx, cw, ce, co go into both lanes.
- Clip of u: `_mm_min_pd (one, _mm_max_pd (minusOne, u))`, the constant first, so NaN passes through as in the scalar code. `hardMean`'s parts above 1 and below -1: `_mm_max_pd (a, one)`, `_mm_min_pd (a, minusOne)`, the variable first. Harmonic's +-1.5 and sinT's +-1e6 the same way. c's floor: `_mm_max_pd (dcMin, c)`.
- `hardMean` with a == b: divide by 1 there and pick the plain clip with a compare mask, per lane.
- `sinT`: hold u to +-1e6, q = u x 0.15915494309189535, r = q - floor (q + 0.5); r > 0.25: 0.5 - r; r < -0.25: -0.5 - r; v = r x 6.2831853071795862; v (1 + v2 (-0.16666666666666666 + v2 (0.0083333333333333332 + v2 (-0.00019841269841269841 + v2 (2.7557319223985893e-6 + v2 x -2.5052108385441720e-8))))). floor by `_mm_cvttpd_epi32`, minus 1 where the result is above its input.
- `prime` and the guard work per lane: one broken channel resets its lane only (fresh is per lane).

Cost per sample and channel: about 30 operations at Off, 110 at 2x, 210 at 4x (Tape 250), plus 1 division (Hard) or 1 square root and 1 division (Soft, Tape) per oversampled sample. Estimate, not a measurement: 150 to 250 cycles per stereo sample at 4x with SSE2, so 16 voices at 96 kHz take 8 to 13 % of a 3 GHz core. Measure it on Windows first. A crossfade runs two cores for 4 ms.

## 11. Figures the C++ must print
Prefix each with `drive:`. **Bits** = equal to the last digit (doubles printed with 17 digits); the same on Windows and Linux.
1. Golden renders. 4,800 samples at 48 kHz: h = 1 (uint32); each call h = h x 1664525 + 1013904223, value h / 4294967296 - 0.5; left[i] = value, then right[i] = 0.5 x the next value. ref = levelRef of the two (whole length; doubles, so make levelTables a template over the sample type) = **0.22138604041367296**. Auto Gain on, not armed, harmonics 0.3; tick t: db 12 for t < 40, 30 for t < 80, 0 for t < 120, then 6; mix 1 for t < 60, then 0.7. Bits:

| | left[1000] | right[4799] | sum of squares, left[i]^2 + right[i]^2 added in order of i |
|---|---|---|---|
| Soft Off | -0.04951649012297297 | -0.22847365417822146 | 479.9408804321437 |
| Soft 2x | -0.0899598457769009 | 0.09094202439827458 | 406.9971486678185 |
| Soft 4x | 0.09101455587957576 | 0.21678449271788675 | 433.5057967160964 |
| Tape Off | -0.03613213447589502 | -0.18913538719946793 | 359.9843805770889 |
| Tape 2x | -0.04549634356375878 | 0.09040368412097251 | 315.2972863491387 |
| Tape 4x | 0.1026523791274917 | 0.21077355897186678 | 331.7484614572616 |
| Harmonic Off | -0.16261879999257772 | -0.21202249739973908 | 481.3369936275577 |
| Harmonic 2x | -0.34973694792116405 | 0.05764308986111721 | 458.1934419630487 |
| Harmonic 4x | 0.038834544522833005 | 0.12814353342169896 | 456.70945272122316 |
| Hard Off | -0.04707089346222317 | -0.22803341891663897 | 479.0596479231717 |
| Hard 2x | -0.09112741132946733 | 0.08624746494660895 | 402.79937069680346 |
| Hard 4x | 0.05827462280826976 | 0.21199812190707823 | 426.0978217226499 |
| Fold Off | -0.04619013375633666 | -0.23255460624539379 | 475.2605720047003 |
| Fold 2x | -0.2009582821972143 | 0.06028612426324738 | 406.6714919035532 |
| Fold 4x | -0.06030236430604447 | 0.12864152438808318 | 405.23822414210713 |

2. `coefs` at ref 0.1, mix 0.7, harm 0.3, auto 1. Bits:

| d | gi | cx | cw |
|---|---|---|---|
| 3 Soft | 4.086595889524861 | 0.8911981533522484 | 0.030777667956632417 |
| 3 Tape | 4.086595889524861 | 0.8917549965016496 | 0.03177074891215625 |
| 3 Harmonic | 6.2665706865775 | 0.9953367649604384 | ce 0.0021188282943982615, co 0.0013870987205277443 |
| 3 Hard | 5.009375606514346 | 0.8910764829037543 | 0.022004915598005655 |
| 3 Fold | 6.996674812672122 | 0.8924001494022715 | 0.01877556977964498 |
| 60 Soft | 778.6847937679698 | 0.3131667327371218 | 0.07115808514817583 |
| 60 Tape | 778.6847937679698 | 0.30633782876995175 | 0.09168654016545502 |
| 60 Harmonic | 6.2665706865775 | 0.4334844194182709 | ce 0.08105555688256003, co 0.05306331784444716 |
| 60 Hard | 954.5168439736404 | 0.3134465987259909 | 0.07084911334179135 |
| 60 Fold | 21.79674731275448 | 0.3575952052125451 | 0.11566243584178058 |

3. The test sounds: 48 kHz, 96,000 samples, noise nz[i] = 2 h / 4294967296 - 1 from the same generator with h = 5 (one step before each value). hit (t, i) = 0.9 e^(-t / 0.03) (0.6 sin (2 pi 90 t) + 0.4 nz[i]). One hit: t = i / 48000. Loop: t = (i mod 12000) / 48000. Pluck: 0.8 e^(-t / 0.15) (2 / pi) x the sum of sin (2 pi 196 k t) / k over 196 k < 16000. RMS change in dB, Auto Gain on, 2x, at 3 / 12 / 24 / 36 / 60 dB, each within 0.1:

| | Soft | Tape | Harmonic | Hard | Fold |
|---|---|---|---|---|---|
| one hit in 2 s | -0.21 -1.08 -0.56 0.46 2.53 | -0.25 -1.21 -0.31 0.91 3.22 | 0.00 -0.08 -0.28 -0.56 -0.82 | -0.22 -1.22 -0.20 1.06 3.07 | -0.23 -1.49 -0.99 -0.81 -0.50 |
| drum loop | -0.21 -1.10 -0.55 0.50 2.59 | -0.22 -1.08 -0.18 1.07 3.36 | 0.02 0.11 0.06 -0.13 -0.42 | -0.23 -1.26 -0.16 1.11 3.13 | -0.24 -1.52 -0.99 -0.82 -0.49 |
| pluck | -0.12 -0.92 -0.44 0.60 2.74 | -0.10 -0.18 1.04 2.50 5.02 | -0.02 -0.28 -0.57 -0.83 -0.93 | -0.13 -1.11 -0.06 1.23 3.30 | -0.19 -1.42 -0.82 -0.61 -0.17 |

4. Level reference of the three: -14.2, -13.9, -13.5 dBFS, within 0.05 dB.
5. Every row of section 9 that has a criterion: the figure, and the criterion as the gate. Aliasing within 1 dB of the figures here, Harmonic within its gate, the rest within 0.2 dB.
6. Bits: total 0 and not armed (never called); any split of a tick into runs, with every setting changing on the way; SSE2 against scalar.
7. Chase with Drive on: compare from 0.3 s after Play, not from the first sample (-32 dB after 5 ms, -193 dB after 0.3 s). ns per stereo sample for every Character and Quality: printed.
