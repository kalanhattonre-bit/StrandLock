# M8.6 Shaping: the look and words

Drawn in `ui-mock.html` (same folder). Read against origin/m85-patterns and the UI snapshots of CI run 51378673078.
Widths are Segoe UI measured with the controls' own formulas; the same method gives today's row to the pixel (Pitch 81,
Volume 95, whole row 1031). Let `preferredWidth()` decide at run time; the numbers are what the tests should print.
W = window width. x values are window pixels at 100 %.

## 1. The mode row

Today: 1031 px of the 1060 px there are (W 1100). Drive (83) and Pan (74) at today's sizes make 1196: 136 too many. A second
row at 1100 would take 31 px from the roll for good, so the row gets tighter and stays one row.

| Change | Where | Saves |
|---|---|---|
| Nodes moves to the selection row, left of Freehand (it only works on selected notes, like its new neighbour) | `buildModeBar`, `layoutSelectionRow` | 68 + its line + 2 gaps = 77 |
| `LaneWrap::arrowWidth` 20 -> 16 (nine arrows) | MainView.cpp | 36 with Drive and Pan |
| Travel, Heads, Grain, Refresh joined into one bar: `setJoins`, each 2 px over its neighbour, side padding 5 not 7 | one component `SampleGroup` | 34 |

`SampleGroup` holds the Sample button with its arrow, 4 px, then the four chips (24 px high, centred). It is ONE flow item, so
the chips never part from Sample. New `FlatButton::setPadX (float)` (default 7) for the chips. Nothing else shrinks; no name is cut.

| Item | width | x at W 1100 | x at W 900 |
|---|---|---|---|
| 1 Build | 60 | 20..80 | 20..80 |
| line | 1 | 84 | 84 |
| 2 Pitch | 77 | 89..166 | same |
| 3 Volume | 91 | 170..261 | same |
| 4 Vibrato | 91 | 265..356 | same |
| 5 Tone | 76 | 360..436 | same |
| 6 Formant | 96 | 440..536 | same |
| 7 Hollow | 89 | 540..629 | same, row 1 ends here |
| 8 Sample + chips (46, 47, 43, 55) | 279 | 633..912 | row 2: 20..299 |
| 9 Drive | 79 | 916..995 | row 2: 303..382 |
| 0 Pan | 70 | 999..1069 | row 2: 386..456 |

At 1100: 1049 of 1060 px, 11 spare. One row from W 1089 up. At 900: two rows, as today, so the roll loses nothing.
If a machine's font is wider the flow wraps by itself; no text is ever cut.

**Selection row:** `[Kits] [Clip presets] | [Nodes] [Freehand] [Slide into...] [Multi]`. Nodes is 68 px, greyed in Build as today.
At W 900 Kits then starts at 441, and "Click again to clear" ends at 453: they would overlap. So `kClickAgain` becomes
**"Click again"** (74 px, ends at 408) and its tooltip "Click again to remove every note". `test_roll_live.cpp:516-519` has the old words.

**Code that stops at mode 8** (all must take 9 and 10; mode 10 has the key '0'):
`kModes[8]` -> 10 entries; `buildModeBar`'s loop; `jlimit (1, 8, ...)` MainView.cpp 475 and 641, RollView.cpp 905;
`clamp (.., 1, 8)` ClipDocument.cpp 397, StateChunks.cpp 386; `KeyRouter::modeDigit` ('9' and '0' of the top row only; the number pad's 9 and 0 stay as they are, plan 7.12 decision 21).
**Two are silent bugs if missed:** `RollState.h:57` `mode >= 8` and `HintBar.cpp:68, 81` `mode >= 8` read modes 9 and 10 as Sample
(must be `== 8`), and `modeHint` prints the mode number, so Pan would say "(10)": print `kModes[mode - 1].key`.
**One is a memory bug:** `RollPainter::paintNote`'s `std::array<LaneId, 6> order` needs 8 once Drive and Pan are sound lanes.
PrototypeImport.cpp 80 keeps 1..8 (the prototype has no more).

**Lane lists** (Mod wheels, Walk, the selection bar's Lane box, Copy / Paste) list by registry order, which would put Drive and Pan after
"Sample: Refresh". Add `kLaneListOrder` = pitch, amp, vib, tone, formant, hollow, drive, pan, travel, heads, grain, refresh and loop over it.
Item ids stay `laneIndex + n`, so nothing saved changes.

## 2. Drive and Pan on a note

Both use today's lane drawing: the lane band is 2.6 rows high (36.4 px at 14 px rows), a ribbon at a-act / a-act-sel, a 1.6 px line,
5.5 px nodes, hollow and filled diamonds.

**Drive.** The ribbon stands on the note's line, as Volume and Hollow do. The note's line = nothing added; the top = +24 dB.

**Pan.** The middle of the band is the centre. **Up is right, down is left** (the plan's 0 = left, 1 = right; also a wheel pushed up = right).
- The ribbon is filled between the curve and the MIDDLE line, not from the note's line. A centred note shows no block of colour, and
  the picture reads at once: colour above = right, below = left. Points `BY(i) - 0.5 lh` replace `BY(i)` on the way back.
- On selected notes a dashed middle line, Travel's (1 px, 3 on 3 off), at alpha **0.9** (0.7 would be 2.8:1 in light).
- On the primary note, small letters "R" and "L" in the lane's colour, `Theme::px (9, bold)`, centred 9 px after the note's end, R at the
  band's top + 3, L at the note's line - 4. Only in mode 0 and only when the row height is 12 px or more. Add their area to `overlayBounds`.

**In the other modes** both join `kSoundLanes` (order: amp, vib, tone, formant, hollow, drive, pan) as faint ribbons. At their defaults both
have no area, so no older snapshot or roll test changes. Pan uses its middle-line fill there too. No middle line, no letters.

**Gestures** (one line per rule; everything not named is as for Volume):

| Gesture | Drive | Pan |
|---|---|---|
| double-click the line / a node / a filled diamond | adds a node / deletes it / straightens | the same |
| drag a node | free; the bottom is exactly 0.0 dB | snaps to the centre within 0.05 (about 2 px, L 10 to R 10) |
| hold Shift while dragging | no difference | free, no snap (Pitch's and Travel's rule) |
| drag several picked nodes | free | free, no snap (as Travel) |
| back to the default | the arrow menu, Reset | the arrow menu, Reset |

Formant has no snap today; Pan follows Pitch and Travel, which do. In `RollGestures` node drag, next to Travel's branch:
`else if (d.lane == LaneId::pan && ! mods.shift && std::abs (v - 0.5) < 0.05) v = 0.5;`

**Value text** (`formatLane`, so drag tag, inspector, Copy / Paste, Walk and drawers all get it):
- Drive: `fmtDb (v * 24)`: "+12.0 dB", at 0 "0.0 dB".
- Pan: p = jsRound ((v - 0.5) * 200). 0 -> "C"; p < 0 -> "L 40"; p > 0 -> "R 40"; ends "L 100", "R 100".

**Typed** (`laneValueFromText`; `clean` lower-cases first):
- Drive: a number is dB, "12", "+12 dB"; clamped 0..24. Else "Type how much drive to add in dB, for example 12".
- Pan: "l 40", "40 l", "left 40", "-40" = left; "r 40", "right 40", "40", "+40" = right; "c", "centre", "center", "middle", "0" = centre;
  "l" or "left" alone = L 100, "r" or "right" alone = R 100. Else "Type a side, for example L 40, R 40 or C".

Walk's first values (`walkDefaults`): Drive { 0.0, 0.6 }, Pan { 0.2, 0.8 }.

## 3. The Shape tab

**Where:** second, right after Sample. Tab names: Sample, **Shape**, Macros, Note settings, Slides, Copy / Paste, Mod wheels, Sound, Diagnostics.
Shape is 51 px wide (76..127) and the row ends at 633 instead of 582. The zoom buttons start at 700 when W is 900: **nothing gives way.**
`kTabIds` gets "shape" at index 1; tabs are saved by name, so old projects open right. The `...Tab` constants in MainView.h shift by one.

**One row, 72 px high, pane 84 px.** At 1100 x 680 it fits whole beside the pattern strip and leaves the roll more room than any other tab.
Three groups; each starts with a small title (label style) over its non-knob control. All knobs are `SampleKnob` (undo, typing, hints, dimming).
x is from the panel's inner left edge (window x - 20); flow gap 6, separators are `TabPanel::separator()`.

| Item | Control | x | width | colour |
|---|---|---|---|---|
| ENVELOPE + picture | new `EnvelopePicture` | 0 | 82 | lane-amp |
| Attack, Decay, Sustain, Release | SampleKnob x 4 | 88, 158, 228, 298 | 64 each | lane-amp |
| line | separator | 368 | 9 | |
| DRIVE CHARACTER over the choices | new `DriveStack` | 383 | 230 | |
| Drive | SampleKnob | 619 | 64 | lane-drive |
| Harmonics | SampleKnob, bipolar | 689 | 77 | lane-drive |
| Mix | SampleKnob | 772 | 64 | lane-drive |
| line | separator | 842 | 9 | |
| FILTER TYPE over the box | new `FilterStack` | 857 | 104 | |
| Resonance | SampleKnob | 967 | 75 | lane-tone |

Total 1042 of 1060. At W 900 (852 inside the scroll bar) the first row ends at 851 with the second line; FILTER TYPE and Resonance are row 2
(x 0 and 110), one scroll down; panel height 162, pane 84, and the pattern strip gives way by today's own rule. With notes selected at
900 x 560 the tabs fold, as they do today for every tab.
Knob colours tie the tab to the lanes: blue = Volume, red = Drive, orange = Tone, as on the Macros tab.

**DriveStack** (230 x 72): title at y 0..16 (`Caption` label); Character `SegmentedControl` without caption at y 17..43: Soft 38, Tape 41,
Harmonic 70, Hard 42, Fold 39. Then y 46..72: `ParamToggle` "Auto Gain" x 0..71; `SegmentedControl` caption "Quality" x 77..221: Off 33, 2x 28, 4x 28.
**FilterStack** (104 x 72): title at 0..16; `ChoiceBox` without caption at y 23..49 (on the dials' line), 104 wide: Low-pass, Band-pass, High-pass.
A box, because three buttons need 211 px and the row would not fit.

**EnvelopePicture** (82 x 72): title at 0..16; box y 17..71, fill `roll`, 1 px `line` outline, corner 4. Inside: left x 3, usable width 76, bottom y 68, height 46.
- s(t) = clamp (log2 (1 + t / 8) / log2 (1251), 0, 1), t in ms. Attack width 2 + 20 s(A). Decay width 0 when Sustain >= 99.5 %, else 4 + 18 s(D).
  Release width 4 + 20 s(R). The flat Sustain part takes the rest (never under 8 px).
- Ribbon in lane-amp at a-act, line 1.6 px lane-amp. Attack straight; Decay and Release 24 points each from the ENGINE's own curve function
  (AmpEnvelope), so the picture cannot disagree with the sound. A dashed `dim` line (2 on, 3 off) where the note ends.
- Redraws only when one of the four values changed. Not draggable. The times are squeezed, so it is a shape, not a ruler.

**Readouts and typing** (one formatter each in `ParamText`, so Cubase shows the same):

| Value | Reads | Typed | Double-click | Drag |
|---|---|---|---|---|
| times | under 10 ms one decimal, no ".0": "0.5 ms", "8 ms"; then "120 ms"; from 999.5 ms "1.20 s"; from 9.995 s "12.0 s" | "120", "120 ms", "1.2 s", "1.2 sec" (a bare number = ms) | 8 / 300 / 60 ms | logarithmic; steps 0.5 below 10 ms, 1 below 100, 5 below 1 s, 50 above; Shift = fine |
| Sustain, Mix, Resonance | "50%" | "50", "50%" | 100% / 100% / 0% | 1 % |
| Drive | "12.0 dB" (no plus: it is not a change) | "12", "12 dB" | 0.0 dB | 0.5 dB |
| Harmonics | "all even", "70% even", "even + odd", "70% odd", "all odd" | those words, "even", "odd", or 0..100 (100 = all odd) | even + odd | 1 %, sticks to the middle within 2 % |

"50%" has no space because every knob today reads so ("25%"). `fmtMs` stays as it is for the old knobs (it would print 0.5 ms as "1 ms").
`parseMs` reads "2 sec" as 2 ms today: accept s, sec, second, seconds in the new parser.

**Dimmed** (today's Fader: 0.42, 0.6 under the mouse; still usable, so a setting can be prepared). New rules in SampleTabRules:

| Control | Dim when | The hint then ends with |
|---|---|---|
| Decay | Sustain >= 99.5 % (so by default) | "Decay falls to the Sustain level, and Sustain is at 100%. Turn Sustain down to hear it." |
| Harmonics | Character is not Harmonic | "Only the Harmonic character uses it. Pick Harmonic to hear it." |
| Harmonics, Mix, Auto Gain, Quality | nothing is driven | "Nothing is driven yet. Turn up Drive, or draw a Drive line on a note (9)." |
| Filter Type, Resonance | the filter is fully open everywhere | "Every note's Tone line is fully open, so the filter does nothing. Draw the Tone lines lower (5) to hear it." |

- "Nothing is driven" = the Drive knob is 0, every note's Drive line in this pattern is flat 0 with no pattern or random, the live template's too, and no
  mod wheel moves Drive. "Fully open" = `toneAllOpen`, the Tone macro and offset not below centre, and no wheel moves Tone.
- Character never dims: it is the first thing to pick. With both Harmonics rules true the "nothing is driven" words win.
- The four envelope knobs' pictures and Attack, Sustain, Release, Drive never dim.
- **The last row is new and matters:** every note starts with Tone fully open, so a new user turns Resonance up and hears nothing. The dimming says why.

Undo names: "Attack", "Decay", "Sustain", "Release", "Drive", "Harmonics", "Drive Mix", "Resonance", "Drive character: Tape", "Drive quality: 4x",
"Auto Gain on" / "off", "Filter type: High-pass".

## 4. Words

Mode buttons (tooltips by today's pattern): "Draw Drive on the notes (notes stay put)", "Draw Pan on the notes (notes stay put)".

**Mode hints:** today's lane line as it is ("DRIVE (9): notes are locked, only Drive changes ..."), and at its end:
- Drive: " · up = more dirt, up to +24 dB on top of the Drive knob (Shape tab); on the note's line = nothing added"
- Pan: " · the middle = centre, up = right, down = left; nodes snap to the centre (hold Shift for free)"

**Try this:**
- 9: "Shapes ▸ Decay: each note starts dirty, then cleans up."
- 0: "Pattern ▸ Squiggle at 1/4: each note swings between left and right."

**Menus:** `laneMenu` builds everything from the lane's name ("Drive on 4 notes", "Remove pattern / random"): no new words. The live-template tooltip
lists lanes as examples; leave it.

**Shape tab** (the text after the name; `knobHint` adds " Drag up or down (Shift = fine), double-click = reset, click the value to type it."):

| Control | Tooltip and hint |
|---|---|
| the picture | "The shape of every note: Attack up, Decay down to Sustain, hold, then Release after the note ends (the dashed line). Long times are squeezed to fit." |
| Attack | "How long each note takes to reach full level. Short = a sharp start, long = it fades in. A piece of a divided note uses at most a quarter of the piece." |
| Decay | "How long the sound takes to fall from full level to the Sustain level." |
| Sustain | "The level a note holds until it ends. 100% = it stays at full level. The Volume line works on top of this." |
| Release | "How long the sound rings on after a note ends. Its lines stay at their last values." |
| Drive | "Pushes the sound into saturation: warm at first, then dirty. Each note's Drive line (9) adds to this." |
| Harmonics | "Which overtones the Harmonic character adds. Left = even (warm, like an octave), right = odd (hollow and buzzy)." |
| Mix | "How much of the driven sound you hear. 100% = all of it, lower = some of the clean sound with it." |
| Auto Gain | "Keeps the loudness about the same as you turn Drive up, so you hear the colour and not just more volume." |
| Resonance | "A peak where the filter cuts: a little adds bite, a lot whistles and quacks. In Band-pass it makes the band narrower. Move the Tone lines (5) to sweep it." |

Choices (a tooltip for each segment; the filter's three go in the box's tooltip as three lines):
- Soft "Rounds the sound off gently. Warm, never harsh." · Tape "Like pushed tape: thick, with softer highs." · Harmonic "Adds new overtones instead of
  squashing the sound. Harmonics picks which." · Hard "Cuts the tops off flat. Loud, bright and aggressive." · Fold "Folds the wave back on itself. Metallic and wild at high Drive."
- Quality caption "How cleanly the drive is worked out. It never delays the sound." · Off "No clean-up: lightest on the computer, can sound rough on high notes." ·
  2x "Clean for most sounds." · 4x "Cleanest, best for high notes and hard drive. Uses the most computer power."
- Low-pass "Low-pass: keeps the lows. Lower Tone lines = darker." · Band-pass "Band-pass: keeps a band around the Tone line. The middle of the sound, like a telephone." ·
  High-pass "High-pass: keeps the highs. Lower Tone lines = thinner."

"Like pushed tape: ... softer highs" and "quacks" describe what the engine design promises; if a character lands differently, change the words, not the sound.

## 5. Colours

Two new tokens, appended AFTER chip-warn-txt (77 -> 79): `lane-drive`, `lane-pan`. shell.html has 77 and stays the prototype's, so the theme test compares the
first 77 with the fixture and checks the last two for contrast only. `kNumTokens`, `laneToken`, MainView's `laneTok`, `KnobColour` follow.

The plan's four colours all pass 3:1. Two are too close to a neighbour (dE2000; today's closest pairs, Formant / error red and Tone / playhead, are 9 to 11):

| Token | Plan | Use | Lowest contrast on the rows | Closest neighbours, dE before -> after |
|---|---|---|---|---|
| lane-drive dark | #ff3b3b | **#ff3a2a** | 4.49 (root row) | error red 9 -> 13, Formant 19 -> 23, playhead 21 -> 19 |
| lane-drive light | #c81e1e | **#b81d12** | 5.22 (#e3e6ee) | error red 12 -> 16, Formant 20 -> 23, playhead 22 -> 22 |
| lane-pan dark | #a9b8d0 | **#9fb4e0** | 7.69 (root row) | dimmed text 10 -> 14, Volume 18 -> 15, grid bar 31 -> 32 |
| lane-pan light | #5d6b82 | **#4d648c** | 4.78 (#e3e6ee) | dimmed text **5** -> 11, Volume 14 -> 12, grid bar 20 -> 24 |

- On #18191c Drive 4.93, Pan 8.44; on #eef0f5 5.72 and 5.24; on the strip #e8ebf6 5.48 and 5.02, dark strip #1c2046 4.38 and 7.50.
- Ink on a lit button: #111 on Drive 5.3, on Pan 9.1; white on light Drive 6.5, on light Pan 6.0.
- Line of an unselected note (alpha 0.65, today's rule): Drive dark 2.6, Pan light 2.6. Under 3, but so are today's Volume (2.9 dark, 2.4 light) and Tone (2.1 light).
  Leave the rule; it belongs to all lanes.
- For red-weak eyes (simulated) Drive keeps 3.0:1 on the dark row, but red and the orange playhead come close (dE 7, green-weak): the playhead stays a 2 px upright line with a
  triangle, and no Drive line is upright, so shape tells them apart.
- Shape tab: labels (dim on panel2) 6.5 dark, 4.7 light; the envelope's line on `roll` 5.9 and 4.6. Dimmed controls fall under 3:1, as every dimmed control does today.
- Already so before M8.6: light Tone, Sample and playhead are 2.87:1 on the out-of-scale row (#e3e6ee); the test looks only at #eef0f5 and #e8ebf6. Not this milestone's job.

## 6. Pictures the builder makes (test_m86_snapshots.cpp, whole window)

| File | State | Look for |
|---|---|---|
| m86_drive_dark, _light | 1100 x 680, mode 9, tabs folded; one note with 3 nodes, one Decay, one pattern, one flat | one mode row, Drive lit; "DRIVE (9)" in the hint; flat note shows no red; red not taken for the playhead |
| m86_pan_dark, _light | mode 0, dragging a node at L 40 | fill from the middle; R above, L below; tag "L 40"; a centred note has no block; hint "PAN (0)" |
| m86_build_all_lanes_light | mode 1, notes with drawn Drive and Pan | both faint ribbons there; notes at default look as in roll_build_light_100 |
| m86_shape_default_light | 1100 x 680, defaults | one row, no scroll bar; Decay, Harmonics, Mix, Auto Gain, Quality, Filter type and Resonance dim; picture a block with steep sides |
| m86_shape_used_dark, _light, _dark_200 | 120 ms, 450 ms, 50%, 1.20 s; Harmonic, 12.0 dB, 70% even, 80%; Resonance 35%, Tone lines drawn | nothing dim; no text cut ("HARMONICS", "even + odd"); the picture's four parts |
| m86_shape_hint_dark | the mouse on dimmed Resonance | the whole reason readable over the hint bar |
| m86_narrow_dark, _light | 900 x 560, mode 0, Shape open | row 2 starts with Sample and its chips; Nodes left of Freehand; envelope and Drive whole; scroll bar |
| m86_narrow_clear_light | 900 x 560, Clear all pressed once | "Click again" clear of Kits |
| m86_mode8_dark | mode 8, Heads | the joined chips: the lit one filled, one 2 px line between neighbours |

Checks that need no eyes: the mode row is one row at W 1100 and two at 900; no mode item, tab or selection-row button overlaps another at 900 (also while asking);
the Shape pane is 84 px at 1100 x 680; the top row's 9 and 0 pick modes 9 and 10, and the number pad's 9 and 0 do what they did before; every Shape readout, typed back, gives the same value;
older roll snapshots at default lanes change only in the mode and selection rows.
