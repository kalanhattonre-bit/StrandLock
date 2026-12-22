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
  start: one voice for ever, no new attack. With Auto Slide Off it starts again each pass.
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
| whole-loop note, three passes | > 0.999, 0.002 | 1.000000, one voice, 0.000000 off 1x |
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
