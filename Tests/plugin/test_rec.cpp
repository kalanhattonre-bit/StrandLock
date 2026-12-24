// Rec, the mod wheels and MIDI Learn (PLUGIN-PLAN 4 M8, 7.10 decisions 1 to 3):
// - Rec timing: every recorded start and end is the played sample's own beat, bit for bit, at any block size; with the
//   Grid on 1/16 every start is on the Grid; the start plays back on the sample it was played on;
// - Rec lanes: a bend of +1 at Bend Range 7 is 0.5 + 7/24 on the Pitch lane; each of the 12 lanes takes a wheel's curve
//   within 0.012 of every value played; a wheel nobody moved writes nothing;
// - Rec undo: one pass is one step, a loop pass keeps the notes before it, an edit in the middle makes two steps, the
//   4096-note stop with its toast; the sustain pedal, Stop, a jump, Preview, a held drag, a full queue; a tempo change and
//   Cubase's cycle at the loop end; the toast for a bend past 12 semitones;
// - the audio thread allocates nothing while Rec listens, with the queue full too (group alloc: also on the Debug CRT);
// - MIDI Learn, Let go, wheels that move only live keys, and INST keeping the targets and CCs (group state).

#include <juce_audio_processors/juce_audio_processors.h>

#include "PluginProcessor.h"
#include "core/JsCompat.h"
#include "core/Lanes.h"
#include "doc/CommandQueue.h"
#include "doc/Recorder.h"
#include "engine/RecTap.h"
#include "model/Clip.h"
#include "model/Node.h"
#include "params/ParamIds.h"
#include "params/ParameterLayout.h"
#include "support/AllocCounter.h"
#include "support/Check.h"
#include "support/Harness.h"
#include "support/TestRegistry.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using harness::MidiEvent;

    constexpr double kSr = 48000.0;
    constexpr double kBeatsPerSample = 120.0 / 60.0 / kSr;   // as the engine's clock computes it
    constexpr juce::int64 kBeat = 24000;                     // samples

    /** A processor with an empty clip, Rec armed, and a host playing at 120 bpm. */
    struct RecRig
    {
        StrandLockProcessor p;
        harness::FakePlayHead head;
        std::size_t steps0 = 0;
        juce::int64 stopAt = std::numeric_limits<juce::int64>::max();                 // the host stops there
        std::function<double (juce::int64)> ppqAt = [] (juce::int64 s) { return (double) s * kBeatsPerSample; };
        std::function<void (juce::int64)> onBlock;                                    // before each block
        int hearEvery = 8;                                                            // blocks between two message-thread ticks

        explicit RecRig (double bars = 4.0, double grid = 0.0, bool arm = true)
        {
            p.waitForSounds();
            p.editClip ("Start", model::newClip (bars));
            setGrid (grid);
            p.setPlayHead (&head);
            head.info.setBpm (120.0);
            steps0 = p.historySize();
            p.setRecArmed (arm);
        }

        ~RecRig()
        {
            p.setPlayHead (nullptr);
            p.releaseResources();
        }

        RecRig (const RecRig&) = delete;
        RecRig& operator= (const RecRig&) = delete;

        void setGrid (double beats)
        {
            auto ui = p.getUiState();
            ui.gridBeats = (float) beats;
            p.setUiState (ui);
        }

        void setParam (params::P which, float plain) { params::setPlainValue (p.getParam (which), params::index (which), plain); }

        harness::Rendered play (const std::vector<MidiEvent>& events, juce::int64 total, const harness::BlockSizes& sizes = harness::fixedBlocks (256))
        {
            int block = 0;
            return harness::render (p, kSr, total, sizes, events, 4096, [&] (juce::int64 start, int)
            {
                if (hearEvery > 0 && ++block % hearEvery == 0)
                    p.hearAudioThread();
                head.info.setIsPlaying (start < stopAt);
                head.info.setPpqPosition (ppqAt (std::min (start, stopAt)));
                if (onBlock)
                    onBlock (start);
            });
        }

        std::vector<model::NotePtr> notes() const { return p.getDocument().current()->notes; }
        int newSteps() const { return (int) p.historySize() - (int) steps0; }
        std::string label() const { return p.undoLabel().value_or ("none"); }

        std::vector<std::string> toasts()
        {
            std::vector<std::string> out;
            for (const auto& r : p.takeSoundReports())
                if (! r.message.empty())
                    out.push_back (r.message);
            return out;
        }
    };

    double laneAt (const model::Note& n, core::LaneId lane, double t) { return model::evalNodes (model::noteLane (n, lane), t); }

    /** The most a lane strays from its default. */
    double strays (const model::Note& n, core::LaneId lane)
    {
        double most = 0.0;
        for (const auto& q : model::noteLane (n, lane))
            most = std::max (most, std::abs (q.v - core::laneDef (lane)));
        return most;
    }

    struct Played { juce::int64 on, off; int key, velocity; };

    std::vector<MidiEvent> eventsOf (const std::vector<Played>& notes)
    {
        std::vector<MidiEvent> ev;
        for (const auto& n : notes)
        {
            ev.push_back (harness::noteOn (n.on, n.key, n.velocity));
            ev.push_back (harness::noteOff (n.off, n.key));
        }
        return ev;
    }

    int countWith (const std::vector<std::string>& texts, const std::string& part)
    {
        return (int) std::count_if (texts.begin(), texts.end(), [&part] (const std::string& t) { return t.find (part) != std::string::npos; });
    }
}

//==================================================================================================
SL_TEST ("rec", recTimesAreExact)
{
    section ("Rec timing: every start and end is the beat of the sample it was played on, at every block size; Grid 1/16 snaps the start with error 0");

    // Odd samples, a chord, two notes inside one block, and one across many blocks.
    const std::vector<Played> played = { { 1237, 8011, 60, 100 },  { 10007, 30011, 64, 80 },  { 10007, 31013, 67, 1 },
                                         { 33331, 33391, 72, 127 }, { 33401, 60013, 55, 64 }, { 95999, 96001, 48, 90 } };
    struct Sizes { const char* name; harness::BlockSizes sizes; };
    const std::vector<Sizes> all = { { "64", harness::fixedBlocks (64) }, { "480", harness::fixedBlocks (480) }, { "2048", harness::fixedBlocks (2048) },
                                     { "1, 7, 333 in turn", harness::cycledBlocks ({ 1, 7, 333 }) }, { "random 1 to 1500", harness::randomBlocks (1, 1500, 7) } };
    for (const auto& s : all)
    {
        RecRig loose;
        loose.play (eventsOf (played), 5 * kBeat, s.sizes);
        loose.p.setRecArmed (false);

        RecRig grid (4.0, 0.25);
        grid.play (eventsOf (played), 5 * kBeat, s.sizes);
        grid.p.setRecArmed (false);

        int starts = 0, ends = 0, plays = 0, rest = 0, onGrid = 0;
        for (const auto& n : loose.notes())
            for (const auto& q : played)
                if (n->p > q.key - 0.5 && n->p < q.key + 0.5)
                {
                    starts += juce::exactlyEqual (n->s, (double) q.on * kBeatsPerSample) ? 1 : 0;
                    ends += (std::abs ((n->s + n->l) / kBeatsPerSample - (double) q.off) < 1e-6
                             || (q.off - q.on < 1500 && std::abs (n->l - 0.0625) < 1e-12)) ? 1 : 0;   // the shortest note is 1/16 of a beat
                    plays += (juce::int64) std::ceil (n->s / kBeatsPerSample - 1e-7) == q.on ? 1 : 0;   // Clock::kOf
                    rest += std::abs (n->vel - q.velocity / 127.0) < 1e-12 ? 1 : 0;
                }
        for (const auto& n : grid.notes())
            for (const auto& q : played)
                if (n->p > q.key - 0.5 && n->p < q.key + 0.5)
                    onGrid += juce::exactlyEqual (n->s / 0.25, std::floor (n->s / 0.25))
                                      && juce::exactlyEqual (n->s, core::jsRound ((double) q.on * kBeatsPerSample / 0.25) * 0.25) && n->l >= 0.25 - 1e-12 ? 1 : 0;
        const int want = (int) played.size();
        check ((int) loose.notes().size() == want && starts == want && ends == want && plays == want && rest == want,
               fmt ("blocks of %s, Grid Free: %d of %d starts bit for bit, %d ends within 1e-6 samples, %d play back on their sample, %d velocities",
                    s.name, starts, want, ends, plays, rest));
        check ((int) grid.notes().size() == want && onGrid == want, fmt ("blocks of %s, Grid 1/16: %d of %d starts on the nearest 1/16 (error 0), each at least 1/16 long", s.name, onGrid, want));
    }

    // Cubase's position: the clip's own beat, whatever bar the song is in, and the clip's offset.
    RecRig moved;
    model::Clip shifted = model::newClip (4.0);
    shifted.offsetBeats = 1.5;
    moved.p.editClip ("Offset", shifted);
    moved.ppqAt = [] (juce::int64 s) { return 33.0 + (double) s * kBeatsPerSample; };   // beat 31.5 of the clip's clock: 15.5 of 16
    moved.play ({ harness::noteOn (24000, 60, 100), harness::noteOff (36000, 60) }, 2 * kBeat);
    moved.p.setRecArmed (false);
    const auto one = moved.notes();
    check (one.size() == 1 && std::abs (one[0]->s - 0.5) < 1e-9 && std::abs (one[0]->l - 0.5) < 1e-9,
           fmt ("song beat 34 with the clip 1.5 beats late, on its third time round: the note is at beat %.6f (0.5)", one.empty() ? -1.0 : one[0]->s));

    // Controls: Rec off, and the host stopped.
    RecRig off (4.0, 0.0, false), stopped;
    stopped.stopAt = 0;
    off.play (eventsOf (played), 5 * kBeat);
    stopped.play (eventsOf (played), 5 * kBeat);
    stopped.p.setRecArmed (false);
    check (off.notes().empty() && off.newSteps() == 0 && stopped.notes().empty() && stopped.newSteps() == 0,
           "control: with Rec off, or Cubase stopped, the same keys record nothing and make no step");
}

SL_TEST ("rec", recLanesFollowTheWheels)
{
    section ("Rec lanes: a bend of +1 at Bend Range 7 is 0.5 + 7/24 on the Pitch lane; a wheel's curve stays within 0.012 of every value played, on each of the 12 lanes");

    {
        RecRig r;
        r.setParam (params::P::bendRange, 7.0f);
        r.play ({ harness::pitchBend (500, 16383), harness::noteOn (2400, 60, 100), harness::noteOff (26400, 60),
                  harness::pitchBend (30000, 0), harness::noteOn (36000, 62, 100), harness::noteOff (48000, 62) }, 3 * kBeat);
        r.p.setRecArmed (false);
        const auto n = r.notes();
        double up = 1.0, down = 1.0;
        if (n.size() == 2)
        {
            up = down = 0.0;
            for (const double t : { 0.0, 0.25, 0.5, 1.0 })
            {
                up = std::max (up, std::abs (laneAt (*n[0], core::LaneId::pitch, t) - (0.5 + 7.0 / 24.0)));
                down = std::max (down, std::abs (laneAt (*n[1], core::LaneId::pitch, t) - (0.5 - 7.0 / 24.0)));
            }
        }
        check (n.size() == 2 && up <= 1e-6 && down <= 1e-6, fmt ("bend +1 and -1 at Bend Range 7: the Pitch lane is within %.2g and %.2g of 0.5 +- 7/24", up, down));
        check (n.size() == 2 && strays (*n[0], core::LaneId::vib) < 1e-12 && strays (*n[0], core::LaneId::tone) < 1e-12,
               "the wheels nobody moved write nothing (Vibrato and Tone stay at their defaults)");
    }

    // A wheel per lane: a slow swell, a fast sine, steps far apart and small jitter in one 5 beat note.
    std::vector<std::pair<juce::int64, int>> moves;
    for (int i = 0; i < 40; ++i)
        moves.emplace_back (3000 + i * 600, 3 * i);
    for (int i = 0; i < 60; ++i)
        moves.emplace_back (28000 + i * 480, 64 + (int) std::lround (60.0 * std::sin (0.5 * i)));
    for (int i = 0; i < 6; ++i)
        moves.emplace_back (60000 + i * 6000, i % 2 == 0 ? 10 : 120);
    for (int i = 0; i < 20; ++i)
        moves.emplace_back (98000 + i * 300, 80 + (i * 7) % 5);
    const juce::int64 on = 2400, end = 122400;

    int lanesOk = 0, othersOk = 0;
    std::size_t most = 0;
    double worst = 0.0;
    for (int lane = 0; lane < core::kNumLanes; ++lane)
    {
        const int wheel = lane % 2;
        RecRig r;
        r.p.setWheelTarget (wheel, lane);
        r.p.setWheelTarget (1 - wheel, -1);
        std::vector<MidiEvent> ev = { harness::noteOn (on, 60, 100), harness::noteOff (end, 60) };
        for (const auto& [at, value] : moves)
            ev.push_back (harness::controller (at, wheel + 1, value));   // Mod 1 is on CC 1, Mod 2 on CC 2
        r.play (ev, 6 * kBeat);
        r.p.setRecArmed (false);
        const auto notes = r.notes();
        if (notes.size() != 1)
            continue;
        const auto& n = *notes[0];
        const auto id = core::kLanes[lane].id;
        double far = std::abs (laneAt (n, id, 0.0) - core::laneDef (id));   // before the first move the lane rests at its default
        for (const auto& [at, value] : moves)
            far = std::max (far, std::abs (laneAt (n, id, (double) (at - on) / (double) (end - on)) - core::wheelOnLane (id, value / 127.0)));
        far = std::max (far, std::abs (laneAt (n, id, 1.0) - core::wheelOnLane (id, moves.back().second / 127.0)));
        worst = std::max (worst, far);
        most = std::max (most, model::noteLane (n, id).size());
        lanesOk += far <= 0.012 + 1e-9 ? 1 : 0;
        bool others = true;
        for (int k = 0; k < core::kNumLanes; ++k)
            others = others && (k == lane || strays (n, core::kLanes[k].id) < 1e-12);
        othersOk += others ? 1 : 0;
    }
    check (lanesOk == core::kNumLanes, fmt ("%d of 12 lanes: the curve is within %.5f of the %d values played (0.012)", lanesOk, worst, (int) moves.size()));
    check (othersOk == core::kNumLanes, fmt ("%d of 12: no other lane changes", othersOk));
    check (most > 8 && most < 100, fmt ("the curve is simplified: at most %d nodes for %d moves", (int) most, (int) moves.size()));

    // The curve alone, on 300 random shapes: smooth segments bow away from the lines RDP measures.
    std::uint32_t seed = 99;
    const auto next = [&seed] { seed = seed * 1664525u + 1013904223u; return (double) (seed >> 8) / 16777216.0; };
    int within = 0, bowed = 0;
    double far = 0.0;
    for (int c = 0; c < 300; ++c)
    {
        std::vector<doc::RecPoint> pts;
        double t = 0.0, v = next();
        const double rough = c % 3 == 0 ? 0.02 : c % 3 == 1 ? 0.15 : 1.0;
        const int count = 3 + (int) (next() * 90.0);
        for (int i = 0; i < count; ++i)
        {
            pts.push_back ({ t, v });
            t += 0.05 + next();
            v = std::clamp (v + rough * (next() - 0.5), 0.0, 1.0);
        }
        const double last = pts.back().t;
        for (auto& q : pts)
            q.t /= last;
        const auto strayOf = [&pts] (const model::NodeList& nodes)
        {
            double d = 0.0;
            for (const auto& q : pts)
                d = std::max (d, std::abs (model::evalNodes (nodes, q.t) - q.v));
            return d;
        };
        model::NodeList plain;
        for (const auto& q : pts)
            plain.push_back (model::mkNode (q.t, q.v));
        const double got = strayOf (doc::recordedCurve (pts));
        far = std::max (far, got);
        within += got <= 0.012 + 1e-9 ? 1 : 0;
        bowed += strayOf (model::rdp (plain, 0.012)) > 0.012 + 1e-9 ? 1 : 0;
    }
    check (within == 300, fmt ("300 random curves: %d stay within 0.012 of every point (the worst %.5f)", within, far));
    check (bowed > 0, fmt ("control: RDP alone strays further on %d of them, so the check can fail", bowed));

    // Keys outside the roll's rows land octaves inside.
    RecRig keys;
    keys.play (eventsOf ({ { 1000, 5000, 5, 90 }, { 7000, 9000, 120, 90 }, { 11000, 13000, 97, 90 }, { 15000, 17000, 24, 90 } }), kBeat);
    keys.p.setRecArmed (false);
    std::string got;
    for (const auto& n : keys.notes())
        got += fmt ("%.0f ", n->p);
    check (got == "29 96 85 24 ", "keys 5, 120, 97 and 24 land on 29, 96, 85 and 24 (got " + got + ")");
}

//==================================================================================================
SL_TEST ("rec", recPassIsOneUndoStep)
{
    section ("Rec undo: one pass is one undo step; the next time round adds to it; an edit in the middle ends the pass");

    // One bar (4 beats): two notes, one held over the loop end, one in the second pass, stopped in the third.
    RecRig r (1.0);
    r.stopAt = 844 * 256;   // a block of its own: 216064
    r.play (eventsOf ({ { 6000, 12000, 60, 100 }, { 24000, 36000, 64, 100 }, { 84000, 108000, 67, 100 }, { 120000, 132000, 72, 100 }, { 200000, 230000, 74, 100 } }), 10 * kBeat);
    r.p.hearAudioThread();
    auto n = r.notes();
    const auto at = [&n] (std::size_t i, double s, double l) { return i < n.size() && std::abs (n[i]->s - s) < 1e-9 && std::abs (n[i]->l - l) < 1e-9; };
    check (n.size() == 6 && at (0, 0.25, 0.25) && at (1, 1.0, 0.5) && at (2, 3.5, 0.5) && at (3, 0.0, 0.5) && at (4, 1.0, 0.5) && at (5, 8.0 / 24.0, 16064.0 * kBeatsPerSample),
           fmt ("%d notes: the one held over the loop end is written to beat 4 and carries on from beat 0; the last ends where Cubase stopped", (int) n.size()));
    check (r.newSteps() == 3 && r.label() == "Record (1 note)", fmt ("%d undo steps for 3 passes, the last \"%s\"", r.newSteps(), r.label().c_str()));
    r.p.undo();
    const auto two = r.notes().size();
    const auto label2 = r.label();
    r.p.undo();
    const auto three = r.notes().size();
    const auto label3 = r.label();
    r.p.undo();
    check (two == 5 && label2 == "Record (2 notes)" && three == 3 && label3 == "Record (3 notes)" && r.notes().empty(),
           fmt ("Undo takes one pass at a time: %d, %d, %d notes left (\"%s\", \"%s\")", (int) two, (int) three, (int) r.notes().size(), label2.c_str(), label3.c_str()));
    r.p.redo();
    check (r.notes().size() == 3, "Redo brings the first pass back");

    // An edit between two notes; a parameter's step; Undo while the pass runs.
    RecRig e;
    int phase = 0;
    std::size_t atEdit = 0;
    e.hearEvery = 1;
    e.onBlock = [&] (juce::int64 start)
    {
        if (phase == 0 && start >= kBeat)
        {
            ++phase;
            atEdit = e.notes().size();
            model::Clip c = *e.p.getDocument().current();
            c.tieAcrossLoop = false;
            e.p.editClip ("Tie off", c);
        }
        if (phase == 1 && start >= 2 * kBeat)
        {
            ++phase;
            e.setParam (params::P::vibRate, 7.0f);
            e.p.pushUndoStep ("Vibrato speed", { params::P::vibRate });
        }
    };
    e.play (eventsOf ({ { 2000, 4000, 60, 100 }, { 6000, 8000, 62, 100 }, { 26000, 30000, 64, 100 }, { 50000, 55000, 65, 100 }, { 56000, 60000, 67, 100 } }), 3 * kBeat);
    const bool canUndo = e.p.canUndo();
    std::vector<std::string> labels;
    std::vector<int> counts;
    while (e.p.canUndo() && labels.size() < 5)
    {
        e.p.hearAudioThread();
        labels.push_back (e.label());
        e.p.undo();
        counts.push_back ((int) e.notes().size());
    }
    check (atEdit == 2 && canUndo && labels == std::vector<std::string> { "Record (2 notes)", "Vibrato speed", "Record (1 note)", "Tie off", "Record (2 notes)" }
               && counts == std::vector<int> { 3, 3, 2, 2, 0 },
           fmt ("an edit and a knob in the middle: each keeps the notes before it as their own step (%d steps; the newest \"%s\")", (int) labels.size(),
                labels.empty() ? "none" : labels[0].c_str()));
}

SL_TEST ("rec", recTempoAndCycle)
{
    section ("Rec over the loop end while Cubase's tempo changes, and with Cubase's cycle on: each time round is one step, no note twice, starts on their samples");

    const auto byKey = [] (const std::vector<model::NotePtr>& notes, int key)
    {
        std::vector<model::NotePtr> out;
        for (const auto& n : notes)
            if (n->p > key - 0.5 && n->p < key + 0.5)
                out.push_back (n);
        return out;
    };
    const auto nearly = [] (double a, double b, double tol = 1e-9) { return std::abs (a - b) < tol; };

    // One bar. At the block that starts near the loop end (sample 96000) the tempo goes from 120 to 121 and Cubase's position is
    // 0.006 beat ahead of the engine's clock, or behind it. The engine follows: over the loop end, or back before it.
    struct Turn { const char* name; juce::int64 at; int block; double off; };
    for (const Turn& t : { Turn { "ahead", 95900, 2740, 0.006 }, Turn { "behind", 96100, 961, -0.006 } })
    {
        constexpr double faster = 121.0 / 60.0 / kSr;
        const auto beatAt = [&t] (juce::int64 s) { return s < t.at ? (double) s * kBeatsPerSample : (double) t.at * kBeatsPerSample + t.off + (double) (s - t.at) * faster; };
        RecRig r (1.0);
        r.ppqAt = beatAt;
        r.onBlock = [&r, &t] (juce::int64 start) { r.head.info.setBpm (start < t.at ? 120.0 : 121.0); };
        const juce::int64 k = t.at + 10;   // a key right after the turn: behind, the clock is back before a loop end already passed
        r.play (eventsOf ({ { 10000, 20000, 60, 100 }, { 90000, 110000, 62, 100 }, { k, 100000, 64, 100 }, { 120000, 130000, 65, 100 } }), 139000, harness::fixedBlocks (t.block));
        const double inClip = r.p.getEngine().clipBeat();
        r.p.setRecArmed (false);
        const auto n = r.notes();
        const auto a = byKey (n, 60), h = byKey (n, 62), c = byKey (n, 64), b = byKey (n, 65);
        const bool whole = n.size() == 5 && a.size() == 1 && h.size() == 2 && c.size() == 1 && b.size() == 1;
        check (inClip > 1.0 && inClip < 2.5 && whole && r.newSteps() == 2 && r.label() == "Record (3 notes)",
               fmt ("Cubase %s at the loop end: %d notes (5) in %d steps (2), the last \"%s\"", t.name, (int) n.size(), r.newSteps(), r.label().c_str()));
        if (! whole)
            continue;
        check (juce::exactlyEqual (a[0]->s, 10000.0 * kBeatsPerSample) && juce::exactlyEqual (h[0]->s, 90000.0 * kBeatsPerSample) && nearly (h[0]->s + h[0]->l, 4.0)
                   && juce::exactlyEqual (h[1]->s, 0.0) && nearly (h[1]->l, beatAt (110000) - 4.0),
               fmt ("the held note is written once up to beat 4 and once from beat 0 (to %.6f, played %.6f)", h[1]->s + h[1]->l, beatAt (110000) - 4.0));
        check (nearly (c[0]->s, std::max (0.0, beatAt (k) - 4.0)) && nearly (b[0]->s, beatAt (120000) - 4.0) && nearly (b[0]->l, 10000.0 * faster),
               fmt ("the key right after the change is at beat %.6f, the next one at %.6f, where they were played (%.6f)", c[0]->s, b[0]->s, beatAt (120000) - 4.0));
    }

    // Cubase's cycle over the bar, its wrap inside a block (511 samples): the same notes and steps as without the cycle.
    const auto cycled = [] (double beats, juce::int64 samples, bool cycle, std::vector<model::NotePtr>& notes)
    {
        RecRig r (1.0);
        if (cycle)
        {
            r.head.info.setIsLooping (true);
            r.head.info.setLoopPoints (juce::AudioPlayHead::LoopPoints { 0.0, beats });
            r.ppqAt = [samples] (juce::int64 s) { return (double) (s % samples) * kBeatsPerSample; };
        }
        r.play (eventsOf ({ { 10000, 20000, 60, 100 }, { 80000, 110000, 62, 100 }, { 120000, 130000, 64, 100 }, { 191000, 200000, 65, 100 } }), 9 * kBeat, harness::fixedBlocks (511));
        r.p.setRecArmed (false);
        notes = r.notes();
        return r.newSteps();
    };
    std::vector<model::NotePtr> with, without, jumped;
    const int stepsWith = cycled (4.0, 4 * kBeat, true, with), stepsWithout = cycled (4.0, 4 * kBeat, false, without);
    int same = 0;
    for (std::size_t i = 0; i < with.size() && i < without.size(); ++i)
        same += nearly (with[i]->p, without[i]->p) && nearly (with[i]->s, without[i]->s) && nearly (with[i]->l, without[i]->l) ? 1 : 0;
    check (stepsWith == 3 && stepsWithout == 3 && with.size() == 6 && without.size() == 6 && same == 6,
           fmt ("the cycle over the clip, three times round: %d steps and %d notes, %d the same as without the cycle", stepsWith, (int) with.size(), same));

    // A cycle of 3.5 beats does not fit the bar: its wrap, inside a block too, is a jump. A key held there ends at 3.5 and goes on at 0.
    const int stepsJumped = cycled (3.5, 84000, true, jumped);
    const auto held = byKey (jumped, 62);
    check (stepsJumped >= 2 && held.size() == 2 && nearly (held[0]->s + held[0]->l, 3.5, 1e-4) && nearly (held[1]->s, 0.0, 1e-4) && nearly (held[1]->l, 26000.0 * kBeatsPerSample, 1e-4),
           fmt ("a cycle of 3.5 beats: the held key ends at beat %.4f and goes on from %.4f", held.empty() ? -1.0 : held[0]->s + held[0]->l, held.size() < 2 ? -1.0 : held[1]->s));
}

SL_TEST ("rec", recSaysABendWasCut)
{
    section ("Rec: a bend past 12 semitones is recorded as 12, and a toast says so once a pass");

    // One bar at Bend Range 24: two notes bent all the way in the first pass, one in the second, none in the third.
    const auto run = [] (float range, std::vector<model::NotePtr>& notes)
    {
        RecRig r (1.0);
        r.setParam (params::P::bendRange, range);
        r.toasts();
        std::vector<MidiEvent> ev = eventsOf ({ { 6000, 20000, 60, 100 }, { 30000, 50000, 62, 100 }, { 100000, 120000, 64, 100 }, { 200000, 220000, 65, 100 } });
        for (const juce::int64 at : { 8000, 32000, 102000 })
        {
            ev.push_back (harness::pitchBend (at, 16383));
            ev.push_back (harness::pitchBend (at + 4000, 8192));
        }
        r.play (ev, 10 * kBeat);
        r.p.setRecArmed (false);
        notes = r.notes();
        return countWith (r.toasts(), "Bends over 12 semitones are recorded as 12 semitones");
    };
    std::vector<model::NotePtr> wide, edge;
    const int saidFar = run (24.0f, wide), saidEdge = run (12.0f, edge);
    const auto top = [] (const std::vector<model::NotePtr>& notes)
    {
        double most = 0.0;
        for (const auto& q : notes.empty() ? model::NodeList() : model::noteLane (*notes[0], core::LaneId::pitch))
            most = std::max (most, q.v);
        return most;
    };
    check (wide.size() == 4 && saidFar == 2 && top (wide) > 1.0 - 1e-9 && top (wide) < 1.0 + 1e-9,
           fmt ("Bend Range 24: the line stops at the lane's top (%.3f, 12 semitones), and the toast comes in the 2 passes that had such a bend (%d)", top (wide), saidFar));
    check (edge.size() == 4 && saidEdge == 0 && top (edge) > 0.999, fmt ("control: a full bend at Bend Range 12 fits (%.3f), and nothing is said (%d)", top (edge), saidEdge));
}

SL_TEST ("rec", recStopsAtTheNoteCap)
{
    section ("Rec undo: a pass that reaches 4096 notes stops adding notes, says so once, and is still one undo step");

    RecRig r;
    model::Clip c = model::newClip (4.0);
    for (int i = 0; i < 4093; ++i)
        c.notes.push_back (std::make_shared<const model::Note> (model::mkNote (24 + i % 72, 8.0 + (i % 100) * 0.05, 0.04, "x" + std::to_string (i))));
    r.p.editClip ("Many", c);
    r.steps0 = r.p.historySize();
    r.toasts();
    std::vector<Played> played;
    for (int i = 0; i < 7; ++i)
        played.push_back ({ 1000 + i * 5000, 4000 + i * 5000, 60 + i, 100 });
    r.play (eventsOf (played), 2 * kBeat, harness::fixedBlocks (512));
    r.p.setRecArmed (false);
    const auto said = r.toasts();
    const auto full = r.notes().size();
    const auto label = r.label();
    const int steps = r.newSteps();
    r.p.undo();
    check (full == 4096 && steps == 1 && label == "Record (3 notes)" && r.notes().size() == 4093,
           fmt ("7 keys on a clip of 4093 notes: %d notes, %d step \"%s\", and one Undo gives back %d", (int) full, steps, label.c_str(), (int) r.notes().size()));
    check (countWith (said, "4096 notes") == 1, fmt ("it says so once (%d): \"%s\"", countWith (said, "4096 notes"), said.empty() ? "" : said[0].c_str()));
}

SL_TEST ("rec", recHeldNotes)
{
    section ("Rec: the sustain pedal, Rec off and a jump with a key down, Preview, the piano strip, a held drag");

    {
        RecRig r;
        r.play ({ harness::noteOn (2400, 60, 100), harness::controller (4800, 64, 127), harness::noteOff (7200, 60), harness::noteOn (9600, 64, 100),
                  harness::noteOff (12000, 64), harness::controller (24000, 64, 0), harness::noteOn (28800, 60, 100), harness::noteOff (31200, 60) }, 2 * kBeat);
        r.p.setRecArmed (false);
        const auto n = r.notes();
        check (n.size() == 3 && std::abs (n[0]->s + n[0]->l - 1.0) < 1e-9 && std::abs (n[1]->s + n[1]->l - 1.0) < 1e-9 && std::abs (n[2]->l - 0.1) < 1e-9,
               "with the pedal down two keys let go sound on, and end when it comes up (beat 1); after that a key ends when it is let go");
    }
    {
        RecRig r;
        r.play ({ harness::noteOn (2400, 60, 100) }, kBeat);
        const auto before = r.notes().size();
        r.p.setRecArmed (false);
        const auto n = r.notes();
        check (before == 0 && n.size() == 1 && std::abs (n[0]->s + n[0]->l - 1.0) < 1e-9 && r.newSteps() == 1 && ! r.p.isRecArmed(),
               "Rec off with a key down: the note ends there, one step");
        r.play ({ harness::noteOff (100, 60), harness::noteOn (2400, 62, 100), harness::noteOff (4800, 62) }, kBeat);
        r.p.hearAudioThread();
        check (r.notes().size() == 1, "and nothing more is recorded");
    }
    {
        // the position jumps from beat 2 to beat 9 while a key is down
        RecRig r;
        r.ppqAt = [] (juce::int64 s) { return (double) s * kBeatsPerSample + (s >= 2 * kBeat ? 7.0 : 0.0); };
        r.play (eventsOf ({ { 36000, 60000, 60, 100 } }), 3 * kBeat, harness::fixedBlocks (480));
        r.p.setRecArmed (false);
        const auto n = r.notes();
        check (n.size() == 2 && std::abs (n[0]->s - 1.5) < 1e-9 && std::abs (n[0]->l - 0.5) < 1e-9 && std::abs (n[1]->s - 9.0) < 1e-9 && std::abs (n[1]->l - 0.5) < 1e-9 && r.newSteps() == 2,
               fmt ("the position jumps with a key down: the note ends at the old place and carries on at the new one (%d notes, %d steps)", (int) n.size(), r.newSteps()));
    }
    {
        // Preview, with Cubase stopped at song beat 0: its clock is the clip's
        RecRig r;
        r.stopAt = 0;
        r.p.setPreview (true);
        r.play (eventsOf ({ { 12000, 24000, 60, 100 } }), 2 * kBeat);
        r.p.setRecArmed (false);
        const auto n = r.notes();
        check (n.size() == 1 && std::abs (n[0]->s - 0.5) < 1e-9 && std::abs (n[0]->l - 0.5) < 1e-9, "Preview records too, on its own clock");
    }
    {
        // the piano strip's keys are played live; an audition (a note dragged on the roll) is not
        RecRig r;
        r.onBlock = [&r] (juce::int64 start)
        {
            auto& q = r.p.getCommandQueue();
            if (start == 2560)
            {
                q.push (doc::UiCommand::keyOn (60, 0.8));
                q.push (doc::UiCommand::auditionOn (67, 0.7));
            }
            if (start == 12800)
            {
                q.push (doc::UiCommand::keyOff (60));
                q.push (doc::UiCommand::auditionOff (67));
            }
        };
        r.play ({}, kBeat);
        r.p.setRecArmed (false);
        const auto n = r.notes();
        check (n.size() == 1 && n[0]->p > 59.5 && n[0]->p < 60.5 && juce::exactlyEqual (n[0]->s, 2560.0 * kBeatsPerSample) && std::abs (n[0]->vel - 0.8) < 1e-12,
               fmt ("a key on the piano strip is recorded, an audition is not (%d notes)", (int) n.size()));
    }
    {
        // the roll holds a drag: its steps start from the clip it began with, so the note waits
        RecRig r;
        bool held = true;
        r.p.setEditHeldCheck ([&held] { return held; });
        r.play (eventsOf ({ { 2400, 4800, 60, 100 } }), kBeat);
        r.p.hearAudioThread();
        const auto waiting = r.notes().size();
        held = false;
        r.p.hearAudioThread();
        check (waiting == 0 && r.notes().size() == 1, "while a drag is held the recorded note waits, and joins the clip when it ends");
        r.p.setEditHeldCheck (nullptr);
    }
    {
        // a hit just before the loop end with the Grid on is beat 0 of the next time round
        RecRig r (1.0, 0.25);
        r.play (eventsOf ({ { 95000, 95900, 60, 100 }, { 191000, 200000, 62, 100 } }), 9 * kBeat);
        r.p.setRecArmed (false);
        const auto n = r.notes();
        check (n.size() == 2 && n[0]->s < 1e-12 && std::abs (n[0]->l - 0.25) < 1e-12 && n[1]->s < 1e-12 && std::abs (n[1]->l - 8000.0 * kBeatsPerSample) < 1e-9,
               fmt ("keys hit a moment before the loop end land on beat 0, each once (%d notes)", (int) n.size()));
    }
    {
        // another project: Rec goes off and nothing of the old take reaches it
        RecRig r;
        juce::MemoryBlock state;
        r.p.getStateInformation (state);
        r.hearEvery = 0;
        r.play ({ harness::noteOn (2400, 60, 100), harness::noteOff (4800, 60), harness::noteOn (7200, 62, 100) }, kBeat);
        r.p.setStateInformation (state.getData(), (int) state.getSize());
        r.p.hearAudioThread();
        check (! r.p.isRecArmed() && r.notes().empty() && ! r.p.canUndo(), "loading a project turns Rec off, and the notes still waiting do not join it");
    }
}

SL_TEST ("rec", recQueueFull)
{
    section ("RecTap: a full queue (8192 events) drops events, counts them, and Rec says so once; the audio thread never waits");

    RecRig r;
    r.hearEvery = 0;   // the message thread is busy
    std::vector<MidiEvent> ev = { harness::noteOn (100, 60, 100) };
    for (int i = 0; i < 9000; ++i)
        ev.push_back (harness::controller (200 + i * 5, 1, i % 128));
    ev.push_back (harness::noteOff (46000, 60));
    r.play (ev, 2 * kBeat, harness::fixedBlocks (512));
    auto& tap = r.p.getRecTap();
    const auto lost = tap.droppedEvents();
    const auto waiting = tap.getQueue().size();
    // begin, the key, 9000 moves and the key up: 9003 events
    check (waiting == engine::RecQueue::capacity() && lost == 9003u - 8192u, fmt ("%d events waiting, %u dropped of 9003", (int) waiting, lost));
    r.toasts();
    r.p.hearAudioThread();
    r.hearEvery = 8;
    r.play (eventsOf ({ { 1000, 5000, 64, 100 } }), kBeat);
    r.p.setRecArmed (false);
    const auto said = r.toasts();
    const auto n = r.notes();
    check (countWith (said, "811 events were not recorded") == 1 && countWith (said, "not recorded") == 1,
           fmt ("one toast with the count: \"%s\"", said.empty() ? "" : said[0].c_str()));
    check (n.size() == 2 && n[0]->s + n[0]->l < 2.0 && n[1]->p > 63.5 && std::abs (n[1]->l - 4000.0 * kBeatsPerSample) < 1e-9,
           fmt ("the note whose key up was lost ends at the gap, and the next one is recorded as played (%d notes)", (int) n.size()));

    RecRig q;
    q.hearEvery = 0;
    q.play (ev, 2 * kBeat, harness::fixedBlocks (512));
    q.p.setRecArmed (false);
    check (countWith (q.toasts(), "811 events were not recorded") == 1 && q.notes().size() == 1, "Rec switched off right after a gap says it too, and keeps the note");
}

SL_TEST ("alloc", recAllocatesNothing)
{
    section ("RecTap allocates nothing: Rec armed with keys, bends, wheels and the pedal over the loop end, then with the queue full");

    StrandLockProcessor p;
    p.waitForSounds();
    p.editClip ("Start", model::newClip (1.0));
    harness::FakePlayHead head;
    p.setPlayHead (&head);
    head.info.setBpm (120.0);
    head.info.setIsPlaying (true);
    p.setPlayConfigDetails (0, 2, kSr, 64);
    p.prepareToPlay (kSr, 64);
    p.setRecArmed (true);

    juce::AudioBuffer<float> buffer (2, 64);
    juce::MidiBuffer midi;
    midi.ensureSize (4096);
    juce::Random rng (5);
    alloc::reset();
    const int blocks = 15000;   // 20 s
    std::size_t recorded = 0;
    for (int b = 0; b < blocks; ++b)
    {
        midi.clear();
        const bool second = b >= blocks / 2;
        if (b % 20 == 0)
            midi.addEvent (juce::MidiMessage::noteOn (1, 48 + (b / 20) % 24, (juce::uint8) 100), 3);
        if (b % 20 == 13)
            midi.addEvent (juce::MidiMessage::noteOff (1, 48 + (b / 20) % 24), 40);
        if (b % 97 == 0)
            midi.addEvent (juce::MidiMessage::controllerEvent (1, 64, b % 2 == 0 ? 127 : 0), 10);
        for (int i = 0; i < (second ? 4 : 1); ++i)
            midi.addEvent (i % 2 == 0 ? juce::MidiMessage::pitchWheel (1, rng.nextInt (16384)) : juce::MidiMessage::controllerEvent (1, 1, rng.nextInt (128)), i * 9);
        head.info.setPpqPosition ((double) b * 64.0 * kBeatsPerSample);
        if (! second && b % 75 == 0)
            p.hearAudioThread();   // the message thread's work is not counted
        if (b == blocks / 2)
            recorded = p.getDocument().current()->notes.size();
        const alloc::Scope counting;
        p.processBlock (buffer, midi);
    }
    const auto c = alloc::counts();
    const auto dropped = p.getRecTap().droppedEvents();
    check (c.news == 0 && c.deletes == 0, fmt ("%d blocks with Rec armed: %lld allocations, %lld frees on the audio thread (counting %s)", blocks, c.news, c.deletes, alloc::coverage()));
    check (recorded > 300 && dropped > 10000u, fmt ("control: it was recording (%d notes) and the queue did overflow (%u events dropped)", (int) recorded, dropped));
    p.setRecArmed (false);
    p.setPlayHead (nullptr);
    p.releaseResources();
}

//==================================================================================================
SL_TEST ("rec", midiLearnAndLetGo)
{
    section ("MIDI Learn takes the first CC with no fixed use after it is armed; Let go gives the lane back; the wheels move only live keys");

    RecRig r (4.0, 0.0, false);
    auto& p = r.p;
    const auto ccs = [&p] { const auto s = p.getInstState(); return std::make_pair ((int) s.mod1Cc, (int) s.mod2Cc); };

    p.learnWheel (0);
    const bool armed = p.getLearningWheel() == 0;
    r.play ({ harness::controller (100, 64, 0), harness::controller (150, 123, 0), harness::controller (200, 74, 90), harness::controller (300, 75, 30) }, 1024);
    p.hearAudioThread();
    const auto said = r.toasts();
    check (armed && ccs() == std::make_pair (74, 2) && p.getLearningWheel() == -1 && r.newSteps() == 1 && r.label() == "Learn CC",
           fmt ("CC 64, 123, 74, 75 arrive: Mod 1 learns CC %d (74), one step \"%s\"", ccs().first, r.label().c_str()));
    check (countWith (said, "Mod 1 now follows CC 74") == 1 && std::isnan (p.getWheelValue (0)), "it says so, and the move that taught it plays nothing");
    r.play ({ harness::controller (100, 74, 127), harness::controller (300, 1, 5) }, 1024);
    check (std::abs (p.getWheelValue (0) - 1.0f) < 1e-6f, "CC 74 moves Mod 1 now, and CC 1 no longer does");

    p.learnWheel (1);
    p.learnWheel (1);   // the second click
    r.play ({ harness::controller (100, 20, 1) }, 512);
    p.hearAudioThread();
    const bool stopped = ccs() == std::make_pair (74, 2) && p.getLearningWheel() == -1;
    p.learnWheel (1);
    r.play ({ harness::controller (100, 74, 1) }, 512);
    p.hearAudioThread();
    check (stopped && ccs() == std::make_pair (74, 74), "a second click on Learn stops it; Mod 2 may learn the CC Mod 1 uses");
    p.undo();
    p.undo();
    check (ccs() == std::make_pair (1, 2), "two Undos give back CC 1 and CC 2");

    // Let go: the engine's wheel is free, and a held key sounds as if nobody had moved it.
    const auto tail = [] (bool move, bool letGo)
    {
        RecRig k (4.0, 0.0, false);
        k.p.setWheelTarget (0, core::laneIndex (core::LaneId::amp));
        k.stopAt = 0;
        k.onBlock = [&k, letGo] (juce::int64 start)
        {
            if (letGo && start == 12800)
                k.p.getCommandQueue().push (doc::UiCommand::letGoWheel (0));
        };
        std::vector<MidiEvent> ev = { harness::noteOn (100, 60, 100) };
        if (move)
            ev.push_back (harness::controller (4000, 1, 0));
        auto out = k.play (ev, 48000);
        const bool isFree = std::isnan (k.p.getEngine().wheelNow (0));
        double sum = 0.0;
        for (std::size_t i = 36000; i < 48000; ++i)
            sum += (double) out.left[i] * (double) out.left[i];
        return std::make_pair (std::sqrt (sum / 12000.0), isFree);
    };
    const auto still = tail (false, false), down = tail (true, false), back = tail (true, true);
    check (still.first > 1e-3 && down.first < still.first * 0.05 && std::abs (back.first / still.first - 1.0) < 0.02 && back.second && ! down.second,
           fmt ("Mod 1 on Volume, moved to 0 on a held key: level %.5f, held down %.5f, after Let go %.5f", still.first, down.first, back.first));

    // Decision 3: the clip's notes never hear the wheels.
    const auto clipWith = [] (bool wheel, bool live)
    {
        RecRig k (4.0, 0.0, false);
        model::Clip c = model::newClip (4.0);
        if (! live)
            c.notes.push_back (std::make_shared<const model::Note> (model::mkNote (60, 0, 2, "n")));
        k.p.editClip ("Note", c);
        k.p.setWheelTarget (0, core::laneIndex (core::LaneId::amp));
        std::vector<MidiEvent> ev;
        if (live)
            ev.push_back (harness::noteOn (0, 60, 100));
        if (wheel)
            ev.push_back (harness::controller (4000, 1, 10));
        return k.play (ev, 24000);
    };
    const double onClip = harness::maxDifference (clipWith (true, false), clipWith (false, false));
    const double onLive = harness::maxDifference (clipWith (true, true), clipWith (false, true));
    check (juce::exactlyEqual (onClip, 0.0) && onLive > 1e-3, fmt ("the wheel moved while a clip note plays: %.3g apart (bit for bit); a live key: %.3f apart (the control)", onClip, onLive));
}

SL_TEST ("state", instKeepsTheWheels)
{
    section ("INST keeps the mod wheels: each of the 12 targets and off, and the CCs, through a save and a load");

    int same = 0, bytes = 0;
    for (int lane = -1; lane < core::kNumLanes; ++lane)
    {
        StrandLockProcessor a, b;
        a.waitForSounds();
        b.waitForSounds();
        a.setWheelTarget (0, lane);
        a.setWheelTarget (1, core::kNumLanes - 2 - lane);   // 11 .. -1: the other way round
        auto s = a.getInstState();
        s.mod1Cc = (std::uint8_t) (20 + lane + 1);
        s.mod2Cc = (std::uint8_t) (127 - lane - 1);
        a.setInstState (s);
        juce::MemoryBlock saved, again;
        a.getStateInformation (saved);
        b.setStateInformation (saved.getData(), (int) saved.getSize());
        b.getStateInformation (again);
        const auto got = b.getInstState();
        const auto inst = b.readInst();
        same += got.mod1Target == (lane < 0 ? "off" : core::kLanes[lane].code) && got.mod1Cc == s.mod1Cc && got.mod2Cc == s.mod2Cc
                        && got.mod2Target == s.mod2Target && inst.mod1.target == lane && inst.mod2.target == core::kNumLanes - 2 - lane
                        && inst.mod1.cc == s.mod1Cc && inst.mod2.cc == s.mod2Cc ? 1 : 0;
        bytes += saved == again ? 1 : 0;
    }
    check (same == 13 && bytes == 13, fmt ("%d of 13 pairs of targets and CCs come back, in the document and for the audio thread; %d saves are the same bytes again", same, bytes));
}
