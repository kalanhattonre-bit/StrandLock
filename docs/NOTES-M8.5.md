# NOTES M8.5: Patterns and Divide

One section per part (P1 to P4, then Fix). Each part keeps its Progress list current.

## P1: Divide, the computer keys, and notes past the clip end

### Progress

- Done: `model::divide`, the short fades of pieces, the fixture budget (8 MB, decision 15; no fixture was added), the
  wheel gesture with its badge and cut lines, the Divide panel in the Tools drawer, the computer keys (decision 8), notes
  past the clip end (decision 9), and their tests.
- Done: run 51233445943 (2b4d417) is green in every job and step. Its pictures were looked at. They showed the Divide
  panel's number box cut to a sliver and the badge standing on the cut lines. Both are fixed, and a check measures the box.
- Last: the commit with these lines gets its own green run, then main is fast-forwarded to it.

### Where things are

- `model/Tools`: `divide` and `DivideCurves`, beside `chop`. Both make their pieces with `pieceOf` and `slicePiece`.
- `model/SnapshotCompiler`: `setPieceFades` finds the pieces. `core::NoteSnap::attackMax` and `releaseMax` carry the short
  fades in beats (0: the engine's own). `engine/Voice::fadeStep` turns them into samples at the tempo of the moment.
- `ui/roll/DivideGesture`: the preview as a state machine, no window. `ui/roll/DivideBadge`: the badge and its number box.
  `RollView` joins them (`divideWheel`, `divideHover`, `divideKey`, `cancelDivide`). `RollPainter` draws the cuts.
- `ui/roll/SelectionBar`: `SelectionTools::divide` does every divide, from the wheel and from the bar. The panel is
  `DividePanel` in `Drawers.cpp`. `UserSettings::divideRepeats` keeps Slice or Repeat.
- `ui/LiveKeys`: the keys that play. `KeyRouter` asks the open badge first (`divideKey`) and hands `LiveKeys` what is no
  shortcut (`noteKey`), both only with Keys on.
- `ui/roll/RollGeometry`: `longestNote`, `latestStart`, `carriedBeats` and `shownBeats` are the rules for notes past the end.
- Tests: `Tests/model/test_divide.cpp`, `Tests/engine/test_divide_fades.cpp`, `Tests/ui/test_divide_gesture.cpp`,
  `test_live_keys.cpp`, `test_past_end.cpp`, and the `m85_*` pictures.

### Decisions

- **What a piece is for the short fades (decision 7).** The saved clip has no mark for a piece, so the snapshot compiler
  finds them: a note with Restart sample here that starts where another note ends, at the same pitch, or at any pitch when
  that note has Restart too (a piece moved to another row is still a piece). So Chop's pieces have the short fades as
  well. A Restart note anywhere else plays as before, and the prototype's 73 renders pass unchanged.
- **The first piece keeps the engine's own 8 ms attack**, because it is not a restarted piece. Divided very fine, the first
  few milliseconds are softer than the rest.
- **Only a cut uses the short release.** Stop, a deleted note and a stolen voice let go as they always did.
- **The last edge is s + l itself.** The other edges are s + l k / N. `l * N / N` is not `l` for every number.
- **The first notch.** The preview opens at 1, so the first notch up shows ÷2 and the first notch down shows ÷1. A click at
  ÷1 closes it and changes nothing.
- **Ctrl + the wheel still zooms over a selected note,** and a sideways wheel still scrolls. A wheel while a drag is held
  scrolls as before.
- **The badge stands still while the pointer goes to it.** It sits up and right of the last place the wheel was turned over a
  note. The pointer may stray 26 px around it. The wheel on the badge counts too. A click on its number does not divide,
  because a double-click opens the box. Enter in the box divides, and any other way out of the box cancels.
- **An edit under the open preview closes it** (Undo, a key, Rec adding a note, another selection or mode).
- **Typed above 128 is 128.** 0 never starts a number.
- **The bar's Divide panel is asleep in the lane modes** and says to press Build. `SelectionTools::divide` refuses there too.
- **Backspace** takes a digit away while the badge shows. Without the badge it deletes the selected notes, as before.
- **The computer keys.** An octave change leaves a held key on its pitch, and a pitch two keys hold sounds until both are up,
  as in the prototype. Shift with a letter plays too. They do not play while the Diagnostics tab hides the roll, where no
  shortcut runs either. The editor's timer also looks for a key up that another window got.
- **How far past the end.** A note is at most one loop long, because the engine plays no more of it. So a note from beat 0
  still stops at the clip end, and a note from beat 3 of 4 can end on beat 7. Decision 9 can also be read as one loop past
  the end for every note, but then part of the drawing would never sound.
- **Moving a note that crosses the end** keeps it crossing: it goes left freely and never further right. It does not jump
  back inside the clip. Its start can be dragged left until the note is one loop long. A note that does not cross still
  stops at the clip end when it is moved. Duplicate and Paste still cut their copies at the end.
- **The roll grows to the right** while a note crosses the end, so its end dot can be reached again.
- **The mouse wheel line in Build's hint** ("mouse wheel over a selected note = divide it") is new. The hint is no longer the
  prototype's word for word there.

### Figures (run 51233445943; Windows, and the same checks pass on Linux)

| Row | Test | Got |
|---|---|---|
| divide (model) | `model/divideEveryFixtureNote` | 65 notes x 128 counts x Slice and Repeat: 1,073,150 pieces; starts, lengths, last end and lanes bit for bit, 0 wrong |
| divide (model) | `model/dividePiecesAreChops`, `divideSelectionAndCaps` | ids, links, Restart and keys equal Chop's (23,436 notes); 4096 notes accepted, 4097 refused |
| short fades | `model/divideShortFades` | only pieces have them; 0 of the 103 notes of the 12 clip presets |
| divide (sound) | `engine/divideBy128` | Tape and Voice: 128 onsets; peak 0.622 (0.98); steps at the edges 1.021 x those inside (1.5); the control, fades of one sample, 5.272 x |
| divide (sound) | the same | at most 2 voices at once; with the engine's own times 9 |
| other notes | `engine/divideLeavesOtherNotesAlone`, `engine/renders.json` | pieces of a beat, and the demo clip, bit for bit; 73 of 73 cases pass |
| divide (gesture) | `ui/divideWheelCounts` | 260 of 260 notches, the whole ladder up and down, 20 of 20 smooth steps; 0 undo steps, 0 clip versions |
| divide (gesture) | `ui/divideCommitAndCancel` | 1 step "Divide (÷7)"; the caps' toasts: "That would make 4157 notes; the limit is 4096.", "That would make the clip 35.4 MB; the limit is 32 MB." |
| keys | `ui/divideKeysInTheEditor` | Keys off: 0 of 291 key presses kept |
| lane modes | `ui/divideNeverInLaneModes` | 10 lanes x 500 events, 1,453 wheels over a selected note: 0 previews, 0 notes divided |
| decision 8 | `ui/liveKeysAsThePrototype`, `liveKeysInTheEditor` | 17 of 17 keys at 0.8; the octave 24 to 96 |
| decision 9 | `ui/pastEndDragged`, `pastEndGhost`, `pastEndInTheEditor` | 14 of 14 lengths; the ghost 0.0000 px off the note's own line; no press or box finds it |

The whole run: 2832 checks on Windows and 2823 on Linux, in 473 tests. The sanitizers: 1130 and 250 checks. The Debug
allocation run: 48 checks and 0 JUCE assertions. The Debug pictures: 0 JUCE assertions. pluginval passes. The fixtures are
still 4.97 MB, of 8 MB now.

### For the architect

- **Dividing a note held over the clip end.** The pieces keep the note's own edges, as the plan says. So the pieces that
  start past the clip end never play, although that part of the undivided note does play at the clip's start. The toast
  says how many ("2 start after the clip's end and will not play"). They could be moved one loop earlier instead, but then
  they would also play in the very first pass, before the note has started. Kalan may want to choose. (Fix: they go one loop
  earlier now, so no sound is lost. The first pass is as described here.)
- **Very short pieces.** `normalizeNote` (the prototype's rule) makes a note at least 1/1000 beat long. A piece shorter
  than that (a 1/64 note divided by more than 62) is made exactly, but it plays, and loads again, 1/1000 beat long.
- Plan 1.1's tree gets `ui/LiveKeys`, `ui/roll/DivideGesture` and `ui/roll/DivideBadge`. Plan 1.4's `NoteSnap` gets
  `attackMax` and `releaseMax`. Plan 5.4 still says 5 MB.
- The computer keys and Divide need a line each in the M8.5 checklist section (P4) and in M9's README.

### Hand-off for P2

- **The caps over the bank.** `SelectionTools::divide` calls `model::divide` with the default cap of 4096, and
  `ClipDocument::apply` then holds both caps through `limitEdit`. Hold the whole bank's caps in `apply`, and Divide, Chop
  and the rest follow. The bar's panel works out its warning from `model::divide` alone (`dividePreview`): give it the
  notes the other patterns leave. Its text names `kMaxClipNotes`.
- **Selecting a slot** gives the document another clip. The Divide preview closes by itself then
  (`DivideGesture::isStale` compares the clip, the selection and the mode).
- **The short fades are worked out at compile time**, so a pattern's snapshot has them with nothing more to do. P3: a
  trigger's note-off should let go with `Voice::release` as it is. The short release belongs to the cut at a note's end.
- **`tieAcrossLoop` and `loop` are the clip's**, so each pattern has its own rule for notes past its end.
- `UserSettings` is one object for every window of the process. Tests that change it put it back.
- An editor test that presses note keys sets `MainView::getLiveKeys().isDown`, because no real key is down there.

## P2: the bank (model, document, state) and kits

### Progress

- Done: `model/Bank`, `doc/BankDocument`, the history over the bank, the caps over the bank, `CLPS`, `.slkit` with the Kits
  menu and its save box, and their tests.
- Done: the pictures were looked at. Run 51321888636 (77eee21) is green on Linux, sanitizers too. On Windows only the comparison with
  M8's hashes failed, because it held Linux' hashes. Each system has its own now.
- Last: the commit with these lines gets its own green run, then main is fast-forwarded to it.

### Where things are

- `model/Bank`: the 16 patterns as a value, what the caps count (`bankLoad`), the names, and the slot commands (`renamePattern`,
  `duplicatePattern`, `pastePattern`, `clearPattern`). `capText` is the toast of every cap.
- `doc/BankDocument`: the bank and the selected slot. It is a `ClipDocument`, and that one is the selected pattern, so no editor,
  tool, preset, import or Rec had to change. `ClipDocument::elsewhere` is what the other patterns hold.
- `doc/EditHistory`: a `DocState` holds the whole bank and the slot its step was made in.
- `PluginProcessor`: `selectPattern`, `renamePattern`, `duplicatePattern`, `copyPattern`, `pastePattern`, `clearPattern`,
  `setBankPlay`, `setBankStart`, `setTriggerZoneStart`, `saveKit`, `loadKitFile`.
- `state/StateChunks`: `encodeClps`, `decodeClps`, `isPlainBank`. `state/PresetFiles`: `Kit`, `encodeKit`, `decodeKit`.
- `ui/PresetMenus`: the third kind, `PresetKind::kit`. Its button, Kits, is in the selection row beside Clip presets.
- Tests: `Tests/plugin/test_bank_state.cpp`, `test_kit.cpp`, `M8States.h`, `Tests/ui/test_kits_menu.cpp` (and the `m85_kit_*`
  pictures), `Tests/fixtures/state/m8_*.bin` (written by the M8 build itself, branch `m85-m8-baseline`).

### Decisions

- **A project of one pattern on Follow song has no `CLPS`.** It is then the same bytes as before M8.5. `CLPS` is written as soon
  as there is a second pattern, a name, another selected slot, or another Play, Start or zone. A kit always has it.
- **An empty slot shows an empty 4-bar clip** and stays empty until the first edit there. Slot 1 can be empty too, after Clear:
  `CLIP` then holds an empty clip, and `CLPS` says that the slot is not used.
- **Every step selects its slot on Undo**, also one that changed no pattern (a knob, a sound). Decision 10 says each step.
- **A kit's step remembers two slots.** Undo goes back to the slot the person was in, Redo to the one the kit selects.
- **Copy is no undo step.** It changes nothing. The copied pattern stays with this StrandLock, not on the clipboard.
- **Play, Start and the trigger zone are undo steps.** They are part of the state a kit replaces, so Undo has to know them.
- **Duplicate and Paste do not select the slot they fill.** The search for an empty slot starts after the pattern and goes
  round. The copy keeps the name.
- **Selecting a pattern is no edit for a project that could not be read.** A damaged `CLPS`, or a project from a newer
  version, is still written back as it was after another slot was selected.
- **Patterns past the caps together are not loaded.** No StrandLock writes such a bank. The first pattern loads, the rest is
  kept as it was, and the banner says so.
- **Rec and another slot.** The keys still down end in the pattern they were played in, and Rec stays on in the new one. While a
  drag is held on the roll no other slot can be selected, because the drag would write its notes there.
- **The live template waits.** Its note belongs to one pattern. With another pattern selected the keys have no template, and it
  is back when its pattern is. It is cleared only when no pattern has that note any more.
- **A kit replaces the whole instrument, or nothing.** With any part damaged or missing it is refused, with a toast. Only the
  sound's audio may be damaged: then the sound is looked for at its path, as for a `.slsound`. The window (tab, mode, zoom) is
  not in a kit. A parameter a kit does not name gets its default.
- **A kit that is ready while a drag is held waits** until the drag ends.
- **A `.slkit` dropped on the window loads**, as the other presets do.

### Figures (run 51321888636, Linux: 2960 checks in 493 tests, and the sanitizers with 1130 and 366; Windows runs the same)

| Row | Test | Got |
|---|---|---|
| bank state: no CLPS | `state/bankOlderStates` | 4 of 4 files of the M8 build load as one pattern on Follow song, are saved again byte for byte, and play M8's hashes bit for bit (Windows and Linux each against its own M8 run); the same from the fifth slot of a full bank |
| CLPS round trip | `state/clpsRoundTrip` | 24 seeded banks, 276 patterns, byte for byte; equal to section 3's table written by hand |
| forward compatibility | `state/bankForwardCompat`, `bankUnreadable` | 4 of 4 newer chunks kept; a pitch edit changes 2 bytes |
| truncation | `state/bankTruncation` | 4693 prefixes, each also with its header fixed up; 3059 cut payloads refused |
| corruption | `state/bankCorruption` | 10,000 mutations with their CRCs fixed up: 8115 read, 1885 refused, 0 out of range; 2000 random payloads |
| caps | `state/bankCaps`, `bankByteCap` | Add, Duplicate, Paste, Chop, Divide, preset, `.slclip`, import, Rec and both slot commands refused: "That would make 4097 notes over all patterns; the limit is 4096.", "That would make the patterns 34.4 MB; the limit is 32 MB." |
| slot 3 only | `state/bankEditsStayInTheirSlot`, `bankRecAcrossSlots` | 10 of 10 tools; Rec |
| Undo across slots | `state/bankUndoAcrossSlots`, `bankSlotCommands` | slots 6, 1, 6, 3 back and 3, 6, 1, 6 again; each command one step |
| kit | `state/kitRoundTrip`, `kitCarriesItsSample` | the same file byte for byte; with the 882,104-byte WAV deleted and the library off bit for bit, no banner; Link only: no SAUD, 17,808 bytes |
| kit | `state/kitRefusesHalf`, `kitWaitsForADrag`, `ui/kitsMenu` | 10 of 10 kits with a damaged or missing part refused |

The pictures `m85_kit_*` were looked at: the menu, the save box, Link only, dark, light and in the narrow window.

### For the architect

- **Which note is the live template.** INST holds the note's id only. Two patterns can hold a note with the same id (a
  duplicate, or the first note drawn at the same place), and then the template works in both.
- Plan 3 could say that a plain bank has no `CLPS`, and that `CLPS` may take 64 KB more than 32 MiB for its own fields.
- Decision 10 has Undo change the shown pattern also for a knob moved while another pattern was selected. Kalan may prefer
  that Undo stays where he is for steps that changed no pattern.

### Hand-off for P3

- `getDocument().state()` gives the bank and the selected slot together. `bank.slots[i].clip` is null for an empty slot.
  `bank.playMode()`, `startMode()` and `triggerZoneStart` are what the triggers need.
- `ClipDocument::onClipChanged` tells of the selected clip only. The per-slot snapshots need a callback of their own. The bank
  changes in two places: `BankDocument::hold` (selecting, slot commands, Undo, a project, a kit) and `ClipDocument::accept`
  (an edit of the selected pattern).
- One snapshot may take 256 MB of lane tables (`kSnapshotBudgetBytes`). 16 of them must share a budget.
- Two patterns can hold notes with the same ids. The engine lets a voice live on when the new snapshot has its note's id.
- `kitCarriesItsSample` sets Play to Follow song before it renders, so triggers do not change it.

### Hand-off for P4

- The strip needs nothing but the processor's functions above. A refused command says its own toast. `selectPattern` returns
  false while a drag is held. After any of them call `RollView::edited`.
- `model::kMaxPatternName` is 40. `BankState::selected` counts from 0, the words count from 1.
- The checklist needs a line for kits: save one, load it in a new project, Undo.

## P3: patterns played by Cubase trigger notes

### Progress

- Done: the engine's triggers, the trigger zone, the pattern's place in time, one snapshot per pattern, Rec over a trigger, and
  their tests.
- Done: run 51347832946 (33c4dd6) passes every test on Linux and Windows. There are no new pictures.
- Last: the commit with these lines gets its own green run, then main is fast-forwarded to it.

### Where things are

- `engine/Engine`: `setPattern` (one slot's snapshot), `setBankPlay` (Triggered or Follow song, and the selected slot),
  `triggerPattern`, `releasePattern`, `playingPattern`. `setSnapshot` is still there: it is `setPattern` for the selected slot,
  taken up at once. On Follow song the engine runs the same code as before.
- `engine/Clock.cpp`: `Clock::move`, the clock half of `setTransport`. Two clocks follow the host now: the pattern's and the
  song's.
- `engine/Voice::letGo`: a voice of a pattern that is let go fades out on its own copy of the clock.
- `host/PatternTriggers`: the zone, which notes are down, and `patternOrigin`. `MidiRouter` asks it about every note, and
  `HostSync` gives it the host's position (`BlockTransport::songBeat`, `wrapSongBeat`).
- `doc/SnapshotPublisher`: compiles the whole bank, only what changed, and then tells the audio thread how the bank plays
  (`playSettings`). `BankDocument::bankVersion` is what it gets; `onBankChanged` tells of changes that leave the selected clip
  alone.
- `PluginProcessor::getPlayingPattern()` is the slot that plays now, or -1.
- Tests: `Tests/engine/test_triggers.cpp`, `Tests/plugin/test_trigger_play.cpp`, `hostsync/hostSyncWithABank`,
  `doc/snapshotsShareTheirBudget`.

### Decisions

- **`triggerPattern (slot, beat)`, not `(slot, sampleOffset)`.** `MidiRouter` renders up to the trigger's sample first, as it
  does for every note, so the offset would always be 0. The second argument is where the pattern starts: 0 for From the note,
  the song's place for Locked.
- **One exchange per slot.** Each pattern's snapshot is handed over on its own, as the one clip's was. A trigger only changes
  which one is read. The slots' other facts (note count, order, template) are worked out when a version comes in.
- **An old pattern fades out on its own clock.** The engine's clock goes on with the new pattern. Without a copy the last 60 ms
  of the old notes would jump to another place in their lanes.
- **A pattern with its loop off ends at its length.** A note over the end is cut there, and a note after it never plays. On
  Follow song the prototype's rule stays: with the loop off such notes play.
- **Locked with the loop off:** the trigger starts at the song's place in the pattern (the song's position modulo its length),
  and it plays on from there once to its end. A trigger up to 0.1 beat before the pattern's bar 1 means that bar 1.
- **A chase into a triggered pattern keeps the note's own 32-sample grid** (`Voice::chaseJoin`). The prototype begins a new grid
  where Play starts, and then the note's end moves by up to 31 samples (measured: 5.6e-04 in the tail). So Locked is bit for
  bit at the notes' ends too. Follow song keeps the prototype's way, or its renders would change.
- **The control grid starts again at each trigger,** so a trigger copied to another place plays the same samples.
- **From the note, the pattern goes on whatever the song does** while its note is held: over a Cubase cycle, and when the
  position is moved. Plan 1.10's formula would leave it silent there, because the song is then before the trigger.
- **When the host stops, the pattern stops,** with or without a note-off. A trigger played while the song stands still plays at
  the host's tempo; Locked then starts at the cursor's place.
- **A note pressed twice needs two note-offs.** Two trigger notes of one pattern that overlap a little play on.
- **A note that went down as a key comes up as a key,** and a trigger as a trigger, also when the zone or the Play switch
  changed in between.
- **Preview plays the selected pattern on Triggered too,** and a trigger note plays nothing meanwhile.
- **All notes off (CC 120, 123) and a host reset end the pattern.**
- **An empty slot's trigger** ends the pattern before it and plays nothing.
- **Keys and Rec have the song's clock.** With no trigger held, synced Scatter and Refresh on a key follow the song, as on Follow
  song. Rec writes at the selected pattern's own beat while a trigger holds that one, and at the song's place in it when none or
  another one plays. A key held while a trigger starts its pattern again becomes two notes.
- **The 16 snapshots share 256 MB.** On Follow song the selected pattern comes first, at the resolution it had in M8. On
  Triggered all patterns have one limit, so the sound does not depend on which one the roll shows. Past even the coarsest
  resolution the last patterns are silent, and the banner says so. No edit is refused for that.
- **`Follow song` with a slot just selected** takes that slot's snapshot, which is ready already.

### Figures (run 51347832946; Linux, and the same checks pass on Windows)

| Row | Test | Got |
|---|---|---|
| triggers | `engine/triggersStartOnTheirSample` | offsets 0, 1 and 511, at 120 and 133 bpm: 42 of 42 starts on their exact sample; silent 60 ms after the note-off |
| triggers | `engine/aSecondTriggerReplacesTheFirst` | on Tape, Voice, Cloud and Lock the two together are the first let go plus the second alone (at most 1.5e-08 off, float rounding); the old note-off changes no bit |
| triggers | `engine/loopOffEndsAtThePatternLength` | 2 starts in 12 beats; the note over the end is cut at beat 4 |
| triggers | `engine/aTriggerPlaysTheSameAnywhere` | another slot, place and velocity: 0 difference on 4 engines |
| triggers | `engine/theZonesEdgesAreKeys` | zones from note 0, 36 and 112: 52 of 52 notes right on Triggered, 52 of 52 are keys on Follow song |
| triggers | `engine/triggersAndTheHost` | 4 wraps of a 5-beat cycle, a moved position, 0.003 beat of jitter, a stopped song: 0 difference |
| Locked | `engine/lockedJoinsTheSong` | 10 positions, from 0.1 s after Play: Tape 0 difference, also with 3 heads, Spread and Vibrato, and at 133 bpm |
| Locked | the same | Voice, Cloud and Lock: envelopes and playheads 0 off; the largest step after Play 0.0176, 0.0240 and 0.0179 (the uninterrupted render's 0.0214, 0.0243 and 0.0211) |
| Locked | the same | held from the song's start it is Follow song's render bit for bit on all 6 cases |
| Follow song parity | `engine/followSongParityWithABank` | 73 of 73 cases, each bit for bit what the clip gives with no bank |
| Follow song parity | `hostsync/hostSyncWithABank` | the 7 host-sync rows again with 16 patterns: all pass |
| allocations | `alloc/triggersAllocateNothing` | 6000 triggers in 60 s over 16 slots: 0 allocations, 0 frees, 0 snapshots compiled |
| versions | `engine/triggersNeverReadAFreedSnapshot` | 800 triggers and 100 edits: 0 reads of a freed snapshot; each edit compiled 1 pattern |
| budget | `doc/snapshotsShareTheirBudget` | 16 patterns of 102 MB each: 189 MB on Follow song (the selected one at res 256), 195 MB on Triggered (all at 32) |
| Rec, Learn, template | `rec/recNeverTakesATrigger`, `learnAndTemplateNeverSeeATrigger` | no trigger recorded or learned; the live template changes no bit of a triggered pattern |

The Locked row measures from 0.1 s after Play, as M8's chase rows do. Before that the chase still fades in, and the
uninterrupted render still has the 60 ms tails of notes that ended just before Play. A chase does not bring those back.

### Hand-off for P4

- `getPlayingPattern()` is the light. It is as of the last block, and works on Follow song too (the selected slot while the song or
  Preview runs). With the loop off it goes out at the pattern's end.
- The trigger note of slot `i` is `bank().triggerZoneStart + i`.
- The display frame's beat and playing are the selected pattern's (or the song's place in it).
- The checklist needs: overlapping trigger notes, Stop inside a trigger, a trigger over the cycle's end, Play inside a long
  trigger with Locked, and the keyboard's low notes with the song stopped.

### For the architect

- Plan 1.10 says that `patternOrigin` is the trigger's host beat. It moves along at a cycle or a jump (above).
- Plan 1.1's tree gets `host/PatternTriggers` and `engine/Clock.cpp`.
- A bank that does not fit 256 MB at the coarsest resolution (about 800,000 beats of notes with all 10 lanes drawn) is not
  refused at edit time. A cap in `ClipDocument` over all patterns would need the slot commands to know it too.

## P4: the pattern strip and the checklist

### Progress

- Done: `ui/bank/PatternStrip` and `ui/bank/TriggerClip`, their place in `MainView`, the light from the editor's timer,
  `Tests/ui/test_pattern_strip.cpp` with the `m85_strip_*` pictures, the checklist's M8.5 section, the README list and the
  summary below.
- Done: run 51361844283 passed every test. It counted 2 JUCE assertions in the Debug pictures. Its pictures showed "C#-2"
  cut to "C#-" in the narrow window, and a roll 66 px high under a question and two rows of chips. All three are fixed.
- Done: run 51378673078 (876c5a3) is green in every job and step, and its pictures were looked at.
- Last: the commit with these lines gets its own green run, then main is fast-forwarded to it.

### Where things are

- `ui/bank/PatternStrip`: the 16 slots, their menu (in the roll's menu panel), the name box, the three controls. It only calls the
  processor's bank functions. `MainView::syncRollControls` refreshes it; `PluginEditor::takeDisplayFrame` hands it the light.
- `ui/bank/TriggerClip`: the MIDI file of a drag. It goes into "StrandLock patterns" among the temporary files.
- `MainView::resized`: the strip's 52 px, and when it gives way.

### Decisions

- **No drag-out code existed.** M7 built only drops into the window. The handle uses JUCE's own file drag
  (`performExternalDragDropOfFiles`). The clip has no tempo and no time signature, so Cubase keeps the project's.
- **StrandLock's window does not take the clip it drags out.** Else a drag let go there would ask for a sound.
- **The strip gives way on a short window:** before an open tab would fold, before a drawer leaves the roll less than 110 px,
  and when anything else (a question with a song's rows of chips) leaves it less than 80 px. Decision 6 of M5 did the same with
  the inspector's line.
- **An empty slot has no handle and never lights,** because its trigger plays nothing. The engine still counts it as held.
- **A right-click selects nothing.** A click on the handle without a drag selects the slot.
- **On Follow song the trigger notes, Start and the zone box are faint.** They still work.
- **The trigger zone box** lists every C first, then all other notes by octave.
- **The 900 x 560 roll picture test** asked for 150 px of notes. It is 110 px now, because the strip has its room above the roll.
- **The picture of the name box is made in Release only.** JUCE's label asserts in Debug when its text box opens without a
  window, and a test's editor has none. The Release tests check the box.

### Figures (run 51378673078; Windows, and the same checks pass on Linux)

| Row | Test | Got |
|---|---|---|
| selecting | `ui/patternStripSelects` | 16 of 16 clicks select their slot and show its pattern; 0 undo steps |
| the menu | `ui/patternStripMenu` | Rename, Duplicate, Paste and Clear 1 step each, Copy 0; with 16 patterns Duplicate says "All 16 patterns are in use. Clear one first" |
| the light | `ui/patternStripLight` | 4 of 4 triggers light their own slot alone, in the drawn picture too; a second trigger takes the light, a note-off puts it out; on Follow song the selected slot |
| the labels | `ui/patternStripLabels` | 6 of 6 zones move all 16 names, 1 step each; the box offers 113 notes, C-2 to E7 |
| the switches | `ui/patternStripSwitches` | Play, Start and the zone each write their byte of CLPS and change what the same Cubase note plays |
| the handle | `ui/patternStripHandle` | 8 of 8 drags give one note at the trigger's pitch, as long as the pattern; 0 tempo or bar marks |
| the room | `ui/patternStripFits` | slots 63 px wide at 1100 x 680 (100 and 200 %) and 50 px at 900 x 560 (100 and 75 %); the longest note name is 21.2 px of 28 at least; a tab and a drawer still open there; under a question and two rows of chips the roll has 117 px |
| the banner | `ui/patternStripTooDetailed` | the banner on Triggered, none on Follow song, and none after two patterns are cleared |

What no test can show: whether Cubase takes the dragged clip. The checklist asks Kalan (step 11).

### For the architect

- Plan 1.1's tree gets `ui/bank/PatternStrip` and `ui/bank/TriggerClip`.
- If Cubase does not take the drag, hide the handle (decision 12): `PatternStrip::Slot::onHandle` and the dots in its `paint`, and
  the two texts that name it in `slotText`.
- At 900 x 560 the roll shows about 110 px of notes under the strip. Kalan may want a switch that hides the strip.

### For the README (M9)

- **Patterns.** Build your phrases in StrandLock and arrange them in Cubase. There are 16 slots above the roll, one pattern in
  each. Click a slot to work on its pattern. Right-click it to rename, duplicate, copy, paste or clear it. All patterns share
  the sound, the Sample tab, the macros and the mod wheels.
- **Trigger notes.** Set Play to Triggered. Then the notes C-2 to D#-1 on the Cubase track play patterns 1 to 16, each for as
  long as its note. Move and copy those notes, and the music moves with them. Change a pattern once, and every copy changes.
  All other notes play the sound as keys. If you need those low keys, pick another place in Trigger notes from.
- **One pattern plays at a time.** A new trigger note takes over from the old one. A pattern shorter than its note goes round, or
  plays once when its loop is off. How hard the trigger note is played makes no difference.
- **Draw the trigger notes, or drag them.** Drag a slot by its six dots onto a track (only if Kalan's checklist says that Cubase
  takes it; else show how to draw the notes).
- **Start.** From the note: the pattern starts at its bar 1 where the trigger note is. Locked to the song: it keeps step with the
  song's bars. To press Play in the middle of a trigger note, use Locked, and have Note ticked in Cubase under
  Preferences > MIDI > Chase Events (to be confirmed by the checklist, step 10). With From the note, start before the trigger note.
- **Preview** plays the pattern in the roll, and trigger notes wait while it runs.
- **Divide.** Click a note in Build and turn the mouse wheel over it: up to 128 equal pieces of its own length. Hold Shift for
  bigger steps. Click to divide. Or double-click the number and type it, or use Divide in the Tools drawer. Slice cuts the
  curves along with the note; Repeat plays the whole curve in every piece.
- **Kits.** Kits saves the whole instrument in one file: the sound with its audio, every setting and all 16 patterns. It loads on
  any computer, also when the sound file has moved. Undo brings back what was there.
- **Play from the computer keyboard.** With Keys on, A to K are the white keys and W, E, T, Y and U the black ones. Z and X change
  the octave. Space still goes to Cubase.
- **Notes past the clip end.** With Hold over the loop end on, drag a note's end past the end of the clip. It holds on into the next
  time round, and a faint copy at the start shows what plays on there.

## M8.5 summary

M8.5 lets Kalan build phrases inside StrandLock and arrange them in Cubase with single trigger notes. It was built in four
parts on branch `m85-patterns`, each merged to main when its CI run was green. It adds no parameters.

- **P1, Divide.** A note is cut into 1 to 128 equal pieces by the wheel, by typing or from the Tools drawer. 65 notes at all 128
  counts, with Slice and Repeat, made 1,073,150 pieces with no edge off by a single bit. A quarter note cut into 128 plays 128 clean
  attacks on Tape and on Voice: the steps at the cuts are 1.021 times those inside the pieces, and 1.5 was allowed. The computer keys
  play notes, and a note can be drawn past the clip end.
- **P2, the bank and kits.** 16 patterns live in the project under one undo history. The 4 projects of the M8 build load and
  play the same hashes and are saved again byte for byte. 10,000 damaged saves were read or refused with nothing out of range. A
  kit whose sound file is deleted plays bit for bit the same.
- **P3, trigger notes.** 42 of 42 triggers start on their exact sample. A trigger copied to another place plays the same samples.
  On Locked, Play in the middle of a trigger note matches the uninterrupted render bit for bit on Tape from 0.1 s on; on Voice, Cloud and Lock the
  envelopes and playheads are the same. 6000 triggers in a minute allocate nothing. With Follow song all 73 prototype renders
  are unchanged.
- **P4, the pattern strip.** The 16 slots with their names, trigger notes, lights, menu and drag handle, the Play and Start switches
  and the trigger zone box, above the roll at every window size. The checklist has 16 steps for Kalan.
- **Figures at the end** (run 51378673078): 3180 checks on Windows and 3171 on Linux, in
  517 tests, all passing. The sanitizers (1210 and 372 checks), the Debug allocation run (52 checks), the Debug pictures (0 JUCE
  assertions) and pluginval at strictness 10 pass.
- **Not done, or open:** whether Cubase takes the dragged clip, and whether it sends a held trigger note when Play starts inside
  it (both are in the checklist); a bank of about 800,000 beats of notes with every lane drawn has silent patterns and says so in
  the banner; each part's
  "For the architect" list; Kalan's answers to the M8.5 checklist.

## Fix: the fixes after the review

### Progress

- Done: every finding of the three reviewers was read in the code. All of them were real. The fixes and their tests are written.
- Done: run 51406698516. All new checks passed but one, the Scatter case of the Locked row. It had found a real fault (below).
- Done: run 51412828167 has that fixed. The changed picture (`m85_strip_naming_light`) was looked at.
- Last: the commit with these lines gets its own run, then main is fast-forwarded to it.

### What changed

- **A note's start can no longer be dragged past the clip end** (DRK-1). With a note held over the end, its start dot went as far
  as the note's end. Past the clip end the note never played again. It stops inside the clip now.
- **The pieces of a note held over the clip end all play** (DRK-3). Those that would start past the end move back by one loop
  (`model::wrapPieces`). There the note itself sounded. The piece that crosses the end stays, held over it. The toast says "2 play
  at the clip's start, where the note was held over". Chop had the same gap and does the same now. `model::divide` and
  `model::chop` themselves are as the plan has them; the tools wrap what they made. The first time through the clip these
  pieces play too, where the whole note had not begun yet.
- **A piece that ends exactly on the loop end** gets its short fade as well, when a piece starts at the clip's start. Wrapped pieces
  often meet there.
- **A click beside the Divide badge divides nothing** (DRK-4). The 26 px around the badge only keep the preview open while the
  pointer travels. A click there closes the preview and is used up.
- **Another slot selected while the song plays joins at once** (TU-1). On Follow song the old pattern fades out in 60 ms, and the new
  one's notes under way are chased, as when Play is turned back to Follow song. The clock also moves to the new pattern's own
  offset and loop passes at that moment (`Engine::rejoin`). An offset 0.1 beat or less apart was not taken up before. An edit
  of the same pattern is as in M8: the voices follow it. When the two patterns are copies, the change is a short crossfade.
- **Scatter at the loop point** (found by TU-3's new case). A Scatter note on the first beat of a pass could jump twice, 32
  samples apart. Whether it did hung on rounding, and so on where Play began: 4743 of 25516 random Play positions. The beat came
  out as 8 less 1e-15 instead of 0, which is another step for Scatter. A Refresh locked to the beat has the same rule. A tick
  within 1e-9 beat of the loop point is beat 0 now (`Voice::tick`). The prototype has this fault too.
- **The name box says which pattern it names** (TU-5): "PATTERN 4" beside the box. The slots it covers are hidden while it is open.

### What the tests do now

- `state/bankBigTruncation` (BSK-1): 200 cuts of a 2 MB state with 16 patterns, and the time of the whole load.
- `state/bankTruncation` prints a figure that adds up, and checks it (BSK-2).
- `engine/divideBy128` plays Voice 5 semitones under the sound's key too (TU-2). At the key itself Voice passes a sine through.
- `engine/lockedJoinsTheSong` has 4 more cases (TU-3): Scatter, Reverse, a Refresh that counts from the note, and a Travel path.
- `engine/anotherSlotJoinsTheSong`, `engine/divideHeldOverTheLoop`, `engine/chopSixteenths`, `model/dividePastTheLoopEnd` are new.

### Figures (run 51406698516, Windows; Linux has the same but for the times)

| Test | Got |
|---|---|
| `state/bankBigTruncation` | 2.18 MB, 16 patterns of 64 notes with every lane drawn: the whole load takes 26.66 to 28.42 ms on Windows and 28.33 to 30.29 ms on Linux (target 50 ms, gate 250 ms); the slowest cut 2.58 ms; 90 of 90 cuts inside `CLPS` keep the first pattern alone |
| `state/bankTruncation` | 3076 of 3076 cut states keep the first pattern alone |
| `engine/divideBy128` | Voice 5 semitones lower: 128 onsets, peak 0.716, the step at the edges 1.023 times the largest inside (1.5 allowed); with fades of one sample 2.625 times |
| `engine/chopSixteenths` | a 1/16 piece lasts 1504 samples into the next one, in M8 2880; 0 samples differ outside those tails |
| `engine/anotherSlotJoinsTheSong` | the new pattern sounds 32 samples after the change; from 0.1 s on 0 difference from playing it all along |
| `engine/lockedJoinsTheSong` | Reverse, Refresh and the Travel path: 0 difference on Tape, playheads and envelopes 0 off on Cloud; Scatter failed here (0.133) and passes with the fix above |

So a full bank needs no load target of its own.

### For the architect

- **Chop's short pieces have shorter tails than in M8** (DRK-2). The rule stays as P1 built it, because the plan's own words are "every
  restarted piece" and "Slice matches Chop", and a clip does not say which tool made a piece. But it touches the row "renders
  bit for bit with the M8 build": an M8 project with Chop pieces under 240 ms (1/16 at 120 bpm, not 1/8), or a hand-made line
  of short notes that all have Restart sample here, now sounds a little drier. `engine/chopSixteenths` pins how much: the tail
  of a 1/16 piece is 31 ms where it was 60 ms, and outside the tails the render is M8's bit for bit. The checklist asks Kalan
  which he likes better. If he wants M8's tails, the cap could hold only where a quarter of a piece is under 8 ms, but then a
  Divide changes its sound abruptly at 32 ms pieces.
- **Scatter at the loop point** (above) is a small change from the prototype: plan 8.2 could list it.
- **Plan 4's "piece k runs from s + l k / N"** holds for the model. In the roll, pieces past the end of a held note are one
  loop earlier.
- **The roll at 900 x 560 is lower** (TU-4). The pattern strip takes 52 px, so M5's picture test asks for 110 px of notes where it
  asked for 150. Kalan could have a switch that hides the strip. It is his call; the plan could record the 110 px until then.
