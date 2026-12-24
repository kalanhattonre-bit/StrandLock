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
Stopped on 2026-12-23 at 5:25 pm for the usage limit (5-hour window at 74 %). Continue here.

Done:
- `Source/engine/Drive.h/.cpp`: the stage and the level reference, ported from the corrected `drive-ref.js`. Not proven yet: no test calls it.
- `tools/fixtures/drive.js` and `Tests/fixtures/drive/drive.json` (122 cases, 170 KB).
- `node tools/shaping/drive-check.js`, the parts bits, filters, level, idle, golden, safe, tables, cost: 34 checks, all pass.

Next:
1. Read the CI run of this branch's head. Run 51480430789 stopped at one error, the name `kSlewSeconds` (`EngineConfig.h` has one too). It is
   `kDriveSlewSeconds` now. Linux reported no other error in `Drive.cpp`; Windows was not looked at.
2. `Tests/engine/test_drive.cpp`. Play every fixture case with the scalar path and with SSE2 (`play` in `tools/fixtures/drive.js` says how).
   Then every row of the spec's section 9 that has a criterion, and section 11. The JS for each is in `tools/shaping/drive-check.js`.
   Put the light tests in group `engine` (the sanitizer job runs it), the long measurements in a group of their own, the allocation test in
   `engine` and `alloc`, the times in `cpu`.
3. `tools/README-fixtures.md`: a line for `drive/drive.json`, and `drive` in the list of areas.
4. The parts harmonics, gain, feel, alias and steps of `drive-check.js`, and the whole `make-fixtures.js --check`. They have not run on this
   computer: free memory was 0.5 to 2.2 GB. CI runs the fixture check.
5. The cost on Windows. If 16 voices at 4x and 96 kHz take more than a third of a core, make it faster.
6. The figures and the hand-off below, then the merge to main.

### Decisions
- One template holds the steps. It runs on a pair of plain doubles (scalar) or on one SSE2 register. So both paths have one order of
  operations, and `useScalar (true)` picks the plain one for the tests.
- State loads and stores are unaligned ones, so a voice needs no special alignment.
- The crossfade's buffers are on the stack (4 x 32 doubles), not shared by the voices. So the stage needs nothing passed in.
- `coefs` is skipped only when no tracked value moved and no `retake` came since (spec, section 3).
- A Character or Quality outside its list is held to the list. The reference does not check.
- The level reference is the class `DriveLevels`. Its `build` takes a function that reads a sample, so `Drive.h` does not include `SampleData.h`.

### Hand-off for S3 (as the code stands)
- `prepare (sr)` when the rate is set. `reset()` at `initClip`, `initLive` and `chaseFinishState`.
- `beginTick (DriveTick)` once per tick, last in `Voice::tick`, and not while `ff`. `process` does not call it (the JS does).
- `if (drive.on()) resets += drive.process (bL, bR, run, ph);` after the heads. The result counts broken channels: add it to `Stats::filterResets`.
- `drive.retake (ph)` in `Voice::retakePlace`, before `ph = 0`.
- `SampleData` holds a `DriveLevels`, built beside the decode in all four makers:
  `levels.build (s->n, [&] (int ch, std::int64_t i) { return s->at (ch, i); });`. The tick reads `levels.ref (reg.rs, reg.L)`.
