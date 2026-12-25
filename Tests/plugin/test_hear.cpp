// Hearing notes while they are edited, through the processor (T1, PLUGIN-PLAN 7.14 decisions 1 and 5). Rows:
// - the newest edit: 200 edits, each followed at once by its hearing, with the compiler held back: nothing older is heard, and what
//   is heard then has the edit's pitch; a clip version that never comes leaves silence, and the request ends after 1 s;
// - outside: Rec records nothing of it; all notes off, Cubase's start, Preview's start, another pattern on screen and a
//   project load end it; the project load takes the start marker away;
// - a hearing asked for while Cubase gave StrandLock no time for a second is dropped, also one that was already waiting for its
//   clip version then, and one from before prepareToPlay;
// - Preview plays from the marker, and jumps to it while it runs;
// - no allocation on the audio thread (group "alloc", so the Debug-CRT run checks it too).

#include <juce_audio_processors/juce_audio_processors.h>

#include "PluginProcessor.h"
#include "doc/CommandQueue.h"
#include "doc/SnapshotPublisher.h"
#include "model/Clip.h"
#include "params/ParamIds.h"
#include "params/ParameterLayout.h"
#include "support/AllocCounter.h"
#include "support/Check.h"
#include "support/Harness.h"
#include "support/Measure.h"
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
    constexpr int kBlock = 256;

    model::Clip clipOf (int bars, const std::vector<model::Note>& notes)
    {
        model::Clip c = model::newClip (bars);
        for (const auto& n : notes)
            c.notes.push_back (std::make_shared<const model::Note> (n));
        return c;
    }

    /** The processor on Tape with one long note in the pattern's second half, and Cubase, stopped at beat 2. */
    struct Rig
    {
        StrandLockProcessor p;
        harness::FakePlayHead head;
        juce::AudioBuffer<float> buffer { 2, kBlock };
        juce::MidiBuffer midi;
        double ppq = 2.0;
        bool playing = false;

        Rig()
        {
            p.setPlayHead (&head);
            p.setPlayConfigDetails (0, 2, kSr, kBlock);
            p.prepareToPlay (kSr, kBlock);
            p.waitForSounds();
            params::setPlainValue (p.getParam (params::P::engine), params::index (params::P::engine), 0.0f);
            p.editClip ("start", clipOf (4, { model::mkNote (60, 8, 8, "n") }));
            p.waitForSnapshot();
        }

        ~Rig()
        {
            p.setPlayHead (nullptr);
            p.releaseResources();
        }

        Rig (const Rig&) = delete;
        Rig& operator= (const Rig&) = delete;

        /** Renders secs seconds (whole blocks) and gives the left channel. */
        std::vector<float> run (double secs)
        {
            std::vector<float> out;
            const auto blocks = (int) std::ceil (secs * kSr / kBlock);
            for (int b = 0; b < blocks; ++b)
            {
                head.info.setIsPlaying (playing);
                head.info.setBpm (120.0);
                head.info.setPpqPosition (ppq);
                if (playing)
                    ppq += kBlock * 2.0 / kSr;
                p.processBlock (buffer, midi);
                midi.clear();
                out.insert (out.end(), buffer.getReadPointer (0), buffer.getReadPointer (0) + kBlock);
            }
            return out;
        }

        double level (double secs)
        {
            const auto x = run (secs);
            return measure::peak (x.data(), x.size());
        }

        /** The long note is heard, then what happens: silent 50 ms later. */
        bool endsWith (const std::function<void()>& what)
        {
            p.waitForSnapshot();
            p.hearNote ("n");
            const bool before = level (0.2) > 0.01;
            what();
            run (0.05);
            return before && level (0.2) < 1e-5;
        }
    };

    double pitchHz (double note) { return 440.0 * std::pow (2.0, (note - 69.0) / 12.0); }
}

SL_TEST ("plugin", hearingTheNewestEdit)
{
    section ("A hearing right after an edit plays the edit, however slow the compiler: 200 edits; a version that never comes leaves silence");

    Rig r;
    auto& publisher = r.p.getSnapshotPublisher();
    int right = 0;
    double worst = 0.0;
    for (int i = 0; i < 200; ++i)
    {
        const double pitch = 50 + (i * 11) % 24;
        publisher.setHeld (true);
        if (i % 3 == 0)
        {   // a quick drag: two edits, two hearings, and only the last counts
            r.p.editClip ("drag", clipOf (4, { model::mkNote (pitch + 5, 8, 8, "n") }));
            r.p.hearNote ("n");
            r.run (0.005);
        }
        r.p.editClip ("edit", clipOf (4, { model::mkNote (pitch, 8, 8, "n") }));
        r.p.hearNote ("n");
        r.run (0.01);   // the audio runs on while the edit waits for its compiler
        publisher.setHeld (false);
        r.p.waitForSnapshot();
        const auto x = r.run (0.42);
        const double cents = std::abs (measure::centsBetween (measure::autocorrFundamentalHz (x, kSr, pitchHz (pitch) * 0.7, pitchHz (pitch) * 1.4), pitchHz (pitch)));
        worst = std::max (worst, cents);
        right += cents < 10.0 && measure::peak (x.data() + 4800, x.size() - 4800) > 0.01 ? 1 : 0;
    }
    check (right == 200, fmt ("%d of 200 hearings have the edit's pitch (the furthest %.2f cents off)", right, worst));

    r.p.hearStop();
    r.run (0.05);
    publisher.setHeld (true);
    r.p.editClip ("edit", clipOf (4, { model::mkNote (72, 8, 8, "n") }));
    r.p.hearNote ("n");
    const double early = r.level (0.5);
    publisher.setHeld (false);
    r.p.waitForSnapshot();
    const double then = r.level (0.2);
    check (early < 1e-5 && then > 0.01, "while the edit waits nothing sounds, not even the note as it was; half a second later it is heard");

    r.p.hearStop();
    r.run (0.05);
    publisher.setHeld (true);
    r.p.editClip ("edit", clipOf (4, { model::mkNote (67, 8, 8, "n") }));
    r.p.hearNote ("n");
    const double waiting = r.level (1.1);
    publisher.setHeld (false);
    r.p.waitForSnapshot();
    check (waiting < 1e-5 && r.level (0.3) < 1e-5, "after a second without it the request is over");

    // let go while it waits: the note is heard all the same, and only up to its 4 s
    publisher.setHeld (true);
    r.p.editClip ("edit", clipOf (16, { model::mkNote (64, 8, 32, "n") }));
    r.p.hearNote ("n");
    r.p.hearLetGo();
    r.run (0.05);
    publisher.setHeld (false);
    r.p.waitForSnapshot();
    const double heard = r.level (3.8);
    r.run (0.5);
    check (heard > 0.01 && r.level (0.2) < 1e-5, "let go before it could start: heard, and over after 4 s");

    // Cubase gives no time for a second: what the mouse did then is old
    r.p.hearTone (64.5, 0.8, true);
    r.p.hearNote ("n");
    juce::Thread::sleep (1100);
    check (r.level (0.3) < 1e-5, "a hearing older than a second is not played");
    r.p.hearTone (64.5, 0.8, true);
    const auto tone = r.run (0.5);
    const double off = measure::centsBetween (measure::autocorrFundamentalHz (tone, kSr, 200.0, 500.0), pitchHz (64.5));
    check (std::abs (off) < 3.0, fmt ("a tone between two keys through the processor: %.2f cents off", off));
    r.p.hearLetGo();
    r.run (0.05);
    check (r.level (0.1) < 1e-5, "and it ends when it is let go");

    // the same while the request already waits in the audio thread for its clip version
    int pitchNow = 69;   // each time another pitch: the same clip again would be no edit, and nothing would wait
    const auto waits = [&r, &publisher, &pitchNow] (const std::function<void()>& meanwhile)
    {
        r.p.hearStop();
        r.run (0.05);
        publisher.setHeld (true);
        r.p.editClip ("edit", clipOf (4, { model::mkNote (++pitchNow, 8, 8, "n") }));
        r.p.hearNote ("n");
        const bool silent = r.level (0.02) < 1e-5;
        publisher.setHeld (false);
        r.p.waitForSnapshot();
        meanwhile();
        const double after = r.level (0.3);
        return silent ? after : -1.0;
    };
    const double soon = waits ([] {}), late = waits ([] { juce::Thread::sleep (2100); }), prepared = waits ([&r] { r.p.prepareToPlay (kSr, kBlock); });
    check (soon > 0.01 && late >= 0.0 && late < 1e-5 && prepared >= 0.0 && prepared < 1e-5,
           fmt ("a note that waits for its clip is heard (%.3f), but not after 2 s without a block (%.6f), nor after prepareToPlay (%.6f)", soon, late, prepared));
}

SL_TEST ("plugin", previewStartsAtTheMarker)
{
    section ("The start marker: Preview begins on it, and a press on the ruler while it runs jumps there; moving the marker alone changes nothing");

    Rig r;
    r.ppq = 7.3;   // where Cubase stands, stopped
    const double step = kBlock * 2.0 / kSr;   // beats a block at 120 bpm; the snapshot shows where the next block begins
    const auto block = [&r]
    {
        r.run (0.5 * kBlock / kSr);
        return r.p.getDiag().snapshot();
    };
    const auto isAt = [] (double a, double b) { return std::abs (a - b) < 1e-9; };

    r.p.setStartMarker (2.0);
    const auto before = block();
    r.p.playFromStart();
    const auto first = block();
    check (! before.previewPlaying && first.previewPlaying && isAt (first.previewBeat, 2.0 + step), fmt ("the first block begins at beat 2 (the next one at %.6f, expected %.6f)", first.previewBeat, 2.0 + step));
    auto at = first;
    for (int i = 0; i < 9; ++i)
        at = block();
    r.p.setStartMarker (3.5);
    const auto alone = block();
    check (isAt (at.previewBeat, 2.0 + 10.0 * step) && isAt (alone.previewBeat, 2.0 + 11.0 * step), fmt ("a marker moved without playing leaves it where it is (%.6f)", alone.previewBeat));
    r.p.playFromStart();
    const auto jumped = block();
    check (isAt (jumped.previewBeat, 3.5 + step), fmt ("played from there while it runs, it jumps to 3.5 (%.6f)", jumped.previewBeat));
    r.p.playFromStart();
    const auto again = block();
    check (isAt (again.previewBeat, 3.5 + step), fmt ("and again from the same marker (%.6f)", again.previewBeat));
    r.p.setPreview (false);
    (void) block();
    r.p.clearStartMarker();
    r.p.setPreview (true);
    const auto cursor = block();
    check (isAt (cursor.previewBeat, 7.3 + step), fmt ("without a marker it begins at Cubase's cursor, beat 7.3 (%.6f)", cursor.previewBeat));
}

SL_TEST ("plugin", hearingEnds)
{
    section ("What ends a hearing: stop, all notes off, Cubase's start, Preview, another pattern, a project; Rec records none of it");

    {
        Rig r;
        check (! r.endsWith ([] {}), "it goes on by itself while the mouse button is down");
        check (r.endsWith ([&] { r.p.hearStop(); }), "hearStop");
        check (r.endsWith ([&] { r.p.getCommandQueue().push (doc::UiCommand::allNotesOff()); }), "all notes off");
        check (r.endsWith ([&] { r.playing = true; }), "Cubase starts (where the pattern has no note)");
        check (! r.endsWith ([] {}), "while Cubase plays a note can be heard beside the song");
        check (! r.endsWith ([&] { r.ppq = 1.0; }), "and it rings on when Cubase's cycle comes round");
        r.playing = false;
        r.ppq = 2.0;
        r.run (0.1);
        check (r.endsWith ([&] { r.p.setPreview (true); }) && r.p.isPreviewPlaying(), "Preview starts");
        check (! r.endsWith ([] {}), "while Preview plays a note can be heard beside it");
        r.p.setPreview (false);
        r.run (0.1);
        check (r.endsWith ([&] { r.p.selectPattern (1); }), "another pattern comes on screen");
    }
    {
        Rig r;
        r.p.setStartMarker (3.0);
        juce::MemoryBlock project;
        r.p.getStateInformation (project);
        const bool had = r.p.getStartMarker().has_value();
        const bool ended = r.endsWith ([&] { r.p.setStateInformation (project.getData(), (int) project.getSize()); });
        check (ended && had && ! r.p.getStartMarker().has_value(), "a project load ends it, and the start marker is gone (it is not part of the project)");
    }
    {
        Rig r;
        r.playing = true;
        r.ppq = 0.0;
        r.run (0.1);
        r.p.setRecArmed (true);
        r.run (0.1);
        r.p.hearNote ("n");
        r.run (0.1);
        r.p.hearChordAt ("n");
        r.run (0.1);
        r.p.hearTone (61.3, 0.8, true);
        r.run (0.1);
        r.p.hearAudioThread();
        r.midi.addEvent (juce::MidiMessage::noteOn (1, 72, (juce::uint8) 100), 0);
        r.run (0.2);
        r.midi.addEvent (juce::MidiMessage::noteOff (1, 72), 0);
        r.run (0.1);
        r.p.hearLetGo();
        r.run (0.1);
        r.p.setRecArmed (false);
        const auto& notes = r.p.getDocument().current()->notes;
        const auto keys = std::count_if (notes.begin(), notes.end(), [] (const model::NotePtr& n) { return std::abs (n->p - 72.0) < 1e-9; });
        check (notes.size() == 2 && keys == 1, fmt ("Rec writes the key played and nothing of the hearings (%d notes, %d of them the key)", (int) notes.size(), (int) keys));
    }
}

SL_TEST ("alloc", hearingAllocatesNothing)
{
    section ("20 s at 48 kHz / 64-sample blocks with notes, chords and tones heard, followed, let go and stopped, edits under them, the start marker "
             "and Preview: no allocation or free on the audio thread");

    constexpr int block = 64;
    StrandLockProcessor proc;
    harness::FakePlayHead head;
    proc.setPlayHead (&head);
    proc.setPlayConfigDetails (0, 2, kSr, block);
    proc.prepareToPlay (kSr, block);
    proc.waitForSounds();
    proc.waitForSnapshot();
    const auto demo = *proc.getDocument().current();

    juce::AudioBuffer<float> buffer (2, block);
    juce::MidiBuffer midi;
    midi.ensureSize (1024);
    const auto total = (int) (20.0 * kSr / block);
    double ppq = 0.0, loudest = 0.0;
    int asked = 0, previewed = 0;
    alloc::reset();
    for (int b = 0; b < total; ++b)
    {
        const bool playing = (b / 3000) % 2 == 1;
        if (b % 40 == 0)   // outside the counted scope: the mouse, on the message thread
        {
            const auto& notes = demo.notes;
            const std::string id = notes[(std::size_t) (asked * 5) % notes.size()]->id;
            switch (asked % 8)
            {
                case 0: proc.hearNote (id); break;
                case 1:
                {
                    model::Clip c = demo;
                    c.bars = 4 + asked % 2;
                    proc.editClip ("edit", c);
                    proc.hearChordAt (id);
                    break;
                }
                case 2: proc.hearLetGo(); break;
                case 3: proc.hearTone (60.0 + asked % 7, 0.8, true); break;
                case 4: proc.hearTone (60.4 + asked % 7, 0.8, false); break;
                case 5: proc.hearStop(); break;
                case 6: proc.hearChordAt (id); break;
                case 7:
                    if (asked % 3 == 0)
                    {
                        proc.setStartMarker (asked % 5);
                        proc.playFromStart();
                    }
                    else
                    {
                        proc.setPreview (false);
                    }
                    break;
                default: break;
            }
            ++asked;
        }
        head.info.setIsPlaying (playing);
        head.info.setBpm (120.0);
        head.info.setPpqPosition (ppq);
        if (playing)
            ppq += block * 2.0 / kSr;
        {
            const alloc::Scope counting;
            proc.processBlock (buffer, midi);
        }
        previewed += proc.isPreviewPlaying() ? 1 : 0;
        loudest = std::max (loudest, (double) buffer.getMagnitude (0, block));
    }
    const auto c = alloc::counts();
    check (asked > 300 && previewed > 0 && loudest > 0.01, fmt ("%d asks, %d blocks with Preview, and it sounds", asked, previewed));
    check (c.news == 0 && c.deletes == 0, fmt ("allocations in processBlock: %lld, frees: %lld (largest request %zu bytes)", c.news, c.deletes, c.largest));
    proc.setPlayHead (nullptr);
}
