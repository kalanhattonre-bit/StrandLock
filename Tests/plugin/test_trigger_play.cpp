// Triggered play through the processor (M8.5 P3; PLUGIN-PLAN 1.10 "Triggered play", 7.11 decisions 5, 10 and 11):
// - Rec writes the keys into the selected pattern, at that pattern's own beat while a trigger holds it and at the song's place
//   when another one plays, and never a trigger note;
// - MIDI Learn and the live template never see a trigger note;
// - the slot commands, Undo and a loaded project reach the engine: what a trigger plays is what the bank holds.
// Groups "rec" and "state". The engine's rows are in Tests/engine/test_triggers.cpp.

#include <juce_audio_processors/juce_audio_processors.h>

#include "PluginProcessor.h"
#include "core/Lanes.h"
#include "model/Bank.h"
#include "model/Clip.h"
#include "model/Node.h"
#include "support/Check.h"
#include "support/Harness.h"
#include "support/TestRegistry.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;

    constexpr double kSr = 48000.0;
    constexpr juce::int64 kBeat = 24000;   // at 120 bpm

    model::Clip clipOf (int bars, const std::vector<model::Note>& notes)
    {
        model::Clip c = model::newClip (bars);
        for (const auto& n : notes)
            c.notes.push_back (std::make_shared<const model::Note> (n));
        return c;
    }

    /** A processor on Triggered whose third pattern (note 2 of the zone) is selected, and a host. */
    struct Rig
    {
        StrandLockProcessor p;
        harness::FakePlayHead head;
        std::function<void (juce::int64)> before;

        explicit Rig (bool triggered = true)
        {
            p.waitForSounds();
            p.setPlayHead (&head);
            head.info.setBpm (120.0);
            head.info.setIsPlaying (true);
            auto ui = p.getUiState();
            ui.gridBeats = 0.0f;
            p.setUiState (ui);
            p.editClip ("first", clipOf (2, { model::mkNote (48, 0, 1, "one") }));
            p.selectPattern (2);
            p.editClip ("third", clipOf (1, { model::mkNote (55, 3, 0.5, "old") }));
            if (triggered)
                p.setBankPlay (model::BankPlay::triggered);
        }

        ~Rig()
        {
            p.setPlayHead (nullptr);
            p.releaseResources();
        }

        Rig (const Rig&) = delete;
        Rig& operator= (const Rig&) = delete;

        harness::Rendered play (const std::vector<harness::MidiEvent>& events, juce::int64 total)
        {
            p.waitForSnapshot();
            int block = 0;
            return harness::render (p, kSr, total, harness::fixedBlocks (256), events, 256, [&] (juce::int64 start, int)
            {
                if (++block % 8 == 0)
                    p.hearAudioThread();
                head.info.setPpqPosition ((double) start / (double) kBeat);
                if (before)
                    before (start);
            });
        }

        std::vector<model::NotePtr> notes() const { return p.getDocument().current()->notes; }
    };

    /** The clip holds a note at this pitch, start and length (within 1e-6 beat). */
    bool holds (const std::vector<model::NotePtr>& notes, double pitch, double s, double l)
    {
        return std::any_of (notes.begin(), notes.end(), [=] (const model::NotePtr& n)
        {
            return std::abs (n->p - pitch) < 1e-9 && std::abs (n->s - s) < 1e-6 && std::abs (n->l - l) < 1e-6;
        });
    }

    std::string listOf (const std::vector<model::NotePtr>& notes)
    {
        std::string s;
        for (const auto& n : notes)
            s += fmt ("%s%g at %.6f for %.6f", s.empty() ? "" : "; ", n->p, n->s, n->l);
        return s;
    }

    double peakOf (const harness::Rendered& r, juce::int64 from, juce::int64 to)
    {
        double peak = 0.0;
        for (auto i = (std::size_t) from; i < (std::size_t) to && i < r.left.size(); ++i)
            peak = std::max ({ peak, std::abs ((double) r.left[i]), std::abs ((double) r.right[i]) });
        return peak;
    }
}

//==================================================================================================
SL_TEST ("rec", recNeverTakesATrigger)
{
    section ("Rec on Triggered: the keys go into the selected pattern at its own beat, a trigger note never; with another pattern playing, at the song's place");

    {
        Rig r;
        const auto first = r.p.getDocument().bank().slots[0].clip;
        r.p.setRecArmed (true);
        const juce::int64 t = 1000;
        r.play ({ harness::noteOn (t, 2, 100), harness::noteOn (t + kBeat, 60, 100), harness::noteOff (t + kBeat * 3 / 2, 60),
                  harness::noteOn (t + kBeat * 6, 72, 64), harness::noteOff (t + kBeat * 13 / 2, 72), harness::noteOff (t + kBeat * 7, 2) },
                t + kBeat * 8);
        r.p.setRecArmed (false);
        const auto got = r.notes();
        check (got.size() == 3 && holds (got, 55, 3, 0.5) && holds (got, 60, 1, 0.5) && holds (got, 72, 2, 0.5) && r.p.getSelectedPattern() == 2,
               "two keys over two passes of the triggered pattern: " + listOf (got));
        check (r.p.getDocument().bank().slots[0].clip == first, "the other pattern is as it was");
    }
    {
        Rig r;
        r.p.setRecArmed (true);
        // the first pattern plays, the third is selected (4 beats long): song beat 5.25 is its beat 1.25
        r.play ({ harness::noteOn (1000, 0, 100), harness::noteOn (kBeat * 21 / 4, 64, 100), harness::noteOff (kBeat * 23 / 4, 64) }, kBeat * 7);
        r.p.setRecArmed (false);
        check (r.notes().size() == 2 && holds (r.notes(), 64, 1.25, 0.5), "another pattern plays: the key is at the song's place in the selected one: " + listOf (r.notes()));
    }
    {
        Rig r;
        r.p.setRecArmed (true);
        // a key held over the same trigger pressed again: the pattern starts again under it
        r.play ({ harness::noteOn (1000, 2, 100), harness::noteOn (1000 + 2 * kBeat, 67, 100), harness::noteOff (1000 + 3 * kBeat, 2), harness::noteOn (1000 + 3 * kBeat, 2, 100),
                  harness::noteOff (1000 + 3 * kBeat + kBeat / 2, 67) },
                1000 + 5 * kBeat);
        r.p.setRecArmed (false);
        check (r.notes().size() == 3 && holds (r.notes(), 67, 2, 1) && holds (r.notes(), 67, 0, 0.5),
               "a key held while the trigger starts its pattern again: one note up to there, one from beat 0: " + listOf (r.notes()));
    }
    {
        // a no-op is not a pass: on Follow song note 2 is a key, and Rec takes it (an octave or more up, where the roll shows it)
        Rig r (false);
        r.p.setRecArmed (true);
        r.play ({ harness::noteOn (1000, 2, 100), harness::noteOff (13000, 2) }, 20000);
        r.p.setRecArmed (false);
        check (r.notes().size() == 2, "control: on Follow song the same note is a key and is recorded: " + listOf (r.notes()));
    }
}

SL_TEST ("rec", learnAndTemplateNeverSeeATrigger)
{
    section ("MIDI Learn waits through a trigger note, and the live template shapes the keys but not a triggered pattern");

    {
        Rig r;
        r.p.learnWheel (0);
        r.play ({ harness::noteOn (100, 2, 100), harness::noteOff (3000, 2) }, 8192);
        r.p.hearAudioThread();
        const bool waits = r.p.getInstState().mod1Cc == 1;
        r.play ({ harness::noteOn (100, 2, 100), harness::controller (2000, 20, 64) }, 8192);
        r.p.hearAudioThread();
        check (waits && r.p.getInstState().mod1Cc == 20, fmt ("a trigger teaches Mod 1 nothing; the CC after it does (CC %d)", (int) r.p.getInstState().mod1Cc));
    }

    const auto play = [] (bool withTemplate, int note)
    {
        Rig r;
        model::Note shape = model::mkNote (55, 3, 0.5, "old");
        shape.lane (core::LaneId::amp) = model::NodeList { model::mkNode (0, 0.05), model::mkNode (1, 0.9) };
        r.p.editClip ("shape", clipOf (1, { shape, model::mkNote (60, 0, 2, "plain") }));
        if (withTemplate)
            r.p.setLiveTemplate ("old");
        return r.play ({ harness::noteOn (500, note, 100), harness::noteOff (90000, note) }, 100000);
    };
    const double onTrigger = harness::maxDifference (play (true, 2), play (false, 2)), onKey = harness::maxDifference (play (true, 60), play (false, 60));
    check (! (onTrigger > 0.0), fmt ("a triggered pattern is the same with a live template and without (%.2e)", onTrigger));
    check (onKey > 0.01, fmt ("control: a key is not (%.3f)", onKey));
}

SL_TEST ("state", triggersPlayWhatTheBankHolds)
{
    section ("The slot commands, Undo and a loaded project reach the engine: a trigger plays what the bank holds, with nothing to wait for");

    // Duplicate, Clear and Undo
    {
        Rig r;
        const auto playSlot = [&r] (int note) { return r.play ({ harness::noteOn (0, note, 100) }, 2 * kBeat); };
        const auto one = playSlot (0);
        check (peakOf (one, 0, kBeat) > 0.02 && ! (peakOf (playSlot (1), 0, 2 * kBeat) > 0.0), "slot 1 plays; the empty slot 2 is silent");
        const auto copy = r.p.duplicatePattern (0);
        check (copy.done && copy.slot == 1 && ! (harness::maxDifference (playSlot (1), one) > 0.0), "Duplicate of slot 1 into slot 2: note 1 plays the same samples");
        r.p.clearPattern (1);
        check (! (peakOf (playSlot (1), 0, 2 * kBeat) > 0.0), "Clear: silent again");
        r.p.undo();
        check (! (harness::maxDifference (playSlot (1), one) > 0.0), "Undo: it plays again");
    }

    // The Play switch while a trigger is held: Undo of "Play: Triggered" lets the pattern go
    {
        Rig r;
        r.head.info.setIsPlaying (false);
        int held = -2, after = -2;
        r.before = [&] (juce::int64 start)
        {
            if (start == 40 * 256)
            {
                held = r.p.getPlayingPattern();
                r.p.undo();
                r.p.waitForSnapshot();
            }
            if (start == 60 * 256)
                after = r.p.getPlayingPattern();
        };
        r.p.waitForSnapshot();
        const auto out = r.play ({ harness::noteOn (0, 0, 100), harness::noteOff (80 * 256, 0) }, 100 * 256);
        check (held == 0 && after == -1 && r.p.getDocument().bank().playMode() == model::BankPlay::followSong && peakOf (out, 30 * 256, 40 * 256) > 0.02
                   && ! (peakOf (out, 41 * 256 + 2881, 100 * 256) > 0.0),
               fmt ("Play goes back to Follow song under a held trigger: its pattern lets go (slot %d, then %d), and its note-off does nothing", held, after));
    }

    // A project
    {
        Rig r;
        r.p.setTriggerZoneStart (24);
        r.p.setBankStart (model::BankStart::lockedToTheSong);
        juce::MemoryBlock saved;
        r.p.getStateInformation (saved);
        const std::vector<harness::MidiEvent> events { harness::noteOn (700, 24, 100), harness::noteOff (30000, 24), harness::noteOn (30000, 26, 100), harness::noteOn (50000, 40, 90) };
        const auto want = r.play (events, 6 * kBeat);

        Rig other (false);
        other.p.setStateInformation (saved.getData(), (int) saved.getSize());
        other.p.waitForSounds();
        const double d = harness::maxDifference (other.play (events, 6 * kBeat), want);
        check (! (d > 0.0) && peakOf (want, 0, 6 * kBeat) > 0.02, fmt ("a project saved with its zone from note 24, Locked: loaded, the same notes play the same samples (%.2e)", d));
    }
}
