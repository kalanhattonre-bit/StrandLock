// Reset everything (PLUGIN-PLAN 7.14, decisions 25 and 26).
//   - resetGivesANewInstance (state): from six different states the project saves the same bytes as a new instance, Undo brings the
//     state before back byte for byte, and Redo resets again; one undo step each.
//   - resetWhileItPlays (state): in the middle of a song, with Rec and Preview on: no allocation on the audio thread's side is
//     asked for here (the Debug allocation run listens to that), the sound goes on without a bad sample, and the result is the same.
//   - resetUndoneOnce (state): what comes after the Undo of a reset still has its own steps, and a project saved after a reset loads.

#include "SongRig.h"

#include "model/Bank.h"
#include "model/ClipEdit.h"
#include "model/Presets.h"
#include "params/ParamBridge.h"
#include "state/PresetFiles.h"
#include "state/StateChunks.h"
#include "state/StateFormat.h"
#include "support/Check.h"
#include "support/Harness.h"
#include "support/TestRegistry.h"

#include <cmath>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using state::Bytes;

    Bytes stateOf (StrandLockProcessor& p)
    {
        const auto m = songs::saveOf (p);
        const auto* d = static_cast<const std::uint8_t*> (m.getData());
        return Bytes (d, d + m.getSize());
    }

    /** The chunks that differ, for a failure's line. */
    std::string differences (const Bytes& a, const Bytes& b)
    {
        const auto pa = state::parseContainer (a.data(), a.size()), pb = state::parseContainer (b.data(), b.size());
        std::string out = fmt ("%d and %d bytes, %d and %d chunks", (int) a.size(), (int) b.size(), (int) pa.chunks.size(), (int) pb.chunks.size());
        for (std::size_t i = 0; i < std::min (pa.chunks.size(), pb.chunks.size()); ++i)
        {
            const auto &x = pa.chunks[i], &y = pb.chunks[i];
            if (x.tag != y.tag || x.payloadLength != y.payloadLength || (x.payloadLength > 0 && std::memcmp (x.payload, y.payload, x.payloadLength) != 0))
                out += "; " + state::tagName (x.tag) + " differs from " + state::tagName (y.tag);
        }
        return out;
    }

    model::ClipPtr presetClip (const char* id) { return std::make_shared<const model::Clip> (*model::loadClipPreset (id)); }

    void moveEverything (StrandLockProcessor& p, std::uint32_t seed)
    {
        songs::Noise noise (seed);
        for (int i = 0; i < params::kNumParams; ++i)
        {
            const auto& s = params::kParams[i];
            const double u = (double) (noise.next() * 0.5f + 0.5f);
            if (i != params::index (params::P::bypass))
                songs::setPlain (p, static_cast<params::P> (i), params::legalPlain (i, (float) (s.min + u * (s.max - s.min))));
        }
    }

    void pushAll (StrandLockProcessor& p)
    {
        std::vector<params::P> all;
        for (int i = 0; i < params::kNumParams; ++i)
            all.push_back (static_cast<params::P> (i));
        p.pushUndoStep ("Setup", all);
    }

    void fillBank (StrandLockProcessor& p)
    {
        model::Bank b = model::bankOf (presetClip ("legato-lead"));
        b.slots[0].name = "Verse";
        b.slots[1] = { "Refrain", presetClip ("bloom") };
        b.slots[5] = { "Bridge", presetClip ("vowel-morph") };
        b.play = 1;
        b.start = 1;
        b.triggerZoneStart = 12;
        p.getDocument().replaceBank (b, 5);
        p.selectPattern (1);
        p.loadClipPreset ("backward-vowel");
    }

    juce::File smallSound()
    {
        static const juce::File file = []
        {
            const auto f = songs::tempFolder ("reset").getChildFile ("a tone.wav");
            songs::writeWav16 (f, 1, 44100.0, 3 * 44100, [] (std::int64_t start, int count, float* const* o)
            {
                for (int i = 0; i < count; ++i)
                    o[0][i] = 0.3f * (float) std::sin (2.0 * 3.141592653589793 * 220.0 * (double) (start + i) / 44100.0);
            });
            return f;
        }();
        return file;
    }

    void settle (StrandLockProcessor& p)
    {
        p.waitForSounds (60000);
        p.waitForAnalysis (60000);
        p.waitForEmbed (60000);
    }

    void changeWindow (StrandLockProcessor& p)
    {
        auto ui = p.getUiState();
        ui.mode = 8;
        ui.subLane = "heads";
        ui.tab = "macros";
        ui.folded = 0;
        ui.zoomH = 2.5f;
        ui.scrollBeat = 7.0;
        ui.gridBeats = 0.5f;
        ui.copyMask = 5;
        ui.stripViewA = 0.25;
        ui.stripViewB = 0.5;
        ui.trailing = { 1, 2, 3 };
        p.setUiState (ui);
    }

    struct Case
    {
        const char* what;
        std::function<void (StrandLockProcessor&)> make;
    };

    std::vector<Case> cases()
    {
        return {
            { "every knob moved, another starter, key, wheels", [] (StrandLockProcessor& p)
              {
                  p.loadStarterSound (sounds::StarterId::pad);
                  p.waitForSounds();
                  moveEverything (p, 7);
                  auto s = p.getInstState();
                  s.seed = 41;
                  s.key = 9;
                  s.scale = "Minor";
                  s.scaleLock = 1;
                  s.mod1Target = "formant";
                  s.mod1Cc = 21;
                  s.mod2Target = "off";
                  p.setInstState (s);
                  pushAll (p);
              } },
            { "patterns in four slots, on Triggered, the window's own settings", [] (StrandLockProcessor& p) { fillBank (p); changeWindow (p); } },
            { "a sound file kept in the project, with a Region", [] (StrandLockProcessor& p)
              {
                  p.loadSoundFile (smallSound());
                  p.waitForSounds (60000);
                  p.setRegionStep (0.1234567890123, 0.7654321098765, "Region");
              } },
            { "a sound file by its link only", [] (StrandLockProcessor& p)
              {
                  p.setKeepInProject (false);
                  p.loadSoundFile (smallSound());
                  p.waitForSounds (60000);
                  changeWindow (p);
              } },
            { "a project from a later version, with a chunk nobody here knows", [] (StrandLockProcessor& p)
              {
                  StrandLockProcessor from;
                  from.waitForSounds();
                  fillBank (from);
                  const auto bytes = stateOf (from);
                  const auto parsed = state::parseContainer (bytes.data(), bytes.size());
                  Bytes chunks;
                  int at = 0;
                  for (const auto& c : parsed.chunks)
                  {
                      if (++at == 3)
                          state::appendChunk (chunks, state::fourCC ("ZZZZ"), 1, 0, { 9, 8, 7, 6, 5 });
                      state::appendChunk (chunks, c.tag, c.version, c.flags, Bytes (c.payload, c.payload + c.payloadLength));
                  }
                  const auto whole = state::makeContainer (chunks);
                  p.setStateInformation (whole.data(), (int) whole.size());
                  p.waitForSounds (60000);
                  p.editClip ("Delete", model::removeNotes (*p.getDocument().current(), p.getDocument().current()->notes[0]->id));
              } },
            { "a kit of mine, then a note selected", [] (StrandLockProcessor& p)
              {
                  {
                      StrandLockProcessor from;
                      from.waitForSounds();
                      moveEverything (from, 3);
                      fillBank (from);
                      (void) from.saveKit ("reset kit", StrandLockProcessor::PresetKeep::automatic);
                      from.waitForPresetSaves (60000);
                  }
                  (void) p.loadKitFile (state::presetFile (state::PresetKind::kit, "reset kit"));
                  p.waitForSounds (60000);
                  p.getDocument().setSelection ({ p.getDocument().current()->notes[0]->id }, p.getDocument().current()->notes[0]->id);
              } },
        };
    }
}

//==================================================================================================
SL_TEST ("state", resetGivesANewInstance)
{
    section ("Reset everything: from six states the project saves what a new instance saves, byte for byte; Undo brings every byte back");

    StrandLockProcessor fresh;
    settle (fresh);
    const auto wanted = stateOf (fresh);

    int n = 0, resetRight = 0, undoRight = 0, redoRight = 0, steps = 0;
    const auto all = cases();
    for (const auto& c : all)
    {
        StrandLockProcessor p;
        settle (p);
        c.make (p);
        settle (p);
        const auto before = stateOf (p);
        const auto stepsBefore = p.historySize();
        const bool differs = before != wanted;
        p.takeSoundReports();

        const bool asked = p.resetEverything() != 0;
        settle (p);
        const auto after = stateOf (p);
        std::string toast;
        for (const auto& r : p.takeSoundReports())
            toast = r.message;
        const bool step = p.historySize() == stepsBefore + 1 && p.undoLabel().value_or ("") == "Reset everything" && ! p.isRecArmed() && ! p.isPreviewOn();
        const bool kitGone = ! p.isKitLoaded ("reset kit");

        p.undo();
        settle (p);
        const auto undone = stateOf (p);
        p.redo();
        settle (p);
        const auto redone = stateOf (p);

        ++n;
        resetRight += asked && differs && after == wanted && kitGone && toast == "Everything is back to how StrandLock starts. Undo brings it all back." ? 1 : 0;
        steps += step ? 1 : 0;
        undoRight += undone == before ? 1 : 0;
        redoRight += redone == wanted ? 1 : 0;
        if (after != wanted)
            note (fmt ("%s, after the reset: %s", c.what, differences (after, wanted).c_str()));
        if (undone != before)
            note (fmt ("%s, after Undo: %s", c.what, differences (undone, before).c_str()));
        if (redone != wanted)
            note (fmt ("%s, after Redo: %s", c.what, differences (redone, wanted).c_str()));
    }
    check (n == 6 && resetRight == n, fmt ("%d of %d: the saved project is a new instance's, byte for byte (%d bytes)", resetRight, n, (int) wanted.size()));
    check (steps == n, fmt ("%d of %d: one undo step \"Reset everything\"", steps, n));
    check (undoRight == n, fmt ("%d of %d: Undo brings the state before back, byte for byte", undoRight, n));
    check (redoRight == n, fmt ("%d of %d: Redo resets it again", redoRight, n));
}

SL_TEST ("state", resetWhileItPlays)
{
    section ("Reset everything while the song plays, with Rec on and a chord held: the audio stays finite, Rec ends first, and Undo is whole");

    StrandLockProcessor fresh;
    settle (fresh);
    const auto wanted = stateOf (fresh);

    int right = 0, n = 0;
    for (const auto& c : cases())
    {
        StrandLockProcessor p;
        settle (p);
        c.make (p);
        settle (p);
        harness::FakePlayHead head;
        head.info.setBpm (120.0);
        head.info.setIsPlaying (true);
        p.setPlayHead (&head);
        std::vector<harness::MidiEvent> events;
        for (const int note : { 48, 55, 64 })
        {
            events.push_back (harness::noteOn (2400, note, 100));
            events.push_back (harness::noteOff (90000, note));
        }
        Bytes before;
        bool recWas = false, recIs = true;
        const auto out = harness::render (p, 48000.0, 96000, harness::fixedBlocks (512), events, 512, [&] (juce::int64 start, int)
        {
            head.info.setPpqPosition ((double) start / 24000.0);
            if (start == 512 * 40)
            {
                before = stateOf (p);
                p.setRecArmed (true);
                recWas = p.isRecArmed();
            }
            if (start == 512 * 50)
                (void) p.resetEverything();
            if (start == 512 * 60)   // the message thread takes it up while the blocks go on
            {
                p.waitForSounds (60000);
                recIs = p.isRecArmed();
            }
        });
        p.setPlayHead (nullptr);
        p.releaseResources();
        settle (p);
        int bad = 0;
        for (std::size_t i = 0; i < out.left.size(); ++i)
            bad += std::isfinite (out.left[i]) && std::isfinite (out.right[i]) ? 0 : 1;
        const auto after = stateOf (p);
        const bool named = p.undoLabel().value_or ("") == "Reset everything";
        p.undo();
        settle (p);
        // what Rec took from the held chord is its own step before the reset
        if (p.undoLabel().value_or ("").find ("Rec") != std::string::npos)
        {
            p.undo();
            settle (p);
        }
        const auto undone = stateOf (p);
        ++n;
        const bool ok = bad == 0 && recWas && ! recIs && after == wanted && named && undone == before;
        right += ok ? 1 : 0;
        if (! ok)
            note (fmt ("%s: %d bad samples, Rec %d then %d, reset %s, undo \"%s\" %s", c.what, bad, (int) recWas, (int) recIs, differences (after, wanted).c_str(),
                       p.undoLabel().value_or ("").c_str(), differences (undone, before).c_str()));
    }
    check (n == 6 && right == n, fmt ("%d of %d", right, n));
}

SL_TEST ("state", resetThenOn)
{
    section ("Reset everything: the work goes on after it, an Undo of it leaves the earlier steps, and a reset of a new instance is still one step");

    StrandLockProcessor p;
    settle (p);
    p.loadClipPreset ("bloom");
    changeWindow (p);
    const auto steps = p.historySize();
    const auto first = stateOf (p);
    (void) p.resetEverything();
    settle (p);
    p.loadClipPreset ("scatter-18t");
    p.undo();
    p.undo();
    settle (p);
    const bool back = stateOf (p) == first && p.historySize() >= steps;
    p.undo();   // the clip preset before the reset
    const bool earlier = p.undoLabel().value_or ("") != "Reset everything" && p.getUiState().tab == "macros";
    check (back && earlier, "an edit after it, two Undos: every byte from before; the next Undo is the step before the reset, and leaves the window's settings alone");

    // the newest load wins: a sound picked right after it
    StrandLockProcessor q;
    settle (q);
    moveEverything (q, 5);
    pushAll (q);
    const auto count = q.historySize();
    q.getSampleManager().setHeld (true);
    (void) q.resetEverything();
    q.loadStarterSound (sounds::StarterId::pad);
    q.getSampleManager().setHeld (false);
    settle (q);
    check (q.historySize() == count + 1 && q.getSampleRef().starterId == "pad", "a sound picked before the reset was taken up wins, as with kits: one step, no half reset");
}
