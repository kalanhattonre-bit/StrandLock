// Triggered play (PLUGIN-PLAN 4 "M8.5", 1.10 "Triggered play", 7.11 decisions 3, 5, 11, 13 and 14): the rows "triggers",
// "Locked to the song", "Follow song parity" and "allocations". A fake play head read by diag::readHostBlock, HostSync,
// PatternTriggers and MidiRouter play a real Engine that holds the 16 patterns, as processBlock does.
//
// - A trigger's pattern starts on the trigger's own sample, at any place in a block; its loop goes on while the note is held;
//   its note-off lets it go.
// - A second trigger lets the first pattern go exactly as its note-off would, and starts its own exactly as it would alone.
// - With the loop off the pattern ends at its length.
// - A trigger copied anywhere plays the same samples; its velocity does nothing.
// - The zone's edges are keys; on Follow song the whole zone is keys.
// - Locked to the song: Play inside a held trigger joins the uninterrupted render.
// - Follow song: another slot selected while the song plays joins it where it is, on its own offset and loop passes.
// - The host's cycle, a moved position and Stop.
// - Follow song: every engine/renders.json case, the clip the sixth of 16 patterns. (The host-sync rows run again with a bank
//   in test_hostsync.cpp.)
// - 100 triggers a second for a minute through the processor: no allocation, no snapshot compiled; and triggers while every
//   pattern is edited: no snapshot is read after it was freed.
//
// Notes on a constant (DC) source sound from their first sample and are silent between notes, so a start is the first sample
// that is not 0. Groups "engine" and "alloc".

#include <juce_audio_processors/juce_audio_processors.h>

#include "PluginProcessor.h"
#include "engine/EngineRender.h"
#include "engine/RenderCompare.h"
#include "engine/VoiceRig.h"
#include "model/ModelFixture.h"
#include "support/AllocCounter.h"
#include "support/Check.h"
#include "support/FixtureJson.h"
#include "support/Harness.h"
#include "support/TestRegistry.h"
#include "support/TestSignals.h"

#include "core/Inst.h"
#include "core/Lanes.h"
#include "diag/DiagModel.h"
#include "engine/DisplayFrame.h"
#include "engine/Engine.h"
#include "host/HostSync.h"
#include "host/MidiRouter.h"
#include "host/PatternTriggers.h"
#include "model/Bank.h"
#include "model/Clip.h"
#include "model/Presets.h"
#include "model/SnapshotCompiler.h"
#include "rt/VersionExchange.h"
#include "sounds/StarterSounds.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;

    constexpr double kSr = 48000.0;
    constexpr std::int64_t kBeat = 24000;      // samples per beat at 120 bpm
    constexpr std::int64_t kRelease = 2880;    // the 60 ms release

    static_assert (engine::kPatternSlots == model::kBankSlots, "the engine holds one snapshot per pattern of the bank");

    model::NotePtr noteOf (double p, double s, double l, const std::string& id)
    {
        return std::make_shared<const model::Note> (model::mkNote (p, s, l, id));
    }

    model::Clip clipOf (int bars, std::vector<model::NotePtr> notes, bool loop = true, bool tie = true)
    {
        model::Clip c = model::newClip (bars);
        c.loop = loop;
        c.tieAcrossLoop = tie;
        c.notes = std::move (notes);
        return c;
    }

    core::Inst instOf (core::Engine engine, bool lock = false)
    {
        core::Inst inst = core::defaultInst();
        inst.engine = engine;
        inst.lock = lock;
        return inst;
    }

    core::Inst tapeInst() { return instOf (core::Engine::tape); }

    std::unique_ptr<engine::SampleData> dcSample() { return render::monoSample (signals::dc (4.0, kSr, 0.4), kSr); }
    std::unique_ptr<engine::SampleData> toneSample() { return render::monoSample (signals::tone (signals::midiHz (60), 6.0, kSr), kSr); }

    std::unique_ptr<engine::SampleData> sawSample()
    {
        const sounds::StarterSound saw = sounds::makeStarterSound (sounds::StarterId::sawopen, 1);
        return engine::makeSampleData (saw.left, saw.right, saw.sampleRate, "sawopen");
    }

    /** A host, its keyboard and an engine with a bank of 16 patterns, as processBlock joins them. */
    struct Band
    {
        harness::FakePlayHead head;
        host::HostSync sync;
        host::PatternTriggers triggers;
        host::TriggerSettings zone;
        std::unique_ptr<engine::Engine> e = std::make_unique<engine::Engine>();
        std::unique_ptr<engine::SampleData> sample;
        std::array<std::unique_ptr<core::Snapshot>, engine::kPatternSlots> snaps;
        std::vector<std::unique_ptr<core::Snapshot>> old;
        std::uint64_t epoch = 0;
        int selected = 0;

        std::multimap<std::int64_t, std::array<std::uint8_t, 3>> keys;   // MIDI by sample
        std::function<double (std::int64_t)> ppqAt;                      // the host's position at a block's first sample
        std::function<void (std::int64_t)> before;                       // before each block
        double bpm = 120.0;
        bool playing = true, preview = false;
        double loopStart = 0.0, loopEnd = 0.0;                           // the host's cycle (none: both 0)
        juce::MidiBuffer midi;
        std::vector<float> L, R;

        explicit Band (const core::Inst& inst, std::unique_ptr<engine::SampleData> s, bool triggered = true)
        {
            e->prepare (kSr);
            e->setInst (inst);
            e->snapRamps();
            sample = std::move (s);
            e->setSample (sample.get(), 1);
            sync.prepare (kSr);
            zone.on = triggered;
            ppqAt = [this] (std::int64_t k) { return static_cast<double> (k) * bpm / 60.0 / kSr; };
        }

        void pattern (int slot, const model::Clip& clip)
        {
            auto& at = snaps[static_cast<std::size_t> (slot)];
            if (at != nullptr)
                old.push_back (std::move (at));
            at = model::compileSnapshot (clip, 128);
            zone.offsets[static_cast<std::size_t> (slot)] = at->offsetBeats;
            zone.once[static_cast<std::size_t> (slot)] = at->loop ? 0.0 : 4.0 * at->bars;
            e->setPattern (slot, at.get(), ++epoch);
        }

        void add (std::int64_t at, int status, int d1, int d2)
        {
            keys.emplace (at, std::array<std::uint8_t, 3> { { static_cast<std::uint8_t> (status), static_cast<std::uint8_t> (d1), static_cast<std::uint8_t> (d2) } });
        }

        void on (std::int64_t at, int note, int velocity = 100) { add (at, 0x90, note, velocity); }
        void off (std::int64_t at, int note) { add (at, 0x80, note, 0); }
        void control (std::int64_t at, int cc, int value) { add (at, 0xb0, cc, value); }

        /** Plays on for n samples. */
        Band& play (std::int64_t n, int block = 512)
        {
            const auto end = static_cast<std::int64_t> (L.size()) + n;
            while (static_cast<std::int64_t> (L.size()) < end)
            {
                const auto k = static_cast<std::int64_t> (L.size());
                const int len = static_cast<int> (std::min<std::int64_t> (block, end - k));
                if (before)
                    before (k);
                head.info.setIsPlaying (playing);
                head.info.setBpm (bpm);
                head.info.setPpqPosition (ppqAt (k));
                head.info.setIsLooping (loopEnd > loopStart);
                if (loopEnd > loopStart)
                    head.info.setLoopPoints (juce::AudioPlayHead::LoopPoints { loopStart, loopEnd });
                midi.clear();
                for (auto it = keys.lower_bound (k); it != keys.end() && it->first < k + len; ++it)
                    midi.addEvent (it->second.data(), 3, static_cast<int> (it->first - k));

                const core::Snapshot* clip = snaps[static_cast<std::size_t> (selected)].get();
                sync.setPreview (preview);
                const auto t = sync.plan (diag::readHostBlock (&head, len, false), len, clip != nullptr ? clip->offsetBeats : 0.0, clip == nullptr || clip->loop,
                                          clip != nullptr ? 4.0 * clip->bars : 0.0);
                triggers.set (zone);
                triggers.beginBlock (t, len, kSr);
                e->setBankPlay (zone.on && ! t.previewing, selected);
                host::MidiSettings settings;
                settings.triggers = &triggers;
                L.resize (L.size() + static_cast<std::size_t> (len));
                R.resize (R.size() + static_cast<std::size_t> (len));
                host::MidiRouter::renderBlock (*e, t, midi, settings, L.data() + k, R.data() + k, len);
            }
            return *this;
        }

        engine::DisplayFrame frame()
        {
            auto f = std::make_unique<engine::DisplayFrame>();
            e->fillDisplay (*f);
            return *f;
        }
    };

    bool silent (const Band& b, std::int64_t from, std::int64_t to)
    {
        return render::firstSounding (b.L, b.R, from, std::min (to, static_cast<std::int64_t> (b.L.size()))) < 0;
    }

    /** The first sample of every stretch of sound that follows silence. */
    std::vector<std::int64_t> starts (const Band& b)
    {
        std::vector<std::int64_t> out;
        bool sounding = false;
        for (std::size_t i = 0; i < b.L.size(); ++i)
        {
            const bool now = std::abs (b.L[i]) > 0.0f || std::abs (b.R[i]) > 0.0f;
            if (now && ! sounding)
                out.push_back (static_cast<std::int64_t> (i));
            sounding = now;
        }
        return out;
    }

    std::string listOf (const std::vector<std::int64_t>& v)
    {
        std::string s;
        for (const auto x : v)
            s += (s.empty() ? "" : ", ") + std::to_string (x);
        return s;
    }

    /** The largest difference of a[from + i] and b[at + i] over n samples (1e9 past an end). */
    double difference (const Band& a, std::int64_t from, const Band& b, std::int64_t at, std::int64_t n)
    {
        if (from < 0 || at < 0 || from + n > static_cast<std::int64_t> (a.L.size()) || at + n > static_cast<std::int64_t> (b.L.size()))
            return 1e9;
        double d = 0;
        for (std::int64_t i = 0; i < n; ++i)
        {
            const auto x = static_cast<std::size_t> (from + i), y = static_cast<std::size_t> (at + i);
            d = std::max ({ d, std::abs (static_cast<double> (a.L[x]) - b.L[y]), std::abs (static_cast<double> (a.R[x]) - b.R[y]) });
        }
        return d;
    }

    /** No difference at all (the renders hold no NaN: the engine's guard). */
    bool same (double difference) { return ! (difference > 0.0); }

    double peakOf (const Band& b)
    {
        double p = 0;
        for (std::size_t i = 0; i < b.L.size(); ++i)
            p = std::max ({ p, std::abs (static_cast<double> (b.L[i])), std::abs (static_cast<double> (b.R[i])) });
        return p;
    }

    /** Three short notes in one bar. */
    model::Clip threeNotes() { return clipOf (1, { noteOf (60, 0, 0.25, "a"), noteOf (64, 0.5, 0.25, "b"), noteOf (67, 1.75, 0.25, "c") }); }

    struct EngineCase
    {
        const char* name;
        core::Engine engine;
        bool lock;
    };
    constexpr EngineCase kEngines[] = { { "Tape", core::Engine::tape, false },
                                        { "Voice", core::Engine::voice, false },
                                        { "Cloud", core::Engine::cloud, false },
                                        { "Lock", core::Engine::cloud, true } };
}

SL_TEST ("engine", triggersStartOnTheirSample)
{
    section ("A trigger at samples 0, 1 and 511 of a 512-sample block: every note of its pattern starts exactly at the trigger's sample plus its own start, "
             "the loop goes on while it is held, and the note-off lets it go");

    for (const double bpm : { 120.0, 133.0 })
        for (const int offset : { 0, 1, 511 })
        {
            Band b (tapeInst(), dcSample());
            b.bpm = bpm;
            b.pattern (4, threeNotes());
            const std::int64_t at = 40 * 512 + offset;
            const double spb = 60.0 / bpm * kSr;
            // held for two passes and a bit: the note-off falls in the first note of the third
            const auto up = at + static_cast<std::int64_t> (8.1 * spb);
            b.on (at, 4);
            b.off (up, 4);
            int heldSlot = -2, afterSlot = -2;
            b.before = [&] (std::int64_t k) {
                if (k == 80 * 512)
                    heldSlot = b.e->playingPattern();
            };
            b.play (up + 9600);
            afterSlot = b.e->playingPattern();

            std::vector<std::int64_t> want;
            for (int pass = 0; pass < 3; ++pass)
                for (const double s : { 0.0, 0.5, 1.75 })
                    if (pass < 2 || s < 0.1)
                        want.push_back (at + static_cast<std::int64_t> (std::ceil ((4 * pass + s) * spb - 1e-7)));
            const auto got = starts (b);
            check (got == want, fmt ("%g bpm, offset %d: %zu starts, each on its sample (%s; got %s)", bpm, offset, got.size(), listOf (want).c_str(), listOf (got).c_str()));
            check (! silent (b, up + 2000, up + 2100) && silent (b, up + kRelease + 1, up + 9600) && heldSlot == 4 && afterSlot == -1,
                   fmt ("%g bpm, offset %d: after the note-off the pattern fades out in 60 ms and stays silent (slot %d while held, %d after)", bpm, offset, heldSlot, afterSlot));
        }
}

SL_TEST ("engine", triggersLeaveLongTails)
{
    section ("M8.6 (E4) through the keyboard: a pattern let go by its own note-off, or by another pattern whose key comes first, rings on the same for its 2 s Release");

    model::Note falling = model::mkNote (72, 0, 8, "a");
    falling.lane (core::LaneId::pitch) = model::NodeList { model::mkNode (0, 0.9, model::NodeShape::linear), model::mkNode (1, 0.1, model::NodeShape::linear) };
    auto inst = tapeInst();
    inst.outGain = -12;
    inst.shape.ampRelease = 2000;
    const std::int64_t t1 = 5003, t2 = 5003 + 61234;
    const auto play = [&] (bool another, std::int64_t off) {
        auto b = std::make_unique<Band> (inst, toneSample());
        b->pattern (0, clipOf (2, { std::make_shared<const model::Note> (falling) }));
        b->pattern (9, clipOf (1, {}));
        b->on (t1, 0);
        if (another)
            b->on (t2, 9);
        b->off (off, 0);
        b->play (t2 + 100000);
        return b;
    };
    const auto own = play (false, t2), other = play (true, t2 + 700), later = play (false, t2 + 700);
    const double d = difference (*own, 0, *other, 0, t2 + 100000), late = difference (*own, 0, *later, 0, t2 + 100000);
    check (same (d) && late > 0.001 && ! silent (*own, t2 + 90000, t2 + 91000) && silent (*own, t2 + 96100, t2 + 100000),
           fmt ("the two tails are %g apart; a note-off 700 samples later would be %.4f away", d, late));
}

SL_TEST ("engine", aSecondTriggerReplacesTheFirst)
{
    section ("One pattern at a time: a new trigger lets the old pattern go as its note-off would, and plays as it would alone; the old note-off then does nothing");

    // A's long note bends down all the time, so a tail that followed the new pattern's clock would jump in pitch.
    model::Note falling = model::mkNote (72, 0, 8, "a");
    falling.lane (core::LaneId::pitch) = model::NodeList { model::mkNode (0, 0.9, model::NodeShape::linear), model::mkNode (1, 0.1, model::NodeShape::linear) };
    const model::Clip first = clipOf (2, { std::make_shared<const model::Note> (falling) });
    const model::Clip second = clipOf (1, { noteOf (55, 0, 0.5, "x"), noteOf (59, 1, 0.75, "y") });

    for (const EngineCase& c : kEngines)
    {
        auto inst = instOf (c.engine, c.lock);
        inst.outGain = -12;   // the three renders add up only while the limiter rests
        const std::int64_t t1 = 5003, t2 = 5003 + 61234, t3 = t2 + 60000, n = t3 + 12000;
        const auto play = [&] (bool a, bool b, std::int64_t aOff) {
            auto band = std::make_unique<Band> (inst, toneSample());
            band->pattern (0, first);
            band->pattern (9, second);
            if (a)
            {
                band->on (t1, 0);
                if (aOff > 0)
                    band->off (aOff, 0);
            }
            if (b)
            {
                band->on (t2, 9);
                band->off (t3, 9);
            }
            band->play (n);
            return band;
        };
        const auto both = play (true, true, t2 + 700), onlyA = play (true, false, t2), onlyB = play (false, true, 0), never = play (true, true, 0);
        double worst = 0, tail = 0;
        for (std::size_t i = 0; i < both->L.size(); ++i)
        {
            worst = std::max ({ worst, std::abs (static_cast<double> (both->L[i]) - onlyA->L[i] - onlyB->L[i]),
                                std::abs (static_cast<double> (both->R[i]) - onlyA->R[i] - onlyB->R[i]) });
            if (static_cast<std::int64_t> (i) >= t2 && static_cast<std::int64_t> (i) < t2 + kRelease)
                tail = std::max (tail, std::abs (static_cast<double> (onlyA->L[i])));
        }
        check (worst <= 1e-6 && tail > 0.01 && peakOf (*both) < 0.85,
               fmt ("%s: the two together are the first let go there plus the second alone, sample for sample (largest difference %.2e; the tail reaches %.3f, the peak %.3f)", c.name,
                    worst, tail, peakOf (*both)));
        check (same (difference (*both, 0, *never, 0, n)), fmt ("%s: the first trigger's note-off, 700 samples after the second trigger, changes nothing", c.name));
    }

    // The same note twice: the first of the two note-offs is the older note's.
    Band b (tapeInst(), dcSample());
    b.pattern (3, threeNotes());
    b.on (1000, 3);
    b.on (9000, 3);
    b.off (9000, 3);
    b.off (9000 + 5 * kBeat, 3);
    b.play (9000 + 7 * kBeat);
    const auto got = starts (b);
    const std::vector<std::int64_t> want { 1000, 9000, 9000 + kBeat / 2, 9000 + 7 * kBeat / 4, 9000 + 4 * kBeat, 9000 + 9 * kBeat / 2 };
    // the first pattern's first note still fades out when the second starts: one stretch of sound, so its start is not seen
    std::vector<std::int64_t> seen;
    for (const auto w : want)
        if (w != 9000)
            seen.push_back (w);
    check (got == want || got == seen, fmt ("the same trigger again before its note-off: it starts again and one note-off leaves it down (starts %s)", listOf (got).c_str()));
}

SL_TEST ("engine", loopOffEndsAtThePatternLength)
{
    section ("A pattern whose loop is off plays once and ends at its length: a note over the end is cut there, a note after it never plays");

    const std::int64_t at = 3 * 512 + 77, held = 12 * kBeat;
    const auto play = [&] (bool loop) {
        auto b = std::make_unique<Band> (tapeInst(), dcSample());
        // joined to the note past the end (Auto Slide legato), so the cut has to win over the slide too
        b->pattern (0, clipOf (1, { noteOf (60, 0, 0.25, "a"), noteOf (62, 3.5, 1, "over"), noteOf (65, 4.5, 0.5, "past") }, loop, false));
        b->on (at, 0);
        b->off (at + held, 0);
        return b;
    };
    auto once = play (false);
    once->play (at + 4 * kBeat - 512);
    const int before = once->e->playingPattern();
    once->play (1024);
    const int after = once->e->playingPattern();
    once->play (held);
    const auto got = starts (*once);
    const std::vector<std::int64_t> want { at, at + 7 * kBeat / 2 };
    const std::int64_t end = at + 4 * kBeat;
    check (got == want, fmt ("two starts in 12 beats (%s)", listOf (got).c_str()));
    check (! silent (*once, end - 100, end) && silent (*once, end + 32 + kRelease + 1, at + held + 9000), "the note over the end lets go at the pattern's length");
    check (before == 0 && after == -1, fmt ("its light is on until its end (slot %d before it, %d after)", before, after));

    // a no-op is not a pass: with the loop on the same pattern goes on
    auto loops = play (true);
    loops->play (at + held + 9000);
    check (starts (*loops).size() >= 4, fmt ("control: with its loop on it goes round (%zu starts)", starts (*loops).size()));
}

SL_TEST ("engine", aTriggerPlaysTheSameAnywhere)
{
    section ("Start From the note: the same pattern from any slot, at any place in the song and in the block, at any velocity, plays the same samples");

    auto demo = *model::loadClipPreset ("strand-demo");
    for (const EngineCase& c : kEngines)
    {
        auto inst = instOf (c.engine, c.lock);
        inst.heads = 2;
        const auto play = [&] (int slot, std::int64_t at, int velocity) {
            auto b = std::make_unique<Band> (inst, sawSample());
            b->pattern (slot, demo);
            b->on (at, slot, velocity);
            b->play (at + 10 * kBeat);
            return b;
        };
        const std::int64_t a1 = 0, a2 = 77777, n = 10 * kBeat;
        const auto one = play (0, a1, 100), two = play (13, a2, 1);
        const double d = difference (*one, a1, *two, a2, n);
        check (same (d) && peakOf (*one) > 0.05, fmt ("%s: slot 1 at the song's start and slot 14 at sample 77777, velocity 100 and 1 (largest difference %.2e, peak %.3f)", c.name, d, peakOf (*one)));
        // control: velocity counts for a key
        check (difference (*one, a1, *two, a2 - 1, n) > 1e-4, fmt ("%s: control: one sample off, they differ", c.name));
    }
}

SL_TEST ("engine", theZonesEdgesAreKeys)
{
    section ("The trigger zone is 16 notes: the notes on either side of it are live keys, and on Follow song every note is");

    for (const int start : { 0, 36, 112 })
        for (const bool triggered : { true, false })
        {
            int right = 0, wrong = 0;
            for (int note = std::max (0, start - 1); note <= std::min (127, start + 16); ++note)
            {
                Band b (tapeInst(), dcSample(), triggered);
                for (int s = 0; s < engine::kPatternSlots; ++s)
                    b.pattern (s, clipOf (1, { noteOf (30 + s, 0, 4, "n") }));
                b.zone.zoneStart = start;
                b.playing = false;   // the keyboard alone, with Cubase stopped
                b.on (100, note);
                b.play (1024);
                const auto f = b.frame();
                const bool inZone = triggered && note >= start && note < start + 16;
                const bool ok = f.numVoices == 1
                             && (inZone ? f.voices[0].kind == static_cast<std::uint8_t> (engine::VoiceKind::clip) && f.voices[0].p == 30 + note - start
                                              && b.e->playingPattern() == note - start
                                        : f.voices[0].kind == static_cast<std::uint8_t> (engine::VoiceKind::live) && f.voices[0].p == note && b.e->playingPattern() == -1);
                right += ok ? 1 : 0;
                wrong += ok ? 0 : 1;
            }
            check (wrong == 0 && right == (start == 36 ? 18 : 17),
                   fmt ("zone from note %d, %s: %d notes, %d wrong", start, triggered ? "Triggered (16 patterns, the notes beside them keys)" : "Follow song (all keys)", right, wrong));
        }

    // A key held when Play goes on Triggered is still a key when it comes up; a trigger held when the zone moves still lets go.
    Band b (tapeInst(), dcSample(), false);
    b.pattern (2, clipOf (1, { noteOf (60, 0, 4, "n") }));
    b.playing = false;
    b.on (0, 2);
    b.off (5000, 2);
    b.on (12000, 2);
    b.off (20000, 2);
    b.before = [&b] (std::int64_t k) {
        b.zone.on = k >= 2048;
        b.zone.zoneStart = k >= 15000 ? 40 : 0;
    };
    b.play (30000, 256);
    check (! silent (b, 4000, 4100) && silent (b, 5000 + kRelease + 1, 12000), "a key pressed on Follow song and let go on Triggered stops");
    check (! silent (b, 19000, 19100) && silent (b, 20000 + kRelease + 1, 30000), "a trigger let go after the zone has moved away stops too");

    // All notes off is the triggers' too.
    Band all (tapeInst(), dcSample());
    all.pattern (0, threeNotes());
    all.on (0, 0);
    all.control (2000, 123, 0);
    all.off (90000, 0);
    all.play (120000);
    check (silent (all, 2000 + 241, 120000) && ! silent (all, 1000, 2000), "All notes off (CC 123) ends the pattern");
}

SL_TEST ("engine", lockedJoinsTheSong)
{
    section ("Locked to the song: Play at 10 seeded positions inside a held trigger gives, after the bounded chase, what playing through gives (7.11 decision 14)");

    // A 2-bar pattern from beat 1.5 of the song, on notes an octave apart (C3 is the sound's root: 1x, 2x and 0.5x), with gaps, so
    // nothing slides. The trigger is held from the song's start.
    model::Clip plain = clipOf (2, { noteOf (60, 0, 2.5, "a"), noteOf (72, 1, 1.5, "b"), noteOf (48, 3, 2.75, "c"), noteOf (60, 4, 1.25, "d"), noteOf (72, 6, 1.5, "e") });
    plain.offsetBeats = 1.5;
    model::Clip wobbly = plain;
    for (auto& n : wobbly.notes)
    {
        model::Note w = *n;
        w.lane (core::LaneId::vib) = model::flat (0.5);
        n = std::make_shared<const model::Note> (w);
    }
    auto busy = tapeInst();
    busy.heads = 3;
    busy.spread = 0.5;
    auto scatter = tapeInst();
    scatter.motion = core::Motion::scatter;
    auto backwards = tapeInst();
    backwards.motion = core::Motion::backward;
    auto stutter = tapeInst();
    stutter.refresh.mode = core::RefreshMode::sync;
    stutter.refresh.lockToBeat = false;   // it counts from the note's start, so a chase has to count along
    stutter.refresh.skip = 0.3;
    model::Clip path = plain;
    for (auto& n : path.notes)
    {
        model::Note w = *n;
        w.sample.travel = model::TravelKind::path;
        w.lane (core::LaneId::travel) = { model::mkNode (0.0, 0.1), model::mkNode (1.0, 0.7) };
        n = std::make_shared<const model::Note> (w);
    }

    struct Case
    {
        const char* name;
        const model::Clip& clip;
        core::Inst inst;
        double bpm;
        double limit;   // the largest difference allowed on samples; below 0: the playheads and envelopes are compared
    };
    const Case cases[] = { { "Tape", plain, tapeInst(), 120, 0 },
                           { "Tape, 3 heads, Spread and Vibrato", wobbly, busy, 120, 1e-5 },
                           { "Tape at 133 bpm", plain, tapeInst(), 133, 1e-5 },
                           { "Tape, Scatter", plain, scatter, 120, 1e-5 },
                           { "Tape, Reverse", plain, backwards, 120, 1e-5 },
                           { "Tape, Refresh at 1/16 from the note", plain, stutter, 120, 1e-5 },
                           { "Cloud on a Travel path", path, instOf (core::Engine::cloud), 120, -1 },
                           { "Voice", plain, instOf (core::Engine::voice), 120, -1 },
                           { "Cloud", plain, instOf (core::Engine::cloud), 120, -1 },
                           { "Lock", plain, instOf (core::Engine::cloud, true), 120, -1 } };
    for (const Case& c : cases)
    {
        const double beatsPerSample = c.bpm / 60.0 / kSr;
        const auto held = static_cast<std::int64_t> (24.0 / beatsPerSample);
        // 0.1 s, as M8's chase rows: the chase's 10 ms fade-in is over, and so are the 60 ms tails of notes that ended just before
        // Play, which a chase does not bring back
        const std::int64_t settle = 4800, span = 24000;
        core::Inst inst = c.inst;
        inst.outGain = -12;   // the limiter rests: its slow release would remember what came before Play
        // Tape on the ramp source, whose samples are the playhead itself, as M8's chase rows measured it
        const auto sound = [&c] { return c.limit >= 0 ? rig::sampleOf (signals::rampSource (8, kSr)) : toneSample(); };
        const auto playFrom = [&] (std::int64_t from, std::int64_t n, bool triggered) {
            auto b = std::make_unique<Band> (inst, sound(), triggered);
            b->bpm = c.bpm;
            b->zone.locked = true;
            b->selected = triggered ? 0 : 6;
            b->pattern (6, c.clip);
            b->ppqAt = [from, beatsPerSample] (std::int64_t k) { return static_cast<double> (from + k) * beatsPerSample; };
            if (triggered)
                b->on (0, 6);   // Cubase chases the held trigger: its note-on is on the first sample
            b->play (n);
            return b;
        };
        const auto through = playFrom (0, held, true);
        const double largestStep = std::max (rig::maxStep (through->L, 1, held), rig::maxStep (through->R, 1, held));

        signals::Lcg lcg (85);
        double worst = 0, worstPos = 0, worstEnv = 0, worstStep = 0;
        int sounding = 0, voicesRight = 0;
        for (int i = 0; i < 10; ++i)
        {
            const auto from = static_cast<std::int64_t> ((2.0 + 18.0 * lcg()) / beatsPerSample);
            const auto joined = playFrom (from, settle, true);
            // the playheads where the chase has settled: the straight render stopped at the same moment of the song
            const auto straight = playFrom (0, from + settle, true);
            const auto a = straight->frame(), b = joined->frame();
            bool matched = true;
            int others = 0;
            for (int w = 0; w < b.numVoices; ++w)
                others += b.voices[w].released ? 0 : 1;
            for (int v = 0; v < a.numVoices; ++v)
            {
                if (a.voices[v].released)
                    continue;   // the tail of a note that ended before Play is not chased
                --others;
                bool found = false;
                for (int w = 0; w < b.numVoices; ++w)
                    if (a.voices[v].noteIdHash == b.voices[w].noteIdHash && a.voices[v].numHeads > 0 && b.voices[w].numHeads > 0)
                    {
                        found = true;
                        worstPos = std::max (worstPos, std::abs (static_cast<double> (a.voices[v].heads[0].pos) - b.voices[w].heads[0].pos));
                        worstEnv = std::max (worstEnv, std::abs (static_cast<double> (a.voices[v].env) - b.voices[w].env));
                    }
                matched = matched && found;
            }
            voicesRight += matched && others == 0 ? 1 : 0;
            sounding += a.numVoices > 0 ? 1 : 0;
            joined->play (span);
            worst = std::max (worst, difference (*through, from + settle, *joined, settle, span));
            worstStep = std::max ({ worstStep, rig::maxStep (joined->L, 1, settle), rig::maxStep (joined->R, 1, settle),
                                    std::abs (static_cast<double> (joined->L[0])), std::abs (static_cast<double> (joined->R[0])) });
        }
        const std::string at = fmt ("%s: at 10 positions (%d inside notes)", c.name, sounding);
        if (c.limit >= 0)
            check (worst <= c.limit && sounding >= 6 && peakOf (*through) > 0.05,
                   at + fmt (" the samples from 0.1 s after Play are the uninterrupted render's (largest difference %.2e, allowed %g)", worst, c.limit));
        else
            note (at + fmt (" the samples differ by up to %.3f, because grains start on their own phase", worst));
        check (voicesRight == 10 && worstPos <= 0.002 && worstEnv <= 1e-3 && sounding >= 6,
               at + fmt (" the same voices (%d of 10), their playheads within %.2e (0.002) and envelopes within %.2e (1e-3)", voicesRight, worstPos, worstEnv));
        if (c.limit < 0)
            check (worstStep <= largestStep, at + fmt (" no step in the 0.1 s after Play is larger than the uninterrupted render's largest (%.4f, %.4f)", worstStep, largestStep));

        // Held from the song's start, a locked pattern is what Follow song plays.
        const auto song = playFrom (0, held, false);
        const double off = difference (*through, 0, *song, 0, held);
        check (same (off), fmt ("%s: held from the song's start it is Follow song's render bit for bit (%.2e)", c.name, off));
    }

    // Long pads: Play deep inside four of them needs more ticks than one moment may run, so the chase is spread over blocks.
    {
        const model::Clip pads = clipOf (8, { noteOf (60, 0, 30, "a"), noteOf (72, 1, 29, "b"), noteOf (48, 2, 28, "c"), noteOf (67, 3, 27, "d") });
        const auto playPads = [&pads] (double beat, std::int64_t n) {
            auto b = std::make_unique<Band> (tapeInst(), rig::sampleOf (signals::rampSource (20, kSr)));
            b->zone.locked = true;
            b->pattern (6, pads);
            b->ppqAt = [beat] (std::int64_t k) { return beat + static_cast<double> (k) / 24000.0; };
            b->on (0, 6);
            b->play (n);
            return b;
        };
        double worstPos = 0;
        int right = 0;
        for (const double beat : { 11.3, 20.75, 26.02 })
        {
            const std::int64_t later = 16800;   // 0.35 s (9: Play inside long notes)
            const auto joined = playPads (beat, later), straight = playPads (0, static_cast<std::int64_t> (std::llround (beat * 24000)) + later);
            const auto a = straight->frame(), b = joined->frame();
            int found = 0;
            for (int v = 0; v < a.numVoices; ++v)
                for (int w = 0; w < b.numVoices; ++w)
                    if (a.voices[v].noteIdHash == b.voices[w].noteIdHash && a.voices[v].numHeads > 0 && b.voices[w].numHeads > 0 && b.voices[w].env > 0.999f)
                    {
                        ++found;
                        worstPos = std::max (worstPos, std::abs (static_cast<double> (a.voices[v].heads[0].pos) - b.voices[w].heads[0].pos));
                    }
            right += found == 4 && a.numVoices == 4 && b.numVoices == 4 ? 1 : 0;
        }
        check (right == 3 && worstPos <= 0.002, fmt ("Play deep inside four long pads: within 0.35 s all four sound (%d of 3 places), their playheads within %.2e (0.002)", right, worstPos));
    }

    // a no-op is not a pass: From the note, Play inside the trigger starts the pattern at its bar 1
    Band note0 (tapeInst(), dcSample());
    note0.pattern (6, plain);
    note0.ppqAt = [] (std::int64_t k) { return 9.0 + static_cast<double> (k) / 24000.0; };   // 7.5 beats into the pattern: silence
    note0.on (0, 6);
    note0.play (2000);
    Band locked (tapeInst(), dcSample());
    locked.pattern (6, plain);
    locked.zone.locked = true;
    locked.ppqAt = note0.ppqAt;
    locked.on (0, 6);
    locked.play (14000);
    check (! silent (note0, 0, 1) && silent (locked, 0, 12000) && ! silent (locked, 12000, 12001),
           "control: From the note starts at the pattern's bar 1, Locked waits for the song to come to it");

    // Locked before the song's bar 1 plus the offset: nothing until then
    Band early (tapeInst(), dcSample());
    early.pattern (6, plain);
    early.zone.locked = true;
    early.on (300, 6);
    early.play (3 * kBeat);
    check (render::firstSounding (early.L, early.R, 0, 3 * kBeat) == 3 * kBeat / 2, "Locked, triggered before bar 1 of the pattern: its first note is on time, on beat 1.5");

    // A pattern whose loop is off: the song's place in it, then once to its end. The trigger at song beat 9 is its beat 1; the one a
    // sample before beat 16 is its bar 1; the one at beat 21 (its beat 1 again) is held over a cycle back to beat 16.
    Band once (tapeInst(), dcSample());
    auto single = threeNotes();
    single.loop = false;
    once.pattern (6, single);
    once.zone.locked = true;
    once.on (9 * kBeat, 6);
    once.off (15 * kBeat, 6);
    once.on (16 * kBeat - 1, 6);
    once.off (21 * kBeat - 5000, 6);
    once.on (21 * kBeat, 6);
    once.loopEnd = 22.5;
    once.loopStart = 16.0;
    once.ppqAt = [] (std::int64_t k) { return static_cast<double> (k < 45 * kBeat / 2 ? k : k - 13 * kBeat / 2) / 24000.0; };
    once.play (57 * kBeat / 2, 511);
    const std::vector<std::int64_t> want { 39 * kBeat / 4, 16 * kBeat, 33 * kBeat / 2, 71 * kBeat / 4, 87 * kBeat / 4,
                                           45 * kBeat / 2, 23 * kBeat, 97 * kBeat / 4 };
    const auto got = starts (once);
    check (got == want, fmt ("Locked with the loop off: from the song's place once to its end, and again after the host's cycle (%s; got %s)", listOf (want).c_str(), listOf (got).c_str()));
}

SL_TEST ("engine", anotherSlotJoinsTheSong)
{
    section ("Follow song: another slot selected while the song plays is chased, so notes under way sound at once, as at a Play there");

    // the change comes at a block's start; 480 samples divide the beat
    const auto select = [] (Band& b, std::int64_t at, std::int64_t n) -> Band& {
        b.before = [&b, at] (std::int64_t k) { b.selected = k >= at ? 1 : 0; };
        return b.play (n, 480);
    };
    const std::int64_t at = 6 * kBeat;
    {
        Band b (tapeInst(), dcSample(), false);
        b.pattern (0, clipOf (4, { noteOf (60, 0, 1, "short") }));
        b.pattern (1, clipOf (4, { noteOf (60, 0, 16, "pad") }));
        select (b, at, 9 * kBeat);
        const auto first = render::firstSounding (b.L, b.R, at - 480, 9 * kBeat);
        check (silent (b, 2 * kBeat, at) && first >= at && first <= at + 2400,
               fmt ("two 4-bar patterns, the second a note of 16 beats, selected on beat 6: it sounds %d samples later (at most 2400, 50 ms)", static_cast<int> (first - at)));
    }
    {
        auto inst = tapeInst();
        inst.outGain = -12;
        const auto band = [&inst] {
            auto b = std::make_unique<Band> (inst, rig::sampleOf (signals::rampSource (8, kSr)), false);
            b->pattern (0, clipOf (4, { noteOf (60, 0, 16, "same"), noteOf (67, 5, 3, "old") }));
            b->pattern (1, clipOf (4, { noteOf (48, 0, 16, "same"), noteOf (72, 4, 4, "new") }));
            return b;
        };
        const auto joined = band(), straight = band();
        select (*joined, at, 8 * kBeat);
        straight->selected = 1;
        straight->play (8 * kBeat, 480);
        const double d = difference (*joined, at + 4800, *straight, at + 4800, kBeat);
        check (d <= 1e-5 && peakOf (*straight) > 0.05,
               fmt ("from 0.1 s on it is the render of that pattern played from the song's start (largest difference %.2e, allowed 1e-5)", d));
        check (difference (*joined, 0, *straight, 0, at) > 1e-3, "control: before the change it was the other pattern");
    }
    {
        // 0.05 beat of offset is too little for the clock to see as a jump: the new pattern still plays on its own beat
        Band b (tapeInst(), dcSample(), false);
        b.pattern (0, clipOf (4, { noteOf (60, 0, 1, "short") }));
        model::Clip late = clipOf (4, { noteOf (60, 8, 1, "a") });
        late.offsetBeats = 0.05;
        b.pattern (1, late);
        select (b, at, 10 * kBeat);
        const auto first = render::firstSounding (b.L, b.R, at, 10 * kBeat);
        check (std::abs (static_cast<double> (first) - 8.05 * kBeat) <= 1.0,
               fmt ("a pattern 0.05 beat later than the one before starts its note on its own beat (sample %d, wanted %d)", static_cast<int> (first), static_cast<int> (8.05 * kBeat)));
    }
    {
        // the song starts on beat 16.5, in the second pass; the note held over the loop end belongs to the first
        Band b (tapeInst(), dcSample(), false);
        b.pattern (0, clipOf (4, {}, true, false));
        b.pattern (1, clipOf (4, { noteOf (60, 14, 4, "over") }));
        b.ppqAt = [] (std::int64_t k) { return 16.5 + static_cast<double> (k) / 24000.0; };
        select (b, kBeat / 2, 3 * kBeat);
        check (silent (b, 0, kBeat / 2) && ! silent (b, kBeat / 2 + 2400, kBeat) && silent (b, 3 * kBeat / 2 + kRelease + 64, 3 * kBeat),
               "a note the new pattern holds over the loop end sounds too, until its end");
    }
    {
        // a new version of the same pattern is an edit: nothing starts again
        const auto band = [] {
            auto b = std::make_unique<Band> (tapeInst(), toneSample(), false);
            b->pattern (0, clipOf (4, { noteOf (64, 0, 16, "pad") }));
            return b;
        };
        const auto edited = band(), plain = band();
        edited->before = [&edited, at] (std::int64_t k) {
            if (k == at)
                edited->pattern (0, clipOf (4, { noteOf (64, 0, 16, "pad"), noteOf (72, 9, 1, "added") }));
        };
        edited->play (10 * kBeat, 480);
        plain->play (10 * kBeat, 480);
        check (same (difference (*edited, 0, *plain, 0, 9 * kBeat)) && difference (*edited, 9 * kBeat, *plain, 9 * kBeat, kBeat) > 1e-3,
               "an edit of the selected pattern while it plays changes no sample before the note it adds");
    }
}

SL_TEST ("engine", triggersAndTheHost)
{
    section ("A held trigger and the host: its cycle, a moved position, jitter, a tempo change, Stop, and no song at all");

    const model::Clip clip = clipOf (1, { noteOf (60, 0, 1.5, "a"), noteOf (67, 1.75, 0.5, "b"), noteOf (64, 2.5, 1.25, "c") });
    const auto band = [&clip] (std::int64_t at) {
        auto b = std::make_unique<Band> (tapeInst(), toneSample());
        b->pattern (1, clip);
        b->on (at, 1);
        return b;
    };
    const std::int64_t at = 10007, n = 24 * kBeat;
    const auto plain = band (at);
    plain->play (n);

    // From the note, a pattern held over the cycle's end goes on: the cycle is 5 beats, the pattern 4.
    for (const bool splits : { false, true })
    {
        const auto cycled = band (at);
        cycled->loopStart = 0;
        cycled->loopEnd = 5.0;
        cycled->ppqAt = [] (std::int64_t k) { return static_cast<double> (k % (5 * kBeat)) / 24000.0; };
        cycled->play (n, splits ? 480 : 511);   // 480 divides the cycle, so there the host splits its blocks at the wrap
        const double d = difference (*plain, 0, *cycled, 0, n);
        check (d <= 1e-6, fmt ("From the note, held over 4 wraps of a 5-beat cycle (%s): the pattern goes on (largest difference %.2e)",
                               splits ? "at block starts" : "inside blocks", d));
    }
    {
        const auto moved = band (at);
        moved->ppqAt = [] (std::int64_t k) { return static_cast<double> (k) / 24000.0 + (k >= 100 * 512 ? 7.3 : 0.0); };
        moved->play (n);
        const double d = difference (*plain, 0, *moved, 0, n);
        check (d <= 1e-6, fmt ("From the note, the song's position moved by 7.3 beats: the pattern goes on (%.2e)", d));
    }
    {
        signals::Lcg lcg (4);
        const auto jitter = band (at);
        jitter->ppqAt = [&lcg] (std::int64_t k) { return static_cast<double> (k) / 24000.0 + (k > 0 ? (lcg() * 2 - 1) * 0.003 : 0.0); };
        jitter->play (n);
        check (same (difference (*plain, 0, *jitter, 0, n)), "the host's position off by up to 0.003 beat: bit for bit the same");
    }

    // The same pattern with Cubase stopped: the keyboard plays it at the host's tempo.
    {
        const auto stopped = band (at);
        stopped->playing = false;
        stopped->ppqAt = [] (std::int64_t) { return 3.25; };
        stopped->play (n);
        const double d = difference (*plain, 0, *stopped, 0, n);
        check (d <= 1e-6, fmt ("with the song stopped, a trigger plays the same (%.2e)", d));
    }

    // Stop ends it, with no note-off; Play then starts nothing by itself.
    {
        const auto halts = band (at);
        const std::int64_t stopAt = 190 * 512;   // inside the third note
        halts->before = [&halts, stopAt] (std::int64_t k) { halts->playing = k < stopAt || k >= 2 * stopAt; };
        halts->ppqAt = [stopAt] (std::int64_t k) { return static_cast<double> (std::min (k, stopAt)) / 24000.0; };
        halts->play (3 * stopAt);
        check (! silent (*halts, stopAt - 600, stopAt) && silent (*halts, stopAt + kRelease + 1, 3 * stopAt) && halts->e->playingPattern() == -1,
               "when the host stops, the pattern stops, though no note-off came");
    }

    // A tempo change from 120 to 90 at a block's start: the notes after it are on the new beats.
    {
        Band b (tapeInst(), dcSample());
        b.pattern (1, threeNotes());
        const std::int64_t change = 100 * 512, from = 512 * 3 + 5;
        b.on (from, 1);
        b.before = [&b, change] (std::int64_t k) { b.bpm = k < change ? 120.0 : 90.0; };
        b.ppqAt = [change] (std::int64_t k) { return static_cast<double> (std::min (k, change)) / 24000.0 + static_cast<double> (std::max<std::int64_t> (0, k - change)) / 32000.0; };
        b.play (from + 7 * 32000);
        const double beatThere = static_cast<double> (change - from) / 24000.0;
        const auto got = starts (b);
        bool right = got.size() >= 5;
        const double beats[] = { 0, 0.5, 1.75, 4, 4.5 };
        for (std::size_t i = 0; right && i < std::size (beats); ++i)
        {
            const double t = beats[i] < beatThere ? static_cast<double> (from) + beats[i] * 24000 : static_cast<double> (change) + (beats[i] - beatThere) * 32000;
            right = std::abs (static_cast<double> (got[i]) - t) <= 1.0;
        }
        check (right, fmt ("a tempo change under a held trigger: each start within a sample of its beat (%s)", listOf (got).c_str()));
    }

    // Preview plays the selected pattern, and a trigger then plays nothing.
    {
        const auto shown = band (4000);
        shown->pattern (0, clipOf (1, { noteOf (50, 0, 4, "s") }));
        shown->playing = false;
        shown->preview = true;
        shown->ppqAt = [] (std::int64_t) { return 0.0; };
        shown->play (9000);
        const auto f = shown->frame();
        check (f.numVoices == 1 && f.voices[0].p == 50 && shown->e->playingPattern() == 0, "Preview plays the selected pattern on Triggered too, and a trigger does not disturb it");
    }

    // With no trigger held, the keys played live follow the song: Scatter at 1/8 jumps on the song's own grid.
    {
        auto inst = tapeInst();
        inst.motion = core::Motion::scatter;
        const auto play = [&inst] (bool triggered) {
            auto b = std::make_unique<Band> (inst, toneSample(), triggered);
            b->pattern (0, clipOf (2, {}));
            b->ppqAt = [] (std::int64_t k) { return 0.37 + static_cast<double> (k) / 24000.0; };
            b->on (1234, 60);
            b->play (4 * kBeat);
            return b;
        };
        const auto t = play (true), f = play (false);
        check (same (difference (*t, 0, *f, 0, 4 * kBeat)) && peakOf (*t) > 0.05, "a key played with Play on Triggered sounds as on Follow song, bit for bit");
    }
}

SL_TEST ("engine", followSongParityWithABank)
{
    section ("Follow song parity: every engine/renders.json case with its clip the sixth of a full bank of 16 patterns");

    core::JsonValue doc;
    if (! fixture::load ("engine/renders.json", doc))
        return;
    std::map<std::string, model::Clip> clips;
    if (! modelfx::clipsFrom (doc, clips))
        return;
    const core::JsonValue& cases = doc["cases"];
    modelfx::FileTally tally ("engine/renders.json with a bank", 73);
    int asAlone = 0;
    for (std::size_t c = 0; c < cases.size(); ++c)
    {
        const std::string name = cases[c]["name"].asString();
        render::Rendered r;
        std::string why;
        render::FixtureOptions options;
        options.bankSlot = 5;
        bool hashMatch = false;
        if (render::renderFixtureCase (cases[c], clips, r, why, options) && render::renderMatches (r, cases[c]["out"], hashMatch, why))
            tally.pass (hashMatch);
        else
            tally.fail (name + ": " + why);
        render::Rendered alone;
        asAlone += render::renderFixtureCase (cases[c], clips, alone, why) && ! alone.L.empty() && alone.L == r.L && alone.R == r.R && alone.stats == r.stats ? 1 : 0;
    }
    tally.finish();
    check (asAlone == 73, fmt ("%d of 73 cases are bit for bit what the clip gives with no bank, voice counts and load included", asAlone));
}

SL_TEST ("engine", triggersNeverReadAFreedSnapshot)
{
    section ("Triggers while every pattern is edited, through the processor: no snapshot is read after it was freed, and each edit is compiled alone");

    StrandLockProcessor p;
    p.waitForSounds();
    harness::FakePlayHead head;
    head.info.setIsPlaying (true);
    head.info.setBpm (120.0);
    p.setPlayHead (&head);
    for (int slot = 0; slot < model::kBankSlots; ++slot)
    {
        p.selectPattern (slot);
        p.editClip ("pattern", clipOf (1, { noteOf (48 + slot, 0, 4, "same id"), noteOf (60 + slot, 1, 2, "b" + std::to_string (slot)) }));
    }
    p.setBankPlay (model::BankPlay::triggered);
    p.waitForSnapshot();
    p.setPlayConfigDetails (0, 2, kSr, 256);
    p.prepareToPlay (kSr, 256);
    const auto compiled0 = p.getSnapshotPublisher().stats().compiled;

    juce::AudioBuffer<float> buffer (2, 256);
    juce::MidiBuffer midi;
    signals::Lcg lcg (7);
    int edits = 0, note0 = -1, oldRead = 0, poisoned = 0;
    double peak = 0;
    std::array<int, model::kBankSlots> heard {};
    const int blocks = 4000;   // 21 s
    for (int b = 0; b < blocks; ++b)
    {
        if (b % 40 == 0)
        {
            // another pattern, or the one that plays, gets longer or shorter notes
            p.selectPattern (static_cast<int> (lcg() * 16));
            const auto now = p.getDocument().current();
            model::NotePatch patch;
            patch.l = 1.0 + 2.0 * lcg();
            if (p.editClip ("edit", model::updateNotes (*now, model::Ids (now->notes[0]->id), patch)).accepted)
                ++edits;
            p.waitForSnapshot();
        }
        midi.clear();
        if (b % 5 == 0)
        {
            const int note = static_cast<int> (lcg() * 16), at = static_cast<int> (lcg() * 256);
            if (note0 >= 0)
                midi.addEvent (juce::MidiMessage::noteOff (1, note0), at);
            midi.addEvent (juce::MidiMessage::noteOn (1, note, static_cast<juce::uint8> (90)), at);
            note0 = note;
        }
        head.info.setPpqPosition (static_cast<double> (b) * 256.0 / 24000.0);
        p.processBlock (buffer, midi);
        peak = std::max (peak, static_cast<double> (buffer.getMagnitude (0, 256)));
        if (const int slot = p.getPlayingPattern(); slot >= 0)
            ++heard[static_cast<std::size_t> (slot)];
        p.getEngine().forEachSnapshotRead ([&] (int slot, const core::Snapshot* s, std::uint64_t epoch) {
            const auto& exchange = p.getSnapshotExchange (slot);
            if (rt::looksPoisoned (s) || s->epoch != epoch || epoch < exchange.inUse())
                ++poisoned;
            oldRead += epoch < exchange.currentEpoch() ? 1 : 0;
        });
        if (b % 8 == 0)
            p.collectVersions();
    }
    const auto st = p.getSnapshotPublisher().stats();
    std::size_t largestPool = 0;
    for (int i = 0; i < 40; ++i)   // 0.2 s with no trigger: the tails end
    {
        midi.clear();
        if (i == 0)
            midi.addEvent (juce::MidiMessage::noteOff (1, note0), 0);
        p.processBlock (buffer, midi);
    }
    p.collectVersions();
    for (int s = 0; s < model::kBankSlots; ++s)
        largestPool = std::max (largestPool, p.getSnapshotExchange (s).poolSize());
    check (edits > 80 && peak > 0.02 && *std::min_element (heard.begin(), heard.end()) > 0,
           fmt ("%d edits and %d triggers in 21 s; each of the 16 patterns played (peak %.3f)", edits, blocks / 5, peak));
    check (poisoned == 0 && oldRead > 0, fmt ("%d reads of a freed snapshot; %d times a pattern let go still read one that an edit had replaced", poisoned, oldRead));
    check (st.compiled - compiled0 == static_cast<std::uint64_t> (edits), fmt ("each edit compiled its own pattern and no other (%d for %d edits)", static_cast<int> (st.compiled - compiled0), edits));
    check (largestPool == 1, fmt ("after the last tail every pattern keeps one snapshot (most %d)", static_cast<int> (largestPool)));
    p.releaseResources();
    p.setPlayHead (nullptr);
}

SL_TEST ("alloc", triggersAllocateNothing)
{
    section ("100 triggers a second across all 16 patterns for 60 s: 0 allocations and frees on the audio thread, no snapshot compiled");

    StrandLockProcessor p;
    p.waitForSounds();
    harness::FakePlayHead head;
    head.info.setIsPlaying (true);
    head.info.setBpm (120.0);
    p.setPlayHead (&head);
    auto demo = *model::loadClipPreset ("strand-demo");
    for (int slot = 0; slot < model::kBankSlots; ++slot)
    {
        p.selectPattern (slot);
        model::Clip c = demo;
        c.loop = slot % 3 != 0;
        c.offsetBeats = slot % 2;
        p.editClip ("pattern", c);
    }
    p.setBankPlay (model::BankPlay::triggered);
    p.waitForSnapshot();
    p.setPlayConfigDetails (0, 2, kSr, 64);
    p.prepareToPlay (kSr, 64);
    const auto before = p.getSnapshotPublisher().stats();

    juce::AudioBuffer<float> buffer (2, 64);
    juce::MidiBuffer midi;
    midi.ensureSize (1024);
    const int total = static_cast<int> (60 * kSr) / 64;
    std::array<int, model::kBankSlots> triggers {};
    int count = 0, last = -1, wrongSlot = 0;
    double peak = 0;
    bool locked = false;
    std::int64_t nextTrigger = 0;
    alloc::reset();
    for (int b = 0; b < total; ++b)
    {
        if (b == total / 2)
        {
            p.setBankStart (model::BankStart::lockedToTheSong);   // the second half chases into its patterns
            p.waitForSnapshot();
            locked = true;
        }
        const std::int64_t k = static_cast<std::int64_t> (b) * 64;
        midi.clear();
        int now = last;
        while (nextTrigger < k + 64)
        {
            const int at = static_cast<int> (nextTrigger - k), slot = (count * 7) % 16;
            const juce::uint8 on[3] = { 0x90, static_cast<juce::uint8> (slot), 100 };
            midi.addEvent (on, 3, at);
            if (last >= 0)
            {
                const juce::uint8 off[3] = { 0x80, static_cast<juce::uint8> (last), 0 };   // after the next one, as overlapping notes are
                midi.addEvent (off, 3, at);
            }
            ++triggers[static_cast<std::size_t> (slot)];
            ++count;
            last = now = slot;
            nextTrigger += 480;
        }
        head.info.setPpqPosition (static_cast<double> (k) / 24000.0);
        {
            const alloc::Scope counting;
            p.processBlock (buffer, midi);
        }
        peak = std::max (peak, static_cast<double> (buffer.getMagnitude (0, 64)));
        wrongSlot += p.getPlayingPattern() == now || (locked && now % 3 == 0) ? 0 : 1;   // (locked, a pattern that plays once is over)
        if (b % 1500 == 0)
            p.collectVersions();
    }
    const auto c = alloc::counts();
    const auto after = p.getSnapshotPublisher().stats();
    const auto st = p.getEngineStats();
    check (count == 6000 && *std::min_element (triggers.begin(), triggers.end()) >= 375 && wrongSlot == 0 && peak > 0.02,
           fmt ("%d triggers in 60 s, at least %d of each pattern, the right one playing after every block (%d wrong; peak %.3f)", count,
                *std::min_element (triggers.begin(), triggers.end()), wrongSlot, peak));
    check (c.news == 0 && c.deletes == 0, fmt ("on the audio thread: %lld allocations and %lld frees; counting %s", c.news, c.deletes, alloc::coverage()));
    check (after.compiled == before.compiled, fmt ("no snapshot was compiled meanwhile (%d)", static_cast<int> (after.compiled - before.compiled)));
    check (st.nonFinite == 0 && st.filterResets == 0, "no sample had to be replaced");
    p.releaseResources();
    p.setPlayHead (nullptr);
}
