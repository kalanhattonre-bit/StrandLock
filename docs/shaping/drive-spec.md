# M8.6 Drive stage: the builder's spec

Reference: `drive-ref.js` (port it line by line). Proof: `node drive-check.js` (40 checks, all pass; about 3 minutes; `node drive-check.js alias gain` runs single parts).
All arithmetic is double, with only + - * /, sqrt, floor, min/max and compares. No std::tanh, exp, log, sin or pow anywhere, so Windows and Linux give the same bits (the repo already builds with /fp:precise and -ffp-contract=off).

## 1. Where it sits
heads (bufL, bufR) -> **Drive** -> hollow -> formant -> Tone -> gain x envelope. One `DriveStage` per voice.
In `Voice::renderRun`, after the heads loop and before `hL.run`: `if (drive.on()) drive.process (bL, bR, run, ph);`. In `Voice::tick`, last (only when not `ff`): `drive.beginTick (...)`.
JS `process` calls `beginTick` when `tick.ph === 0`; in C++ call it from `tick`. `ph` is the voice's own `ph` (samples of the tick already done).

Tick input: db0, db1 (knob + Drive lane v x 24 at the tick's start and end), armed, character 0..4 (Soft, Tape, Harmonic, Hard, Fold), harmonics, mix, autoGain, quality (0 Off, 1 2x, 2 4x), ref (Region RMS).
`armed` = the note's Drive lane table holds any value above 0 (find it once per lane table: at compile time in the Snapshot, and for the live template).

## 2. On and off
- Off (`on == false`): the stage is not called; the output is bit for bit the input.
- At the first rendered tick of a voice: on if db0 > 0 or db1 > 0 or armed. No crossfade; everything starts at its value.
- Later (the knob or a wheel moves up under a sounding note that was off): on, with a 4 ms crossfade from the plain sound.
- **Once on it stays on until the voice ends.** At total 0 it is then a flat all-pass (0 dB, 2.6 to 3.8 samples of delay), so a lane that touches 0 never switches anything. This is why "skip at 0" is decided per note and not per tick.
- `reset()` at initClip, initLive and at the end of a chase. The first tick after it starts at once at the lane's value.

## 3. What is tracked (at each tick, in this order: old values give c0, moved values give c1)
| value | how it moves |
|---|---|
| d (total dB, 0..60) | to db1, at most 3000 dB/s (2 dB per tick at 48 kHz) |
| ref (max of Region RMS and 0.001) | to the target, by at most the same dB per tick, as a factor |
| mix, harm, auto (0 or 1) | whole range in 10 ms |
NaN gives the default (d 0, ref the floor, mix 1, harm 0.5). c0 and c1 are the numbers of section 5 at the tick's two ends; inside the tick every number is `c0 + (c1 - c0) * i / (32 os)`, with i = (ph + j) os + s + 1 (computed from i, never added up). When nothing moved, c1 = c0 and coefs() can be skipped.

## 4. Oversampling
Two-branch all-pass half-bands (elliptic). Section: `y = c (x - y1) + x1`. Even coefficients form branch A, odd ones branch B.
- up (one in, two out): first = A(x), second = B(x).
- down (two in, one out): `0.5 * (A(second) + B(first))`. Up then down is exactly all-pass, so it is flat.
- outer, 1x <-> 2x: 8 coefficients, stop-band from 0.26 of the 2x rate, -81.7 dB; ripple 3e-8 dB to 0.24.
  0.057517185398527154, 0.2059330315051795, 0.3922044347000687, 0.5693387832524198, 0.713911428354714, 0.8229583565036125, 0.9042701536745227, 0.9694581539359977
- inner, 2x <-> 4x: 3 coefficients, from 0.375, -89.5 dB; ripple 5e-9 dB to 0.125.
  0.07022405925320405, 0.2850862804444172, 0.6845413589235864
- The steep outer filter is needed: a hard-clipped 5 kHz tone has a strong 25 kHz harmonic, 1 kHz above Nyquist at 48 kHz.
- Quality Off runs the plain curve at 1x with no filter and no delay.

## 5. Per tick: gi, cx, cw, ce, co (function `coefs`)
s = min (1, d / 3), m = s s (3 - 2 s), **p = m x mix**. auto a = 0..1.
Curve characters (all but Harmonic): K = 0.35 Soft, 0.35 Tape, 0.25 Hard, 0.70 Fold; dB into the curve = d x 0.8 Soft, 0.8 Tape, 1.0 Hard, 0.42 Fold (Fold above 36 dB: 15.12 + 0.10 (d - 36)).
- gi = K x 10^(dB/20) / ref
- q, rho: the AG tables at d / 3, straight line between entries
- g = 1/K + a (1/q - 1/K)
- N = 1 + a (1 / sqrt ((1-p)^2 + p^2 + 2 p (1-p) rho) - 1): keeps the level at any Mix
- cx = N (1 - p), cw = N p g ref, ce = co = 0
Harmonic: A = 0.125 x 2^(d/10), we = sqrt (1 - harm), wo = sqrt (harm), r = ref sqrt 2, gi = 1 / r
- Q = sqrt (1 + 2 (2 A wo CO + A^2 (we^2 VE + wo^2 VO))), rho = (1 + 2 A wo CO) / Q, VE 0.67365, VO 0.80359, CO 0.14967
- g = gOff + a (1/Q - gOff) with gOff = 1 / (1 + A/4); N as above
- cx = N ((1-p) + p g), ce = N p g A we r, co = N p g A wo r, cw = 0
10^(x/20) and 2^x are `dbGain` and `pow2` (series + std::ldexp).

## 6. Per oversampled sample (function `shape`); x is the input
| Character | curve | in words |
|---|---|---|
| Soft | v / sqrt (1 + v^2); mean over a step = (v + v1) / (s + s1), s = sqrt (1 + v^2) | round, warm push; stays soft even at 36 dB |
| Tape | emphasis +6 dB above 3 to 6 kHz -> Soft's curve = w -> w + 0.25 (w^2 - its mean) -> emphasis undone | like Soft with a little even warmth; the highs give way first |
| Harmonic | b = c - 4/27 c^3, c = x gi held to +-1.5; even = b^2 (6 - 4 b^2) (T2 - T4/2 + constants); odd = b (5.5 + b^2 (-14 + 8 b^2)) (T5/2 - T3) | adds chosen overtones; nothing clips |
| Hard | clip at +-1; mean over a step = `hardMean` | buzzy, square, loud edge |
| Fold | sin (x gi) | glassy, metallic, FM-like; sweep Drive to hear it move |
- Order for Soft, Tape, Hard at 2x and 4x: dry xd = 9/16 (x1 + x2) - 1/16 (x + x3); the curve's input is x1; shift x3 = x2, x2 = x1, x1 = x; Tape's emphasis; v = input x gi; the mean from v1 to v. So dry and curve are both centred 1.5 oversampled samples late, and Mix does not comb.
- Harmonic and Fold use x directly for both (their curves are smooth, so they need no antiderivative). Quality Off uses the plain curves for all.
- The antiderivative form of Soft has no small difference to divide by. `hardMean` divides by a - b, but every term is exact when they are close; only a == b needs the plain clip. No threshold anywhere.
- slow average (5 Hz) of the curve's result (w, or Harmonic's odd part): `slow += k (w - slow)`, output uses w - slow. It takes out the DC that a lopsided sound leaves in any clipper.
- even part's mean (Tape's w^2, Harmonic's even), 20 Hz, fast start: `mean += c (e - mean); c = c (1 - c); if (c < cMin) c = cMin;` with c = 0.5 at first, so it averages from the first sample.
- output y = xd cx + (w - slow) cw, or for Harmonic x cx + (even - mean) ce + (odd - slow) co.
- T2 and T4 have opposite signs, and so have T3 and T5: with these signs the quiet end of a note always comes up. With equal signs the fundamental cancels at one drive setting.

## 7. Starts, changes, resets
- `prime`: a path's first sample x fills its state as if x had been held for ever (all-pass x1 = y1 = x going up, = the output y going down; x1..x3, v1, s1, Tape's four states, mean = the even part). `slow` starts at 0. Without it, a note that starts at a wave's peak ran through Fold's whole curve in a few samples (a step 6.7 x too large with a 0.5 ms attack).
- Character or Quality changes: two cores per voice. The other core is reset, primes itself, and fades in on a straight line over `fadeTicks` = round (0.004 sr / 32) ticks while the old one runs on. One change at a time; a newer choice waits for the end of the fade.
- Everything else (drive, lane, Mix, Harmonics, Auto Gain, Region) only moves the numbers of section 5; nothing is reset.
- Guard, after each run and channel: a state that is not within +-1e12, or an output not within +-1e9, zeroes the bad samples, resets that path and counts one in `filterResets`.

## 8. The level reference
- `energyTable`: running sum of (L^2 + R^2)/2 at every 256th frame (doubles; mono: L^2). Built once next to the decode, never on the audio thread. 8 bytes per 256 frames: 0.8 % of a 16-bit stereo sound, 0.4 % of a float one.
- `regionRms (rs, L)`: two look-ups with a straight line between points, at each tick. Dragging the Region moves it smoothly.
- One figure for both channels, so the stereo image stays.
- Floor 0.001 (-60 dBFS): a silent Region at 60 dB gives nothing for silence in, and Hard stays near -40 dBFS peak if sound comes.
- The heads add up as 1 / sqrt (heads) with a centre gain of 1 (VoiceTick), so the Region's RMS is the right scale for any number of heads that are not in step.
- Level follower, rejected: on a decaying note it keeps the same dirt to the end (3rd harmonic -12 dB for 2 s; the Region reference goes -11, -14, -23, -38, -55 dB, the tail cleans up as on an amp); and after Play is pressed inside a note its output still differs by -1 dB of the signal after 5 ms (Region reference -36 dB, only a slow offset, and -117 dB after 0.3 s). Its one advantage: starters stay within 2.2 dB of dry instead of 3.1.

## 9. Figures (Node, this reference)
| row | figure | criterion |
|---|---|---|
| bypass | bit for bit | bit for bit |
| any split of a tick, 60 cases with changes on the way | bit for bit | bit for bit |
| 5 kHz, Hard 24 dB, 4x: 44.1 / 48 / 96 kHz | -65.7 / -68.0 / -80.1 dB | -60, 3 to spare |
| same, 4x without the antiderivative | -46.1 / -47.0 / -55.4 | fails |
| same, 2x with (without) | -54.6 (-36.9) / -51.0 (-35.2) / -54.6 (-39.8) | printed |
| same, Off | -13.6 / -13.8 / -26.1 | printed |
| 1987 Hz saw, Hard 24 dB, 48 kHz: 4x / 2x / Off | -66.4 / -44.8 / -18.6 | printed |
| 1987 Hz saw, 24 dB, 48 kHz, 4x / 2x | Soft -73 / -49, Tape -62 / -48, Harmonic -93 / -37, Fold about -87 / -42 | printed |
| Auto Gain, pink -30, -18, -6 dBFS, drive 0 1 12 24 36 60 | worst 0.79 dB | 1.5 |
| Auto Gain at Mix 25, 50, 75 %; at 44.1 and 96 kHz, all Qualities | 0.67; 0.99 dB | 1.5 |
| Auto Gain off | at most +11.4 dB RMS, peak 20.5 dB over the Region's RMS | bounded |
| Harmonic, 200 Hz, 6 to 60 dB | even or odd over the other by 120 dB or more | 20 |
| flatness just above 0, to 16 kHz: 2x at 44.1 / 48, 4x | 0.32 / 0.23, 0.02 dB | 0.5 |
| delay at 1 kHz: 2x, 4x | 2.6 to 3.4, 3.4 to 3.8 samples | none reported |
| changes (2,718 cases) | 1.15 x the largest step around | 1.5 |
| note starts, attack 0.5 and 8 ms, any phase | 1.35 x | 1.5 |
| DC after 0.5 s, all five, also a 15 % pulse | -75 dB of the RMS | (own: -50) |

First 9 harmonics of a 110 Hz sine, dB against the 1st (a dash is below -100):
| | 12 dB | 24 dB |
|---|---|---|
| Soft | - -18 - -31 - -44 - -56 | - -12 - -19 - -24 - -30 |
| Tape | -21 -18 -32 -31 -43 -44 -54 -56 | -25 -12 -29 -19 -32 -25 -36 -30 |
| Harmonic 0 % | -10 - -20 - -37 - -61 - | -3 - -13 - -30 - -54 - |
| Harmonic 50 % | -14 -14 -23 -23 -40 -39 -64 -61 | -7 -8 -17 -17 -34 -33 -58 -55 |
| Harmonic 100 % | - -12 - -21 - -37 - -58 | - -5 - -14 - -30 - -52 |
| Hard | - -18 - -31 - -35 - -41 | - -10 - -15 - -19 - -23 |
| Fold | - -16 - -43 - -78 - - | - +2 - -14 - -38 - -67 |
The saw's table is printed by `drive-check.js harmonics`.

Known limits
- A harmonic that falls less than 1 kHz above Nyquist folds to less than 1 kHz below it (4.5 kHz at 44.1 kHz: -46 dB, at 21.6 kHz). Nobody hears it. Do not pick such a frequency for a test.
- Hard at 36 dB and 4x reads -53 dB at 48 kHz. The row asks for 24 dB only.
- The curve itself (not the dry part) loses 1.2 dB at 16 kHz at 2x and 0.3 dB at 4x for Soft, Tape and Hard.
- After a loud note stops dead, Tape's and Harmonic's average takes up to 100 ms to die away (under the voice's own release in practice).
- The first wave of a Tape or Harmonic note carries a small push: -18 to -24 dB of the RMS over one period, with the 8 ms attack.

## 10. State and cost
State per path (one channel of one core): 44 doubles of all-pass state (4 x 8 + 4 x 3), x1..x3, v1, s1, 4 Tape, mean, c, slow, fresh. Two channels, two cores: about 230 doubles (1.8 KB) per voice. No allocation. Work buffers: 4 x 32 doubles, which the voices can share.

Operations per sample and channel (+, -, *): all-pass 48 at 2x and 90 at 4x (combining included); curve, ramps, dry and averages about 30 per oversampled sample, plus 1 division (Hard) or 1 square root and 1 division (Soft, Tape). About 30 at Off, 110 at 2x, 210 at 4x (Tape 250).
**Write it with SSE2, left and right in one `__m128d`** (as `levelDot` does): both channels then cost what one does. Keep the scalar path with the same order of operations. SSE2 has no floor: `sinT` holds its input to +-1e6 so the turns fit `_mm_cvttpd_epi32` (which cuts towards 0: take 1 off when the result is above its input).
Estimate, not a measurement: 150 to 250 cycles per stereo sample at 4x with SSE2, so 16 voices at 96 kHz take 8 to 13 % of a 3 GHz core. The M2 Tape row (10.5x real time) becomes about 5x. An engine that alone runs at 2x real time becomes about 1.6x. Hand-written straight-line JavaScript, one channel at a time, on this laptop while other builds ran, took 160 to 310 ns per channel and sample: 1.0 to 2.1x real time for 16 stereo voices, the drive alone. So plain scalar C++ risks the row "faster than real time" on Cloud and Lock; SSE2 should not. Measure it first, on Windows, before the UI work.
During a 4 ms fade a voice runs two cores. A Quality change hits all voices at once: about 4 ms at twice the cost.

## 11. Tests to write from this
- `test_drive.cpp`: the plan's rows, plus: splits of a tick, armed lane (no switch at 0), Character and Quality changes under a held sine, NaN in, silence in, DC on a 15 % pulse, one C++ render per Character compared with `drive-ref.js` output (a small fixture; same arithmetic, so within 1e-12 or bit for bit).
- Chase with Drive on: compare from 0.3 s after Play, not from the first sample.
