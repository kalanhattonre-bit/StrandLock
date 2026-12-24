# M8.6 shaping: amp envelope, Tone filter, Pan. What the builder ports

`shape-ref.js` is the code to port line by line. `node shape-check.js` proves it (about 40 s, exit 1 on a failure; planted bugs were each caught). Figures are its output. "Today" = main ca686d4 (all of M8.5). Nothing here has run in the C++ engine: what the reference cannot prove is a numbered engine test, E1 to E17 in section 7. (R..) = the architect's ruling.

## 1. Envelope (`engine/AmpEnvelope.h`, held by Voice; replaces env, st, aStep, rStep, sStep)

**Curves.** Attack is a straight line. Decay and Release are one family: `y = y * r + c` from 1 to 0.
- `bend (ms)`: 0 up to 60 ms; `5 * u * sqrt (u)`, `u = log10 (ms / 60)`; 5 from 600 ms on; below 1e-6 it is 0.
- `step = 1 / ((ms / 1000.0) * sr)`. bend 0: `r = 1, c = -step`. Else `r = exp (-k step)`, `E = exp (-k)`, `c = (r - 1) * E / (1 - E)`. Compute c from the rounded r, as written.
- Why 5: the plan wants a 2 s Release above -60 dB at 1.9 s. 5 gives -54.3 dB. 6.9 (a -60 dB fall) would give -67.7 and fail.
- Why u to the power 1.5: with a plain `5 * u` the start of the fall gets faster as the knob goes up just past 60 ms. With 1.5 no moment of any fall is quieter at a longer setting (40 to 1000 ms in 0.1 % steps, 59 moments each: 0 cases).

| Release ms | 40 | 60 | 100 | 200 | 400 | 600 | 1000 | 2000 |
|---|---|---|---|---|---|---|---|---|
| to -20 dB, ms | 36 | 54 | 87 | 153 | 226 | 269 | 449 | 897 |
| to -40 dB, ms | 40 | 59 | 99 | 194 | 363 | 491 | 819 | 1638 |

**Stages** (keep EnvStage's numbers 1 to 4, add `decay = 5`):
- attack: `e += aStep`; at 1 set `e = 1`, `y = 1`, go to decay.
- decay: `y = y * r + c`, at 0 go to sustain. decay and sustain: `e = S + (1 - S) * y`. y is kept apart from S, so Sustain can be automated at any time. At S = 1, e is exactly 1 during the decay too.
- release: `e = e * rr + rc`; done at 0. steal: `e -= sStep`, as today, from wherever it is.
- `env` (planner, display) = e x the chase fade.

**Release level.** `rc = c * level`, starting from the current env:
- held or in the decay: level = the level it has. The fall takes the whole Release (0.3 with 2 s: rings 2.000 s).
- unfinished attack: level = 1. The note joins the full curve at its height (0.25 rings 1.454 s, 0.9 rings 1.958 s). At 60 ms this is today's constant slope.
- unfinished chase fade: level = the envelope without the fade.

**Read times.** Attack and Decay at the voice's start (initClip, initLive). Release inside `Voice::release ()`, not in init. Sustain at each voice tick: it needs the ramp20ms smoother, and moves in a straight line across the tick (`s0 + ds * (ph + j + 1)`; s0 itself when ds is 0). A slide chain keeps its envelope through switchTo. Live keys and the pedal need no rule of their own: all end in `release ()`.

**Proof.** 700 random notes per rate at 44.1, 48, 88.2, 96 kHz, random run lengths: held and released, released in the attack, stolen, stolen in the release, chased, chased and released in the fade, short pieces: 0 of 36.7 million samples differ.

A Release from 1 ms to 20 s ends within 1 sample of its set time. The attack's 0.99 comes at 99.00 ms, exactly on the edge of +- 1 ms: time the level 1.0 instead. The other figures are in section 8.

**The closing step of a chain that goes round for ever (R2).** `Voice::retakePlace` calls `retake (Attack, Decay now, Sustain now)` before its new tick. The voice is never released there (startClip skips released voices).
- A new attack begins from the level the envelope has and takes the Attack's own time: `na = ceil (1 / aStep - 1e-9)` samples, `aStep = (1 - e) / na`, counted down in `aLeft`; when it is out, e = 1 and the decay follows. (The first attack still ends at `e >= 1`, as today.) The knobs are read again, as a new note reads them. The chase fade, if it still runs, goes on.
- An attack that is not over yet (Attack longer than the pass) goes on untouched; the next new attack begins at the first closing step after its end.
- Why a fixed time and not a fixed slope: every pass from the second on is then the same, whatever the settings. With a fixed slope a slow Attack with a fast Decay makes loud and soft passes take turns, and a chase would have to replay them all.
- At Sustain 1 the level is 1, the step 0: 0 of 16.6 million samples differ from no closing step. Parity holds.
- The first pass begins at 0, not at the level of the later ones. With Attack 8 ms that lasts 8 ms.

**Chase.** `envStartU` = the beat where the voice began (initClip's startBeat; switchTo and follow leave it). chaseFinishState needs kNow.
- Ordinary: `chase (kNow - clock->kOf (envStartU))`, then the 10 ms fade, a separate factor (it no longer changes aStep).
- A chain that closes on itself (`resolved ().chain.loops` and `clock->ties ()`): doChase starts the voice at the last closing step, in pass mF (= Voice::m). `closingChase (mF, na, Lb / db)` gives N (passes one envelope covers; 1 in the ordinary case), back (passes from the envelope's start to this one) and again (it began at a closing step). `kE = kOf (envStartU - back * Lb)`, age = kNow - kE. When again: also pass `len = kE - kOf (envStartU - (back + N) * Lb)` and Sustain; the level it began from is `S + (1 - S) * fallAt (dec, max (0, len - na))`. So the age counts from the last closing step, or, with an Attack longer than a pass, from the last one that began a new attack.
- An attack of 10 ms or less counts as finished for the level: 1 at once, as today. Its decay still begins only where the attack ends (`age < na`: hold 1 for the other na - age samples), as in the played note; begun at the play point it is up to 0.25 off. A longer attack stands at `from + age * aStep`.
- Closed form against the running recursion: ordinary at most 3.1e-6, closing chains 9.2e-5 (one sample of an 11 ms attack or 40 ms decay; 6,594 places, Attack up to 5.5 passes long), 300 random settings 5.2e-12.
- Accepted: the chase takes today's Sustain, Attack and Decay for the past too; a voice still chasing at the closing step, and Play exactly on it, start as a new note from 0 (startClip, today). When an Attack ends within one sample of a pass's end and a pass is not a whole number of samples, N can be one off. No round setting does this: exactly one pass (2000 ms at 120 bpm) is tested.
- Cost: one or two exp, about 0.1 microseconds, for any age. The replayed ticks of plan 1.8 stay as they are.

**Pieces of a divided note** (`attackMax`, `releaseMax`, in beats):
- restarted piece: attack step = `fadeStep (Attack, attackMax)`; cut note: release step = `fadeStep (Release, releaseMax)`. The bend is taken from the length that really plays (`effMs`).
- **Added rule** `firstPieceAttack`. The first piece has no attackMax. With Attack 500 ms on 62.5 ms pieces it would reach only 0.12, and every later piece 1.0. So when Attack > 8, attackMax == 0, releaseMax > 0 and `releaseMax >= 0.25 * l - 1e-3` (the note that cuts it is at least as long, as pieces are): attack = min (Attack, max (8 ms, a quarter of l)). It cannot act at the default. A long note cut by a short Restart note keeps its own Attack. Attack in ms, l, attackMax, releaseMax -> result, 120 bpm: 500, 1/8, 0, 1/32 -> 15.625; 500, 1/128, 0, 1/512 -> 8; 500, 1, 0, 0.03 -> 500; 500, 1/8, 0, 0 -> 500; 500, 1/8, 1/32, 1/32 -> 500; 8, 1/8, 0, 1/32 -> 8; 12, 1, 0, 1/4 -> 12.
- The last piece has no releaseMax: it rings for the whole Release. Stop and jumps use the whole Release on any piece.

## 2. A long Release around the engine

`long` below = the voice's own Release (`relMs`, the length that really plays, set in release ()) is above 60 ms; for a voice not released yet, the knob's. Every rule marked (long) is off at the default, so the fixtures stay bit for bit. Checked against main ca686d4.

**The place in the note stands still (long).** Kalan's rule (plan section 4, item 1): a tail holds every lane at its last value. On the first tick after the voice was let go, t (0 to 1 along the note) is worked out once more, then kept: `heldPlace` in `Voice::tick`. That holds every lane and a slide's glide, for every end: the note's own end (t is 1, or less when the clip cuts the note short), Stop, a jump, a pattern change, an edit that takes the note away, and key-up of a live key. What goes on: the heads, Motion, everything read from the beat (Scatter, a Refresh locked to the beat), the wheels on a live key, macros, offsets and automated knobs. At a Release of 60 ms or less the lines go on, as in M8.5. (Until the fix pass of M8.6 the lines went on under long tails too.)

| Where | What happens / the rule |
|---|---|
| Jump, host cycle that is not a whole number of clips | `moveClip` calls releaseClipVoices after `C.move`: the tail then takes another place of the note, and its Scatter and Refresh another beat. (long): `letGo (before)`: copy the clock moveClip kept as `before` into ownClock, detach, release. Do it for every clip voice not done and not detached, also one already released. `rechase ()` passes the clock as it is. |
| Stop | The place in the note stands still, wherever Stop came. At one tempo the stopped clock still counts on, so the tail's beat is right until the next Play moves the anchor. The same call covers both: the voice left the clock at Stop. |
| Loop comes round | The clock does not jump. The tail rings over the next pass, its lanes held (t stays 1, by the rule above). No rule of its own. |
| Pattern trigger's end, a newer trigger, another pattern on Follow song, the switch | `letClipGo` runs before the clock changes and lets released voices go too. `letGo ()` = `letGo (*clock)`. No rule. |
| An edit under a tail (playSlot) | Today a released voice follows its note into the new snapshot. Moving that note would throw the tail to another place in its lanes. (long): playSlot skips a released voice; it keeps the version it reads, as a detached one does. |
| Tempo change under a tail | The clock moves by 0.1 beat at most. No rule. |
| All notes off (CC 120, 123, the button), a new sample | Stays a 5 ms steal: this is the way to silence a 20 s tail. |
| Polyphony | Tails count, as today, so the 64-voice pool cannot overflow. Released voices are stolen first. |
| Which tail is stolen (admitVoice) | Today: the one that started first. When any released voice is long: among released voices the lowest `level * env`, equal ones by serial. |
| Grain budget (plan) | Released voices thin first already. (long): "room again" skips a released voice (else an old tail fades out and in again). |
| A tail with nothing left (end of tick, not ff, vt > 0) | (long): done when no head is on and none is both wanted and allowed; or when g0 and g1 are both 0. The Volume line stands still, so it cannot rise again. Only a wheel on Volume can bring a live key's tail back: then it lives on. |
| Live keys | keyBeats counts on, but no longer moves t: the template's lines stand still from key-up. The wheels, bend, macros and offsets go on, as for a held key. |
| `getTailLengthSeconds` | `ms <= 60 ? 0.0 : ms / 1000.0`, ms = the larger of the Release knob and the longest relMs still ringing (long tails only; the audio thread writes it once a block). So turning the knob down does not make a host cut a tail. test_plugin_type.cpp demands exactly 0.0 at the defaults. |

**Old snapshots (R21).** `VersionExchange::collect` frees below the lowest epoch in use, so a 20 s tail keeps every version made meanwhile.
- Audio side, once per block and pattern slot, from `forEachSnapshotRead`: { current epoch, count, the epochs read } (at most 66: slot, engine, 64 voices) into an `rt::LatestSlot` in the exchange, only when it changed. No lock, no allocation.
- Message side, collect (), under its mutex: take the latest record; free a version when its epoch is below the record's current epoch and not in the list. Never free at or above it: the audio thread may have taken such a version since.
- Safe because a voice only ever moves to the engine's newest version: a later list holds nothing but epochs of this one, or newer.
- Samples keep today's `setInUse (lowest)` (a new sample steals every voice in 5 ms). setPrepared (false) clears the record.

Polyphony 16, one line of notes, Release 20 s: the stolen tail stands at -17.8 dB (2 notes a second), -8.8 dB (4) or -4.4 dB (8), and goes in 5 ms. With Release 2 s nothing is stolen up to 8 notes a second.

## 3. Values from the host (R9)

**Range** for Attack 0.5 .. 10000, Decay 1 .. 10000, Release 1 .. 20000 ms: `NormalisableRange<float> (min, max, from0to1, to0to1)`, interval 0, with `logFrom0to1` and `logTo0to1`. Floats in and out, doubles inside, exact at both ends. No setSkewForCentre. (JUCE clamps the 0..1 value, and `snapToLegalValue` clamps the plain one.) A value comes back within 3.5e-7 of itself.

| Where on 0..1 | 1 ms | 8 ms | 50 ms | 300 ms | 1000 ms | the middle is |
|---|---|---|---|---|---|---|
| Attack | 0.069990 | 0.279961 | 0.465005 | 0.645927 | 0.767498 | 70.711 ms |
| Decay | 0 | 0.225773 | 0.424742 | 0.619280 | 0.750000 | 100 ms |
| Release | 0 | 0.209971 | 0.395015 | 0.575937 | 0.697507 | 141.421 ms |

**Exact defaults.** Without a rule Decay 300 comes back as 300.00006 and Release 60 as 60.000004: not today's sound bit for bit. `FloatParameter::setValue (x)`: with `d01 = convertTo0to1 (defaultPlain)`, x equal to d01 or to either float next to it (std::nextafter) stores defaultPlain itself; else convertFrom0to1 (x) (`plainFromHost`). For every float parameter; choices, switches and whole numbers round anyway. The step beside is needed because hosts pass values through their own number formats. The 12 defaults: 8, 300, 1, 60, 0, Soft, 0.5, 1, On, 2x, 0, Low-pass: all exact from d01, from either float beside it, and through 9 printed digits. `ms / 1000.0`, never `* 0.001`: they differ for 2,674 of the whole ms up to 20,000 (not for 8 and 60).

## 4. Tone filter (`engine/ToneFilter`; replaces lL, lR)

**Two forms of the same filter.**
- Plain = Low-pass with no Resonance in effect, and Band-pass at Tone 1: today's `setLow (sr, 60 * 2^(8.3 v), kSqrt1_2)` and `Biquad::run`, stepping at the tick as today.
- Everything else: a state-variable filter (trapezoidal), `g = tan (pi f / sr)`, `k = 1 / Q`. g, k and the three output weights move in a straight line across the tick.
- Going from one to the other converts the two states (`biquadToSvf`, `svfToBiquad`). Responses agree within 1.2e-11; nine changes under a Saw move no sample by more than 1.3e-12.

Why not the biquad with gliding coefficients: Tone jumping 0.1 <-> 0.8 at Resonance 1 made it peak at +13.6 dB (Low), +17.8 (Band) and +26.0 (High), against +2.8, +0.2 and -6.4 held still. The state-variable form: +2.6, +0.1, -3.0. Slowing the Tone move to 27 ms did not save the biquad.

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

RMS and peaks: the 8 starter sounds and pink noise, Tone 0.3 to 0.85. Without the level rule RMS rose by 4.8, 9.9 and 6.5 dB. With High-pass opening from 0.9 as in the draft, Resonance 1 still rang at -27 dB after 1 s (it peaks at 16 Hz there): so 0.75.

**Type change under a note.** The old filter stays where it is and fades out over 20 ms; a new one starts from silence and fades in. A second change waits for the end of the fade. Sharpest corner: 10 x the sine's own, with no fade 20,808 x. A voice holds two cores and uses them again and again, so `start ()` sets every field, `landed` to false too; the second costs only during those 20 ms.

**Voice.** Resonance goes through ramp20ms. A voice's first tick starts at its settings, with no glide. `lpHz` (display) = f clamped, for every type. Keep the +-1e9 / NaN reset and its counter after both forms. Cost in Node: about 7 ns a sample a channel over the biquad with settings moving; C++ is to be measured. Skip the per-sample division when p0 equals p1.

**retakePlace in the middle of a tick (R3)**, before its new tick, when ph > 0: `cut (ph)` sets the END value to where the line has got to, as retakePlace does for g1 (tick () then takes it as the start): the filter's p1 (all five), Pan's b, Sustain's s1, each `start + (end - start) * ph / 32`. (Drive's line: drive-spec.md.)
- Not in the plain form: it steps, and its p1 must stay on the settings of its coefficients, or a change of form goes wrong.
- After a cut `landed` is false: one more tick glides before the filter goes back to the plain form.
- The old filter of a type change stands still; its 20 ms fade goes on.
- Measured: g goes on at no more than its own slope (31 x without the rule); Pan's gain step 5.89e-3 a sample (0.189 without).

## 5. Pan (after the gain; last in the voice)
- `gL = sqrt 2 * cos (v pi / 2)`, `gR = sqrt 2 * sin (v pi / 2)`. Within 1e-6 of 0.5: exactly 1 and 1. At 0 and 1: exactly 0 on the far side.
- Per tick each gain moves to its target by at most `sqrt 2 * 32 / (0.005 sr)` (5 ms side to side), in a straight line. The first tick starts on target. When both ends are 1 and 1 the voice runs today's loop.
- The loop: `outL += bL * g * panL`. `level` (planner) does not see pan.
- **Wheel on Pan (R11)** `wheelPan (w)`, w = d2 / 127 as MidiRouter sends it: `cc = w * 127; cc <= 64 ? cc / 128 : 0.5 + (cc - 64) / 126`. CC 0, 32, 64, 96, 127 give 0, 0.25, 0.5, 0.753968, 1; CC 64 has gains exactly 1 and 1. In two places, for the Pan target only: Voice::tick where E.wheel replaces the lane, and Recorder.cpp's wheelValue, or a take would not play back what was heard.
- Power error 9e-16 at any place; the far side at 0 and 1 is exactly silent; the correlation of the Pad moves by 3.5e-14 at a fixed place.
- A lane that moves changes the correlation over a whole second (0.99 to 0.70 for a wide sweep). That is what panning is; the test needs a fixed place.
- The limiter: a single note hard left peaks at 0.41 to 0.94 for the 8 starter sounds (0.29 to 0.67 in the middle). Only Saw and Vowel reach it, by 0.4 dB. The limiter is linked, so it never moves the picture.
- All together (Resonance 1, every type, Tone sweeping, hard left): 2.76 before the limiter, 0.900 after. The 0.98 guard holds.

## 6. Order in the voice

heads -> Drive -> hollow -> formant -> Tone filter -> gain x envelope -> pan. The plan's "Files" line puts Tone before hollow: that would change today's samples. In retakePlace: cut the lines (g1, Sustain, Tone, Pan, Drive), `retake ()`, ph = 0, tick.

## 7. Engine tests (the reference cannot run these; the limits come from reading the code, so report the real figures)

48 kHz, 120 bpm, ramps 0, outGain -12 (the limiter rests), unless said. "Same" = bit for bit. Each has a control that must fail. A "long tail" test also runs once at Release 60 and must equal today's render there. E9, E10: test_envelope.cpp; E16: test_pan (part S4); E17: test_params (part S1); the others test_tails.cpp.
- **E1 Jump.** 8-beat clip, one Tape note, beats 0 to 4, Pitch, Tone and Volume lanes drawn as ramps, Release 2000. Loop off. A: at beat 1 the host jumps to beat 5 (nothing sounds there). B: at beat 1 it stops. A and B the same for 2.2 s, the tail 2.000 s long +- 64 samples. Control (for E3 too): one voice alone, whose clock is moved 4 beats under its tail, with and without a clock of its own. The lines stand still either way, so the control's note has Motion Scatter, Jump every 1/8: without its own clock it differs by more than 0.01.
- **E2 Stop, then Play.** The same note. Stop at beat 1; A: Play from beat 5, 0.5 s later (a multiple of 32 samples). B: no Play. Same.
- **E3 A tail released before the jump.** 8-beat clip, loop off, note beats 0 to 1, Release 2000, Motion Scatter, Jump every 1/8. 0.3 s after its end the host jumps from beat 1.6 to 5.1. Against no jump: same. Control: detach only voices that are not released yet: differs.
- **E4 Triggers.** Patterns 1 (E1's note) and 2 (empty). At beat 1 pattern 2 is triggered, against pattern 1's note-off: same. Then pattern 1 again 0.5 s later: its new voice is an addition; subtracted, the old tail is within 1e-6. Through PatternTriggers, note-off after note-on too.
- **E5 Edits under a tail.** 8-beat clip, Release 4000, note beats 0 to 1. At 1 s, five runs: the note moved +4 beats, made 3 beats longer, its Pitch lane redrawn, deleted, the clip made 1 bar longer. Over the next 1 s each is the same as no edit. A second note held at that moment does follow its edit.
- **E6 Stealing the quietest.** Live keys, polyphony 2, Release 4000: 60 down at 0 s, 64 down at 0.1, 64 up at 0.2, 60 up at 3.0, 67 down at 3.05. steals = 1; 10 ms later 64 is gone and 60 rings on with env > 0.8. Control: by today's rule 60 goes. At Release 60 (both down as before, 64 up at 3.00, 60 up at 3.02, 67 down at 3.03) 60 goes, as today.
- **E7 Thinned heads of a tail.** Cloud with Lock, Lock Grain 12, 8 heads (24 units a head, B = 192). 8-beat clip. A: beats 0 to 2, Release 20000. Note B from beat 3 to 4 with a Heads lane of 3/14 (4 heads); the knob goes to 60 ms at beat 3.5. A's heads on: 8, then 2 from 25 ms after B starts, and never more until its end. Control: A held instead of released gets back to 5.
- **E8 A tail with nothing left.** (a) E7 with B on 8 heads: A is done within 30 ms of B's start. (b) Release 20000, Volume lane 0 over the second half: voices = 0 within 64 samples of the note's end. (c) Stop inside a stretch at Volume 0 that rises later: no voice within 64 samples. Stop before that stretch: it rings the whole Release, the same bits as with a flat Volume line at the level it had.
- **E8b The lines stand still.** A Pitch line that falls an octave over 4 beats, Release 4000. Stop at beat 1, a jump at beat 1, and key-up at beat 1 of a live key with that note as its template: the tail stays 3 semitones down (0.2 Hz). A slide of an octave stopped in its middle stays 6 down. Tick by tick: from the first tick after the end on the pitch does not move. At Release 60 the tail is the held note times today's straight fall, within 1e-6.
- **E9 A closing chain.** A 1-bar clip (2 s at 120 bpm; on a longer one Attack 2000 and 3000 never reach the case N > 1). One whole-loop note, tie on, Attack 100, Decay 500, Sustain 0.3, at 120 and at 127.3 bpm (there the loop point is not on the voice's tick grid). Read env every sample, counted from each closing step's own sample (cut the blocks there, or use blocks of 1): a pass is 90,494.9 samples at 127.3 bpm, and one sample of this attack is already 1.5e-4. DisplayVoice::env: one voice, passes 2, 3 and 4 the same within 1e-4 at the same place, 0.300 +- 1e-4 just before a closing step, 1.0 at 100 ms +- 33 samples after it. Play from pass 3 at 50, 300 and 1500 ms: from 11 ms on env is the played one's within 2e-4. The same with Attack 2000 and 3000 at 120 bpm. Play 2 ms after a closing step with Attack 8, Decay 300: from 11 ms on within 1e-3. At the defaults tieLoopWholeLoopNote and tieLoopChaseLaterPasses pass unchanged.
- **E10 The lines at retakePlace.** VoiceRig: the voice 7 samples into a tick, with Pan going from side to side and Tone (High-pass, Resonance 1) and Sustain moving. Around retakePlace the new start values equal the old lines at 7/32 within 1e-12. Control: without cut () Pan is off by more than 0.1. Part S3 adds Drive: with a Drive lane moving, the stage's gi just after retakePlace equals the old line at 7/32 within 1e-12; control: without the call to `drive.retake (ph)` it does not.
- **E11 Tail length.** getTailLengthSeconds: 0.0 exactly at the defaults and at 60 ms; 2.0 at 2000; 20.0 at 20000. A note let go at 20 s, then the knob at 60 ms: 20.0 while it rings, 0.0 after it. A 2000 ms tail after Stop: the last sample that is not 0 lies 1.99 to 2.002 s after it.
- **E12 Divide with a long envelope.** 1 beat divided by 8, Attack 500, Release 2000, Sustain 1. Loop off, display read every 8 samples: env of pieces 1 to 7 over their own 3000 samples is the same within 1e-6 (piece 1 included), full after 750. At most 2 voices at once. Piece 8 rings 2.000 s +- 64 samples. Piece 4 stopped by the host: the whole Release.
- **E13 Many tails.** Polyphony 16, Release 20000, 8 notes a second for 30 s. Voice engine, 1 head, and Cloud with 2 heads (16 tails fit into the budget): 16 voices, cuts = 0. Lock, 8 heads x 12: cuts may happen, as today, and one note fills the budget. All: nonFinite = 0, never more than 16 voices not stealing, maxGrains <= budget. Then CC 123: voices = 0 within 5 ms + 32 samples. test_alloc_engine runs this scene too: 0 allocations.
- **E14 Snapshots under a tail.** Engine + VersionExchange, poison on. One note, Release 20000, note end; then every block for 2 s: publish a new version, process, collect (): poolSize () <= 3 throughout, forEachVersionRead meets no freed version, and 1 is left after the tail. Control: the lowest-epoch rule keeps more than 300 at 256-sample blocks.
- **E15 The same with two threads.** test_exchange's random run with Release 1 to 3000 ms and triggers over 4 slots: no freed version read, under the sanitizers.
- **E16 Wheel.** test_pan: Mod 1 on Pan at CC 64 renders the same as a wheel never touched; CC 0 has an exactly silent right side. A take with the wheel on Pan at CC 64 writes 0.5 +- 1e-7.
- **E17 Host values.** test_params: walk all parameters: setValue (getDefaultValue ()) and the float either side: plain == the default, exactly.

## 8. Figures the C++ must print

Port the check's groups as `test_envelope`, `test_filter_types`, `test_pan`, `test_params`. "Exact" = the same bits.

| Figure | Expected | Tolerance |
|---|---|---|
| Envelope at the defaults against today's loop, 4 rates | 0 samples differ | exact |
| Attack 100 ms reaches 1.0 | 100.000 ms | 1 sample |
| Sustain 0.5 from 309 ms to 5 s | error 0 | 1e-9 |
| Release 2 s at 1.9 s; ends | -54.3 dB; 2.0000 s | 0.1 dB; 2 samples |
| bend at 80, 100, 200, 400 ms | 0.220808, 0.522463, 1.890477, 3.739286 | 1e-9 of the reference |
| Sustain 1 -> 0.2 -> 1 in 20 ms, largest step | 8.33e-4 | 1 % |
| Chase, ordinary / closing chain, largest error | 3.1e-6 / 9.2e-5 | at most 1e-5 / 1e-4 |
| Play inside an attack of 10 ms or less, played against chased from 11 ms on | 5.2e-4 | at most 1e-3 |
| Closing steps at Sustain 1 | 0 samples differ | exact |
| Level at a 2 s closing step, Attack/Decay/Sustain 500/2000/0 | 0.0169 | 1e-4 |
| The same, 1500/10000/0.2 | 0.8218 | 1e-4 |
| Passes 2 to 5 against each other | 6.5e-6 | at most 1e-5 |
| The table of section 3 | as printed | 1e-6 |
| The 12 defaults through the host, 3 values each | 0 wrong | exact |
| Low-pass at Resonance 0; Low and Band at Tone 1 | 0 samples differ | exact |
| High-pass at Tone 1, 20 Hz to 20 kHz, 44.1 to 192 kHz | within 0.085 dB | 0.1 dB |
| Resonance 1, highest gain: Low, Band, High | 16.3, 14.4, 15.1 dB | 0.1 dB |
| 1 s after a tuned square: Low, Band, High | -126, -128, -100 dB | under -90 dB |
| Two forms, 9 changes under a Saw | 1.3e-12 | 1e-7 |
| A type change, sharpest corner | 10 x the sine's | under 60 x |
| A filter core used again against a new one (S2 adds it to test_filter_types) | 0 samples differ | exact |
| Pan 0, 0.5, 1 | (sqrt 2, 0), (1, 1), (0, sqrt 2) | exact |
| Pan jump, and Pan cut mid-tick, step a sample at 48 kHz | 5.89e-3 | 0.01 % over |
| Wheel CC 0, 32, 64, 96, 127 | 0, 0.25, 0.5, 0.753968, 1 | 1e-6; CC 64 exact |
| Everything on, hard left: before / after the limiter | 2.76 / 0.900 | at most 0.98 after |
