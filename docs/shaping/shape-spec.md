# M8.6 shaping: amp envelope, Tone filter, Pan. What the builder ports

`shape-ref.js` is the code to port line by line. `node shape-check.js` proves it (17 s, exit 1 on a failure; six planted
bugs were each caught). Figures below are its output. "Today" = origin/m85-patterns. The figures are from the JS
reference; nothing here has run in the C++ engine.

## 1. Envelope (`engine/AmpEnvelope.h`, held by Voice; replaces env, st, aStep, rStep, sStep)

**Curves.** Attack is a straight line. Decay and Release are one family: `y = y * r + c` from 1 to 0.
- `bend (ms)`: 0 up to 60 ms; `5 * u * sqrt (u)`, `u = log10 (ms / 60)`; 5 from 600 ms on; below 1e-6 it is 0.
- `step = 1 / ((ms / 1000.0) * sr)`. bend 0: `r = 1, c = -step`. Else `r = exp (-k step)`, `E = exp (-k)`,
  `c = (r - 1) * E / (1 - E)`. Compute c from the rounded r, as written.
- Why 5: the plan wants a 2 s Release above -60 dB at 1.9 s. 5 gives -54.3 dB. 6.9 (a -60 dB fall) would give -67.7 and fail.
- Why u to the power 1.5: with a plain `5 * u` the start of the fall gets faster as the knob goes up just past 60 ms. With 1.5
  no moment of any fall is quieter at a longer setting (40 to 1000 ms in 0.1 % steps, 59 moments each: 0 cases).

| Release ms | 40 | 60 | 100 | 200 | 400 | 600 | 1000 | 2000 |
|---|---|---|---|---|---|---|---|---|
| to -20 dB, ms | 36 | 54 | 87 | 153 | 226 | 269 | 449 | 897 |
| to -40 dB, ms | 40 | 59 | 99 | 194 | 363 | 491 | 819 | 1638 |

**Stages** (keep EnvStage's numbers 1 to 4, add `decay = 5`):
- attack: `e += aStep`; at 1 set `e = 1`, `y = 1`, go to decay.
- decay: `y = y * r + c`, at 0 go to sustain. decay and sustain: `e = S + (1 - S) * y`.
  y is kept apart from S, so Sustain can be automated at any time. At S = 1, e is exactly 1 during the decay too.
- release: `e = e * rr + rc`; done at 0. steal: `e -= sStep`, as today, from wherever it is.
- `env` (planner, display) = e x the chase fade.

**Release level.** `rc = c * level`, starting from the current env:
- held or in the decay: level = the level it has. The fall takes the whole Release (0.3 with 2 s: rings 2.000 s).
- unfinished attack: level = 1. The note joins the full curve at its height (0.25 rings 1.454 s, 0.9 rings 1.958 s).
  At 60 ms this is today's constant slope.
- unfinished chase fade: level = the envelope without the fade.

**Read times.** Attack and Decay at the voice's start (initClip, initLive). Release inside `Voice::release ()`, not in init.
Sustain at each voice tick: it needs the ramp20ms smoother, and moves in a straight line across the tick
(`s0 + ds * (ph + j + 1)`; s0 itself when ds is 0). `retakePlace` cuts that line as it does g0, g1. A slide chain keeps its
envelope through switchTo. Live keys and the pedal need no rule of their own: all end in `release ()`.

**Proof.** 700 random notes per rate at 44.1, 48, 88.2, 96 kHz, random run lengths: held and released, released in the attack,
stolen, stolen in the release, chased, chased and released in the fade, short pieces: 0 of 36.7 million samples differ.

| Row | Measured | Criterion |
|---|---|---|
| Attack 100 ms | 0.99 after 99.00 ms, 1.0 after 100.00 ms | 100 +- 1 ms |
| Sustain 0.5 after Decay | error 0 up to 5 s | 1e-3 |
| Release 2 s | -54.3 dB at 1.9 s, exactly 0 after 2.0000 s | > -60 dB, silent by 2.1 s |
| Release 1 ms to 20 s | ends within 1 sample of the set time | - |
| Sustain 1 -> 0.2 -> 1 on a held note | largest step 8.33e-4 = its 20 ms line | no jump |

The attack row is exactly at the edge of +- 1 ms when 0.99 is timed (a line reaches it at 99 ms). Test with half a
sample of slack, or time the level 1.0.

**Chase.** `envStartK` = the voice's startK (the chain's first note: doChase passes `C.kOf (Uf)`). For a chain that closes on itself
(`chain.loops`) use `C.kOf (Uf - mF * Lb)`: it keeps one envelope over all passes. In `chaseFinishState` (it needs kNow) call
`chase (kNow - envStartK)`, then the 10 ms fade, a separate factor.
- An attack of 10 ms or less counts as finished (today). A longer one stands at `age * aStep`.
- The closed form against the running recursion: at most 3.1e-6 (one sample of a slow fall), 2,415 places up to 18 s in.
- Cost: one exp, about 30 ns in Node, for any age. No ticks are added. The replayed ticks of plan 1.8 stay as they are.

**Pieces of a divided note** (`attackMax`, `releaseMax`, in beats):
- restarted piece: attack step = `fadeStep (Attack, attackMax)`; cut note: release step = `fadeStep (Release, releaseMax)`.
  The bend is taken from the length that really plays (`effMs`).
- **Added rule.** The first piece has no attackMax. With Attack 500 ms on 62 ms pieces it would reach only 0.12, and every
  later piece 1.0. So when `attackMax == 0 && releaseMax > 0 && Attack > 8`: attack = min (Attack, max (8 ms, a quarter of
  X.l)). It cannot act at the default.
- The last piece has no releaseMax: it rings for the whole Release. Stop and jumps use the whole Release on any piece.

## 2. A long Release around the engine

`long` below = the voice's Release is above 60 ms (`inst.ampRelease` for one that is not released yet). Every rule marked
(long) is off at the default, so the fixtures stay bit for bit.

| Where | What happens / the rule |
|---|---|
| Stop, jump | `releaseClipVoices` uses `release ()`, so the tail reads the clock that has just moved: its lanes jump to another place in the note. (long): use `letGo ()` with the clock from BEFORE `C.move` (moveClip has it as `before`), also for clip voices already released. Then the tail plays on as if nothing had moved. |
| Play again while a tail rings | Covered by the same rule: the tail left the clock at Stop. |
| Loop comes round | The clock does not jump. The tail rings over the next pass, lanes held (t stays 1). No rule. |
| Host cycle that is not a whole number of clip lengths | A jump: the old note rings for Release under the chased one. |
| Pattern trigger's end, a newer trigger | `letClipGo` already gives each voice its own clock before anything changes. No rule. |
| All notes off (CC 120, 123, the button) | Stays a 5 ms steal: this is the way to silence a 20 s tail. |
| Polyphony | Tails count, as today, so the 64-voice pool cannot overflow. Released voices are stolen first. |
| Which tail is stolen | Today: the note that started first. (long): among released voices the one with the lowest `level * env`, so a pad that has just ended is not cut before an old faint tail. |
| Grain budget | Released voices thin first already. (long): a released voice's thinned head never comes back (else an old tail fades out and in again), and a released voice with no head on and none allowed is done. |
| A tail at Volume 0 | (long): done at the first tick where g0 and g1 are both 0. Else it costs grains for 20 s in silence. |
| `getTailLengthSeconds` | `Release <= 60 ? 0.0 : Release / 1000.0`. test_plugin_type.cpp demands exactly 0.0 at the defaults. |
| Old snapshots | A tail holds its snapshot version, and `collect ()` frees only below the lowest epoch in use. Dragging notes under a 20 s tail keeps every version made meanwhile. Free by the set of epochs in use, not by the lowest. |

Polyphony 16, one line of notes, Release 20 s: the stolen tail stands at -17.8 dB (2 notes a second), -8.8 dB (4) or
-4.4 dB (8), and goes in 5 ms. With Release 2 s nothing is stolen up to 8 notes a second.

## 3. Values back from the host

In JUCE's float formula (double results rounded to float) every default comes back exact: 8, 300, 1, 60, 0, 0.5, 1, 0.
But it hangs on the last bit: half a float step beside Attack's 0..1 value is 7.999996 or 8.000007; beside Release's, 60.00003.
MSVC's powf, logf and expf may round otherwise. A Release of 60.00003 is not today's sound bit for bit.
**Rule** in `FloatParameter::setValue`: `if (x == convertTo0to1 (defaultPlain)) plain = defaultPlain`, else as now. No interval.
The test walks every parameter. `ms / 1000.0`, never `* 0.001`: they differ for 2,674 of the whole ms up to 20,000 (not
for 8 and 60).

## 4. Tone filter (`engine/ToneFilter`; replaces lL, lR)

**Two forms of the same filter.**
- Plain = Low-pass with no Resonance in effect, and Band-pass at Tone 1: today's `setLow (sr, 60 * 2^(8.3 v), kSqrt1_2)` and
  `Biquad::run`, stepping at the tick as today.
- Everything else: a state-variable filter (trapezoidal), `g = tan (pi f / sr)`, `k = 1 / Q`. g, k and the three
  output weights move in a straight line across the tick.
- Going from one to the other converts the two states (`biquadToSvf`, `svfToBiquad`). Responses agree within 1.2e-11; nine
  changes under a Saw move no sample by more than 1.3e-12.

Why not the biquad with gliding coefficients: Tone jumping 0.1 <-> 0.8 at Resonance 1 made it peak at +13.6 dB (Low), +17.8 (Band)
and +26.0 (High), against +2.8, +0.2 and -6.4 held still. The state-variable form: +2.6, +0.1, -3.0. Slowing the
Tone move to 27 ms did not save the biquad.

**Numbers.** (`closed (v)` = 1, falling to 0 at Tone 1 by a smoothstep that starts at 0.9; at 0.75 for High-pass)
- `Q = kSqrt1_2 * 2^(4 * Resonance * closed (v))`: 0.7071 to 11.3 (21 dB).
- Why 11.3: at 60 Hz it dies away by 126 dB in 1 s. There is no feedback above unity, so it cannot oscillate by itself.
- Low, Band: `f = 60 * 2^(8.3 v)`, clamped 10 .. 0.45 sr. High: `f = 7.5 * 2^(11.3 (1 - v))`, clamped 1 .. 0.45 sr.
- Level: x `(kSqrt1_2 / Q) ^ p`, p = 0.2 Low, 0.4 Band, 0.25 High: -4.8, -9.6, -6.0 dB at Resonance 1.
- Band-pass: weight on v1 = `closed * sqrt 2`, on v2 (the low-pass) = `1 - closed`. At Tone 1 it is today's Low-pass.

| Row | Low | Band | High |
|---|---|---|---|
| Tone 1, any Resonance, 4 rates | today bit for bit | today bit for bit | within 0.085 dB, 20 Hz to 20 kHz |
| RMS change at Resonance 0.25 / 0.5 / 0.75 / 1, dB | 0.1 / 0.0 / -0.2 / -0.4 | 0.3 / 0.4 / 0.2 / -0.2 | 0.4 / 0.5 / 0.6 / 0.4 |
| Highest peak at Resonance 1 over Resonance 0, dB | 12.1 | 9.0 | 12.4 |
| 1 s after a square tuned to it stops, Resonance 1, dB | -126 | -128 | -100 |
| Tone swept in 100 ms, false step: stepped / gliding, dB | -40 / -83 | -34 / -82 | -27 / -82 |
| Tone jumping 0.25 <-> 0.75, peak (held still), dB | 3.5 (2.4) | 2.2 (1.3) | -0.9 (0.2) |

RMS and peaks: the 8 starter sounds and pink noise, Tone 0.3 to 0.85. Without the level rule RMS rose by 4.8, 9.9 and 6.5 dB.
With High-pass opening from 0.9 as in the draft, Resonance 1 still rang at -27 dB after 1 s (it peaks at 16 Hz there): so 0.75.

**Type change under a note.** The old filter stays where it is and fades out over 20 ms; a new one starts from silence and fades
in. A second change waits for the end of the fade. Sharpest corner: 10 x the sine's own, with no fade 20,808 x. A voice
holds two cores; the second costs only during those 20 ms.

**Voice.** Resonance goes through ramp20ms. A voice's first tick starts at its settings, with no glide. `lpHz` (display) = f
clamped, for every type. Keep the +-1e9 / NaN reset and its counter after both forms. `retakePlace` with ph > 0: first set p0 to
`p0 + (p1 - p0) * ph / 32`. Cost in Node: about 7 ns a sample a channel over the biquad with settings moving; C++ is to be measured.
Skip the per-sample division when p0 equals p1.

## 5. Pan (after the gain; last in the voice)

- `gL = sqrt 2 * cos (v pi / 2)`, `gR = sqrt 2 * sin (v pi / 2)`. Within 1e-6 of 0.5: exactly 1 and 1. At 0 and 1: exactly 0
  on the far side.
- Per tick each gain moves to its target by at most `sqrt 2 * 32 / (0.005 sr)` (5 ms side to side), in a straight line.
  The first tick starts on target. When both ends are 1 and 1 the voice runs today's loop.
- The loop: `outL += bL * g * panL`. `level` (planner) does not see pan.

| Row | Measured | Criterion |
|---|---|---|
| Power, any place | error 9e-16 | equal power |
| Far side at 0 and 1 | exactly silent | 60 dB down |
| Correlation of the Pad at a fixed place | moves 3.5e-14 | 0.01 |
| Lane jumping side to side | 5.9e-3 a sample (across one tick 4.4e-2) | no click |

- A lane that moves changes the correlation over a whole second (0.99 to 0.70 for a wide sweep). That is what panning is; the test
  needs a fixed place.
- The limiter: a single note hard left peaks at 0.41 to 0.94 for the 8 starter sounds (0.29 to 0.67 in the middle). Only Saw
  and Vowel reach it, by 0.4 dB. The limiter is linked, so it never moves the picture.
- All together (Resonance 1, every type, Tone sweeping, hard left): 2.76 before the limiter, 0.900 after. The 0.98 guard holds.

## 6. Order in the voice, and tests

heads -> Drive -> hollow -> formant -> Tone filter -> gain x envelope -> pan. The plan's "Files" line puts Tone before
hollow: that would change today's samples.

Port the check's groups as `test_envelope`, `test_filter_types`, `test_pan`. Add engine tests this reference cannot run:
Stop and jump with Release 2 s and a drawn Pitch lane (no jump in pitch); a closing chain's pass 3 chased against played;
polyphony 16 with 20 s tails (no pool cut, thinned tails do not return); a drag under a 20 s tail (versions held).
