# NOTES-M9: the release

One section per part (R1 to R4, then Fix). Each part keeps its Progress list current. The decisions are in plan 7.13.

## R1: The machinery of a release

Branch `m9-machinery`. No sound changes: every render, hash and golden figure is as it was.

### Progress

- Done: version 1.0.0 and the build's kind; the label, the diagnostics page, the copied report.
- Done: the fingerprint script with its writer and test; `Tests/Fingerprints.h` is empty until R4.
- Done: the six files of version 1.0, with their writers and test; none is committed until R4.
- Done: the light theme's three tokens.
- Done: `tools/check-params.js`, `tools/release-check.js`, their test; the release job and the rehearsal.
- Done: a trial of all of R4's steps (see below), and a rehearsal.
- The merge: after M8.6 S4 is on main, by fast-forward once the rebased head is green. If you read this on main, that is done and R1
  has nothing open.

### Where things are

- `Source/core/Version.h` and `.cpp`: `buildName` ("1.0.0" or "Test build 1.0.0") and `buildNameWithCommit`. CMake gives
  `STRANDLOCK_RELEASE` and `STRANDLOCK_COMMIT` to `Version.cpp` alone, so a new commit compiles one file again.
- `.github/workflows/build.yml`: the job `release`, and the input `rehearse_release`.
- `tools/README-release.md`: every step for the architect. `tools/test-release-tools.js`: the test of both tools (42 checks).
- `Tests/FingerprintScript.h`, `Tests/Fingerprints.h`, `Tests/plugin/test_fingerprints.cpp`.
- `Tests/plugin/ReleaseStates.h` (the recipes and `kPlayed`), `Tests/plugin/test_release_states.cpp`.
- `Tests/support/Release.h`: `isCandidate()`. `Tests/plugin/test_version.cpp`: the names, and the label's place.

### Decisions

1. **The label had no room at 900 px.** Up to M8.6 it was simply not shown there. Now it stands small under the wordmark when the
   right end is too narrow, so every picture of the window tells the build. It is 68 px wide there and has 122.
2. **Both kinds are built on every push.** The sanitizer build is compiled with `STRANDLOCK_RELEASE` on. Nobody gets that build. The test
   `buildNames` checks each build against CI's own environment: a tag must give a release, anything else a test build.
3. **The report's first line** is "StrandLock diagnostics report: Test build 1.0.0 (abc1234)". Two older tests that named the version
   were changed for it (`test_diag.cpp`, `test_editor.cpp`). No other older check changed, but for the theme test (6).
4. **The three frozen things hang together.** Once `docs/parameters-v1.json` is there, or a `v*` tag is built, a missing fingerprint
   table or state file is a failure and not a "none yet". So R4 commits all of them at once.
5. **`check-params.js` on a tag** also fails when a parameter would be released without being frozen. Names, texts and notes may change.
6. **The light tokens.** NOTES-M2's figures (2.53 to 2.92) were met by the M3 fix pass for the black keys' row and the strip. Two more
   kinds of row are drawn: out of the scale (#e3e6ee) and the root (#ece5fb). There the three were 2.87 to 2.93. Now: Tone #be7200,
   Sample #a17f33, playhead #d26500, each 3.00:1 on the darkest row, in the prototype's hue. The theme test measures all four rows and the strip.
   Not touched, because decision 10 names only three: Pitch (2.73 on the darkest row) and Hollow (2.46) are the prototype's own.
7. **Velocity 0.8 is MIDI 102** in the fingerprints (0.803): a host cannot send 0.8 itself.
8. **Bypass is at its default in `everything`**: no project holds it (plan 3).
9. **The token that CI's jobs get may only read**, except in the release job.
10. **The release job never replaces a release.** With a draft for the tag there already, it stops and says so.
11. **The state files hold the CI computer's folder** as the path of their sound. That is what a real project does too, and the test needs a
    file that is not there.
12. **A file made on Windows is compared on Linux without the last bits** of notes and nodes (1e-9): the built-in clip is worked out with sin and
    pow, which the two round differently. On the platform that made it, and in memory, every bit counts.

### What the trial showed

R4's steps were done once on this branch, on a commit that was dropped again. The tables of two Windows runs were the same, number
for number. Linux compared 4800 of 4800 numbers and none was off by more than 0.1 %. All six files loaded on both platforms, saved
again byte for byte, and played their hashes. The trial found two things: the last bits of decision 12, and that the program `zip` reads its options from a variable called ZIP. It also
showed that a red Linux job stops the release job (run 51546094485: skipped). The trial was made before
M8.6 S3 and S4 were merged in, so its tables and hashes are not to be used again. Runs: 51546094485 (red, the last bits) and 51550940245 (both
build jobs green, the zip step red).

### Hand-off for R4

- Follow `tools/README-release.md`, section 1. It is one commit: `Tests/Fingerprints.h`, six `v1_0_*.bin`, `kPlayed`,
  `docs/parameters-v1.json`. Wait for R3 first: 12 new presets change the tables (20 presets x 3 notes x 200 numbers, about 220 KB of text).
- The recipes iterate `kNumParams` and `kNumLanes`, so M8.6's new parameters and lanes are in the files by themselves. R3's clip
  presets are not used by them.
- `everything` and `kit` play the same hash, because they hold the same instrument. The four files with their own sound play the same hash on
  both platforms; `defaults` and `clip` do not, because they use the built-in sound, which each platform works out for itself.
- A new preset has to sound at C1, C3 and C5 (its loudest 40 ms above 0.001), or `fingerprintsMatch` fails.
- For R2: the M3 section of `docs/CUBASE-CHECKLIST.md` (step 1) still quotes "(test build: Tape, Voice, Cloud and Lock engines)". The line now
  says "Test build 1.0.0" and the commit.

## R2: the README, the short test and the release notes

Branch `m9-readme`. No code is changed here, so no sound and no test changes.

### Progress

- Done: `README.md`; `docs/release-notes/v1.0.0.md`; `docs/CUBASE-CHECKLIST.md`'s first section "Before the release: 20 minutes" (15 steps) and M6's old step 4
  taken out; the table below.
- Pictures: `docs/images/` holds four of CI's own snapshots (see below).
- Done, by R4: the table looked up again on the finished build, with rows for BARS and the presets (102 rows).
- Done: checked again on M8.6 S4 as it was on main then (81b2d50): the Drive knobs, the Drive and Pan lines, modes 9 and 0, the number pad and the Keys message. All 98 rows of the table have their lines there. Next: nothing in this part.

### What the architect should know

- **A box for the length of a pattern was missing; R5 added it** (BARS, 1 to 32, on the pattern strip; see R5 below). README sections 4, 10 and 15, the
  release notes and step 9 of the short test tell of it. `Clip::loop` still has no control: every pattern made here goes round.
- **NOTES-M8.5's README list says a pattern "plays once when its loop is off".** That switch has no control either, so the README leaves it out.
- **The light theme's lines (plan 7.13, decision 10) are already dark enough.** NOTES-M2, R2-4, gives 2.53 to 2.92:1, but those were the colours before
  M2's fixes. Today's are #d86700 (playhead), #c37500 (Tone) and #a68234 (Sample). Measured on the ground each stands on: 3.47:1 on the light rows
  (#fbfbfd), 3.14:1 on the darker rows (#eef0f5) and 3.01:1 on the strip (#e8ebf6), and `test_theme.cpp` gates it. What is still under 3:1: these three on
  the rows of the key's root (#ece5fb, 2.93) and outside the bars (#e3e6ee, 2.87); Hollow (#0fa0c2) at 2.70 and Pitch (#0b9e74) at 2.99 on the darker rows.
  Nobody has asked for those two; it is the architect's choice.
- **A report can hold folder names.** Copy report writes Cubase's path, so the README asks people to read the text before they paste it.
- **What the README does not count.** It names no number of built-in presets, so R3's new ones do not make it wrong. It names Pluck Decay (2 bars).
- **What only Cubase can tell** (Quick Controls, Chase Events, dragging a slot) is worded so that it holds either way. ASIO-Guard's behaviour on a
  record-enabled track, the menu names of Cubase and the Stop key of the number pad are Cubase's, not ours: no line of code proves them.

### The pictures

Taken again by R4 from run 51585507801 (green, commit e96eda9, with the Bars box): `window-dark.png` is `strandlock_dark_100.png`, `window-light.png` is `strandlock_light_100.png`, `lane-drive.png` is `m86_drive_dark.png`, `shape-tab.png` is `m86_shape_used_dark.png`. Each is under 125 KB, and each was looked at.

They say "Test build 1.0.0" at the top right, as every build without a tag does.

### Decisions

- **M6's step 4 is gone, and the steps after it have moved up by one** (5 to 14 are 4 to 13 now). M7's step 9 had a sentence about it, which went too.
- **"Lines" and not "lanes".** The README calls a lane a line, because that is what one sees. The words on the buttons (Copy lanes) stay as they are.
- **Three rules for fine steps** are told as two: Shift on the Sample and Shape tabs; Ctrl on Macros, Sound and the three Region knobs.

### Every statement of the README, and what proves it

The numbers are the README's sections. The places are lines of the code at this commit; a script looked each one up by its text. A file without a folder at its start is under `Source/`.

| Section | Statement | Where |
|---|---|---|
| 1-2 | The artifact is StrandLock-VST3-Windows; the release zip is StrandLock-<tag>-Windows-x64.zip | `.github/workflows/build.yml:135`, `tools/release-check.js:34` |
| 1-2 | VST3, an instrument, vendor Kalan Hatton | `CMakeLists.txt:106`, `CMakeLists.txt:109`, `CMakeLists.txt:101` |
| 3 | A new StrandLock opens on the Strand Demo and the saw that opens up | `PluginProcessor.cpp:36`, `sounds/StarterSounds.h:46` |
| 3 | A dropped file loads as the sound; WAV, AIFF, FLAC, MP3, OGG | `PluginEditor.cpp:227`, `doc/SampleManager.cpp:379`, `CMakeLists.txt:81`, `CMakeLists.txt:82`, `CMakeLists.txt:83` |
| 3 | Browse...; suggested parts and "Use A2 as the root" above the waveform | `ui/strip/WaveStrip.cpp:74`, `ui/strip/PartChips.cpp:187`, `ui/strip/PartChips.cpp:19` |
| 3 | Clear all asks for a second click | `ui/MainView.cpp:320` |
| 3 | A Tone line starts at the top, so the note is open | `core/Lanes.h:39` |
| 3 | Undo keeps 200 steps | `model/History.h:22` |
| 4 | Rec, Undo, Redo, Light/Dark, Keys, Grid 1/4 to 1/32 or Free, UI Scale 75 to 200 | `ui/MainView.cpp:234`, `ui/MainView.cpp:54`, `ui/MainView.cpp:51`, `ui/MainView.cpp:276` |
| 4 | The arrow on a mode button: shapes, patterns and random | `ui/MainView.cpp:144` |
| 4 | The selection row: Kits, Clip presets, Nodes, Freehand, Slide into..., Multi | `ui/MainView.cpp:346`, `ui/MainView.cpp:343`, `ui/MainView.cpp:337`, `ui/MainView.cpp:339`, `ui/MainView.cpp:341`, `ui/MainView.cpp:658` |
| 4 | The tabs and their order | `ui/MainView.cpp:40` |
| 4 | A click on the open tab folds the panel | `ui/MainView.cpp:367` |
| 4 | A faded control still works and says why | `ui/SampleTabRules.cpp:150`, `ui/tabs/SampleTab.h:98` |
| 4 | The window can be made bigger | `PluginEditor.cpp:51` |
| 5 Keys | Off: every key goes to Cubase. On: all but Space and the number pad's 0 stay | `ui/KeyRouter.cpp:71`, `ui/MainView.cpp:278` |
| 5 all | Click selects; Ctrl or Multi adds or takes out | `ui/roll/RollGestures.cpp:310`, `ui/roll/RollGestures.cpp:964`, `ui/roll/RollGestures.cpp:970` |
| 5 all | A box on empty space: Shift adds, Ctrl toggles | `ui/roll/RollGestures.cpp:820`, `ui/roll/RollGestures.cpp:625` |
| 5 all | A click on empty space lets go | `ui/roll/RollGestures.cpp:933` |
| 5 all | Wheel scrolls, Shift sideways, Ctrl zooms at the pointer; over a selected note in Build it divides | `ui/roll/RollView.cpp:956`, `ui/roll/RollView.cpp:982`, `ui/roll/DivideGesture.cpp:34` |
| 5 all | H-, H+, V-, V+ | `ui/roll/RollView.cpp:20` |
| 5 all | A key of the piano plays while it is held | `ui/roll/PianoStrip.cpp:87` |
| 5 keys | 1 to 9 and 0; the number pad 1 to 8 only | `ui/KeyRouter.cpp:14` |
| 5 keys | Ctrl+Z, Ctrl+Shift+Z, Ctrl+Y, Ctrl+C, Ctrl+V, Ctrl+D, Ctrl+A | `ui/KeyRouter.cpp:38`, `ui/KeyRouter.cpp:40`, `ui/KeyRouter.cpp:42`, `ui/KeyRouter.cpp:44`, `ui/KeyRouter.cpp:46`, `ui/KeyRouter.cpp:48` |
| 5 keys | Delete, Backspace, Esc, B, N | `ui/KeyRouter.cpp:54`, `ui/KeyRouter.cpp:56`, `ui/KeyRouter.cpp:61`, `ui/KeyRouter.cpp:63` |
| 5 keys | B works in Build and Pitch | `ui/roll/RollGestures.cpp:1196` |
| 5 keys | The playing keys, from C3 (60); Z and X change the octave | `ui/LiveKeys.cpp:27`, `ui/LiveKeys.h:65`, `ui/LiveKeys.cpp:56` |
| 5 keys | Ctrl+C copies lines, not notes; Copy notes is on the Copy / Paste tab | `ui/tabs/CopyPasteTab.cpp:68`, `ui/tabs/CopyPasteTab.cpp:75` |
| 5 Build | Double-click makes a note of one beat, and the drag sets its end | `ui/roll/RollGestures.cpp:598`, `ui/roll/RollGestures.cpp:620` |
| 5 Build | A drag moves every selected note | `ui/roll/RollGestures.cpp:574` |
| 5 Build | End dots of selected notes: sideways and bend, 12 semitones, semitone steps, Shift free | `ui/roll/RollGestures.cpp:447`, `ui/roll/RollGestures.cpp:1145`, `ui/roll/RollGestures.cpp:1153` |
| 5 Build | Shift+click: the earlier note slides into the later one; again removes it | `ui/roll/RollGestures.cpp:992`, `ui/roll/RollGestures.cpp:1003` |
| 5 Build | The slide diamonds: length and curve | `ui/roll/RollGestures.cpp:780`, `ui/roll/RollGestures.cpp:793` |
| 5 Build | The right-click menu | `ui/roll/RollGestures.cpp:1572`, `ui/roll/RollGestures.cpp:1573`, `ui/roll/RollGestures.cpp:1579`, `ui/roll/RollGestures.cpp:1609`, `ui/roll/RollGestures.cpp:1629`, `ui/roll/RollView.cpp:546` |
| 5 lines | Double-click the line adds a node; on a node deletes it; first and last stay | `ui/roll/RollGestures.cpp:1028`, `ui/roll/RollGestures.cpp:362`, `ui/roll/RollGestures.cpp:368` |
| 5 lines | A segment diamond curves; a double-click straightens it | `ui/roll/RollGestures.cpp:764`, `ui/roll/RollGestures.cpp:429` |
| 5 lines | Freehand turns into nodes on release | `ui/roll/RollGestures.cpp:941` |
| 5 lines | Nodes: a box picks, a drag moves them all; Shift adds, Ctrl toggles | `ui/roll/RollGestures.cpp:839`, `ui/roll/RollGestures.cpp:831` |
| 5 lines | The menu shows a shape on the notes first (the ghost) | `ui/roll/LaneMenu.cpp:48` |
| 5 lines | The Value box takes real units; L 40 | `ui/roll/Inspector.cpp:258`, `ui/roll/InspectorText.cpp:734` |
| 5 modes | Pitch: +-12 semitones, semitone steps, Shift free | `ui/roll/RollGestures.cpp:744` |
| 5 modes | Drive: bottom adds nothing, top 24 dB on top of the knob | `core/Lanes.h:56`, `ui/HintBar.cpp:86` |
| 5 modes | Pan: middle centre, up right, down left, snaps, Shift free | `ui/HintBar.cpp:88`, `ui/roll/RollGestures.cpp:752` |
| 5 modes | The names and keys of the ten modes | `core/Lanes.h:74` |
| 5 modes | What to try: the tips for modes 3 to 7 and 9 | `ui/HintBar.cpp:122`, `ui/HintBar.cpp:127` |
| 5 Sample | Travel, Heads, Grain, Refresh | `ui/HintBar.cpp:24`, `ui/HintBar.cpp:27`, `ui/HintBar.cpp:29`, `ui/HintBar.cpp:31` |
| 5 Sample | Travel nodes hold on to 1/8x back, stopped and 1x; Shift free | `ui/roll/RollGestures.cpp:748` |
| 5 Sample | More heads do not get louder; Grain does nothing in Tape | `ui/SampleTabRules.cpp:630`, `ui/HintBar.cpp:141` |
| 5 wave | Drag, edges, bar, hold, short click, wheel, Shift+wheel | `ui/strip/WaveStrip.cpp:816`, `ui/strip/WaveStrip.cpp:903`, `ui/strip/WaveStrip.cpp:874`, `ui/strip/WaveStrip.cpp:948`, `ui/strip/WaveStrip.cpp:981` |
| 5 knobs | Ctrl is fine on the sliders of Macros and Sound, and on the three Region knobs | `ui/Controls.cpp:147`, `ui/tabs/SampleTab.cpp:361` |
| 5 knobs | Shift is fine on the Sample and Shape knobs; double-click resets; the value takes typing | `ui/tabs/SampleControls.cpp:548`, `ui/tabs/SampleControls.cpp:557`, `ui/tabs/SampleControls.cpp:220` |
| 6 | The shapes | `model/Shapes.h:38` |
| 6 | Each note, Across | `ui/roll/Drawers.cpp:1214`, `ui/roll/Drawers.cpp:1215` |
| 6 | Pattern 1 bar to 1/64, triplet and dotted, rides on the drawing | `ui/roll/SelectionBar.cpp:1233`, `core/Rates.h:57` |
| 6 | Random stays the same until Re-roll; Turn into nodes; Connect; the Tools | `ui/roll/SelectionBar.cpp:1234`, `ui/roll/SelectionBar.cpp:1289`, `ui/roll/SelectionBar.cpp:1235`, `ui/roll/SelectionBar.cpp:1236` |
| 6 | Walk has Start in the sound | `ui/roll/Drawers.cpp:817` |
| 6 | Slides by themselves; own settings of a note | `ui/tabs/SlidesTab.cpp:108`, `ui/tabs/NoteSettingsTab.cpp:35` |
| 7 | Tape, Voice, Cloud, Lock | `ui/tabs/SampleTab.cpp:282`, `ui/tabs/SampleTab.cpp:283`, `ui/tabs/SampleTab.cpp:284` |
| 7 | Try Cloud and the other suggestions | `ui/SampleTabRules.cpp:456` |
| 7 | The six motions | `ui/tabs/SampleTab.cpp:298`, `ui/tabs/SampleTab.cpp:300`, `ui/tabs/SampleTab.cpp:303` |
| 7 | The Freeze pad (4 heads, Spray, a click on the waveform) | `ui/HintBar.cpp:177`, `ui/HintBar.cpp:193` |
| 7 | Eight recipes, Dice, pins, Preview | `ui/tabs/SampleTab.cpp:62`, `ui/tabs/SampleTab.cpp:42`, `ui/tabs/SampleTab.cpp:49` |
| 7 | Up to 32 voices | `docs/parameters.json:47` |
| 7 | The Sound tab | `ui/tabs/SoundTab.cpp:124`, `ui/tabs/SoundTab.cpp:178`, `ui/tabs/SoundTab.cpp:97`, `ui/tabs/SoundTab.cpp:111` |
| 7 | Keep the sound: 20 MB, 50 MB, the Region | `ui/tabs/SoundTab.cpp:198`, `doc/SampleManager.h:321`, `PluginProcessor.cpp:1749`, `PluginProcessor.cpp:1864` |
| 7 | Locate sample... | `ui/SoundBanner.cpp:15` |
| 8 | The envelope and its ranges; Release up to 20 s | `docs/parameters.json:52`, `docs/parameters.json:55`, `ui/SampleTabRules.cpp:760` |
| 8 | The five characters, in words | `ui/tabs/ShapeTab.cpp:22`, `ui/tabs/ShapeTab.cpp:26` |
| 8 | Drive, Harmonics, Mix, Auto Gain, Quality | `ui/SampleTabRules.cpp:777`, `ui/SampleTabRules.cpp:786`, `ui/SampleTabRules.cpp:796`, `ui/tabs/ShapeTab.cpp:28`, `ui/tabs/ShapeTab.cpp:32`, `ui/tabs/ShapeTab.cpp:33` |
| 8 | The filter types and Resonance; an open Tone line | `ui/tabs/ShapeTab.cpp:14`, `ui/SampleTabRules.cpp:732`, `ui/SampleTabRules.cpp:370` |
| 9 | 1 to 128 pieces; the ladder with Shift; the badge; click divides; off the note nothing | `model/Tools.h:80`, `ui/roll/DivideGesture.h:37`, `ui/roll/RollView.cpp:1179`, `ui/roll/DivideGesture.cpp:136` |
| 9 | Typing: double-click, or digits, Enter and Esc with Keys on | `ui/roll/DivideBadge.cpp:26`, `ui/roll/RollView.cpp:1222` |
| 9 | Slice and Repeat | `ui/roll/Drawers.cpp:994`, `ui/roll/Drawers.cpp:995` |
| 10 | 16 slots and their menu | `model/Bank.h:23`, `ui/bank/PatternStrip.cpp:487`, `ui/bank/PatternStrip.cpp:488` |
| 10 | Follow song; Triggered; C-2 to D#-1; the box | `ui/bank/PatternStrip.cpp:218`, `ui/bank/PatternStrip.cpp:409`, `ui/bank/PatternStrip.cpp:411` |
| 10 | From the note; Locked to the song | `ui/bank/PatternStrip.cpp:221`, `ui/bank/PatternStrip.cpp:223` |
| 10 | The handle, six dots | `ui/bank/PatternStrip.cpp:113`, `ui/bank/PatternStrip.cpp:156` |
| 11 | What each preset holds; Undo brings notes back | `ui/PresetMenus.cpp:443`, `ui/PresetMenus.cpp:389` |
| 11 | The sound inside; Link only; the question; the Region | `ui/PresetMenus.cpp:197`, `ui/PresetMenus.cpp:126`, `ui/PresetMenus.cpp:199`, `ui/PresetMenus.cpp:201` |
| 10 | BARS: shorter keeps the notes, out of sight, silent and not selected; it works while Cubase plays; also for an empty pattern | `model/Glides.h:68`, `doc/ClipDocument.cpp:300`, `Tests/ui/test_pattern_length.cpp:165` |
| 11 | 20 sounds, by name; built-in material only; two rings of 5 and 6 s | `model/Presets.cpp:58`, `model/Presets.cpp:302`, `Tests/ui/test_preset_menus.cpp:269` |
| 11 | 18 clip presets, by name; what each shows | `model/Presets.cpp:419`, `model/Presets.cpp:661`, `Tests/engine/test_factory_presets.cpp:522` |
| 8 | The lines stand still while a note rings on | `engine/VoiceTick.cpp:199` |
| 11 | Documents\StrandLock\Presets | `state/PresetFiles.cpp:173` |
| 12 | Mod 1 starts as CC 1 on Vibrato | `core/Inst.h:149` |
| 12 | Targets, Learn CC, only live keys, Let go | `ui/tabs/ModWheelsTab.cpp:130`, `ui/tabs/ModWheelsTab.cpp:141`, `ui/tabs/ModWheelsTab.cpp:152` |
| 12 | The live template | `ui/tabs/ModWheelsTab.cpp:65` |
| 12 | Rec: keys, wheels, bend, pedal; red; press Play | `ui/MainView.cpp:265`, `ui/MainView.cpp:270`, `engine/RecTap.h:46` |
| 12 | Grid moves the starts; Free does not | `doc/Recorder.cpp:448` |
| 12 | Overdub, one Undo step for each time round | `docs/PLUGIN-PLAN.md:2369`, `docs/CUBASE-CHECKLIST.md:841` |
| 12 | No delay of its own: the reported latency is 0 | `Tests/plugin/test_plugin_type.cpp:40` |
| 13 | The eight macros and their names; the centre changes nothing | `ui/SampleTabRules.cpp:554`, `ui/tabs/MacrosTab.cpp:57` |
| 14 | Paste prototype save; a .json file; a sound of your own | `ui/tabs/SoundTab.cpp:233`, `PluginEditor.cpp:200`, `docs/PLUGIN-PLAN.md:879`, `ui/SoundBanner.cpp:21` |
| 15 | A new pattern is 4 bars; Pluck Decay is 2; BARS goes from 1 to 32 | `ui/bank/PatternStrip.cpp:264`, `PluginProcessor.cpp:878`, `model/Bank.h:72`, `model/Presets.cpp:437` |
| 15 | 10 minutes for a sound | `doc/SampleManager.h:311` |
| 15 | Late by up to about 0.35 s; fewer heads at 96 kHz | `docs/PLUGIN-PLAN.md:2379`, `docs/PLUGIN-PLAN.md:2378` |
| 15 | A Lock tail ends early | `docs/PLUGIN-PLAN.md:2154` |
| 15 | 4,096 notes over all patterns; slow near it | `model/Clip.h:32`, `doc/BankDocument.h:10`, `docs/NOTES-M4.md:625` |
| 15 | A long tail is reported to Cubase, but the locator decides | `PluginProcessor.cpp:916` |
| 15 | Preview and Cubase's Suspend option | `ui/tabs/SampleTab.cpp:51` |
| 16 | Copy report: version, host, sample rate, buffer | `diag/DiagModel.cpp:535`, `diag/DiagModel.cpp:540` |
| dev | CMake 3.22, C++20, JUCE 8.0.15 | `CMakeLists.txt:1`, `CMakeLists.txt:5`, `CMakeLists.txt:49` |

## R3: The factory presets

Branch `m9-presets`. No engine code changes here, so no sound that existed before changes.

### Progress

- Done: 12 sound presets and 6 clip presets in `Source/model/Presets.cpp`, tuned by measuring (see "How they were made").
- Done: `Tests/engine/test_factory_presets.cpp`, the menu test `presetMenusFit`, and the older tests that count presets.
- Done: the menus looked at, dark and light, at 1100 x 680 and 900 x 560.
- Next: nothing in this part.

### The new sound presets

They come after the prototype's eight, in this order. "Loudness" is against the first preset (Saw that opens up) at C3. "Tail" is the time
from the end of the note to silence. The figures are CI's (run 51558068184, and 51614442068 for the three that the fix pass changed; Linux; any later run
prints them again, `factorySoundPresetsPlay`).

| Name (id) | What it is for | Engine | What it shows off | Loudness, peak at C3 | Tail |
|---|---|---|---|---|---|
| Warm pad for a verse (verse-pad) | chords under a voice | Cloud, 4 heads | slow Attack (900 ms), long Release, a closed Low-pass | -0.2 dB, 0.65 | 2.5 s |
| Round tape bass (tape-bass) | a bass | Tape, 2 heads | Tape Drive, Low-pass with Resonance for a Tone line | -1.3 dB, 0.53 | 0.12 s |
| Glass pluck (glass-pluck) | arpeggios, bells on top | Tape | a plucked envelope (Sustain 0), Harmonic Drive, a High-pass that takes 4 dB off the note's own pitch at C3 | -4.8 dB, 0.59 | over before the key is up; 0.5 s when let go early |
| Reedy lead (reed-lead) | a melody | Voice | Harmonic Drive with even and odd overtones, Mirror | -2.2 dB, 0.57 | 0.18 s |
| Frozen choir (frozen-choir) | a wide bed that hangs in the air | Cloud, 5 heads | Freeze, octaves, 5 s Release, Soft Drive | -1.0 dB, 0.49 | 5 s |
| Drum loop to chop up (loop-chop) | Chop, Divide, trigger notes | Tape | the beat played straight, Tape Drive, a short Release | -5.6 dB, 0.34 | 0.08 s |
| Worn tape that sticks (worn-tape) | something old that hangs and goes on | Tape, 2 heads | Refresh that jumps back, 2 heads slightly out of tune, 18 dB of Tape Drive | -2.8 dB, 0.28 | 0.4 s |
| Slow riser (slow-riser) | the bars before a chorus | Cloud, 4 heads | Attack 3.5 s, fifths, High-pass, Region that holds at its end | -3.7 dB, 0.47 | 0.4 s |
| Metal drone (metal-drone) | long low notes, film | Cloud locked to the note | Fold Drive at 4x, Resonance, Mirror | -2.9 dB, 0.50 | 6 s |
| Voice on a small radio (small-radio) | an effect, an intro | Tape | Band-pass and Hard Drive | -5.6 dB, 0.40 | 0.12 s |
| Backward bells (backward-bells) | a run-up, an echo from behind | Cloud, 2 heads | Backward, reversed grains, Harmonic Drive | -4.9 dB, 0.54 | 1.8 s |
| Old church organ (old-organ) | chords, a hymn | Tape, 3 heads | octaves above and below the key, a still part of the square, Soft Drive | -1.5 dB, 0.58 | 0.35 s |

Slow riser takes 1.8 s to reach half its level, Metal drone 0.9 s, Warm pad 0.7 s and Frozen choir 0.5 s. The others are there within 0.2 s.

### The new clip presets

After the prototype's twelve. All are made with the same helper functions, stay inside their bars and hold nothing over the loop end.

| Name (id) | Bars, notes | Key | What it shows off |
|---|---|---|---|
| Drive Builds (drive-builds) | 4, 8 | A minor | the Drive line: every note goes on where the last one ended, up to 0.90 |
| Side to Side (side-to-side) | 4, 36 | C, Am, F, G | the Pan line: an arpeggio left and right, over a low note that swings |
| Scattered Pieces (scattered-pieces) | 2, 33 | D minor | Divide: 2 long notes in 32 pieces, with a random Pan (29 places) |
| Driven Slides (driven-slides) | 4, 8 | E minor | 4 linked slides with a Drive line that rises and falls |
| Squelch Line (squelch-line) | 2, 28 | A minor | a closing Tone line on every note, for a sound with Resonance |
| Trigger Riff (trigger-riff) | 2, 12 | D minor | starts on beat 1 at once and leads back to its start: for a trigger note |

### How they were made

- By measuring, not by ear. **Nobody has listened to them yet.** Each was rendered at C1, C3 and C5, held 6 s and let go, and its level, attack,
  tail and third-octave spectrum were read from CI's log and changed until they fit the name.
- Changed on the way: Drive did nothing you could hear on the first Warm pad, Glass pluck, Frozen choir and Drum loop (under 1 dB in every third
  octave). The pad now has none; the other three have more. Every Drive and every filter setting now moves a third octave by at least 1.1 dB.
- **Macros in the middle, but for Tone.** A key's own Tone is fully open, so Resonance and the three filter types would do nothing. Seven of the
  presets with a filter or a dark sound therefore set the Tone macro. The Tone lane moves on from there.
- **Squelch Line is made for Round tape bass**, whose Resonance it plays. A clip preset cannot set a sound, so on a sound without Resonance it is a plain
  Tone line.
- Auto Slide joins two notes less than 0.13 beat apart. Notes that must not slide into each other stop earlier than that, or have a slide time of 0.
- Quality is 2x, and 4x on Metal drone, because Fold makes the most treble.
- **Voice on a small radio is about 15 dB quieter at C1.** A small radio has no bass; the test allows any preset 20 dB there.
- The names have 24 letters or fewer.

### The checks

`factorySoundPresetsPlay` holds decision 7's numbers for all 20, at three keys (60 takes):

- finite: 60 of 60; highest peak before the limiter 0.90 (limit 1.5); all 20 within 6 dB of the first preset at C3 (furthest 5.6 dB);
- silent, with no voice left, when the Release is over and not before: 60 of 60; and again at C3 when the key is let go after 200 ms: 20 of 20;
- no click: the step that stands out most is 2.46 times its neighbours (limit 2.5). It is a drum hit in Beat loop scatter
  at C5, one of the prototype's own. The control turns the waveform over in one sample, and that is found in 17 of 20 presets (not in Plain saw on
  tape, Square sweep cloud and Glass pluck);
- at the key that is played (the 12 new ones): the third octave of the played note is within 12 dB of the strongest, and nothing that strong is more than
  an octave under it. 29 of 29 takes; 7 are left out by name, with the reason in the test;
- at least 3 dB apart in a third octave at C1, C3 and C5, for the 162 pairs with a new preset in them: the closest are 5.6, 6.6 and 4.9 dB apart.

Two choices in it that the architect should know:

- **Loudness is the loudest 100 ms, K-weighted.** With a plain average over the whole note, some of the prototype's own presets are 6.2 to 6.7 dB under the first,
  and those may not change. A pluck and a pad can only be compared at their loudest moment.
- **The 3 dB are not asked of two of the prototype's own.** At C5 Plain saw on tape and Evolving pad, drifting are 2.1 dB apart, and those may not
  change. The figure for all 190 pairs is printed.

`factorySoundPresetsUseTheirSettings` plays each new preset without its Drive and without its filter and asks for a difference of 1 dB. `factoryClipPresets`
holds the bars, the save and load, and what each new clip shows. `presetMenusFit` holds the menus: all 20 sounds and 18 clips in view at 680 px; at 560 px 18 of 20 sounds, and the
wheel brings the last one in.

### Earlier checks that changed

- `model/test_presets.cpp`: the first 8 and 12 equal the prototype's file, by id, order and node. Before, the whole lists did.
- `plugin/test_presets.cpp`, `ui/test_preset_menus.cpp`: 8 and 12 became 20 and 18. The prototype's eight are still compared to the bit. The new ones
  may differ from their written numbers in a float's last digit (1e-6), which some lose on the way through the host's 0 to 1.
- `plugin/test_shape_params.cpp`: only the prototype's eight set every Shape default. The 12 new ones must set their own Shape settings.
- `model/test_divide.cpp`: "no note of a clip preset has a short fade" leaves out Scattered Pieces. It is made with Divide, so its 32 pieces have one.
- `ui/test_sample_rules.cpp`: the 864 pairs are the prototype's 8 sounds and 12 clips, as its file has them.
- Tests that go through all clip presets (codec, history, saves) now take the six new ones along.

### For the README

- There are 20 sounds and 18 patterns to start from. Loading a sound keeps your notes. Loading a pattern keeps your sound.
- Want chords under a voice? Warm pad for a verse. A bass? Round tape bass. A melody? Reedy lead. Something sparkling on top? Glass pluck.
- Long and floating: Frozen choir and Metal drone. They ring for 5 and 6 seconds after you let go, so leave them room.
- Building up to a chorus: hold Slow riser for about four seconds.
- Drum loop to chop up is made for cutting: draw one long note and use Divide, or put pieces on trigger notes.
- For character: Worn tape that sticks, Voice on a small radio, Backward bells, Old church organ.
- Try Squelch Line together with Round tape bass. Try Drive Builds with any sound: it gets dirtier as it goes.
- Trigger Riff is made for a trigger note: one key starts the whole riff.
- On the Mod wheels and the Macros: the Tone macro is what opens and closes most of the new sounds.

## R5: a box for the length of a pattern

Branch `m9-bars`, from R1 on main (ae83997). The prototype has the box (Bars, `shell.html:233`, `sl-ui.js:2531`), the plan forgot it, R2 found the gap.

### Progress

- Done: BARS on the pattern strip; `StrandLockProcessor::setPatternBars`; notes past the end out of sight, silent and out of reach.
- Done: `Tests/ui/test_pattern_length.cpp` (eight tests, eight pictures `m9_bars_*`); README, release notes, short test, M3's step 1, R2's note.
- Done: rebased onto the M8.6 fix pass and R3 (a442954); the pictures of the strip and the open menu looked at, dark and light.
- Open: the merge, once CI is green on the rebased head. If you read this on main, it is done and R5 has nothing open.

### What it does

- **Place.** Second row of the strip, at its right edge: the pattern's name, then the caption BARS (the look of GRID), then the box. The name no longer
  says how many bars. In a narrow window the name gives way first; the trigger notes box stays whole.
- **The box** is the house's ComboBox: 1 to 32 in four columns of eight, no typing. A clip from an old save may be longer (up to 64): then the
  box says its number, though the menu does not have it.
- **A choice** ends a take that is running and is one undo step, "Bars", as a clip preset is. It sets `Clip::bars` and nothing else.
- **An empty pattern** takes a length too. Its slot is then in use (a chunk in the save), but it looks and reads as empty as long as it has no notes:
  no handle, no light, "(empty)" after its name. The slot's hint says its length. The same now holds after Clear all.
- **The toast** counts every note out of sight, and comes only when the change hid more than there were before.

### Notes past the end: what I found

One rule, in one place: `model::pastTheEnd (clip, note)`: the clip goes round, and the note starts at its end or later. (With the loop off, which only an old save can
bring, such notes do play under Follow song, so there they are not hidden.)

- **They were drawn, and could be hit.** The roll's content is wider than a short clip, and the painter, the press and the select box all took notes there. They now
  leave them out: `RollPainter`, `NoteLayerCache` (the clip's end is part of its key), `RollGeometry::hitNote`, `BoxSelect`. A note that is still *selected* past the end
  is the exception, drawn and held: Humanize or a drag can push it there, and one must be able to take it back.
- **They were not quite silent.** The engine never started them, but `computeGlides` let the last notes before the end slide toward them (Auto Slide, or a drawn link),
  and a hidden piece with Restart cut short the fade of the note before. Both are gone (`Glides.cpp`, `SnapshotCompiler.cpp`). **This is the one place where sound
  can change:** a clip that already holds notes past its end, with one of these two. No render, hash or golden figure of the tests moved.
- **Select all, the selection and recipes.** Select all takes only notes in sight. A shorter length, also by Undo or Redo, lets go of the notes it hides. A recipe with nothing
  selected changed *all* notes, hidden ones too; now it leaves them. Clear all still clears everything.
- **Left as they are:** a hidden note counts toward the 4,096, in the slot's hint, and for the greyed-out controls of the Sample and Shape tabs (a control may look
  in use because of a note one cannot see). Divide with "Hold over the loop end" off may leave pieces past the end: its own toast says so, and they are now out of sight.
- **Duplicate** puts the copy where the last selected note ends, not at the next bar. So the way to double a pattern works at once when the notes fill it, and
  the README says so. Left as the prototype has it.

### Earlier checks that changed

- `Tests/ui/test_pattern_strip.cpp`: the status line without the bars ("Pattern 2, Refrain"), and the places now cover the Bars box too.

## R4: The release candidate

Branch `m9-candidate`. No sound changes and no parameter changes.

### Progress

- Done: all 62 parameters read once as someone who has to live with them in version 2 (see below).
- Done: `docs/parameters-v1.json`, `Tests/Fingerprints.h`, the six `v1_0_*.bin` and `kPlayed`, in one commit.
- Done: the README with R3's list, the short test, the release notes and the four pictures, against the build with the Bars box.
- Done: a green rehearsal, its zip opened, and the figures of the last row of M9's table (below).
- The merge: after one more green rehearsal on the last head. If you read this on main, it is done and R4 has nothing open.

### Decisions

- **The tables and files name R5's run on main** (51585507801, commit e96eda9, Windows). The first run on this branch (51584681770) was made before
  R5 was on main, on a commit that the rebase replaced. Both runs gave the same tables, the same six files byte for byte, and the same
  hashes, on Windows and on Linux. So R5 moved no sound here.
- **The short test asks Kalan to play the 12 new sounds** (step 13 since the fix pass). R3 made them by measuring and nobody has heard them. The tag freezes
  their fingerprints, so this is the last moment to change one.
- **R2's table was looked up again** on the finished build, with four rows more: BARS, the two lists of presets, and the lines that stand
  still in a tail. The zip's name is now found in `tools/release-check.js`.

### For the architect: the parameters before they are frozen

`docs/parameters.json` was read from the first entry to the last: ids, types, ranges, steps, defaults and the texts of the choices.
Nothing in it is wrong. Nothing was changed. These are the places that version 2 may regret. The first two are cheap to change today
and cannot be changed after the tag.

1. **"1 bar" means 4 beats, in every time signature.** This is the first text in `jump` and `refreshRate`, and the second in `vibSync`.
   StrandLock's own window writes "4 beats" when a bar has another length. Cubase shows the parameter's own text, so its automation
   lane says "1 bar" in a 3/4 song and means 4 beats. "4 beats" would always be true. The texts are frozen with the list.
2. **The longest rate is 4 beats.** There is no 2 bars and no 4 bars for Jump Every, Refresh Every or Vibrato Sync. A list cannot grow
   after the release, so slower rates would need a second parameter beside each one.
3. **`grainLock` goes to 16, but the engine plays at most 12 waves.** From 12 to 16 the knob alone changes nothing. It counts only when the
   Grain lane or the Grain macro makes the grain shorter. The range is the prototype's.
4. **Closed lists that people will ask to extend:** `driveChar` (5), `toneType` (3, no notch and one slope), `headTune` (4), `engine` (3).
   Each new option needs a new parameter. That is the plan's rule, and it is only written here so that it is a choice.

Not a worry: names may change later, and new parameters may follow after the last one. So an offset for the Drive lane or the Pan lane can still come.

### Figures (CI run 51594465342, a rehearsal on commit 63ad0e9; every job and step green)

| Figure | Windows | Linux |
|---|---|---|
| Release tests | 3926 checks in 626 tests, 0 failed | 3907 checks in 626 tests, 0 failed |
| Fingerprints: numbers off by more than 0.1 % | 0 of 12000 | 0 of 12000 |
| The six files of 1.0: load, compare, save again, play their hash | all six | all six |
| Release, 10 minutes of audio: allocations and frees on the audio thread | 0 and 0 | 0 and 0 |
| Debug-CRT, 3 minutes: the same, every CRT allocation counted | 0 and 0 (57 checks) | not built there |
| Debug run: JUCE assertions | 0 | not built there |
| Sanitizers: contract, model, engine, analysis; then state | not built there | 1504 and 491 checks, 0 failed |
| pluginval 1.0.4, strictness 10 | SUCCESS | not run there |
| Golden fixtures | 31 files match the prototype | the same check runs on Windows only |

**The zip.** `StrandLock-v1.0.0-Windows-x64.zip` has one folder at its top, `StrandLock.vst3`, with two files. `moduleinfo.json` says version
1.0.0, three times (the module and its two classes). The program's own version is 1.0.0 too, by Kalan Hatton. The text "Test build" is inside, as it should be without a tag. The notes in the artifact
are `docs/release-notes/v1.0.0.md`, unchanged.

### Hand-off for the fix pass

- **The rulings of plan 7.13, decision 12, change some new presets**, so their fingerprints change, on purpose. Take `Fingerprints_h.txt` again
  and see with `git diff` that only those presets' tables moved. The state files and their hashes do not use the new
  presets, so they should stay as they are.
- A run with a changed preset is red until the new table is in. Its artifact is there all the same, because the writers run after a red
  test step too. So take the table from that run, when nothing but `fingerprintsMatch` was red. (`tools/README-release.md` says so since the
  fix pass.)
- Another name for a preset has to change in README section 11 as well, and in step 13 of the short test if it is the first or the last of the twelve.
- The scripts that did the work are not in the repository. `tools/README-release.md` section 1 was followed step by step, and it works.

## M9 summary

**What is ready.** The version is 1.0.0. The machine that builds a release was rehearsed and its zip was opened. The 62 parameters, the sound
of the 20 built-in presets and six files that this version saves are written down, and a test on both systems turns red when one of them
changes. The README, the release notes and a short test for Kalan describe the window as it is, with new pictures. A pattern can be 1 to 32
bars long. There are 12 new sounds and 6 new clip presets.

**What is still open before a tag.** Nothing in the code. The fix pass for the review's rulings is done (below). The commit that gets the tag needs a green
rehearsal of its own.

**What waits for Kalan.**

1. The short test in Cubase: `docs/CUBASE-CHECKLIST.md`, "Before the release: 20 minutes". Only Cubase can tell about the Quick Controls, Chase Events,
   dragging a slot, an export with a long tail, and the load on his computer. Nobody has heard the 12 new sounds yet.
2. The places in the parameters that cannot be changed later (above, "For the architect"). "1 bar" is settled: it is "4 beats" now. Slower rates than 4 beats are
   his question.
3. His yes. Nothing was tagged and no release was made.

**The two commands, only after his yes**, from a clean checkout of main at the rehearsed commit (put its id for COMMIT):

    git tag -a v1.0.0 COMMIT -m "StrandLock 1.0.0"
    git push origin v1.0.0

They start the build with the release label, and then a **draft** that only people with write access see. The public release is one click after that:
"Publish release" in the draft. The build with the release label runs for the first time then, so open the draft's zip and look at the label before the click.

## Fix: the review's findings

Branch `m9-fixes`. The rulings are plan 7.13, decision 12 (a) to (k), and plan 7.12, decision 21.

### Progress

- Done: the machinery (the pin, the rehearsal's gates, the tag on main, pluginval's hash, the zip's version) and the two private paths.
- Done: "4 beats" for the host, and the window's words from one function.
- Done: three presets, their checks and their fingerprints.
- Done: the number pad's 0, the path to Cubase's Suspend option, the README, the short test, `tools/README-release.md`, these notes.
- The merge: after a green rehearsal on the last head. If you read this on main, it is done and the fix pass has nothing open.

### The presets (decision 12 (a) to (e))

- **Old church organ played two octaves too low.** On Tape the speed is the pitch, and it had Speed 0.25. Now it has Speed 1 and keeps its three heads: on the key, an
  octave above and an octave below.
- **Broken tape was out of tune.** On Tape, Drift is a fixed mistuning of each head, and it had all of it. A vibrato would have made it wander, but a sound preset cannot
  carry one: loading a sound leaves the vibrato knobs alone. So the preset has a new name that says what it does, **Worn tape that sticks** (`worn-tape`), with a
  Drift of 0.05 (21 cents at most).
- **Glass pluck's High-pass did nothing at C3.** The Tone macro is now at its lowest, and the filter takes 4.0 dB off the note's own pitch there. At C1 that thins the
  note a lot (24 dB), so low keys are quiet. Its comment in `Presets.cpp` and the table above say so.
- **Only these three moved.** `git diff` of `Tests/Fingerprints.h`: 9 of the 60 tables, those of `glass-pluck`, `old-organ` and `worn-tape` (which was `broken-tape`). The table
  is from run 51614442068, where nothing was red but `fingerprintsMatch` and a new check whose limit was wrong (next list). The six `v1_0_*.bin` came out
  the same byte for byte, and `kPlayed` is as it was.
- **The clips on the sounds** (`factoryClipsOnFactorySounds`): 72 pairs at the volume they come with. The highest peak is 0.90. Before the limiter it is 1.47 (Side to Side), so
  the limiter works a little in two of the six clips.

### Earlier checks that changed

- `factorySoundPresetsPlay`: the Release has a lower limit now, 2 ms. A key let go after 200 ms must still ring for the whole Release, also on the three plucked sounds.
  Four sounds are still in their attack then (Warm pad, Frozen choir, Slow riser, Metal drone). The engine lets them join the fall lower down, so they are over sooner, and the test
  asks for at least their level's share of the Release.
- The pitch check is stronger than the ruling. The old organ passed the 12 dB rule at C3 (its played band was 3 dB under the strongest), because the overtones of its low heads
  fall on the played note. So the test also asks that nothing within 12 dB of the strongest stands more than an octave under the key. The control is the
  organ at Speed 0.25.
- `keysOnNeverTakeSpace`, `keysShortcutsOnlyWithKeysOn`: the number pad's 0 was kept, and now goes on to Cubase.
- `test_params.cpp`, `tools/fixtures/params.js`: the three texts of the rates.
- The one line of the frozen copy's pin in `tools/check-params.js` was made with the new texts in it.

### The other rulings

- **Keys (7.12, 21).** With Keys on StrandLock keeps every key but Space and the number pad's 0, which is Cubase's Stop. An open Divide badge has the 0 first, as a digit. The
  toast, the tooltip, the Diagnostics page and the README say so. The pad's 9 stays with StrandLock and does nothing.
- **"4 beats" (j).** The host's texts of `jump`, `refreshRate` and `vibSync` say 4 beats. "1 bar" and the old codes can still be typed. In the window the lists of the
  Sample tab, the Sound tab, the Note settings and the drawers all take their words from `core::rateLabel (rate, beatsPerBar)`: "1 bar" where a bar has 4 beats, else "4 beats".
- **The frozen copy (g)** is pinned by its count and its SHA-256. **The rehearsal (f)** sets `STRANDLOCK_REHEARSAL`, and `isCandidate` and `check-params.js` treat it as a tag.
- **The release job (h)** reads the version out of the zip, refuses a tag on a commit that is not on main, and starts pluginval only when its SHA-256 is
  the written one. That hash was computed from the v1.0.4 download itself; its size is the one GitHub names.
- **Suspend VST 3 plug-in processing** is in Cubase's Preferences, on the page "VST - Plug-ins" (Steinberg's manual), not in Studio Setup. The box on the Sample tab, the
  README and the checklist name it.
- **The short test** has 14 steps, about 20 minutes. Quick Controls and dragging a slot are left to the longer lists. Step 1 begins with the right build, and step 13 is the new
  sounds and phrases with a question of its own.

### Not changed, and why

- **M5, the address in the history:** decided. Kalan chose the private address on 2026-12-24, and it is in use for every commit since. The history before it is
  not rewritten.
- **Places that still say "1 bar" where a bar is not 4 beats:** the host's text of Slide Time (a number, not a list), the Refresh lane's label while you drag a node, the name of an Undo step
  of Chop, and a tip in the Pattern drawer. None is frozen by the tag.
- **The line numbers in R2's table** are those of R4's commit. The fix pass moved some of them by a few lines.

### For the architect

1. Glass pluck at C1 is 12 dB quieter than at C3 and thin, because its High-pass stands still. That is inside the check (20 dB). If Kalan wants to play it low, the
   filter has to open with the key, which no preset can say today.
2. Slower rates than 4 beats stay Kalan's question. After the tag they need new parameters.
3. The release label and the refusal of a commit off main run for real only on a tag. Their code is tested (`test-release-tools.js`, the sanitizer build), but
   open the draft's zip before publishing.
