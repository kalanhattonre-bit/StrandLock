# StrandLock

StrandLock is a VST3 instrument for Cubase on Windows. Drop in any sound, draw notes on its piano roll,
and then draw on the notes themselves: each one has its own lines for pitch, volume, tone, dirt, left and
right, and for how it moves through the sound. A single word becomes a melody, a drum loop a stutter that
speeds up, a held chord from an old song a pad that stands still while its colour changes.

It is the fourth plugin in Kalan Hatton's Lock suite, after GrainLock, CycleLock and PulseLock.

![The StrandLock window in its dark look: the mode buttons at the top, notes with coloured lines on the piano roll, and the sound's waveform at the bottom](docs/images/window-dark.png)

**On this page:** [Download](#1-download) · [Install](#2-install-it) · [First sound](#3-your-first-sound-in-five-minutes) ·
[The window](#4-the-window) · [Modes, mouse and keys](#5-the-modes-with-every-gesture-and-key) · [Tools](#6-tools-for-many-notes-at-once) ·
[Sounds and engines](#7-sounds-and-engines) · [Shape](#8-the-shape-tab-envelope-drive-and-filter) · [Divide](#9-divide) ·
[Patterns](#10-patterns-and-trigger-notes) · [Presets and kits](#11-presets-and-kits) · [Playing live](#12-playing-live-and-recording) ·
[Quick Controls](#13-macros-and-quick-controls) · [Old saves](#14-saves-from-the-old-strandlock-page) · [Good to know](#15-good-to-know) ·
[Problems](#16-something-wrong-tell-me)

---

## 1. Download

**Easiest: the Releases page**

1. Open <https://github.com/kalanhattonre-bit/StrandLock/releases>.
2. Under the newest release, click the file named `StrandLock-v…-Windows-x64.zip`.
   (If the page shows no releases yet, use the Actions tab below.)

**Newest test build: the Actions tab** (you need to be signed in to GitHub)

1. Open <https://github.com/kalanhattonre-bit/StrandLock/actions?query=branch%3Amain>.
2. Click the top run that has a green tick.
3. Scroll to **Artifacts** and click **StrandLock-VST3-Windows**.

## 2. Install it

1. Close Cubase.
2. Right-click the downloaded zip and choose **Extract All…**.
3. Inside is a folder called **`StrandLock.vst3`**. Copy that whole folder.
4. Paste it into **`C:\Program Files\Common Files\VST3`**. Windows asks for permission; click **Continue**. If an older
   `StrandLock.vst3` is there, replace it.
5. Start Cubase. If StrandLock is not among the instruments, open **Studio → VST Plug-in Manager** and click
   **Rescan All**. Its vendor name is **Kalan Hatton**.

## 3. Your first sound in five minutes

1. **Add an Instrument track** in Cubase and choose **StrandLock** as the instrument.
2. **Press Play.** A new StrandLock opens with a short demo and a built-in sound, a saw wave that opens up. The
   demo goes round and round in time with your song.
3. **Play a key** on your MIDI keyboard. It plays the same sound, on top of the demo. No MIDI keyboard? Hold a key of the piano at the left
   of the roll with the mouse. Or click **Keys** at the top and use the letters A to K of your computer keyboard.
4. **Drop in a sound of your own.** Drag a WAV, AIFF, FLAC, MP3 or OGG file from Windows Explorer onto the window, or
   click **Browse...** at the lower left. A clip from Cubase's own audio tracks works too
   (see [Sounds from Cubase](#sounds-from-cubase)). StrandLock listens to it. For a song it offers the good parts as small
   buttons above the waveform. No file at hand? The box above **Browse...** has eight built-in sounds, from a plain **Saw** to a **Beat loop**.
5. **If it sounds out of tune,** look for a button such as **Use A2 as the root** above the waveform and click it. The *root* is
   the note your sound has by itself. StrandLock has to know it to play in tune.
6. **Make your own notes.** Click **Clear all** twice. Click **1 Build**, then double-click on the empty roll. That is a
   note. Drag it, and pull its end to make it longer. You hear the note whenever you click it or move it.
7. **Draw on it.** Click **5 Tone**, press on the orange line at the top of the note and pull it down. That makes a point where you
   pressed, and the note gets darker there.

You do not need notes on the Cubase track for this. StrandLock plays its own notes whenever Cubase plays. How to place them
in a song is in [Patterns and trigger notes](#10-patterns-and-trigger-notes).

**Undo** (the curved arrow at the top) takes back almost everything, one step at a time. So try things. To begin again from nothing, click
**Reset everything** above the roll: all patterns, the sound and every setting go back to how StrandLock starts. It asks first, and one Undo
brings it all back.

### Sounds from Cubase

- **An audio clip on a track, or in the Pool:** drag it onto the StrandLock window. Its file loads, and the **Region** is exactly the part that you
  dragged. If you drag several clips, StrandLock takes the first.
- **A sound from the MediaBay:** many of those that come with Cubase are locked inside Cubase's own library. Cubase gives other plug-ins only their
  names, so StrandLock cannot open them. To use one:
  1. Drag it onto an audio track.
  2. Select it there and choose **Audio → Bounce Selection**, then **Replace**.
  3. Drag it from the track into StrandLock.

## 4. The window

From top to bottom:

| Where | What is there |
| --- | --- |
| Top bar | **Rec**, **Undo** and **Redo**; **Light** or **Dark**; **Keys** (the computer keyboard, see section 5); the tempo Cubase sends; **GRID**, where notes land (1/4 to 1/32, or Free); **UI SCALE**, 75 % to 200 %. |
| Mode buttons | **1 Build** for the notes, **2** to **9** and **0** for the lines on them. The small arrow on a button opens ready-made shapes for that line. |
| Selection row | What is selected, **Select all**, **Duplicate**, **Delete**, **Clear all** and **Reset everything** (**Reset all** in a small window); **Kits** and **Clip presets**; **Nodes**, **Freehand**, **Slide into...** and **Multi**. |
| Tools and boxes | Only while a note is selected: **Shapes**, **Pattern**, **Random**, **Connect** and **Tools**, and boxes to type a note's start, length, pitch and velocity (how hard it is played). **+ Node** and **Delete node** are here, too. |
| Tabs | **Sample**, **Shape**, **Macros**, **Note settings**, **Slides**, **Copy / Paste**, **Mod wheels**, **Sound**, **Diagnostics**. Click a tab to open it, and click it again (or **Hide**) to give the roll its room back. |
| Pattern strip | 16 slots, each with a pattern of its own; **BARS**, how long the pattern on screen is. |
| Ruler | The bar numbers over the roll. Click it to play the pattern from there while Cubase is stopped. The small **play** button at its left, over the piano keys, starts and stops it. |
| Piano roll | Your notes. The keys at its left play the sound. |
| Waveform strip | Your sound, with the part in use (the **Region**) marked by a bar along its top. |
| Bottom line | Help. It says what the mouse does in this mode. **Try this** suggests something to try. |

- **Rest the mouse on almost anything** to read what it does.
- **A faded control does nothing at the moment.** Rest the mouse on it, and the bottom line says why. You can still set it.
- Drag the lower right corner of the window to make it bigger. In a small window the pattern strip can hide while a tab is open.

![The same window in its light look](docs/images/window-light.png)

## 5. The modes, with every gesture and key

The rule is simple. In **1 Build** the mouse changes the notes. In every other mode the notes stay put, and the mouse
changes one kind of line on them. So you cannot move a note by accident while you draw: click **1 Build** to move them. Only the two ends of a
note work in every mode.

A line belongs to its note: move the note and the line goes along. It is made of *nodes*, the round points you drag.

Rest the mouse on something in the roll, and the line at the bottom of the window says what it is and what you can do with it. Nothing has
to be selected first: the note under the mouse shows its nodes and its ends, and you can grab them at once.

### Keys: on or off

The **Keys** button in the top bar decides who gets your computer keyboard.

- **Off:** when you have clicked the StrandLock window, **Backspace** and **Delete** delete here. Every other key goes to Cubase.
  - **Space**, the number pad and **Ctrl + S** work in Cubase, and Backspace stays with StrandLock. So you can click a node, play, stop, and press
    Backspace: the node goes, and nothing in Cubase does.
  - **Any other key** hands the keyboard to Cubase. From then on Backspace deletes there, until you click in StrandLock again. Clicking in Cubase does the same.
  - If Cubase does not start or stop at Space, StrandLock notices it when you press Space again, gives Cubase the keyboard and says so.
  - Right after you deleted something, **Ctrl + Z** brings it back here, also when you played in between.
- **On:** when you have clicked the StrandLock window, it takes the keys, and the shortcuts below work. The letters play notes, too.
  Two keys always go to Cubase: **Space**, so it still starts and stops the song, and **0 on the number pad**, which is Cubase's Stop.

Every shortcut also has a button, a menu line or a mouse gesture. You never need Keys.

### In every mode

| Do this | And this happens |
| --- | --- |
| Click a note's line | Selects it and plays it, whatever else is selected. |
| Drag the start or the end of a note sideways | Changes where the note starts or ends. When you let go, you hear the note as it is now. |
| Ctrl + click a note (or turn on **Multi** and click) | Adds it to the selection, or takes it out. (Ctrl + click cannot take out the note you clicked last. Click another note first.) |
| Drag on empty space | Draws a box that selects the notes it touches. With Shift it adds them; with Ctrl it adds or takes out. |
| Click empty space | Lets go of the selection. |
| Right-click | A menu with what you can do there. |
| Mouse wheel | Scrolls up and down. (In Build, over a selected note, it divides the note instead: section 9.) |
| Shift + mouse wheel | Scrolls sideways. |
| Ctrl + mouse wheel | Zooms in or out in time, around the mouse. |
| **H−**, **H+**, **V−**, **V+** | Zoom in time, and make the rows lower or taller. |
| Hold a key of the piano at the left | Plays that note. |
| Click the ruler | Puts your **start marker** there, on the **GRID** (with Shift: exactly there), and plays the pattern from it while Cubase is stopped. |
| Drag on the ruler | Moves the start marker. The pattern plays from there when you let go. |
| Right-click the ruler | Takes the start marker away. |

**Playing without Cubase.** The start marker is StrandLock's own: a plugin cannot move Cubase's cursor. The button over the piano keys and
**Preview** on the Sample tab are the same switch. Both play the pattern on screen from your marker, round and round. With no marker they start at Cubase's
cursor. When you press Play in Cubase, Cubase takes over. The marker is not saved with the project.

**What you hear while you edit** is the note as your song plays it: its engine, its own spot in the sound, all its lines, its slide and its envelope.
A long note stops after four seconds once you let go of the mouse. **Rec** does not record it, and it ends when Cubase starts.

| Key, while **Keys** is on | And this happens |
| --- | --- |
| 1 to 9, and 0 | Pick the mode. (On the number pad only 1 to 8 do. Its 0 stops Cubase, and its 9 does nothing.) |
| Ctrl + Z | Undo |
| Ctrl + Shift + Z, or Ctrl + Y | Redo |
| Ctrl + A | Select all |
| Ctrl + D | Duplicate the selected notes, right after themselves |
| Ctrl + C, Ctrl + V | Copy the **lines** of the selected note, and paste them onto every selected note. (To copy the notes, use the **Copy / Paste** tab.) |
| Delete or Backspace (with **Keys** off, too) | Delete what you chose last: the nodes you picked, the node you clicked, or the notes. The first and last node of a line stay: to delete the note, click its line first. |
| Esc | Let go of the selection |
| B | **Slide into**: the next note you click is the one the selected note slides into (in Build and Pitch) |
| N | Turns **Nodes** on or off (in the line modes) |
| A S D F G H J K L ; | Play the white keys, from C3 up |
| W E T Y U O P | Play the black keys |
| Z, X | Move the playing keys down or up an octave |

### 1 Build: the notes

| Do this | And this happens |
| --- | --- |
| Double-click empty space, also right above a note | Makes a note on that row, one beat long. Keep the button down and drag to set its length at once. (With **Scale lock** on, it goes to a row of the scale.) |
| Drag a note | Moves it, with every other selected note. You hear it at every new place. |
| Press Ctrl while you drag a note | Plays every note that sounds where it is now: the chord. |
| Drag the start or the end of a note up or down | Bends that end of the note, by up to an octave, and plays the pitch it is going to. It goes in semitones; hold Shift to go in between. |
| Shift + click a second note | The earlier note now *slides* into the later one, on one voice, like a singer. Do it again to remove the slide. |
| Drag the filled diamonds ◆ on a slide | The one at its start sets how long the slide takes. The one in the middle bends it. |
| Mouse wheel over a selected note | Shows how it would be cut into 2, 3, 4 ... pieces. Click to do it. (Section 9.) |
| Right-click a note | **Slide into the next note I click**, **Remove slide links**, **Jump, no slide**, **Copy lanes**, **Paste lanes**, **Duplicate**, **Delete**, **Use as live template**. |
| Right-click empty space | **New note here**, **Paste notes here**, and the menu for the selected notes. |

*Use it for:* a bass line whose notes run into each other. Draw four notes, click the first, and Shift + click the second, the third and the
fourth.

### 2 to 9, and 0: the lines

These gestures are the same in all of them.

| Do this | And this happens |
| --- | --- |
| Press on the line and pull | Adds a node where you pressed, and you drag it on at once. A pale dot shows where it will be. |
| **+ Node**, above the roll | Adds a node in the middle of the widest gap. The sound does not change until you drag it. (In Build it goes to Pitch and adds one there.) |
| Double-click a note, its line or a small hollow diamond ◇ | Adds a node on the line. The sound does not change until you drag it. |
| Double-click in the space above a note | Adds a node right at the mouse. |
| Drag a node ● | Moves it. A small label shows the value: semitones, dB, Hz and so on. The first and the last one also move the start or the end of the note when you drag them sideways. Their value then stays as it is, until you clearly go up or down as well. |
| **Delete node**, above the roll, or double-click a node | Deletes it. (The first and the last one stay.) |
| Drag a small hollow diamond ◇ up or down | Curves the line between two nodes. The diamond fills in. |
| Double-click a filled diamond ◆ | Makes that piece straight again. |
| **Freehand**, then drag across a note | Paints the line by hand. It turns into nodes when you let go. |
| **Nodes**, then drag a box around nodes of the selected notes | Picks those nodes. Drag one of them and they all move. Shift adds nodes to the pick; Ctrl adds or takes out. A click on another node, on a note or on empty space lets go of the pick. The two ends of a note can still be dragged. |
| The small arrow on the mode button | A menu for every selected note: shapes such as **Ramp up**, **Swell** and **Decay**, a repeating **Pattern**, a **Random** line. Rest the mouse on a shape to see it on the notes first. |
| Right-click | The same shapes, and **Copy lanes**, **Paste lanes**, **Duplicate** and **Delete**. |
| Click a node, then type in the **VALUE** box | Sets it exactly: `+3 st`, `-6 dB`, `2.4 kHz`, `L 40`. |

What each one is for:

| Mode | The line | Try it |
| --- | --- | --- |
| **2 Pitch** | Bends the note, up to 12 semitones up or down. Nodes go in semitones; hold Shift to go in between. The slide diamonds ◆ and Shift + click work here, too. | Start two semitones low and arrive on the note: a singer's scoop. |
| **3 Volume** | How loud the note is, moment by moment. | Arrow, **Pattern settings…**, Square at 1/16: a held chord becomes a rhythm. |
| **4 Vibrato** | How deep the pitch wobbles. Its speed is on the Sound tab. | **Ramp up**: the wobble grows towards the end of a long note. |
| **5 Tone** | A filter, that is, how bright the note is. All the way up it is open. Its type is on the Shape tab. | A pattern of Squiggle: a wah that keeps time. |
| **6 Formant** | The size of the "mouth", without changing the note. Up is smaller, down is bigger. | One long **Ramp down** with **Across** lit: a whole phrase goes from *aah* to *ooh*. |
| **7 Hollow** | Thins the sound out until it is hollow, like a clarinet. | **Swell**: each note goes hollow in the middle and fills up again. |
| **8 Sample** | How the note moves through your sound. Four lines, picked with **Travel**, **Heads**, **Grain** and **Refresh** (below). | Travel below the middle on one note: only that note plays backwards. |
| **9 Drive** | Dirt. The bottom adds nothing, the top adds 24 dB on top of the Drive knob on the Shape tab. | **Decay** on every note of a bass: each one starts dirty and cleans up. Or drive only the last note of a phrase. |
| **0 Pan** | Left and right. The middle is the centre, up is right, down is left. Nodes hold on to the centre; hold Shift to let them go free. | Cut a note into 16, then **Random**: the pieces jump from side to side. |

![Mode 9, Drive: red lines on four notes. One is curved by hand, one falls away, one goes up and down, and one is clean](docs/images/lane-drive.png)

**The four lines of 8 Sample.** A *head* is a playhead: the spot in your sound that is being read. The numbered lines moving
on the waveform are the heads.

- **Travel:** above the middle line the sound plays forwards, below it backwards, and on the line it stands still. Nodes hold on
  to normal speed and to stopped; hold Shift to let them go free.
- **Heads:** from 1 to 8 heads at once. More heads make the sound thicker, not louder.
- **Grain:** longer or shorter *grains*, the small slices the sound is made of. It does nothing in the Tape engine.
- **Refresh:** how often a grain takes fresh sound. It works once **Refresh** on the Sample tab is **Free** or **Synced**.

### On the waveform

| Do this | And this happens |
| --- | --- |
| Drag across it | Makes a new Region: the part of the sound that plays. |
| Drag an edge of the Region, or the bar along its top | Moves that edge, or the whole Region. |
| Hold the mouse button down | You hear the sound from there. (Outside the Region you hear the file as it was recorded.) |
| Click briefly inside the Region, with notes selected | Those notes now start at that spot. |
| Mouse wheel; Shift + mouse wheel | Zooms; moves sideways. **Show all** shows the whole file. |

**AT THE END**, above the waveform, is what a note does when it reaches the end of the Region. **Loop** starts the Region again, **Hold** stays on the
last bit of sound, and **Stop** lets the note end there.

### Knobs

- **Drag up or down.** **Double-click** puts the normal value back.
- **For fine steps, hold Shift** on the knobs of the **Sample** and **Shape** tabs. **Hold Ctrl** on the others: those on the Macros and Sound
  tabs, and Region start, Region end and Loop fade on the Sample tab.
- On the Sample and Shape tabs you can also click the number under most knobs and type.

## 6. Tools for many notes at once

Select some notes and this row appears. **LANE** says which line it changes.

| Button | What it does |
| --- | --- |
| **Shapes** | One-click lines: Ramp up, Ramp down, Swell, Dip, Decay, Reset and more. **Each note** puts the whole shape on every note. **Across** stretches one shape over all of them. |
| **Pattern** | A shape that repeats in time with the song, from 1 bar down to 1/64, with triplets and dotted values. It rides on top of what you drew. |
| **Random** | Movement by chance that still lands on the beat. It stays the same every time you play, until you click **Re-roll**. |
| **Turn into nodes** | Makes a pattern or a random into ordinary nodes that you can move by hand. |
| **Connect** | Joins notes with slides: to the nearest note, the furthest, or by chance. |
| **Tools** | **Walk** (a value that goes from the first note to the last), **Chop** (repeats at a note value), **Divide** (section 9), **Reverse**, **Flip**, **More** and **Less** for the lines, **Select similar**, **Humanize** (small human errors), **Strum** and **Legato** (each note reaches the next one). |

*Use it for:* a sampled word walked through a melody. Load the word, draw eight notes, then **Tools → Walk** with
**Start in the sound**. Each note starts a little further into the word, so the melody says it.

The **Slides** tab makes touching notes, or all notes, slide by themselves. **Note settings** gives single notes an engine, a motion or a
start of their own.

## 7. Sounds and engines

**The Sample tab** says how your sound is played. The *engine* matters most:

| Engine | Good for | What it does |
| --- | --- | --- |
| **Tape** | Drums, loops, anything with punch | Speed and pitch go together, as on a tape machine. Lower is slower. |
| **Voice** | One voice or one instrument | Stays in tune and keeps its character while you slow it down, stop it or play it backwards. |
| **Cloud** | Chords, whole songs, noise | Builds the sound from many small grains. With **Lock** on, anything plays in tune, even noise. |

When another engine suits a sound better, StrandLock says so with a button such as **Try Cloud**.

**Motion** is where the heads go: **Forward**, **Backward**, **Bounce** (they turn round at the edges), **Mirror** (every other head goes
the other way), **Freeze** (they stand still) and **Scatter** (they jump to a new spot in time with the song).

*Make a Freeze pad:* load a record or a voice, choose **Cloud** and **Freeze**, set **Heads** to 4 and turn **Spray** up a little. Select one note
and click a spot on the waveform. The note holds that one moment for as long as you like. Give each note of a chord its own spot.

**Recipes** are eight ready-made settings, such as **Frozen choir** and **Stutter 1/16**. **Dice** rolls new settings that make musical
sense; the small pins keep what you like. **Preview** plays your notes while Cubase is stopped,
from your start marker or from Cubase's cursor (section 5).

**The Sound tab** has the root, the key and scale, **Scale lock** (new and moved notes land on the scale), the vibrato's speed, how far the
pitch wheel bends, how many voices can sound (up to 32) and the output level. **Detect pitch & key** listens to your file and sets the
root and the key.

**Does the sound travel with your project?** Yes, while **Keep the sound in the project** is on (Sound tab). It is on unless you turn it off.

- Up to 20 MB, the file goes into the Cubase project without asking.
- From 20 to 50 MB, StrandLock asks you once.
- Above 50 MB, it keeps the Region and up to one second on either side. If even that is over 50 MB, StrandLock tells you, and the file has to stay
  where it is.

If a sound is missing later, StrandLock says so at the top, with **Locate sample...**.

## 8. The Shape tab: envelope, Drive and filter

![The Shape tab: a picture of the envelope with Attack, Decay, Sustain and Release, then the Drive characters and knobs, then the filter](docs/images/shape-tab.png)

These settings hold for every note. The Volume, Drive and Tone lines work on top of them.

| Control | What it does |
| --- | --- |
| Attack | How long a note takes to reach full level. |
| Decay, Sustain | After that it falls, in the Decay time, to the Sustain level. With Sustain at 100 % there is no fall. |
| Release | How long the sound rings on after the note ends, up to 20 seconds. Its lines stand still while it rings. |
| Drive Character | **Soft** is warm. **Tape** is thick, with softer highs. **Harmonic** adds new overtones. **Hard** is loud and bright. **Fold** is metallic and wild. |
| Drive | How hard the sound is pushed. At 0 only notes with a Drive line are driven. |
| Harmonics | For Harmonic only. Left is warm, like an octave on top. Right is hollow and buzzy. |
| Mix | How much of the driven sound you hear. Below 100 % some of the clean sound comes with it. |
| Auto Gain | Keeps the loudness about the same, so you judge the colour and not the volume. |
| Quality | How cleanly Drive is worked out. It starts at **2x**, which is fine for most sounds. **4x** is the cleanest and uses the most computer power. **Off** uses the least, but high notes can sound rough. |
| Filter Type | What the Tone lines move. **Low-pass** keeps the lows, **Band-pass** the middle, **High-pass** the highs. |
| Resonance | A peak where the filter cuts: a little adds bite, a lot whistles. |

- **Resonance does nothing?** A Tone line that is all the way up leaves the filter fully open. Draw the lines lower in **5 Tone**.
- *A pluck from any sound:* Attack 1 ms, Decay about 150 ms, Sustain 0 %.
- *A pad:* Attack about 1 second and Release about 4 seconds.

## 9. Divide

Divide cuts a note into equal pieces, from 2 to 128.

1. In **1 Build**, click a note, keep the mouse on it and turn the wheel up. A small badge counts: ÷2, ÷3, ÷4. Thin lines show the cuts.
2. Hold **Shift** while you turn for bigger steps: 2, 3, 4, 6, 8, 12, 16, up to 128.
3. **Click** the note to cut it. If you move the mouse off the note instead, nothing happens.

You can also double-click the number on the badge and type one, or just type it while **Keys** is on (**Enter** cuts, **Esc** stops). Or use
**Tools → Divide…**.

**Slice** cuts the note's lines along with it, so together the pieces still draw the same curve. **Repeat** gives every piece the
whole curve, squeezed.

*What it is for:*

- **Rolls and ratchets.** Cut the last beat of a hi-hat or a vocal into 6, 8 or 12.
- **A rise.** Draw a Pitch line that goes up over two beats, cut by 16 with **Slice**, and you have a stutter that climbs.
- **A buzz.** Cut a one-beat note into 64 or 128, and the cuts come so fast that you hear a buzz and not a rhythm.
- **A gate that dances.** Cut by 16, then **0 Pan** and **Random**.

## 10. Patterns and trigger notes

You make phrases inside StrandLock and arrange them in Cubase, each with a single note.

**16 patterns.** The strip above the roll has 16 slots. Click one to work in it. Right-click it to rename, duplicate, copy, paste or clear
it. All patterns share the sound and its settings.

**BARS**, at the right end of the strip, is how long the pattern on screen is: 1 to 32 bars. A new pattern starts with 4. You can change it
while Cubase plays, also before you draw the first note.

- **Shorter:** notes that start after the new end are kept, but you do not see or hear them. **Select all** and **Delete** leave them alone, too. Make
  the pattern longer, and they are back as they were.
- **Twice as long:** set **BARS** from 4 to 8, click **Select all**, then **Duplicate**. The copy starts where the last selected note ends. So when the
  notes fill all 4 bars, bars 5 to 8 are the same music again.

**PLAY** has two positions:

- **Follow song** (as it starts): the pattern you see plays along whenever Cubase plays, round and round. Notes on the Cubase track play the sound.
- **Triggered:** the 16 lowest notes start the patterns. **C-2**, the lowest C there is in Cubase (not C2, which is four octaves higher), plays pattern 1, **C#-2** pattern 2, and so on up to **D#-1**. Each plays for
  as long as its note. All higher notes play the sound, as before.

**To arrange a song:**

1. Set **PLAY** to **Triggered**.
2. Draw a note C-2 on the Cubase track, as long as you want pattern 1 to play. Then C#-2 for pattern 2, and so on.
3. Move, copy and stretch these notes in Cubase as you like. Change a pattern once, and it changes everywhere in the song.

- One pattern plays at a time. A new trigger note takes over from the one before.
- A pattern that is shorter than its trigger note goes round again. How hard the note is played makes no difference.
- Do you need those low keys? Choose another place in **TRIGGER NOTES FROM**.
- **START** decides where a pattern begins. **From the note:** at its own bar 1. **Locked to the song:** in step with the bars of the song, as
  if it had been running all along.
- **To press Play in the middle of a long trigger note,** Cubase has to send that note again. In Cubase, look under
  **Edit → Preferences → MIDI → Chase Events**, and see that **Note** is ticked. If a pattern still waits, start a little before its
  trigger note.
- **The six small dots on a slot** are a handle. You can try to drag it onto a track, to get the trigger note at the right length. If
  Cubase does not take it, draw the note yourself. The result is the same.

## 11. Presets and kits

| Menu | What it holds | What stays as it is |
| --- | --- | --- |
| **Sound presets** (on the waveform strip) | A sound, its engine, and the Sample, Shape and macro settings | Your notes and lines |
| **Clip presets** (above the roll) | Notes with their lines | Your sound |
| **Kits** (above the roll) | Everything: the sound, every setting and all 16 patterns | Nothing. A kit replaces the whole instrument. **Undo** brings it back. |

Each menu ends with a line to save your own. A sound preset or a kit that you save carries its sound inside, so it still plays when the file has
moved, or on another computer. (Choose **Link only** for a small file that only remembers where the sound is. For a sound of 20 to 50 MB,
StrandLock asks how much of it to keep. Above that it keeps the Region.) They are ordinary files in `Documents\StrandLock\Presets`.

There are no built-in kits. The **Kits** menu starts empty and fills with the ones you save.

**20 sounds are built in.** They all use StrandLock's own built-in material, so you can play them before you load anything. In a small window, turn the
mouse wheel over the menu to reach the last ones.

| When you want | Try |
| --- | --- |
| A bass | **Round tape bass** |
| A melody | **Reedy lead**, **Vowel voice**, **Plain saw on tape** |
| Chords under a voice | **Warm pad for a verse**, **Old church organ**, **Evolving pad, drifting** |
| Something sparkling on top | **Glass pluck**, **Pluck arpeggio on tape** |
| Long and floating | **Frozen choir** and **Metal drone**. They ring on for 5 and 6 seconds after you let go, so leave them room. |
| The bars before a chorus | **Slow riser**. Hold it for about four seconds. |
| Drums to cut up | **Drum loop to chop up**, with **Divide** or on trigger notes; **Beat loop scatter** |
| Something with character | **Worn tape that sticks**, **Voice on a small radio**, **Backward bells**, **Noise locked to the note** |
| A plain start for your own | **Saw that opens up**, **Square sweep cloud** |

The **Tone** knob on the **Macros** tab opens and closes most of them.

**18 clip presets are built in.** Load one, look at its lines, and change them. It is the quickest way to see what the modes can do.

| To see | Load |
| --- | --- |
| Many lines at once | **Strand Demo**, the phrase a new StrandLock opens with |
| Volume, Tone, Formant and Heads lines | **Pad Swell**, **Pluck Decay**, **Vowel Morph**, **Bloom** |
| Slides | **Legato Lead**, **Driven Slides** |
| Hollow, Travel and the ways through a sound | **Hollow Drone**, **Saw Mirror Pad**, **Backward Vowel**, **Scatter 1/8T**, **Tape Stop Lead**, **Walk Through** |
| Drive and Pan lines | **Drive Builds** (it gets dirtier as it goes), **Side to Side** |
| Divide | **Scattered Pieces**: two long notes, cut into 32 pieces that jump from side to side |
| Resonance | **Squelch Line**, together with the sound **Round tape bass** |
| Trigger notes | **Trigger Riff**: one key starts the whole riff |

## 12. Playing live, and recording

**Mod wheels and knobs.** On the **Mod wheels** tab there are two wheels, **Mod 1** and **Mod 2**. Mod 1 starts as your keyboard's
mod wheel, on Vibrato. For each one you choose which line it moves: Volume, Tone, Drive, Pan, Travel and so on.

- **MIDI Learn:** click **Learn CC** and move a wheel, knob or fader on your keyboard. From then on it is that one.
- The wheels move only the keys you play. The notes on the roll keep their lines.
- **Let go** hands the line back to the notes. It stays that way until you move the wheel again.

**Live template.** Draw one good note, select it and click **Use as live template** on the **Mod wheels** tab (or right-click the note). Now every key you play follows the lines of that note.

**Recording what you play:**

1. Click **Rec** at the top. It turns red.
2. Press Play in Cubase and play. Notes, pitch wheel, mod wheels and sustain pedal all become notes and lines on the roll.
3. Click **Rec** again to stop recording.

- Set **GRID** to Free to keep your own timing. Any other setting moves the starts onto the grid.
- When the pattern comes round, new notes are added to the ones already there. Each time round is one Undo step.
- This is StrandLock's own **Rec**, not the record button in Cubase.

**Notes that sound late when you play.** StrandLock itself adds no delay. But Cubase works a little ahead of time on tracks you are not playing on. That is called
*ASIO-Guard*. Click the track's record or monitor button while you play, and Cubase handles it live. If it is still late, make the buffer smaller
(**Studio → Studio Setup**, your audio driver, **Control Panel**).

## 13. Macros and Quick Controls

The **Macros** tab has eight big knobs: **Speed, Spread, Heads, Refresh, Grain, Spray, Tone** and **Formant**. In the middle they change nothing. Turn one,
and every note changes at once. They are made for automation and for the knobs on your keyboard.

Cubase's **Quick Controls** are eight knobs per track. Open them in the track's Inspector. If you see the eight names there already, you are done.
If not, set them once: click an empty Quick Control, find StrandLock's parameters in the list, and pick the macros one after another. If Cubase offers to
save Quick Controls as a default, you need to do it only that one time.

## 14. Saves from the old StrandLock page

Did you make something in the old StrandLock page, the prototype that runs in a browser? You can bring it over.

1. Open that page in the same browser as before and press **F12**. A panel opens. Click **Console** in it.
2. Type this and press Enter: `copy(localStorage.getItem('strandlock_v4'))`
   (For the older third version: `copy(localStorage.getItem('strandlock_v3'))`)
3. In StrandLock, open the **Sound** tab, scroll down and click **Paste prototype save**.

You can also save that text as a `.json` file and drop it on the window. The notes and settings come in as one Undo step. If you used a sound file of
your own there, StrandLock asks you to load it again.

## 15. Good to know

- **A pattern is 1 to 32 bars long.** A new one has 4; **BARS** at the right end of the pattern strip changes that. A clip preset brings its own length
  (Pluck Decay, for example, is 2 bars).
- **Exports.** With a long Release, notes ring on past their end. Put the right locator in Cubase after the last note has died away, or the export
  may cut it off.
- **Long files.** One sound can be 10 minutes long. For a longer song you choose which 10 minutes to load.
- **Pressing Play inside a very long note.** Such a note may come in up to about a third of a second late. StrandLock works out where the sound should be
  in small steps, so that Cubase does not crackle.
- **Very thick sounds.** Many long grains with many heads can be too much work. Then StrandLock plays fewer heads on some notes instead of
  overloading Cubase. You notice it first at a sample rate of 96 kHz.
- **Lock with a long Release.** In Cloud with Lock, a note with 8 heads and long grains needs all of that power for itself. The tail of the note before it
  then ends early.
- **Very many notes.** All patterns together hold up to 4,096 notes. Close to that, dragging notes gets slow.
- **Crackles?** Make the buffer in Cubase bigger, use fewer **Heads**, or turn **Voices** down on the Sound tab. If you use Drive, set its **Quality**
  one step lower. It starts at 2x, so that is **Off**: much less work for the computer, but high notes can sound rough.
- **Preview, or the play button over the piano keys, is silent?** Cubase may have paused StrandLock. Turn off **Edit → Preferences → VST → Plug-ins → Suspend VST 3 plug-in
  processing when no audio signals are received**.

## 16. Something wrong? Tell me

**You dragged something in from Cubase and no sound came?** A line of text comes up over the window and says why. If the Diagnostics tab opened by itself,
Cubase sent something StrandLock does not know yet. Please send the report: it holds the whole text that Cubase sent, with the names of your
folders and files in it.

Open the **Diagnostics** tab in StrandLock and click **Copy report**. That copies a text with StrandLock's version, your sample rate, your
buffer size and more. Then open an issue at <https://github.com/kalanhattonre-bit/StrandLock/issues/new>, read the report through, paste it, and add:

- your **Cubase version** (Help → About Cubase),
- your **sample rate** and **buffer size** (Studio → Studio Setup → Audio System), if you could not copy the report,
- **the sound you used**: a built-in one, or what kind of file it was,
- **what you did, what you heard, and what you expected to hear.**

**Careful:** everybody can read an issue, and everybody can hear a sound you attach to it. Do not attach a sound or a kit that is private or that
belongs to somebody else. A kit has the sound inside. Describe it instead, or see whether a built-in sound does the same.

---

## Licences and credits

- StrandLock is made by Kalan Hatton.
- It is built with [JUCE](https://juce.com). JUCE has its own licence terms (a free open-source AGPLv3 option and commercial licences).
  **Check JUCE's licence before you share or sell builds of this plugin.**
- VST and Cubase are registered trademarks of Steinberg Media Technologies GmbH.

## For developers

Builds need CMake 3.22+ and a C++20 compiler. JUCE 8.0.15 is fetched automatically.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
build/StrandLockTests_artefacts/Release/StrandLockTests
```

- `docs/PLUGIN-PLAN.md` is the design. `docs/NOTES-*.md` say how each part was built, and why.
- `prototype-v4/` is the browser prototype. The plugin's sound and rules are checked against it, with the numbers in `Tests/fixtures`
  (`node tools/make-fixtures.js --check`). Its own tests run with `node prototype-v4/tests/run-all.js`.
- `StrandLock-handoff/` is the first brief.
- CI (`.github/workflows/build.yml`) builds on Windows and Linux, runs the tests, checks that the audio thread never allocates memory, runs
  pluginval at strictness 10, and draws pictures of the whole window. The pictures on this page come from there.
