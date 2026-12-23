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
- Under way: the fixtures from the corrected reference, the parity hashes, a green run, the pictures.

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
- **Skipping the division.** While the settings stand still, the state-variable loop works them out once. The numbers are the same bits.

### Earlier checks that changed

- `test_params`: 52 parameters, and bypass is no longer the last one. The logarithmic range is checked next to the skewed ones.
- `test_presets`: a Sound preset sets two more settings (decision 18). The counts come from the list now.
- `test_state`: PARM holds what comes after bypass too, so the check leaves bypass out where it stands.
- `test_bank_state`, `bankOlderStates`: an older project saved again is no longer the same bytes, because the new settings are in
  it (decision 20). It checks that it loads back to the same document, and that the older entries are the same bytes.
- `test_editor`: the Shape tab holds the two new parameters, and one more knob turns from end to end.
- `test_controls`: two more controls on the editor's timer.
- `tools/fixtures/params.js`: bypass had to be last. Now it stands before the plugin-only parameters.
