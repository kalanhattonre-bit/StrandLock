# NOTES-M8: Performance

Each part of M8 writes its own section here (PLUGIN-PLAN 7.10): W1, W2, W3, W4, Fix.

## W1: notes that hold on across the loop end (F3) and Vibrato Sync

### Progress

- Done: F3 (model, snapshot, engine, the switch), Vibrato Sync (engine, the control, the roll's drawing), their tests,
  the snapshots looked at, this section.
- Done after the pause of 11/24: the last red check of run 45502481418 (`rollGesturesMatchPrototype`, 66 of 70 cases).
  The prototype's clips never tie, so the test now sets the tie off, as the other parity tests do. The plugin was right.
- Next: nothing in W1. W2 begins (see the hand-off).

### Where things are

- `model/Glides`: `tiesAcrossLoop`, `loopBeats`, `glideEnd`; `Glide::wraps`; `buildChainLinks` gives each note's next and
  previous note, each with its own `wraps`. `buildChains` is still there and gives the same chains as before.
- `core/Snapshot`: `GlideSnap::wraps`, `ChainSnap::prevWraps` and `nextWraps`. The compiler fills them in.
- `engine/Clock`: `tie`, `ties()` and `effLen`. The steps that wrap are followed in `Voice::tick`, `ffChain`,
  `Engine::startClip` and `doChase`, only while `ties()` is true.
- `core/Inst.h` `vibratoHz (inst, bpm)`: the one vibrato rate. The engine, the roll's drawing and the Sound tab use it.
- `ui/tabs/SlidesTab`: "Hold over the loop end". `ui/tabs/SoundTab`: `VibratoSyncColumn`, beside Vibrato speed.
- `Tests/engine/RenderCompare`: the comparison with `engine/renders.json`, now shared by two tests.

### Decisions

- **A note holds for at most one loop.** `effLen` is min (l, the loop's length) for a note that starts inside the clip.
  So a note has always ended when its own next start comes round, and never plays over itself.
- **Slides into the next pass follow the Auto Slide rules as they are.** With Legato, a note that ends at the loop end
  slides into the next pass's first note, as touching notes do inside the clip. A whole-loop note joins its own next
  start: one voice for ever, no new attack (its playhead takes its place again each pass since the fix pass, see Fix). With
  Auto Slide Off it starts again each pass.
- **A linked slide to an earlier note goes into that note's next start.** In the prototype such a link bends the pitch
  but joins nothing. That is still what it does with the tie off.
- **With the tie on, the engine's clock keeps the song's own beat** and does not fold it into the clip at Play. The pass
  number then counts from bar 1, so Play inside a held tail finds the pass before it. Before bar 1 there is no pass, so
  a tail at beat 0 does not sound. With the tie off the clock folds as the prototype does.
- **Cubase's cycle over the clip is not a jump.** The position goes back by whole loops, so the note holds on
  (`tieLoopHostCycle`). A cycle that does not fit the clip is a jump, as before: the notes stop and are chased.
- **The switch is in the Slides tab.** The plan puts it beside the clip's other settings (bars, loop), but the plugin
  has no Bars or Loop control yet. The Slides tab holds the settings for how notes join. When those controls come
  (M8.5's pattern strip may bring them), the switch can move beside them.
- **Vibrato Sync shows what it plays.** The speed knob fades while a rate is picked, and the line under the list says the
  rate ("4.00 Hz at 120 bpm"). When the clip's bars do not hold 4 beats the list says "4 beats" for "1 bar" (8.2 #31),
  because rates are quarter-note beats. Each pick is one undo step. The Vibrato speed knob now is one undo step too, as
  in the prototype.
- **The prototype's fixtures run with the tie off.** Any new test that replays a prototype clip must set
  `clip.tieAcrossLoop = false`, because `newClip`, the clip presets and the JSON reader all give the plugin's default, on.

### Figures (run 45502481418, the same plugin code; Windows and Linux)

| Row | Target | Got |
|---|---|---|
| note crossing the clip end: min envelope | > 0.999 | 1.000000 (tie off: 0.022222) |
| the playhead after the loop point | within 0.002 | 0.072916, the uncut note 0.072916, 1x 0.072917 |
| whole-loop note, three passes | > 0.999, 0.002 | 1.000000, one voice, 0.000000 off 1x (from each loop point: see Fix) |
| slide into the next pass | +-5 cents | -0.004 cents, one voice |
| `engine/renders.json`, tie off | every case | all 73 pass; tie on: the 67 it cannot reach are bit for bit |
| synced 1/8 at 120 bpm | 0.25 s, 1 % | 0.249999 s over 10 cycles |
| 1/8 at 90 bpm: host playing, stopped, Preview | 1/3 s, 1 % | 0.33333 s each |
| Free against M3 | bit for bit | hash 578be5fd (the M7 build's, run 45489545875) |
| "1 bar" in 4/4 and 3/4 | the same period | bit for bit |

### Hand-off for W2

- A clip preset or an import goes through `processor.editClip (label, clip)`: one undo step, and it plays at once.
- `tieAcrossLoop` is already in the CLIP settings record and in `encodeClip`, so `.slclip` carries it. Imports get it on
  (decision 6): that is `newClip`'s default. Set it off only in tests that compare with the prototype's sound.
- `vibSync` is a parameter, so a sound preset carries it and a clip preset does not touch it. A preset from the
  prototype has no sync: it must set Free (0), or the preset would play at the rate picked before it.
- `tieAcrossLoop` belongs to the clip, so each M8.5 pattern will have its own.

## W2: presets and prototype import

### Progress

- Done: the code (files below), the tests, the pictures. Every new picture was looked at (run 51108175011): both menus,
  the save box with Link only off and on, the 20-50 MB question, the paste control, the line about the sound file.
- Done: run 51108175011 (9dc018d) passed all but two checks. Both were the tests' own mistakes: one counted undo steps
  after an Undo, one clicked the cross of another test's preset. Both are fixed, with no change to the plugin but two
  renamed variables.
- Done: run 51122698322 (d828bbb): every check and every Windows step passed. The sanitizer's leak check stopped the
  `state` group: the import test opened an editor there, and an editor finds its fonts through fontconfig, which keeps
  320 bytes. That comparison is now `ui/pastedSavesImportTheSame`. **Do not open an editor in a `state` test.**
- Last: the commit with these lines gets its own green run, then main is fast-forwarded to it.

### Where things are

- `state/PresetFiles`: what a `.slsound` and a `.slclip` hold, the folder, legal names, the list.
- `state/PrototypeImport`: a save's text to a `PrototypeSave` (clip, instrument, starter, editor settings). It changes
  nothing itself. Also `soundFieldsPatch` (a sound preset's settings) and `wholeInstPatch`.
- `doc/SampleManager`: `loadPreset` (reads the file and finds its sound), `savePreset` (makes the SAUD, writes the
  file), `makeSaud` (split out of `runEmbed`, so a preset's copy is made by the project's own code).
- `PluginProcessor`: `loadSoundPreset`, `loadClipPreset`, `loadSoundPresetFile`, `loadClipPresetFile`, `getPresetPlan`,
  `saveSoundPreset`, `saveClipPreset`, `removePreset`, `importPrototypeSave`.
- `ui/PresetMenus`: the two menus and `PresetSaveBox`. The clip menu's button is in the selection row, the sound menu's
  under the sound on the strip. "Paste prototype save" is in the Sound tab. Drops: `MainView::takeDroppedFile`.
- Tests: `Tests/plugin/test_presets.cpp`, `test_import.cpp`, `Tests/ui/test_preset_menus.cpp` (and the `w2_*` pictures).

### Decisions

- **Settings and sound change together.** A sound preset, a `.slsound` and an import wait for their sound on the worker.
  Then everything goes in at once, as one undo step. A newer load overtakes an older one, and nothing of the older one
  is left behind.
- **A `.slsound` also holds the root and cents.** Section 3 names the parameters a sound preset touches. But the root
  belongs to the sound (plan 2.4) and loading a sound sets it to C3. A tuned sound saved without its root would come
  back out of tune. INST holds the seed and the exact Region edges; its other fields are defaults and are not read.
- **Sound presets leave Vibrato speed and Vibrato sync alone.** W1's hand-off said to set Vibrato sync to Free. But
  `docs/parameters.json` (frozen) does not list either as a sound preset's, and the prototype's sound presets do not
  touch the vibrato. An import does set Vibrato sync to Free, because it sets the vibrato speed too.
- **A built-in clip preset keeps how the clip is played**: loop, offset and "Hold over the loop end". It is bars and
  notes (U4), and the prototype's Loop button stays too. A `.slclip` brings all its own settings.
- **An import keeps the person's own sound file.** Section 3 says the save's starter loads. Decision 6 says an import
  never changes the loaded sound's audio. So a built-in sound gives way to the save's starter, and a sound file stays,
  with its own root and Region (they are fractions of that file).
- **The 20-50 MB question is asked at each save of a preset.** The person can answer differently for two presets of one
  file, and the project's own question stays separate. A preset that holds its file brings that answer into the project,
  so there is no second question.
- **A save is never dropped.** A newer sound does not stop it, and one still waiting when StrandLock closes is written
  first. A sound asked for meanwhile waits for it (a 50 MB file takes about a second).
- **A sound found nowhere still loads the preset's settings**, with the Locate banner. A sound playing from a copy (its
  file is gone) is saved with that copy, as it is.
- **"Load the sound file you used"** is a line under the top bar with Browse..., after an import of a session that ended
  on a sound file. It goes when another sound loads, or on Undo.
- **Removing a preset** puts the file in the Recycle Bin, after a click on its cross and a second one on Remove.
- **Dropped `.slsound` and `.slclip` files load too.** The plan does not ask for it; it is how a preset from another
  computer gets in without finding the folder.

### Tests and figures (run 51108175011, the same plugin code; Windows and Linux)

| Row | Test | Got |
|---|---|---|
| presets | `state/soundPresetsLeaveTheClip` | 8 of 8: 0 clip bytes, 0 other parameters, `applySoundPreset`'s settings, one undo step |
| presets | `state/clipPresetsLeaveTheSound` | 12 of 12: 0 parameters, 0 INST fields, the sound the same |
| presets | `state/presetParameterList` | 50 of 50 agree with `parameters.json`; 32 are a sound preset's |
| presets | `state/userPresetRoundTrip` | `.slclip` and `.slsound`: the same file, byte for byte |
| carries its sample | `state/presetCarriesItsSample` | 2,099,264-byte WAV: SAUD holds its bytes; deleted, 2 s of the clip and a chord are bit for bit; no banner. Link only: 844 bytes, the Locate banner. A changed byte or a moved Region fails the comparison (the controls) |
| carries its sample | `songs/presetKeepsBigSounds` | 21.2 MB: asks; whole, Region (6 s at 99 s) or link. 52 MB: the whole Region is too long, a 2 s one is kept |
| import | `state/prototypeSavesImport` | 4 of 4 cases bit for bit; one undo step each |
| import | `ui/pastedSavesImportTheSame` | 4 of 4: pasted text gives the same project, byte for byte |
| import | `importShapes`, `importKeepsYourSound`, `importRefusesPastTheCap`, `ui/importPasteAndDrop` | bare arrays, quoted text, 300-byte ids, 13 texts that are no save; the person's file stays; 4097 notes refused whole; drops |
| files | `state/presetFilesAndNames`, `state/presetLoadsInOrder` | names, the list, 2000 damaged files; the newest load wins; a save made at the end is written |
| pictures | `ui/presetMenusStayApart`, `ui/presetSaveBox`, `ui/presetPictures` | the menus, ghosts, the cross, the box; 16 `w2_*` pictures |

### For the architect

- Section 3 could say that a `.slsound` also holds rootNote, rootCents and the exact Region edges (see Decisions).
- Section 3 ("the saved starter loads") and decision 6 ("never changes the loaded sound's audio") pull apart when a sound
  file is loaded. W2 keeps the file. Kalan may want to be asked instead.
- Plan 1.1's tree gets `state/PresetFiles`, and `ui/PresetMenus` holds the save box too.
- The preset menus have no limit on how many presets they list (the prototype kept 40). A long menu scrolls.

### Hand-off for W3

- W3's Rec takes a pass's undo step just before any other edit. A preset, an import and a dropped file are such edits.
  They arrive in `StrandLockProcessor::deliverSoundLoads` (a sound comes with them) or in `loadClipPreset`,
  `loadClipPresetFile` and `importPrototypeSave`. End the pass before each of them changes the clip.
- An import and a sound preset set INST through `params::applyStateFields`. A `.slsound` sets only the seed and the
  Region edges, so the wheels' targets and CCs stay the project's.
- A tab's panel that needs a toast can take a callback from `MainView`, as `SoundTab::onPastePrototype` does.
- `MenuItem::on` marks an item with a dot, and `MenuItem::lastWidth` makes a row's last button narrow.
- **M8.5.** A `.slclip` holds one CLIP chunk, so a pattern can use it as it is. A `.slkit` can use `PresetSave` and
  `makeSaud`, and `PresetMenus` takes a third `PresetKind`.

## W3: Rec and the Mod wheels tab

### Progress

- Done: the code (files below) and the tests. Run 51139263595: every test passed on Windows and Linux, and every
  Windows step. The four `w3_*` pictures were looked at.
- Done after that run: each wheel's controls on one line (Mod 2's Let go had wrapped alone onto the next one), a CC learned
  waits for a held drag as the notes do, and the missed-events toast also comes when Rec goes off right after a gap.
- Last: the commit with these lines gets its own green run, then main is fast-forwarded to it.

### Where things are

- `engine/RecTap.h`: Rec's ear on the audio thread. It stands between MidiRouter and the Engine and passes every call on.
  While Rec is armed and the clip plays it pushes a `RecEvent` for each key, bend, wheel and pedal move, and for what the
  clock does (starts, stops, jumps, goes round). `Engine` got a few read-only calls for it (`clipBeat`, `wheelNow`, ...).
- `doc/Recorder`: the notes and their curves (`write` is the prototype's `commitRec`), the passes. `recordedCurve` is the
  curve alone.
- `PluginProcessor`: `setRecArmed`, `hearAudioThread` (the processor's 10 Hz timer and the editor's 30 Hz one),
  `finishRecPass`, `setEditHeldCheck`, `learnWheel`, `setWheelTarget`, `getWheelValue`.
- `doc/ClipDocument::onBeforeEdit`: called before every edit, so Rec's notes become their own step first.
- `host/MidiRouter.h`: `MidiLearn`. `doc/CommandQueue`: `setController`, and `keyOn` / `keyOff` (the piano strip's keys).
- `ui/tabs/ModWheelsTab`; the Rec button is in the top bar, before Undo.
- Tests: `Tests/plugin/test_rec.cpp` (groups rec, alloc, state), `Tests/ui/test_mod_wheels.cpp` (and the `w3_*` pictures).

### Decisions

- **A note's beat is the engine's own.** The tap reads the engine's clock at the exact sample, so a recorded note plays
  back on the sample it was played on. It works the same with Cubase's Play and with Preview.
- **Any edit ends the pass, by one hook.** `ClipDocument` calls it before it changes; `pushUndoStep` does it for a knob.
  Undo, Redo, presets and imports first take the events still waiting (`finishRecPass`).
- **Recorded notes wait while a drag is held.** A drag on the roll (or a slider of the selection bar) builds each step from
  the clip it began with. A note that joined meanwhile would vanish at the next mouse move. So it joins after the drag.
- **The curve is within 0.012 of every value played.** RDP measures against straight lines, but the segments are smooth, as
  in the prototype, and a smooth segment bows away from its line. So the played points that end up too far off are put
  back. A curve that needs more than 128 nodes is simplified further, as every lane is.
- **The wheels are read when they move, not every 30 ms.** Between two moves the curve holds the old value until 30 ms
  before the next one, which is what the prototype's readings gave.
- **Before a wheel is first moved in a note, the lane is at its default.** The prototype wrote 0 there, but the key played
  the default. On Volume that would have recorded silence.
- **A wheel on Pitch and the bend add up**, as they do on a live key. The prototype kept only the bend.
- **A key hit just before the loop end** (with the Grid on) goes to beat 0. The prototype lost it when it was let go before
  the loop end. A key hit just before bar 1 goes to bar 1.
- **A jump of the position ends the pass** too, and a held note carries on at the new place. The prototype had no jumps.
- **The same key again** ends the note before it, also without the pedal, because the engine starts a new voice.
- **MIDI Learn passes over CC 64 and 120 to 127** (the pedal and the channel messages). It takes any other CC, also one a
  wheel has already: MidiRouter plays two wheels on one CC. A second click on Learn stops it. So does closing the window.
- **A full queue**: every note held ends at the gap, because its key up may be lost. The toast gives the count, once.
- **Loading a project turns Rec off.** Rec is not saved.
- **The tab has Bend and Sustain too**, as the prototype's does. Bend range stays on the Sound tab.

### Tests and figures (run 51139263595; Windows, and the same checks pass on Linux)

| Row | Test | Got |
|---|---|---|
| Rec timing | `rec/recTimesAreExact` | 6 of 6 starts bit for bit at 5 block sizes (64, 480, 2048, 1-7-333, random 1 to 1500); Grid 1/16: error 0 |
| Rec lanes | `rec/recLanesFollowTheWheels` | bend +1 and -1 at Bend Range 7: 0 off 0.5 +- 7/24; 10 of 10 lanes within 0.01050 of 126 values played, in 87 nodes; 300 random curves within 0.01196 (RDP alone strays further on 205 of them) |
| Rec undo | `rec/recPassIsOneUndoStep`, `recStopsAtTheNoteCap` | 3 passes, 3 steps; an edit and a knob each end the pass; 4093 + 7 keys = 4096 notes, one toast, one step |
| Rec, other | `rec/recHeldNotes`, `recQueueFull` | pedal, Rec off, jump, Preview, piano strip, held drag, loop end, project load; 9003 events: 8192 kept, 811 counted |
| RecTap | `alloc/recAllocatesNothing` | 15000 blocks: 0 allocations, 0 frees (Release and Debug CRT); 371 notes recorded, 22724 events dropped |
| Learn, Let go | `rec/midiLearnAndLetGo` | CC 64 and 123 passed over, 74 learned; level 0.24741, wheel down 0, let go 0.24741; clip notes bit for bit |
| INST | `state/instKeepsTheWheels` | 11 of 11 pairs of targets and CCs, the saves the same bytes |
| on screen | `ui/recButton`, `modWheelsTab`, `recWaitsForADrag` | the button, 22 of 22 target picks, Learn, sliders, Bend, Sustain, a note played during a drag |

### For the architect

- 8.2 needs rows for: RDP 0.012 with the played points put back; the values before a wheel's first move; the wheel on
  Pitch with the bend; the key just before the loop end.
- The prototype's computer keys (A to K, Z and X) play notes with Keys on. No part of M8 has them in its list. The Keys
  button's toast and `KeyRouter.h` still say they come with M8. They would go through `UiCommand::keyOn`, and Rec would
  record them.

### Hand-off for W4

- The live template: a recorded note does not take the template's lanes yet. `Recorder::write` is the place: after
  `addNote`, before the wheels' lanes. The wheels and the bend then go over them.
- `RecorderHost` is how the Recorder asks the project for anything (add one more function there).
- A clip that comes in (preset, import, Undo) goes through `ClipDocument`; `onClipChanged` is where to look whether the
  template's note is still there. Changing INST there must not end a pass of Rec: `setInstState` calls `onBeforeEdit`.
- `UiCommand::setController` and `ToolSlider::isDragging` are new and general.

## W4: the live template, the engine suggestion on the Sample tab, the checklist

### Progress

- Done: the live template (engine, project, Rec, screen), the suggestion line, their tests, the checklist section
  "M8: playing live", this section and the M8 summary.
- Done: run 51157050008 compiled and passed all but 3 checks. All 3 were the tests' own mistakes: the Rec test had the
  Grid on 1/16, and the LIVE tag was looked for where the note was not in view. Run 51162966228 has them right.
- Last: the commit with these lines gets its own green run, then main is fast-forwarded to it.

### Where things are

- `core/Snapshot::liveTemplate`: the note's index in the snapshot. `SnapshotPublisher` finds it by its id at each
  compile (`liveTemplate` asks the document, `refresh` compiles again when only the template changed, `waitForNewest`
  waits for that too).
- `engine/Voice`: `VoiceContext::liveTemplate` and `Voice::keyBeats` (beats since key-down). `Voice::tick` reads the
  template's lane tables as it reads a clip note's. The audio thread allocates and copies nothing for it.
- `doc/ClipDocument`: `dropGoneTemplateLocked` (a clip without the note has no template) and `onLiveTemplateChanged`.
- `PluginProcessor`: `setLiveTemplate`, `getLiveTemplate`.
- `doc/Recorder`: `templateLane`, and `Held::into` (how long a carried note had sounded).
- `ui/tabs/ModWheelsTab`: the last line. `RollHost::noteItem`: one more item for a note's right-click menu.
  `RollPainter::liveTag`: the LIVE tag.
- `ui/tabs/SampleControls`: `SuggestionBox`. `SampleTab::layoutTop` places it and the paused notice above the rows.
- Tests: `Tests/engine/test_live_template.cpp`, `Tests/plugin/test_live_template.cpp`, and the W4 parts of
  `Tests/ui/test_mod_wheels.cpp` and `test_part_chips.cpp` (with the `w4_*` pictures).

### Decisions

- **A key takes the note's lanes and nothing else.** The engine and the Sample settings stay the instrument's, also when
  the note has its own (8.2 #25). The one exception is the note's Travel kind: with Path, its Travel lane is a place in
  the sound, and read as a speed it would mean something else. The Start stays the Region's start; on a Path the lane
  itself says where the key starts.
- **The time is counted in beats as they pass**, so a tempo change moves on from where the curve is.
- **A new legato key starts the curves again**, as each note of a slide chain in the clip starts its own. Falling back to
  a key still held carries on.
- **A held key follows an edit of the note at once**, as the clip's own notes do.
- **The template goes with its note, inside the same edit.** So one Undo brings both back, and it holds for every way a
  note can go: Delete, Clear all, a clip preset, an import. It does not end a pass of Rec, because it is no edit of its
  own. A project that names a note it does not hold loads with none.
- **The buttons are on the Mod wheels tab**, where the rest of live playing is, and on the note's right-click menu. The
  note wears a small LIVE tag on the roll in every mode.
- **Rec writes what the key played.** The template's own nodes where they draw the same curve; else straight lines within
  0.004, as Turn into nodes makes them (a pattern's phase belongs to the template's place in the song, so it cannot stay a
  pattern). A wheel's lane plays the template until the wheel first moves. The bend adds to the template's Pitch. With
  the Grid on, the curves start at the note's start on the Grid.
- **The suggestion line is the prototype's.** It hides when the engine is on already, because there is nothing to use
  (the strip's chip still says "suits this sound (on)"). The strip and the tab show one suggestion: an answer in one
  place answers both. The prototype's light-bulb emoji is left out, as on the strip.

### Tests and figures (run 51162966228; Windows, and the same checks pass on Linux)

| Row | Test | Got |
|---|---|---|
| lanes | `engine/liveTemplateLanes` | Pitch, Volume, Grain and a Tone pattern within 7.13e-06 of the note's (target 0.002) through a tempo change; the last values held within 2.38e-08; timed wrongly it would be 0.339 or 0.5 off |
| sound | `engine/liveTemplateSoundsLikeTheNote` | Tape, Voice, Cloud and Lock, Speed and Path: 8 of 8 within 2.98e-08 of the clip's own note |
| edits | `engine/liveTemplateFollowsTheSnapshot` | a held key follows an edit; no template, the defaults |
| undo | `rec/liveTemplateUndo` | one step to pick, one to clear; Delete clears it in its own step; Undo and Redo bit for bit; loudness within 1.2 % of the Volume lane's |
| Rec | `rec/recTakesTheLiveTemplate` | cut, held on, up to the loop end and after it: within 0.0022; under a wheel 0.0082 and the bend 0.0095 (0.012) |
| INST | `state/instKeepsTheLiveTemplate` | the id, the bytes and the sound of a key are the same after a save and a load |
| on screen | `ui/liveTemplateOnScreen` | the buttons, the text, the menu, the LIVE tag (194 accent pixels) |
| E3 | `ui/engineSuggestionOnTheSampleTab` | shows and hides with the strip's; Use Cloud is one undo step; its cross changes nothing |

### For the architect

- 8.2 needs rows for: the template's Travel kind; the legato restart; Rec with a template.
- The roll cannot make a note that goes past the clip's end: a drag and the LENGTH box both stop there. Such notes come
  only from imports and presets. So F3 is heard on notes that end exactly at the loop end (a whole-loop note, a slide
  into the first note, a key Rec carried over). The checklist asks for those. If Kalan wants to draw a crossing note, the
  drag's limit would have to go.
- Decision 9c is done: NOTES-M7's open item "E3's line on the Sample tab" is closed.

### Hand-off for the review and M8.5

- **M8.5.** The template is a note id of the document's current clip. With a bank of patterns the id has to be looked up
  in the pattern the note is in (or the template cleared when another pattern becomes the current one):
  `dropGoneTemplateLocked` and `SnapshotPublisher::liveTemplate` are the two places. Trigger notes must be taken out
  before `RecTap::noteOn`, so they never play the template either.
- **M8.6.** Pan becomes one more lane, so live keys and Rec should take it from the template as they do the others. The envelope is
  the voice's; the template's Volume multiplies it.
- A new lane's Rest value in Rec is `core::laneDef`.

## M8 summary

M8 makes StrandLock an instrument to play live, and keeps what is played. It was built in four parts on branch
`m8-live`, each merged to main when its CI run was green.

- **W1, notes that hold on, and Vibrato Sync.** A note that reaches the loop end holds on into the next time round, with
  no gap and no new attack (a whole-loop note plays its stretch of the sound again each time round, since the fix pass); "Hold over the loop end" on the Slides tab turns that off, and then all 73 prototype renders
  still match. The vibrato can follow the song's tempo at 21 rates; an 1/8 at 120 bpm measures 0.249999 s.
- **W2, presets and the prototype's saves.** 8 sound presets change no note and 12 clip presets change no sound. "My
  presets" keeps a person's own; a saved sound holds its file, and plays bit for bit the same when the original file is
  gone. A save of the prototype comes in by Paste or drop as one undo step, exactly.
- **W3, Rec and the Mod wheels tab.** Recorded starts are the played samples exactly, at every block size. The wheels, the
  bend and the pedal are recorded, the curves within 0.012 of what was played. A pass is one undo step. The wheels move
  any of the 10 lanes of the keys played live, and learn their knob.
- **W4, the live template.** The keys follow a chosen note's lanes, in its own beats, within 7.13e-06. Rec writes them
  into the notes. The Sample tab shows the engine suggestion with its button.
- **Figures at the end** (run 51162966228): 2677 checks on Windows and 2668 on Linux, in 449 tests, all passing; the
  sanitizers (1049 and 246 checks), the Debug allocation run (48 checks), the Debug pictures (0 JUCE assertions) and
  pluginval at strictness 10 pass.
- **Not done, or open:** the prototype's computer keys (A to K) as a keyboard (W3); a crossing note cannot be drawn (W4);
  each part's "For the architect" list; Kalan's answers to the M8 checklist.

## Fix: the review's findings

### Progress

- Done: all 12 findings read against the code; every one was real. The fixes and their tests are written.
- Done: run 51200695707 compiled and passed all but 1 check, a mistake of the new Region preset test (its edges rounded to
  another frame). Run 51205555007 is green: 2742 checks on Windows and 2733 on Linux, in 457 tests, with the sanitizers (1093 and
  250 checks), the Debug allocation run and pluginval. The two changed pictures were looked at.
- Last: the commit with these lines gets its own green run, then main is fast-forwarded to it.

### Decisions

- **A chain that goes round the clip for ever takes its place again at each loop point** (ETU-1; the architect's ruling of
  2026-12-22). It is a whole-loop note, or a joined line whose last note slides into its own first note
  (`ChainSnap::loops`). The envelope goes on: no new attack, no gap. The heads go back to where the chain starts
  (`Voice::retakePlace`). The vibrato, Refresh and Scatter clocks and the Spray seeds start again too, or the passes would
  still differ. So a chase replays this pass only. A chain that crosses the loop end without closing is as it was.
- **No click there.** Tape crossfades 5 ms from the old place, with the Region seam's correlation rule (two places that sound
  alike would otherwise add up to 41 % more). Lock re-grabs. A Voice or Cloud head's last grains fade out under the new ones,
  as at a Scatter jump: that is smoother than a second crossfade on top.
- **A chase and the loop point.** A voice still chasing when its chain closes starts there as a new note, because it has not
  sounded. Play exactly on the loop point starts the chain afresh, with nothing to chase.
- **A chasing voice and the next note's start** (ETU-2). The engine walks back along the chain from the note that starts, one
  pass earlier at each step that wraps. When it meets the chasing voice's note, no second voice starts.
- **A note longer than the loop** (ETU-3) slides at the end of the one loop it plays, from the pitch its line has there.
- **An audition never takes the live template** (RW-1; `NoteOnOpts::audition`): the mouse held on the waveform or on a note.
  The piano strip's keys are keys, so they do.
- **A recorded bend past 12 semitones** (RW-2) is still 12, and a toast says so once a pass.
- **An import another sound overtakes** (SPI-2) is not applied, and a toast says so. Applying it on top of the newer sound
  would change a sound the person has just picked.
- **A toast moves clear of the preset's save box** (ETU-6): under it, or over it when there is no room.

### The findings

| Finding | Severity | What was done | The check |
|---|---|---|---|
| ETU-1 a chase of a chain that goes round for ever | medium | Fixed as ruled | `engine/tieLoopWholeLoopNote`, `tieLoopChaseLaterPasses`, `tieLoopPointIsClean` |
| RW-1 auditions played the live template | medium | Fixed | `engine/liveTemplateLeavesAuditionsAlone` |
| SPI-1 no import check could fail on the Region | medium | A fifth save, `prototype-v4-region.json` | `state/prototypeSavesImport`, `ui/pastedSavesImportTheSame` (5 of 5) |
| ETU-2 a second voice during a chase | low | Fixed | `engine/tieLoopChaseHandsOverOnce` |
| ETU-3 a note longer than the loop did not slide | low | Fixed, in the model and the engine | `engine/tieLoopNoteLongerThanTheLoop` |
| ETU-4 the slide was not measured; a control could vanish | low | Both | `engine/tieLoopSlideIntoNextPass`, `tieLoopRendersStillPass` |
| ETU-5 the checklist and the button under the fold | low | Steps 6 and 9 say to scroll | `ui/presetPictures` (`w2_paste_scrolled_dark`) |
| ETU-6 the save box over a toast | low | Fixed | `ui/presetSaveBox` (900 x 560 and 1100 x 680) |
| RW-2 a bend past 12 semitones | low | A toast | `rec/recSaysABendWasCut` |
| RW-3 Rec with a tempo change and a cycle | low | Tests; no fault found | `rec/recTempoAndCycle` |
| SPI-2 an import lost in silence | low | A toast | `state/importIsNeverLostInSilence` |
| SPI-3 two preset paths with no check | low | Tests; no fault found | `songs/presetKeepsBigSounds`, `state/presetCarriesItsSample` |

### Figures (run 51205555007; Windows, and the same checks pass on Linux)

| What | Got |
|---|---|
| whole-loop note on Tape | envelope 1.000000, one voice; each pass 0.000000 off 1x from its own loop point; pass 2 is pass 1 bit for bit |
| the loop point on a steady tone, 4 engines | the largest step at most 1.218 of the steady one (1.5), the peak at most 1.101 (1.12) |
| Play at 6 places in passes 1 to 3, 6 clips | the playhead within 4.3e-06 of playing through (0.002); Tape's samples within 4.3e-06 (1e-4) |
| the slide over the loop end | the slide inside a 2-bar clip, bit for bit; 1.2231 half-way, 1.4915 at its end (G3 is 1.4983) |
| `engine/renders.json` | tie off: 73 of 73; tie on: the 67 it cannot reach are bit for bit |
| auditions with a template | 8 of 8 bit for bit the audition with none |
| Rec at a tempo change on the loop end | 5 notes, 2 steps, starts within 1e-9 beat, the clock 0.006 beat ahead or behind |
| a Region preset with its file gone | within 1.40e-05 of what played before |

### For the architect

- 8.2 needs rows for: a closed chain takes its place again at each loop point (ETU-1); the 12-semitone toast (RW-2); an
  audition without the live template (RW-1); a note longer than the loop slides at the end of that loop (ETU-3).
- **M8.5's "Locked to the song" row asks for bit for bit after a chase.** On Tape that now holds for a whole-loop note. On
  Voice, Cloud and Lock the grains start on their own phase after any chase, as the M3 row says (R12), so there the check
  has to compare the playhead. After Play exactly on a loop point the grains start afresh too. With Vibrato or Spread on
  Tape the samples are within 1e-4, not the same bits, because a chase starts its own grid of 32-sample ticks.
- A joined line that goes round the clip starts its sound's place again at the loop point only. Inside the pass the place
  carries from note to note as before.
- A Region on a kept part can come out one frame (0.02 ms) longer than on the whole file, because its edges are fractions
  rounded down to frames (100 s to 104 s of a 240 s file: 176,400 frames for 176,399). Nobody can hear it. It is M7's rule.
- The fixtures are at 4.97 MB of the 5 MB limit (5.4), so the next milestone's fixtures need a higher limit.
- Settled in the M8.5 plan, and not done here: the prototype's computer keys, and notes past the clip's end.
