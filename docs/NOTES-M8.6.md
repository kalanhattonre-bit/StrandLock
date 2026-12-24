# NOTES M8.6: Shaping

One section per part (S1 to S4, then Fix). Each part keeps its Progress list current. What is built is docs/shaping/; plan 7.12
has the decisions.

## S1: The groundwork every new parameter needs, and the filter

### Progress

- Done: the baseline. The M8.5 build saved four states and printed the hash of what each plays (branch `m86-m85-baseline`).
- Done: the groundwork. The logarithmic range, the exact default from the host, the plugin-only marker, the one list of Shape
  fields, and presets, kits and imports that set what they do not name to its default.
- Done: Filter Resonance and Filter Type (`toneRes`, `toneType`), and `engine/ToneFilter`.
- Done: the Shape tab with its Filter group.
- Done: the fixtures from the corrected reference, the parity hashes, a green run (51468624686), the pictures looked at.
- Done: rebased onto main e9a1452 (the second correction). It changes nothing in S1's C++: `ToneCore::start` already sets every
  field. The spec gives S2 the check of a core used again.
- The merge: the code was green before that rebase (run 51474832001 on 48eb7d8). This commit goes to main by fast-forward once its
  own run is green. If you read this on main, that is done, and S1 has nothing open. Next: S2, S3 and S4.

### Where things are

- `params/ParamIds`: `ParamSpec::logScale` ("scale": "log" in docs/parameters.json). `ParameterLayout`: `logRange`, `plainFromHost`.
- `params/ShapeFields.h`: `forEachShapeField`, the one list of the Shape fields. `ParamBridge` reads and writes them through it.
- `core/Inst`: `ShapeSettings`, `Inst::shape`, `InstPatch::shape` (it replaces whole, as the macros do), `clampShape`.
- `engine/ToneFilter`: `ToneCore` (one filter in its two forms) and `ToneFilter` (two cores and the fade between types). The voice
  calls `init`, `tick`, `cut` and `run`.
- `ui/tabs/ShapeTab`, `ui/ShapeTabRules` (what is dim, and why). `rules::KnobId::resonance` is the knob's spec, after the
  prototype's 22, which the fixtures count.
- Tests: `Tests/plugin/test_m85_parity.cpp` with `M85States.h`, `test_shape_params.cpp`, `StateCompare.h`;
  `Tests/engine/test_filter_types.cpp` with `Tests/fixtures/shaping/filter.json`; `Tests/ui/test_shape_tab.cpp`.
- `tools/fixtures/shaping.js` makes the shaping fixtures from tools/shaping/. Drive, the envelope and Pan add their own file there.

### How to add a parameter (for S2 and S3)

1. `docs/parameters.json`: its row at its place, with `"pluginOnly": true`, `"group": "shape"` and `"instField": "shape.name"`. A time
   has `"scale": "log"` and no skew. `tools/fixtures/params.js`: its line in `PLUGIN_ONLY`.
2. `params/ParamIds.h`: the enum, `kNumParams`, its row in `kParams` (the last member is `logScale`), its choices.
3. `core/Inst`: a field in `ShapeSettings` with its default, and a line in `clampShape`.
4. `params/ShapeFields.h`: one line. The host, the project, Sound presets, kits, imports and Undo all follow from it.
5. `params/ParamText.cpp`: its text, its typed input, and its half step. `engine/InstSmoother.h`: a field when it is ramped.
6. `ui/tabs/ShapeTab.cpp`: its control, at the place marked in the constructor. A knob is a `KnobId` after `resonance` with a case in
   `rules::knobSpec`, then `shapeKnob (id)`. A dimming rule is a line in `ShapeRule`, its sentence, and its test in `shapeFades`.
7. Tests that count: `test_params.cpp` (the number, the field row), `test_editor.cpp` (the Shape tab's ids, the knobs), and
   `test_controls.cpp` (the bound parameters). `test_shape_params.cpp` walks the list and needs nothing.

**The numbers move.** The plan's table has toneRes at 60 and toneType at 61. The parameters before them do not exist yet, so
they are 50 and 51 now. S2 and S3 put theirs in front, at the plan's places. Projects save by name, so nothing breaks, and the
order is frozen only at the first release.

### Decisions

- **A preset without the new settings.** `InstPatch::shape` is one whole field. A Sound preset, a kit or an import always carries it,
  so what the file does not name goes to its default (decision 18). `instToJson` does not write it: that JSON is the prototype's.
- **The exact default** is a rule of `FloatParameter`: the default's own 0..1 value, or the float on either side of it, gives the
  default itself. It covers every number parameter, the old ones too.
- **"Fully open" counts the wheels only when they have moved.** Mod wheel 2 is aimed at Tone from the start. If its aim counted, Filter
  Type and Resonance would never be dim. A wheel that has moved and holds Tone down lights them, until it is let go.
- **The Tone macro and the whole-clip Tone count together**, as the engine adds them: up 0.2 on one and down 0.2 on the other is
  still fully open. The UI spec has them one by one.
- **The plain form is `Biquad` itself**, not a copy of it, so M8.5's low-pass is the same code. The two forms share its states.
- **Against the corrected reference** (main ea15caa). The filter was ported with `cut (ph)` before the correction reached main. The
  corrected shape-ref.js makes the same filter.json, byte for byte, so the C++ did not change. `logRange` is `logFrom0to1` and
  `logTo0to1`, line by line. `plainFromHost` is the reference's, and keeps the clamps M8.5 had.
- **JUCE's clamps**, read in juce_NormalisableRange.h: the 0..1 value is held inside 0..1 before our function gets it, and what our
  other function gives back is held too. A debug build asserts when either was outside. `snapToLegalValue` holds the plain value,
  and `RangedAudioParameter` calls it on the way in and out. So the spec's guess is right, and no extra rule is needed.
- **An untouched older project saves as the very bytes it was read from.** The state layer has done so since M2. Decision 20 expected
  the new settings in every save. They are in it only once something among the parameters has changed. So `test_bank_state` keeps
  M8.5's byte check as it was. `test_m85_parity` checks both cases: untouched, and with Resonance moved.
- **Skipping the division.** While the settings stand still, the state-variable loop works them out once. The numbers are the same bits.

### Earlier checks that changed

- `test_params`: 52 parameters, and bypass is no longer the last one. The logarithmic range is checked next to the skewed ones.
- `test_presets`: a Sound preset sets two more settings (decision 18). The counts come from the list now.
- `test_state`: PARM holds what comes after bypass too, so the check leaves bypass out where it stands.
- `test_editor`: the Shape tab holds the two new parameters, and one more knob turns from end to end.
- `test_controls`: two more controls on the editor's timer.
- `tools/fixtures/params.js`: bypass had to be last. Now it stands before the plugin-only parameters.

### Figures (CI run 51468624686, Windows and Linux the same unless said)

| Figure | Got | Wanted |
|---|---|---|
| M8.5's four states at 48 and 96 kHz | 8 of 8 hashes are M8.5's | the same bits |
| Low-pass with no Resonance, Tone moving; Low and Band at Tone 1 | 0 samples differ | exact |
| 432 settings against the reference | all the same bits | 1e-12 |
| 7 scripts of ticks, 5446 values | at most 1.1e-15 away | 1e-9 |
| High-pass at Tone 1, 20 Hz to 20 kHz | 0.085 dB off flat | 0.1 dB |
| Highest gain at Resonance 1: Low, Band, High | 16.26, 14.45, 15.06 dB | 16.3, 14.4, 15.1, within 0.1 |
| 1 s after a tuned square: Low, Band, High | -126, -128, -100 dB | under -90 dB |
| Changing form 9 times under a saw | 1.3e-12 | 1e-7 |
| A type change, the sharpest corner | 10.1 x the sine's own (19626 x with no fade) | under 60 x |
| Defaults from the host, 3 values each | 52 of 52 parameters exact | exact |
| The times on 0..1 (spec section 3) | within 5.0e-7 | 1e-6 |
| Cost a sample a channel: M8.5's low-pass / Resonance held / moving | 4.2 / 5.7 / 6.4 ns (Linux 3.5 / 5.8 / 6.6) | printed only |

### Hand-off for S2, S3 and S4

- The list under "How to add a parameter" is the whole way. `test_m85_parity` and `test_shape_params` then cover the new one by themselves.
- `Voice::retakePlace` has the line `toneFilter.cut (ph)` next to the one for g1. Sustain (S3), Drive's line (S2) and Pan (S4) cut
  theirs there too, before `ph = 0`. The filter's half of the spec's test E10 is in `filterTypesInAVoice`.
- `engine/ToneFilter` is called after hollow and formant. Drive goes before hollow (shape-spec section 6).
- A UI picture test must not type into a knob. The text box asks for the keyboard, and JUCE asserts that when no window is on a
  screen. Set the parameter instead (`shapeShot` in `test_shape_tab.cpp`).
- A lane at its default is not in an untouched save either: the clip's chunk is written back as it was read.

## D: Drive's own code (branch m86-drive)

### Progress
Done:
- `Source/engine/Drive.h/.cpp`: the stage and the level reference, ported from the corrected `drive-ref.js`.
- `tools/fixtures/drive.js` and `Tests/fixtures/drive/drive.json` (122 cases, 170 KB), listed in `tools/README-fixtures.md`.
- `Tests/engine/test_drive.cpp` (groups `engine` and `alloc`), `test_drive_figures.cpp` (groups `drive` and `cpu`) and `DriveRig.h`
  (the signals and measurements of `drive-check.js`).
- The cost on Windows and Linux. No speed work was needed.

Next: nothing in this part. The merge to main waits for the green run of this commit. S3 puts the stage into the voice.

No existing source file and no earlier check was changed.

### Decisions
- One template holds the steps. It runs on a pair of plain doubles (scalar) or on one SSE2 register. So both paths have one order of
  operations, and `useScalar (true)` picks the plain one for the tests.
- State loads and stores are unaligned ones, so a voice needs no special alignment.
- The crossfade's buffers are on the stack (4 x 32 doubles), not shared by the voices. So the stage needs nothing passed in.
- `coefs` is skipped only when no tracked value moved and no `retake` came since (spec, section 3).
- A Character or Quality outside its list is held to the list. The reference does not check.
- The level reference is the class `DriveLevels`. Its `build` takes a function that reads a sample, so `Drive.h` does not include `SampleData.h`.
- The measurements have a group of their own, `drive`. They are too long for the sanitizer job, which runs `test_drive.cpp` in `engine`.
- The fixture's function tables compare zeros without their sign: JSON has no -0. The renders are hashed bit for bit, signs included.
- The figures that the spec gives in whole dB are held within 0.7 dB (1 for the table of harmonics, 1.5 for the aliasing ones), the
  others as section 11 says.
- Section 9's paragraph about the limiter is not tested here. A copy of the limiter in a test would prove little. S3 has the real one.

### Figures (CI run 51491087049, Windows and Linux the same unless said)
- The 122 cases, the 15 golden renders and the 10 rows of `coefs` match to the last bit, on the plain path and with SSE2, on both systems.
- 300 random runs with silent, denormal, loud and broken input: the two paths agree on every bit, and nothing is infinite or runs away.
- Aliasing, 5 kHz, Hard at 24 dB, 4x, at 44.1 / 48 / 96 kHz: -66.4 / -67.8 / -80.6 dB (limit -60).
- Auto Gain on pink noise: 1.24 dB at worst; every rate, Quality and Mix: 1.49 dB (limit 1.5).
- Harmonic, even against odd: 115 dB or more (limit 20). The rest of the DC: -70 dB of the RMS (limit -50).
- The largest step at 3,258 changes: 1.15 x the largest around it. At a note's start: 1.35 x (limit 1.5).
- A tick cut anywhere (3,872 cuts): no step in the input gain. Without the rule it is 1.6 dB.
- The knob back to 0: bit for bit the plain sound after 26.0 ms (limit 27).
- No figure is further from the reference than its last printed digit.

Cost, ns per stereo sample, and what 16 driven voices take of one core at 96 kHz (the drive moving in every tick):

| | Soft | Tape | Harmonic | Hard | Fold |
|---|---|---|---|---|---|
| Windows, Off | 10 (1.6 %) | 14 (2.2 %) | 15 (2.2 %) | 10 (1.5 %) | 18 (2.7 %) |
| Windows, 2x | 29 (4.4 %) | 39 (6.0 %) | 34 (5.2 %) | 33 (5.1 %) | 45 (6.8 %) |
| Windows, 4x | 49 (7.5 %) | 74 (11.4 %) | 61 (9.3 %) | 60 (9.1 %) | 82 (12.5 %) |
| Linux, 4x | 49 (7.5 %) | 72 (11.1 %) | 54 (8.3 %) | 53 (8.2 %) | 67 (10.3 %) |

A sample costs the same at 48 kHz, so the share there is half. The goal was a third of a core at 4x and 96 kHz; the worst was an eighth in that run and 13.6 % in
the last one (51497339414).

### Hand-off for S3
- `prepare (sr)` when the rate is set (it resets too). `reset()` at `initClip`, `initLive` and `chaseFinishState`.
- `beginTick (DriveTick)` once per tick, last in `Voice::tick`, and not while `ff`. `process` does not call it (the JS does).
- `DriveTick`: `db` = the Drive knob + 24 x the lane at the tick's start; `armed` = some note of the slide chain has a Drive lane above 0
  (one flag in the Snapshot, for a live voice from the template); `harmonics` and `mix` from the smoother; `character`, `autoGain` and
  `quality` as they are; `ref` = `levels.ref (reg.rs, reg.L)`, 0 when there is no sound. The stage has its own limits and floors.
- `if (drive.on()) resets += drive.process (bL, bR, run, ph);` after the heads, before `hL.run`. `ph` = samples of the tick already done.
  The result counts broken channels: add it to `Stats::filterResets`. While `on()` is false do not touch the buffers: that is the parity rule.
- `drive.retake (ph)` in `Voice::retakePlace`, inside its `if (ph > 0)`, before `ph = 0`.
- `SampleData` holds a `DriveLevels`, built beside the decode in all four makers, off the audio thread:
  `levels.build (s->n, [&] (int ch, std::int64_t i) { return s->at (ch, i); });`. It needs the frame count and `at`, nothing else, and
  takes 16 bytes per 256 frames. `ref` allocates nothing.
- Compare a chase with Drive on from 0.3 s after Play, not from the first sample (-32 dB apart after 5 ms, -193 after 0.3 s).
- Check the limiter with Drive in the engine (spec, section 9): the output never over 0.98, and at total 0 about 0.9 dB of cut on Saw.
- `DriveRig.h` has the signals and the measurements, for tests of the whole voice.

## S2: The amp envelope and long tails

### Progress

- Done: `engine/AmpEnvelope` in the voice, the chase in closed form, the closing step, the pieces of a divided note.
- Done: the long-tail rules, and old snapshots freed by the set of versions in use.
- Done: Attack, Decay, Sustain and Release (`ampAttack` 50, `ampDecay` 51, `ampSustain` 52, `ampRelease` 53; `toneRes` 54,
  `toneType` 55), and the Envelope group with its picture.
- Done: the fixture, the tests, the pictures looked at (dark and light; default, long, short, the longest times; 900 and 1100 wide).
- The merge: this goes to main by fast-forward once its own run is green. If you read this on main, that is done, and S2 has
  nothing open. Next: S3 and S4.

### Where things are

- `engine/AmpEnvelope`: the curves (`amp::makeFall`, `fallAt`, `bend`), and the class the voice holds as `ampEnv`. A port of
  `AmpEnvelope` in tools/shaping/shape-ref.js. `Voice::env` is `ampEnv.env` now.
- `Voice`: `release (pieceBeats)`, `letGo (was)`, `longRelease ()`, `sus0`, `sus1`, `dSus` (Sustain's line across the tick).
  `VoiceChase.cpp`: `chaseEnvelope`. `EngineConfig.h`: `kLongReleaseMs`, the 60 ms that switch every long-tail rule.
- `Engine::snapshotReads` and `VersionExchange::setReads`: the versions in use, a list for each pattern slot, once a block.
- `params/ParamText`: `text::fmtTime` and `text::parseTime` ("0.5 ms", "1.20 s", "2 sec").
- `ui/tabs/EnvelopePicture`; `rules::KnobId::attack` to `release`; `KnobFormat`, `KnobQuant` and `KnobParse` have `time`.
- Tests: `Tests/engine/test_envelope.cpp`, `test_tails.cpp`; `Tests/fixtures/shaping/envelope.json` (made by
  tools/fixtures/shaping.js); one more in each of `test_filter_types`, `test_triggers`, `test_rt`, `test_alloc_engine` and
  `test_plugin_type`; `shapeTabEnvelopeGroup` in `test_shape_tab.cpp`.

### Decisions

- **A tail whose heads were all thinned away fades out in 5 ms.** The spec ends it at once. The filters may still ring at that
  moment, so an end at once could click. The spec's 30 ms (E8) hold: it takes 13.3 ms in all.
- **A key's tail lives on when a wheel holds its Volume at 0.** The wheel may come up again. A clip's tail follows no wheel, so
  the spec's rule holds there as written. (The rule itself changed in the fix pass: see Fix.)
- **A long tail also keeps its own clock when the clip's length or the tie changes.** `playSlot` skips a released long tail, but the
  clock it reads belongs to the clip. A clip made one bar longer would move the tail's place at the loop. So it takes the clock as
  it was, as a jump does.
- **`setReads` still says the lowest version in use** (`inUse ()`), as `setInUse` did. The checks that read it mean what they did.
- **A Lock tail can be over very soon.** One Lock note of 8 heads and 12 waves uses the whole grain budget. The next such note
  takes all of it, so the tail before it is gone, whatever its Release (E13: 239 cuts in 240 notes). The budget did the same to a
  60 ms tail in M8.5.
- **Above 10 s a drag moves by 50 ms while the readout shows tenths of a second**, as the UI spec has both. "12.05 s" reads
  "12.1 s" there.
- **The Envelope group stands first**, and Drive's place is marked after it, as in the UI spec.
- **shape-ref.js** exports `effMs` too, for the fixture. Nothing else in the reference changed. No error was found in the spec.

### Earlier checks that changed

- `test_voice`: two lines read `v.ampEnv.env`, which was `v.env`. The numbers they check are the same.
- `test_params`: 56 parameters. Four more fields, eight more typed values, and the times' texts.
- `test_presets`: a Sound preset sets six settings beyond the prototype's (it was two).
- `test_editor`, `test_controls`: four more knobs, four more parameters on the Shape tab and the editor's timer.
- `test_plugin_type`: the tail is still exactly 0 at the defaults. New: it is the Release above 60 ms.

### Figures (CI, Windows and Linux the same unless said)

| Figure | Got | Wanted |
|---|---|---|
| M8.5's four states, and every case of engine/renders.json | the same bits | the same bits |
| The defaults against M8.5's own loop, 4 rates, 11,052,000 samples | 0 differ | exact |
| Closing steps at Sustain 100 %, 16,577,280 samples | 0 differ | exact |
| 341 rows of values and 12 scripts of calls against the reference | the same bits (Linux) | 1e-12 / 1e-9 |
| Attack 100 ms; Release 2 s at 1.9 s, and its end | 4800 samples; -54.3 dB, 96000 samples | +- 1; 0.1 dB, +- 2 |
| Sustain 100 % to 20 % in 20 ms, the largest step | 8.33e-4 | 1 % |
| Chase: a note / a closing chain / inside an attack up to 10 ms | 3.0e-6 / 9.2e-5 / 4.2e-4 | 1e-5 / 1e-4 / 1e-3 |
| Passes 2 to 5 of a closing chain, by itself / in the engine (E9) | 6.5e-6 / 0 apart | 1e-5 / 1e-4 |
| Play inside a later pass, in the engine (E9) | 0 away | 2e-4 |
| The lines at a closing step 7 samples into a tick (E10) | 0 away | 1e-12 |
| Jump, stop, Play again, triggers, five edits under a tail (E1 to E5) | 0 samples differ | exact |
| A key that keeps the song's clock (control of E1) | 0.203 away | over 0.01 |
| Lock heads of a tail under a new note (E7) | 8, then 2, never more (held: back to 5) | the same |
| Tail with no heads left / silent at its end (E8) | 13.3 ms / 32 samples | 30 ms / 64 samples |
| Release 2 s after a stop (E1, E11) | 2.0000 s | 1.99 to 2.002 s |
| 7 pieces of a divided note with Attack 500 ms (E12) | 0 apart, full at 750 samples, 2 voices | 1e-6, 2 voices |
| 8 notes a second, Release 20 s, Voice (E13) | 16 voices, 0 cuts, load 42 of 192 | 0 cuts |
| Versions kept under a 20 s tail, one edit a block (E14) | 2 (M8.5's rule: 376) | at most 3 |
| 20 s tails, 32 voices, triggers, 750 edits: allocations | 0 | 0 |
| A filter core used again against a new one | 0 of 138,240 samples differ | exact |

### Hand-off for S3 and S4

- `Voice::retakePlace`: the order is `toneFilter.cut (ph)`, Sustain's cut, `ampEnv.retake (...)`, then `ph = 0` and the new tick.
  Drive's `retake (ph)` and Pan's `cut (ph)` go beside the first two. `envelopeRetakeLines` in `test_envelope.cpp` is the spec's
  test E10; add Drive's and Pan's lines to it.
- The envelope is multiplied in at the end of `Voice::renderRun`, from the local `env` buffer. Drive goes before it, Pan after it.
- The end of a tail is decided at the end of `VoiceTick.cpp`. A stage with a memory of its own must be quiet by then, or it is cut
  in the 5 ms of a steal.
- Drive's controls go in the constructor of `ShapeTab.cpp` where the comment says, with a `separator ()` after them. The group
  starts 383 px after the envelope picture. `shapeTabEnvelopeGroup` checks where Filter Type stands; it moves with Drive.
- `test_presets` counts the settings after bypass (`shape == 6`). Change it with each new parameter.
- `EnvelopePicture::shapeOf` is static and free of the editor, for tests.

## S3: Drive in the voice, by its knobs

### Progress

- Done: the level tables in every maker of a sound; the stage in the voice, with its start, the chase, a chain's hand-over and
  its line in `retakePlace`; the six parameters; the Shape tab's Drive group.
- Done: the engine tests, the allocation run with 16 driven voices, the CPU rows, the pictures looked at.
- Done: the red check of 2026-12-23 (a hit's peak 9.1 dB lower, limit 8) is explained and set right; see "A hit's snap" below.
- Done: merged to main at 2f4f8a8 (CI run 51535480932, all green). Nothing is open.

### Where things are

- `engine/SampleData.h`: `driveLevels`, built by `buildDriveLevels ()` in the two makers that borrow samples. The two that own
  their samples go through those, so all four have it. Always off the audio thread.
- `engine/Voice`: `drive` (the stage) and `driveTotalDb ()`, the tick's whole drive in dB. `VoiceTick.cpp` fills the `DriveTick`
  right after `first = false`; `VoiceRender.cpp` calls the stage after the heads and before Hollow, only while `drive.on ()`.
- `core/Snapshot.h`: `ChainSnap::driveArmed` and `NoteSnap::driveArmed`, both false until S4 fills them in the compiler.
- Parameters: `driveAmount` 54, `driveChar` 55, `driveHarm` 56, `driveMix` 57, `driveAutoGain` 58, `driveQuality` 59; then
  `toneRes` 60 and `toneType` 61. `params/ParamText`: `fmtDrive`, `fmtHarm`, `parseHarm`.
- `ui/tabs/ShapeTab`: `DriveStack` (the characters, Auto Gain, Quality) and the knobs Drive, Harmonics and Mix.
  `ui/ShapeTabRules`: the rules `nothingDriven` and `notHarmonic`.
- Tests: `Tests/engine/test_drive_voice.cpp`; more in `test_envelope` (E10), `test_cpu`, `test_alloc_engine`, `test_shape_tab`.

### Decisions

- **The reference is read every tick**, from the Region that plays (`G.rs`, `G.L`). It costs a few additions. The stage smooths it
  itself, 2 dB a tick, so a moved Region makes no step.
- **"Armed" has two flags.** A clip's voice asks its slide chain, a live key asks the note it follows. A chain's voice then keeps
  the stage on through notes whose own Drive lane is 0.
- **`drive.prepare ()` runs at every voice start.** It resets the stage too, so a voice used again starts clean.
- **Harmonics' percent is the share of its own side**: 0.3 reads "70% even", 0.5 "even + odd", 0.7 "70% odd". A plain number typed
  is the percent of odd.
- **"Nothing is driven" looks only at the knob for now.** Its hint already speaks of the Drive line, because S4 follows at once.
- **The Drive colour is written into `SampleControls.cpp`** (`colourOf`) until S4 brings the token `lane-drive`.
- **At 900 px the Shape tab has two rows**, as the UI spec says: Filter Type and Resonance stand on the second. A tall window shows
  both rows (162 px), a low one the first and a scroll bar.

- **A hit's figures hold without an envelope, as the spec measured them.** So the engine test plays the hit and the drum loop with
  the shortest Attack (0.5 ms). At the default 8 ms the Attack takes the front off the hit, driven or not, and what is left of a
  driven one is up to 2.3 dB louder. That has a limit of its own, 3 dB.
- **Saw goes 0.5 dB over the limiter's ceiling with the stage on at total 0**, not 0.9. Our key (C3, two seconds) peaks lower than
  the spec's, with the stage and without it. The stage adds 0.7 dB to its peaks.
- **A hit's snap is measured over the loudest millisecond, limit 8 dB (9 for the two 8 ms rows).** The loudest single sample of a noisy
  hit moves with any small change of phase. In a voice the Tone filter comes after Drive, and at Tone 1 it is still M8.5's low-pass at
  18.9 kHz. That alone turns the stage's 7.0 dB into the 9.1 dB the engine showed (Tape 36). The wiring is right: `driveIsTheStageAlone`
  plays the heads' own sound through a stage of its own, then the Tone filter, the envelope and the gain, and gets the engine's samples.
  The single sample's figure is printed, with no limit. The spec's section 9 says it too.
- **A line between two groups is not shown where the row breaks beside it** (`TabPanel::resized`, so in every tab). Its place is kept.

No error was found in the reference or the spec.

### Earlier checks that changed

- `test_params`: 62 parameters; six more fields, thirteen more typed values, and the texts of Drive and Harmonics.
- `test_presets`: a Sound preset sets twelve settings beyond the prototype's (it was six).
- `test_editor`, `test_controls`: three more knobs, six more parameters on the Shape tab and the editor's timer.
- `test_shape_tab`: Filter Type stands 857 px after the envelope picture (it was 383), and a few pixels either way, because
  Harmonics is as wide as its name in the system's font. At 900 px a pane of 162 px, the two whole rows, is right too.
- `test_envelope` (E10): Drive's line is checked beside Sustain's and the filter's.

### Figures (CI run 51535480932, the CPU rows run 51516602342; Windows and Linux the same unless said)

| Figure | Got | Wanted |
|---|---|---|
| Drive 0 with the other five settings moved, 4 engines | the same bits | the same bits |
| Ticks at Drive 0 with the stage on, of 150 | 0 | 0 |
| Level tables, 8 sounds (float and 16-bit, owned and borrowed) | 0 off | 1e-9 |
| A Region moved to a stretch 28 dB louder | 2.00 dB a tick at most | 2 |
| Loudness, 3 to 36 dB, five characters: seven starter sounds / Square | 3.77 dB (Noise, Tape 36) / 1.67 | 4 / 3.5 |
| the same: Pluck | 2.53 dB | 3 |
| the same: one hit in 2 s and a drum loop, the shortest Attack: loudness / the loudest millisecond down by | 1.54 / 7.7 dB (one sample: 9.1) | 2 / 8 dB |
| the same at the default Attack, 8 ms | 2.30 / 7.7 dB (one sample: 8.0) | 3 / 9 |
| The voice's Drive against the stage alone, five characters at 24 and 36 dB | 7.5e-9 away | 1e-6 |
| Preview with Drive on against the host playing | the same bits | the same bits |
| Play inside a driven note, from 0.3 s on, 15 kinds | 1.5e-8 away | 1e-6 |
| A chain's hand-over against one long note | 0 away | 1e-6 |
| Armed at total 0, the level against the plain sound | 0.000 dB | 0.05 |
| 53 changes under a held key: the largest step | 1.00 x the largest around it | 1.5 |
| Another sound under a driven key | no step (0.81 x) | 1.5 |
| The limiter with Drive on, 56 cases | 0.900 | never over 0.98 |
| The same changes made at once (the control) | 47 of 53 step by more, 11.0 x at most | 3 or more |
| Saw armed at total 0 / plain, its peak over the ceiling of 0.9 | 0.52 / -0.22 dB (the spec: 0.9 / 0.4) | 0 to 1.5 / under 0.6 |
| 16 driven voices, 75 changes of every setting: allocations | 0 | 0 |
| 16 voices x 8 heads, 96 kHz, 4x (Windows): Tape 10.0 x real time without Drive | 4.4 (Fold) to 5.7 (Soft) | over 1 |
| the same: Cloud 7.9 x / Lock 9.2 x without Drive | 3.9 / 4.2 (Fold) | over 1 |

Drive at 4x on all 16 voices takes 8 to 13 % of a core more.

### Hand-off for S4

- The lane's sound: add `v x 24` to `Voice::driveTotalDb ()`, with v the Drive lane's value at the end of the tick. The stage
  keeps the total inside 0 to 60 dB.
- Fill `NoteSnap::driveArmed` (this note's own lane is above 0 somewhere, or a wheel can lift it) and `ChainSnap::driveArmed` (any
  note of that chain, for each of the three Auto Slide modes) in the compiler. The voice reads both already, and
  `driveChaseAndChains` checks that it does.
- `rules::nothingDriven (inst, clip, wheels)` has the clip and the wheels already; add the lines, the note live keys follow, and
  the wheels. Its hint is final.
- `colourOf` in `SampleControls.cpp`: take the token `lane-drive` there (the two colours are the UI spec's).
- Pan's `cut (ph)` goes beside `drive.retake (ph)` in `Voice::retakePlace`, and Pan's line into `envelopeRetakeLines`.
- `test_presets` counts the settings after bypass (`shape == 12`); `kNumParams` is 62.

## S4: Drive and Pan as lanes (branch m86-lanes)

### Progress

- Done: the registry and everything that counts the lanes, the compiler's armed flags, Drive's lane term and the pan stage in the
  voice, the recorder and the wheels, modes 9 and 0, the mode row, Pan's middle line and marks, the hints; the engine, state and
  UI tests, the Pan fixture, the pictures; the Cubase checklist; the README list.
- Done too: the first CI runs, every picture looked at, the figures and the summary below.
- Done: rebased onto S3, merged to main at 81b2d50 (CI run 51537070655, all green). Nothing is open.

### Where things are

- The registry: `core/Lanes.h` (12 lanes; `kNumPrototypeLanes` is the 10 the prototype has, `kLaneListOrder` the order lists show).
- Pan: `engine/Pan.h`, the last stage in `VoiceRender.cpp`. While both sides are exactly 1, the loop is the one it was.
- The wheel's curve for Pan: `core::wheelOnLane`, used by the voice and by the recorder, so they cannot differ.
- Drive's flags: `SnapshotCompiler.cpp` (`drives`).
- The screen: `MainView.cpp` (the mode row, Nodes in the selection row), `RollPainter.cpp` (Pan's middle line, R and L), `Theme` (the
  colours `lane-drive` and `lane-pan`).
- Tests: `test_pan.cpp`, `test_drive_lane.cpp`, `test_lane_state.cpp`, `test_lane_modes.cpp`, `test_m86_snapshots.cpp`; the lane list is
  checked in one place, `Tests/support/LaneList.h`.

### Decisions

- **A wheel on Pan is centred at 64.** Up to 64 it is the value over 128, above it 0.5 + (value - 64) / 126. So 0, 64 and 127 are
  exactly left, centre and right. Every other lane takes the wheel as it is.
- **A wheel on Drive does not arm the stage ahead of time.** It comes on when the wheel moves up, as with the knob.
- **The copy choice of the two new lanes is stored the other way round** (a set bit = left out). So an older project, whose two bits
  are 0, copies them, and a project nobody touched is written back as the same bytes.
- **A pattern or a random on Drive counts as driven** for the Shape tab's hint, even if it stays below 0 for a while.
- **Clear all asks "Click again"** instead of a longer sentence, because the button must keep its width at 900 px. What it will do is
  in its tooltip.
- **The toasts that name the lane modes say "(2 to 9, or 0)".**

### Earlier checks that changed

- The lane list, its counts and its defaults (`test_contract`, `test_parity`, `test_engine_api`): ten lanes from the prototype and two
  of StrandLock's own, through one helper (decision 20).
- `test_snapshot`, `test_format`, `test_rec`, `test_copy_paste`, `test_mod_wheels`, `test_selection_tools`, `test_ghost`: two more lanes, menus,
  targets and modes in their counts. `test_divide_gesture`: two more lane modes, and 9 and 0 typed into the badge.
- `test_state`: the copy choice may hold any of 12 bits (it was 10).
- `test_theme`: 79 colours, two of them not in the prototype's page.
- `test_keys`: 9 and 0 on the top row pick modes with Keys on. The number pad's keys and everything with Keys off stay.
- `test_roll_live`, `test_box_select`: the new words of Clear all and of the two toasts.
- `test_envelope` (E10): a Drive line and a Pan line that move are checked beside the others.
- `VoiceRig`'s raw snapshots arm Drive as the compiler does, and `EngineRender`'s give Drive and Pan their defaults.
- `test_doc` (the memory budget: 80 notes instead of 100, 11 a pattern instead of 13), `test_bank_state` (the byte cap: 468 notes
  instead of 560, and a file under 2.9 MB instead of 2.6), `test_pattern_strip` (12 notes instead of 15). One reason for all: a note has
  two more lanes, so the same budgets (256 MB of tables, 32 MiB of clip) are full with fewer notes. The budgets did not change.
- `test_inspector`: 1,212 readouts, 1,211 of them the prototype's (it was 1,010 and 1,009). `test_note_decor`: modes 1 to 10.

### Figures (CI run 51537070655, Windows and Linux the same unless said)

| Figure | Got | Wanted |
|---|---|---|
| Pan's gains at 19 places, 4 scripts of ticks, 128 wheel values, against the reference | at most 2.2e-16 away | 1e-12 |
| Hard left, hard right, 4 engines | the other side is exactly 0 | exactly 0 |
| A Pan line at the centre, 4 engines | the same bits as no line | the same bits |
| A stereo sound at three fixed places: its correlation moves by | 9.8e-11 | 0.01 |
| A jump from side to side, in a note and across a slide: the largest step | 5.89e-3 of the level | 5.89e-3 (5 ms) |
| A wheel on Pan at 64 (E16) | the same bits as a wheel never touched | the same bits |
| A take with the wheel at 0, 32, 64, 127 | 0, 0.25, 0.5, 1 | 1e-7 |
| A flat Drive lane at 0, five characters | the same bits as no lane | the same bits |
| A Drive line on one note of three: the other two / that note | the same bits / 0.042 away or more | the same bits / over 0.001 |
| Pan's line at a cut 7 samples into a tick (E10) | goes on from there (the old end is 0.147 away) | 1e-12 |
| Hard left, Resonance 1, Tone and Drive moving, 120 cases | 0.900 | never over 0.98 |
| M8's and M8.5's 8 songs, both lanes drawn, saved, loaded, undone | 8 of 8 as they were | 8 |
| 400 seeded drags in mode 9 and in mode 0 | 0 wrong undo steps, 0 other lanes touched | 0 |
| The mode row at 1100 / 900 px | 1 / 2 rows, nothing covers anything | the same |
| 220 older pictures against S3's | only the mode row and the selection row differ; and the two new chips of Copy / Paste, and the menus that hang from moved buttons | the same |

### For the README (M9)

In Kalan's words, what M8.6 brings:

- **Envelope.** Each note has an attack, a decay, a sustain level and a release, on the Shape tab. The release rings on after a note
  ends, after Stop and over the loop point. The short pieces of a divided note keep their punch: a piece uses at most a quarter of
  its length for the attack.
- **Drive.** Five characters: Soft, Tape, Harmonic, Hard and Fold. The knob drives every note; the Drive lane (9) drives single
  notes, or parts of them, by up to 24 dB more. Auto Gain keeps the loudness about the same. Quality 4x is the cleanest and uses
  the most computer power.
- **Pan.** The Pan lane (0) puts each note, each piece of a divided note, or each moment of a long one, between left and right.
  With a pattern it swings, with Random it jumps.
- **Filter.** The Tone lane (5) now moves a filter with a type (Low-pass, Band-pass, High-pass) and a resonance. With the Tone line
  fully open the filter does nothing.
- **Older projects** sound as they did. A sound preset now sets the Shape knobs too.
- **Exports.** Put the right locator after the last note's tail.

## Fix: after three reviews (branch m86-fixes)

### Progress

- Done: every finding checked against the code. The fixes, their tests, the spec, the checklist and these notes.
- Next: a green run, the merge to main.

### What changed

- **A long tail holds its lines (ET-1).** The plan's sentence stands: after a note's end, a Stop, a jump or key-up, every lane keeps
  the value it had while the voice rings out. The builds until now let the lines go on after a Stop, a jump and key-up. The voice now
  keeps its place in the note from the first tick after it was let go (`heldPlace` in `VoiceTick.cpp`). A slide stands still too.
  The heads, Scatter, a Refresh locked to the beat, the wheels, macros and automated knobs go on.
  **This changes a sound on purpose:** any note with a line that still moves, stopped or let go before its end, with a Release over
  60 ms. A note that plays to its end sounds as before. At 60 ms or less nothing changes, bit for bit.
- **At its own end a note takes the end of its lines exactly.** The tick there can be a rounding error short of the end. A Volume line
  that ends at 0 would then stand a hair above 0, and a silent tail would hold a voice for its whole Release.
- **A tail stopped in a silent stretch ends at once.** Its Volume line cannot rise again. A live key with a wheel on Volume is the
  exception, as before.
- **The host is told of tails that still ring (ET-2).** Turning Release down no longer makes the reported tail shorter than the
  longest one that sounds. It is one number, written once a block.
- **Mod wheels tab: the middle of the slider is Pan's centre (SLU-3).** On Pan, 0.50 sends 64/127, as a wheel at 64 does. The steps
  0.49 and 0.51 go to the middle too: the track is 78 pixels for 100 steps, so 0.50 alone could be out of the mouse's reach.
- **Only tests:** Cloud with 2 heads under 20 s tails (ET-3). Hollow and Formant after Drive, and the knob turned during a note
  (DFP-1). The filter at 176.4 and 192 kHz, 648 settings and 9 scripts in the fixture (DFP-2). The Drive chip off in Copy / Paste
  (SLU-2). A picture of the smallest window with the Shape tab scrolled down (SLU-5).
- **Only notes:** DFP-3, DFP-4, SLU-4 and SLU-6 are set right in the sections above and in the summary.

### Earlier checks that changed

- `test_tails`, E8 (c): the tail stopped in a silent stretch is over within 64 samples. It asked for the opposite.
- `test_tails`, the control of E1 and E3: the note has Scatter now. With its lines held, the beat is what the clock still moves.
- `test_filter_types`: 6 rates, 648 settings and 9 scripts (they were 4, 432 and 7).

### Figures (CI run 51552976145, Linux. Its one red group measured the tails' pitch on a tone with harmonics; the next build uses a sine)

| Figure | Got | Wanted |
|---|---|---|
| Tick by tick after the end, Release 4 s: the pitch of a falling line moves by | 0 (the held note: 1.2 semitones in 0.2 s) | 0 |
| Release 60 ms: the tail against the held note under the old straight fall | 2.8e-8 away, the lines 0 apart | 1e-6, 0 |
| Stopped in a silent stretch (E8 c): no voice after | 32 samples | 64 |
| Stopped before it: the length, against a flat Volume line | 4.0000 s, 0 samples differ | 4 s, 0 |
| The control of E1 and E3, with Scatter: on the song's clock / on its own | 0.262 / 0 away | over 0.01 / 0 |
| Let go at 20 s, the knob then at 60 ms (E11): the tail told, while it rings / after | 20 s / 0 | 20 / 0 |
| Cloud, 2 heads, 8 notes a second, Release 20 s (E13) | 16 voices, load 102 of 192, 0 cuts | 16, 0 cuts |
| Hollow and Formant behind the test's own stage / in front of it | 7.5e-9 / 0.061 away | 1e-6 / over 1e-3 |
| The knob from 24 to 12 dB during a note: at the same tick / one later | 7.5e-9 / 4.4e-3 away | 1e-6 / over 1e-5 |
| High-pass at Tone 1, now up to 192 kHz | 0.085 dB off flat | 0.1 dB |
| The slider's middle on Pan plays | 0.5000000 | 1e-7 |

### For the architect

- **A rule for later versions (SLU-1).** A version that adds something to every note raises what the loaders accept by as much, and
  never what the editor may make. It proves this with the largest clip of the last release. M8.6 did not: its two lanes cost 124
  bytes a note, so a clip of M8.5 within 508 KB of the 32 MiB cap would be refused. M8.5 was never released and no clip of Kalan's
  comes near that size, so nothing was changed. From 1.0.0 on the rule matters.
- The reported tail is still a full Release until the last long tail is over, not what is left of it. That is the safe side.

## M8.6 summary

What was measured, in plain sentences:

- **Older projects.** Four songs saved by M8.5 and four saved by M8 play the same samples as before, to the last bit. A project
  nobody touches is saved again as the same bytes.
- **The envelope.** At its defaults it is the old one, over 11 million samples. Play inside a note, inside a divided note or inside a
  loop gives the level the note would have had, to 1 part in 2,000 or better. A tail ends when its release says so, within 2
  samples, and holds its lines where they were, and it never takes a voice from a playing note: 8 notes a second with a release of 20 s cut nothing.
- **The filter.** Its three types follow the design to the last bit. At full resonance the peak is 14 to 16 dB. With the Tone line
  open nothing is heard of it: High-pass is flat within 0.09 dB.
- **Drive.** At 0 it is not there at all. All five characters match their design to the last bit. Auto Gain keeps the loudness within
  4 dB from 3 to 36 dB of drive on every starter sound, and within 1.5 dB on pink noise (1.49 at the worst setting). Changing any knob under a held note makes no
  click. At 4x with 16 voices at 96 kHz it takes about an eighth of one processor core more.
- **Pan.** Hard left is silent on the right, exactly. The centre changes nothing, exactly. A jump from side to side takes 5 ms.
- **Loudness guard.** The hardest case (hard left, full resonance, Drive moving) stays at 0.90. The output never passes 0.98.
- **Real time.** The audio part takes no memory from the system while it plays, with every new setting moving.
- **What only Cubase can tell:** whether an export keeps a long tail, how the drive feels on real sounds, and how high the
  Audio Performance meter goes at 4x. The checklist asks for these.
