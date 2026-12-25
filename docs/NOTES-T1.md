# Notes: Kalan's first test round (T1)

The design is docs/PLUGIN-PLAN.md 7.14. Every part writes its own section: a Progress list first, then what it decided, what differs from the plan,
and what the next one must know.

## T1-A Hear

**Progress**
- done: the five hear functions, the engine's heard voices (EngineHear.cpp), the start marker in HostSync
- done: the ruler's mouse, the marker's line, the corner button (RollStart.cpp), README
- done: the tests (test_hear.cpp in engine and plugin, test_ruler.cpp, a row in test_preview.cpp) and the pictures (t1_start_*)
- done: merged to main

**What is where**
- `engine/EngineHear.cpp`: a heard note is a clip voice with the flag `heard` on a clock of its own (`Voice::ownClock`, as a voice a trigger let
  go of has): the pattern's length, loop and tie, the tempo of now, and beat = the note's start at the sample it is asked for. All its lines,
  generators, slides and envelope come from the code the song uses. The song's own searches (retrigger, stop, slide into the next, legato) skip it.
- `PluginProcessor::playHearNext`: a note asked for waits until the engine has the clip version the document had at the call.
- `host/HostSync::setStart`: the marker and a count of the presses. A start of Preview, or a press while it runs, starts its clock at the marker.
- `ui/roll/RollStart.cpp`: the ruler's mouse, the corner button, the line in the roll. `ui/PreviewWords.h`: the words the button, the ruler and the
  Sample tab share.

**What I decided**
- *Which version the engine has.* `Snapshot::clipVersion` does not tell: a pattern that did not change is not compiled again, so its number stays old.
  The publisher now says `servedClipVersion()`: every pattern is at least as new as this. The audio thread reads it once a block, before it takes
  the snapshots.
- *Old requests.* If Cubase gave StrandLock no block for more than a second, a note asked for in that time is not played when the blocks come back.
- *The chord* is taken in the pattern's second time round when the pattern loops with its ties on, so a note held over the loop end sounds in it at
  bar 1 too. The grabbed note starts last, so the head budget thins the others first.
- *The end after 4 s* uses the note's own Release. A note that is replaced or stopped fades in 20 ms, whatever the Release says.
- *The line in the roll* is dashed and stands on whole pixels. The marker in the ruler is wider than the playhead's triangle and has a rim, so both
  can be seen where they meet.
- *The paused notice* comes once each time Preview is turned on, not every 250 ms.
- *Cubase's cycle* coming round, or a jump while Cubase plays, does not end a heard note. Only Cubase's start does. With a one-bar cycle running every
  note heard while editing would be cut off otherwise.
- *A marker is not saved* and a project load takes it away. A marker past the end of a short pattern counts as bar 1, and is back when the pattern is
  long enough again.

**What differs from the plan**
- *The tone's Attack is 20 ms at most.* With a slow pad (Attack 2 s) nothing would sound while Kalan drags the Pitch line, and the tone is there to
  hear the pitch. Decay and Sustain are the sound's own. Notes and chords keep their whole Attack.
- *A tone that has fallen silent* (a short sound with At the end: Stop, or a Sustain of 0) starts again when the pitch comes to the next semitone.
  Without this a drag on a drum hit would be heard once and then never again.
- *A tone ends with the 20 ms fade* when it is let go, not with the sound's Release, so a long Release does not smear over the next one.

**Earlier tests that changed**: none. test_preview.cpp has one new row and its rig passes the marker on.

**What the next must know**
- T1-B: every hearNote, hearChordAt and hearTone counts as asked for with the mouse button down. When the button comes up call hearNote first, if one is
  to be heard then, and `hearLetGo()` last. Without hearLetGo a 16-beat note plays to its end.
- T1-B: when the window closes, `RollView::~RollView` must call `processor.hearStop()`, after the gestures' last pointerUp. I left that to you, as the
  gestures are yours.
- T1-C: Reset everything calls `hearStop()`, `setPreview (false)` and `clearStartMarker()`.
- For a key that plays or stops: `RollView::getPlayButton().onClick()` does all of it, messages too.
- A heard tone lights its key on the piano strip, as a live key does.

## T1-B Hands

### Progress

- Done: Backspace's order (deleteChosen, 21); spotAt (13, 14); the gestures and what is heard (2 to 5, 15 to 17); + Node and Delete node (18);
  the drawing (19); the words and the tip (20); README; the tests and the pictures.
  `handsAreHeardInTheWindow` goes from a press in the window to the sound, on top of T1-A.
- Done: merged to main.
- Next: nothing in part B. One press of a key deletes once, however long it is held: that is T1-C's KeyRouter. `deleteChosen ()` itself
  deletes one thing at each call.

### How it is built

- `Source/ui/roll/RollSpot.*` is the one function `spotAt` with the hint, the tip and the pointer's shape that belong to what it finds. The press
  (RollGestures::pointerDown), RollPainter::paintHover, the hint line and the Divide wheel all ask it.
- RollGestures decides when something is heard and asks for it through `RollHost::hear` (the processor's hearNote, hearChordAt, hearTone, hearLetGo,
  hearStop). `tick ()` runs every 15 ms while the button is down: Ctrl without a move of the mouse, and a note that rests at a place not heard yet.
- RollGeometry's hitNote, hitNode and hitSeg are the prototype's rule. No gesture uses them any more; the fixture tests and some tests' helpers do.

### Decided where the plan leaves room, and small differences from it

- On a level piece of a lane there is no diamond: a pull there adds a node. (The diamond would do nothing there that the eye can see, and it
  sat where most people press first.)
- A short slide's diamonds lie on the end of its note. Where the end's dot is as near, the end wins.
- A note under 12 px wide has no zone for its start: only its end, or nothing of it could be moved.
- Two notes over each other on one row: the one whose edge is under the pointer, then the shorter one, then the one drawn last.
- An end keeps its distance to the pointer while it is dragged, and it moves after 3 px; a note moves up or down after 3 px. So a click never changes
  anything.
- With Ctrl or Multi, a press on the end or the curve of a selected note waits: a drag drags it, a click takes the note out of the selection.
- A pull on a full lane (128 nodes) says so and leaves the lane as it is. (A double-click in the band above the line still thins the lane out first, as before.)
- In Build a double-click in the band just above a note makes a new note on that row, as on empty space (changed in the fix pass, below).

### Earlier tests changed, and why

- `roll/gestures.json` (test_roll_gestures.cpp): 49 of the prototype's 70 cases still run to their end bit for bit. 21 run up to the step where 7.14
  changes the gesture on purpose. `changedByT1` names each one, its step and the reason: ends and end nodes go sideways too (15), a pull on the curve
  adds a node (17), a level piece has no diamond (17), a note dragged in a lane mode says that it stays put (16), the start of a note not yet selected
  (13), a node near the press (13), the diamond of the note under the mouse (14). The test fails when a case differs anywhere else, and also when one
  of the 21 no longer differs. The fixture file is as it was.
- `laneModesLockTheNotes` and `drivePanDrags`: a lane mode still changes nothing but its lane, except the start and the length of the one note whose
  end, start, first node or last node was pressed (15). The tests ask `spotAt` before the press and allow that note alone.
- `rollAddNodeOnFullLane`: more zoom, so that no node is within 13 px of its double-click; nearer than that, the press takes the node (13).


## T1-C Window

### Progress

- Done: the keys (KeyboardHandover, KeyRouter, the editor), Reset everything (button, question, processor, undo), the trigger notes' words, the
  reader of Cubase's drops and the load of a clip's piece, their tests, README and release notes.
- Done: merged to main.
- Next: nothing in part C. The fix pass below changed the rule of the keys with Keys off.

### The keys (decisions 21 to 24)

- `host/KeyboardHandover` is the only file that calls Windows about the keyboard. It remembers the window of Cubase that had the keyboard last (one for all
  StrandLock windows, looked up 30 times a second) and gives the keyboard back to it. On Linux it does nothing.
- **What counts as Cubase's window:** not a StrandLock window, and not a frame around one. The frame gets the keyboard for a moment whenever Windows
  brings it to the front; remembered, it would keep the keyboard for good.
- **Never behind Cubase:** the keyboard goes to the window that had it only when that window is the same top window, or owns StrandLock's frame, or StrandLock's
  is always on top and the other is not. Else, or when that window is gone, hidden or disabled, the frame around StrandLock gets it.
- **Backspace must not slip past.** Windows sends the key and then its character, and JUCE runs `keyPressed` on the character. In a host that does not use the
  hook of JUCE's wrapper the key itself would be on its way to Cubase before StrandLock has answered. So `keyStateChanged` says "ours" for Backspace, Delete, the armed
  Ctrl+Z, and Escape and Return while a question is open.
- **Which keys give the keyboard back, Keys off:** see the fix pass below. After Space, the number pad's keys, Enter and Ctrl+S it stays.
- **Ctrl+Z after a deletion** is StrandLock's only when something was really deleted.
- **An open list, Keys off:** the arrows, Return and Escape work in the list. Backspace and Delete do nothing. Every other key closes the list and goes to
  Cubase; the keyboard follows by the same rule as without a list. (JUCE keeps every key while a list is open, so the editor posts that one itself.)
- **An open question (MessagePanel):** while StrandLock has the keyboard, Escape closes it with Keys on and off, Return does nothing, here or in Cubase, and Space plays
  Cubase. The help after a drop does not take the keyboard, which is Cubase's then: a click on its button or beside it closes it.
- **A window that Cubase closes while it has the keyboard** gives it back to the window that had it.

### Reset everything (25, 26)

- It is a kit that is no file: `SampleManager::loadInstrument` with a fresh `state::Kit`, taken up by `deliverSoundLoads` like any kit. What the project saves
  beside the document (UIST, keep in project, unknown parameters and chunks) is not in a kit: the undo step carries it (`doc::ResetRest`).
- **Bypass stays.** It is the host's, as with kits, Undo and opening a project; no project of ours holds it.
- At 900 px the button says "Reset all" and the row's buttons stand 3 px closer. While Clear all asks for its second click there is no room for it at 900 px:
  it is away for those 2.5 seconds.

### Drops from Cubase (27 to 30)

- `host/CubaseDrop` reads the text; it opens no file. `pieceOfFile` turns start and end into frames when the file's length and rate are known
  (`SampleManager::decodeReader`). The Region's edges are moved by the last bit where the engine's rounding would take one frame more.
- A clip whose start and end are missing or do not fit loads its whole file, and the toast then leaves out "The Region is the part you dragged."
- **Nobody has seen a real text from Cubase 11.** When Kalan sends a report, put its text into `Tests/plugin/test_cubase_drop.cpp` first. The report holds
  the last 16 drops, each up to 100,000 characters.
- The values 0 to 63 apart are read as seconds; so a piece of 100 whole seconds, given in seconds, would be read as 100 samples. The plan accepts that; no
  text we know gives seconds.

### Earlier tests that changed

Each pinned something 7.14 changes on purpose.

- `keysOffPassEverything` is now `keysOffPassAllButDelete`; `keysShortcutsOnlyWithKeysOn`, `keysDriveTheRoll`, `rollLiveKeys`: Backspace and Delete stay here with Keys off.
- `editorKeysSwitch`: the editor takes the keyboard on a click with Keys off too.
- the Divide badge's test: Backspace is the badge's with Keys off.
- `patternStripLabels`, `patternLengthFits`: the box says "C-2 (lowest C)", and is 112 px wide for it where there is room (1100 px), 62 px as before at 900 px.

## Fix

The review of T1 found 11 things, and a check of the fixes found 5 more. All of them were real; the architect ruled how (R1 to R12, and R13 to R17 of the second pass, are his rulings).

### Progress

- Done: the roll (R1 to R7, R12), the keys (R8 to R10), the hearing and the marker's test (R11), README, the checklist's steps 2 to 6, these notes.
- Done: the README's four pictures, from run 51712833746 (the same four snapshots as in NOTES-M9).
- Done: the second pass (R13 to R17): the space bar's safety net, Scale lock above a note, a plain press on a node that is not picked, the diamond's double-click, the checklist and README.
- In progress: one rehearsal of the release by hand, which runs every test as well.
- Next: the merge.

### The mouse in the roll

- **A double-click above a note in Build (R1)** makes a new note on the row under the pointer. The first click still picks and plays the note below. The band is the 2.6 rows
  above a note's line; on the line, the start and the end a double-click stays two clicks.
- **The same with Scale lock on (R14)** never puts the new note on one that sounds there already. The scale's nearest pitch may be the note below (C# is C in C major): then it is
  the scale's next pitch above the row, and when that is taken as well there is no note and a toast. "Taken" looks from the new note's start to the pointer, because with
  the grid on the new note may start a little before a note that lies off the grid.
- **A note clicked twice to hear it never changes its sound (R3).** In a lane mode a double-click on the note's line puts the node on the lane's curve (the code of
  + Node), and a drag that goes on moves the node by as much as the hand. I did the same for a double-click on the curve itself where it runs above the line: it is where a
  person clicks to hear the note too, and a node some pixels beside the curve is a change nobody asked for. In the band the node still goes to the pointer, and the hint says so.
  A piece that is smooth may get two or three nodes instead of one, as Divide does it, where one alone would bend the curve; picked nodes keep their places. A full lane stays as it is, and the
  note is heard. A double-click on a straight stretch's hollow diamond does the same (R16).
- **The first and the last node (R4)** keep their value in a drag sideways until the hand is 8 px or more above or below the press.
- **Under the Nodes switch (R5)** the ends are dragged; the node box starts anywhere else on a selected note.
- **What was chosen last (R7)** is what Backspace takes: Select all, a box, Duplicate, Paste, Select similar and a click on a note's line let go of the selected node and the picked ones.
  So does a plain press on a node that is not picked, for the picked ones (R15); with Shift, Ctrl or Multi they stay. A node added with a Shift double-click leaves the
  picks alone, and then Backspace takes the picked ones.
- **The words (R2, R12).** "Locked" is said only of Cubase's library, a sound's place and START now. A lane mode's line begins: "TONE: pull curve = node · drag nodes, ends · notes
  stay put (1 moves them)". That much is seen at 900 px, and a test measures it. While a node is dragged the line speaks about the node.

### The keyboard with Keys off (R8 to R10)

- **StrandLock keeps the keyboard after Space, the number pad's 0 to 9, + - * / and decimal key, Enter and Ctrl+S.** They go on to Cubase as before. So a node chosen, Space,
  Space, Backspace takes the node here and no part there. (Return and the pad's Enter are one key to a window, so both count.) Every other key hands the keyboard back as before.
- **They do not end the Ctrl+Z after a deletion either.** The plan says "until another key"; but the keyboard stays now, and a note deleted, played without, stopped and
  wanted back is one thought. After any other key Ctrl+Z is Cubase's.
- **The safety net (R13).** Nobody has seen yet whether Cubase answers a Space that comes from StrandLock's window. So a plain Space notes the time, how often Cubase's transport has
  started or stopped (`getHostPlayChanges`) and how many blocks it has asked for. The next plain Space looks. When the transport has moved, all is well. When it has not, a second or more has gone
  by, and Cubase has asked for blocks, Cubase gets the keyboard, a toast says so, and the Diagnostics page's list of keys has a line. Younger than a second: the older one still counts. No
  block: nobody can tell, and the keyboard stays.
- **No timer decides.** The first pass gave the keyboard back 500 ms after a Space that had changed nothing. A big project takes longer to start, and somebody who clicked a note meanwhile
  and pressed Backspace would have deleted a part in Cubase. Nothing is remembered beyond the one Space, and it is forgotten when the keyboard leaves StrandLock and when Keys changes.
- **The number pad (R9).** JUCE's VST3 hook turns the pad's 0 into the character "0". `KeyboardHandover::asPressed` asks Windows which key is down, so the pad's 0 is Cubase's Stop with
  Keys on and does not pick Pan. What an open list passes on is the key that was pressed; Alt with a key goes as WM_SYSKEYDOWN.
- **Return while a question is open (R10)** is kept and does nothing.

### Hearing (R11)

- A note that waits in the audio thread for its clip version is dropped when 2 seconds of the clock have gone by without it being played, and by `prepareToPlay`.
- `previewStartsAtTheMarker` (Tests/plugin/test_hear.cpp) goes through the processor: Preview begins on the marker and jumps there, and a marker that is only moved changes nothing.

### Earlier tests that changed

- `roll/gestures.json`, "seeded gestures, mode 5 #1": it is the prototype's up to step 2 now (24 before). Its second click is a double-click on the Tone curve, some pixels beside it (R3). So the file replays 282
  steps or a few more instead of 304, and the floor of that check is 280 instead of 300. One toast of the file ("Notes are locked in this mode ...") is compared by T1's own words.
- `rollLiveHints`, `drivePanWords`, `rollLiveKeys`, `editorLayout`, `rollDoubleClickMakesOneNote`, the two Divide tests: they pinned the word "locked" (R2).
- `boxSelectNodesSwitch`: a double-click on the line may add more than one node to a smooth piece, and the picks move along by as many (R3).
  Its double-click that deletes a node beside the picked ones holds Shift now, because a plain press lets go of them (R15).
- `keysOffUndoAfterDelete`, `deleteSaysWhat`, `keyboardBackspaceStays`: Space does not end the Ctrl+Z (R8). `keyboardGoesBackToCubase` and `keyboardOddMoments` hand the keyboard over with a letter
  where they did it with Space (R8). `resetQuestion`: Return is kept while the question is open (R10).
