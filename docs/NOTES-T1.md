# Notes: Kalan's first test round (T1)

The design is docs/PLUGIN-PLAN.md 7.14. Every part writes its own section: a Progress list first, then what it decided, what differs from the plan,
and what the next one must know.

## T1-A Hear

**Progress**
- done: the five hear functions, the engine's heard voices (EngineHear.cpp), the start marker in HostSync
- done: the ruler's mouse, the marker's line, the corner button (RollStart.cpp), README
- done: the tests (test_hear.cpp in engine and plugin, test_ruler.cpp, a row in test_preview.cpp) and the pictures (t1_start_*)
- next: a green run on top of main, the merge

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

## T1-C Window

### Progress

- Done (first build running): the keys (KeyboardHandover, KeyRouter, the editor), Reset everything (button, question, processor,
  undo), the trigger notes' words, the reader of Cubase's drops and the load of a clip's piece.
- In progress: tests for each of them.
- Next: pictures, README and release notes, rebase, merge.

## Fix

## For the architect
