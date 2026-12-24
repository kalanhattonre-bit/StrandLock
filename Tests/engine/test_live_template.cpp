// The live template in the engine (PLUGIN-PLAN 4 M8, 7.10 decision 4, A4): a live key plays the lanes of the note the
// snapshot names, each curve timed from key-down in that note's own beats at the tempo of each moment, its last value held
// after the note's end; the wheels and the bend on top; a new legato key starts the curves again; the note's Travel kind
// comes with its Travel lane; a live key sounds as the clip's own note does; and an audition never takes it. Group "engine".

#include "engine/EngineRender.h"
#include "engine/VoiceRig.h"
#include "support/Check.h"
#include "support/TestRegistry.h"
#include "support/TestSignals.h"

#include "core/Inst.h"
#include "core/Lanes.h"
#include "core/Rates.h"
#include "engine/DisplayFrame.h"
#include "engine/Engine.h"
#include "model/Clip.h"
#include "model/Generators.h"
#include "model/Node.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using core::LaneId;

    constexpr double kLaneTol = 0.002;   // the lane tolerance (model::kSliceTol)

    /** 2.5 beats at beat 5: a Pitch curve, a Volume swell, a Tone pattern, and steps on Grain (a Sample lane). */
    model::Note shapeNote (model::TravelKind travel = model::TravelKind::speed)
    {
        using model::mkNode;
        using model::NodeShape;
        auto n = model::mkNote (67, 5, 2.5, "shape");
        n.lane (LaneId::pitch) = { mkNode (0, 0.5), mkNode (0.3, 0.62), mkNode (0.7, 0.44), mkNode (1, 0.58) };
        n.lane (LaneId::amp) = { mkNode (0, 0.2, NodeShape::linear), mkNode (0.5, 0.9, NodeShape::bend, 0.4), mkNode (1, 0.35) };
        n.lane (LaneId::grain) = { mkNode (0, 0.3, NodeShape::step), mkNode (0.4, 0.8, NodeShape::step), mkNode (0.8, 0.55), mkNode (1, 0.65) };
        n.sample.travel = travel;
        if (travel == model::TravelKind::path)
            n.lane (LaneId::travel) = { mkNode (0, 0.1, NodeShape::linear), mkNode (1, 0.9, NodeShape::linear) };
        model::GenPatch g;
        g.shape = model::GenShape::triangle;
        g.rate = core::RateId::r1_8;   // its corners fall on the table's values
        g.d0 = 0.2;
        n.genOf (LaneId::tone) = model::makeGen (model::GenKind::pattern, g);
        return n;
    }

    std::unique_ptr<core::Snapshot> snapshotOf (const model::Note& n)
    {
        model::Clip c = model::newClip (4);
        c.notes.push_back (std::make_shared<const model::Note> (model::mkNote (60, 1, 1, "first")));
        c.notes.push_back (std::make_shared<const model::Note> (n));
        return render::compile (std::move (c));
    }

    const core::NoteSnap* noteOf (const core::Snapshot& s, const std::string& id)
    {
        for (const auto& n : s.notes)
            if (s.ids[static_cast<std::size_t> (n.idIndex)] == id)
                return &n;
        return nullptr;
    }

    constexpr LaneId kFollowed[] = { LaneId::pitch, LaneId::amp, LaneId::grain, LaneId::tone };

    /** What the note's lane plays `beats` after its start (its drawing, plus its pattern), computed from the model. */
    double drawn (const model::Note& n, LaneId lane, double beats)
    {
        const double t = std::clamp (beats / n.l, 0.0, 1.0);
        double v = model::evalNodes (model::noteLane (n, lane), t);
        if (const auto& g = n.genOf (lane))
            v += model::genOffset (*g, n, lane, t);
        return std::clamp (v, 0.0, 1.0);
    }

    /** At an edge of the Grain steps (either side of it is right within a table step, 1/256 beat). */
    bool nearEdge (double beats)
    {
        return std::abs (beats - 0.4 * 2.5) < 0.005 || std::abs (beats - 0.8 * 2.5) < 0.005;
    }
}

SL_TEST ("engine", liveTemplateLanes)
{
    section ("the live template: a live key's lanes are the note's, timed in beats from key-down through a tempo change, then its last values");

    const auto shape = shapeNote();
    rig::VoiceRig r;
    auto inst = core::defaultInst();
    inst.engine = core::Engine::cloud;
    inst.bendRange = 7;
    r.setInst (inst);
    r.setSample (rig::sampleOf (signals::tone (signals::midiHz (60), 1.0, 48000), 48000));
    r.setSnapshot (snapshotOf (shape));
    const auto* T = noteOf (*r.snap, "shape");
    check (T != nullptr, "the snapshot holds the note");
    if (T == nullptr)
        return;
    r.ctx.liveTemplate = T;
    r.clock.bpm = 90;

    // 1.2 s at 90 bpm (1.8 beats), then 180 bpm: the note's 2.5 beats end 0.233 s later. Key-down at an odd sample.
    const std::int64_t k0 = 1237, turn = k0 + 57600;
    auto& v = r.live (60, 0.8, k0);
    double worst = 0, worstHeld = 0, wrongTempo = 0, wrongStart = 0, moved = 0;
    int ticks = 0, held = 0;
    for (std::int64_t k = k0; k < k0 + 96000; k += 32)
    {
        if (k >= turn)
            r.clock.bpm = 180;
        if (k > k0)
            v.tick (k, false);
        const double beats = static_cast<double> (std::min (k, turn) - k0) / 48000 * 1.5 + static_cast<double> (std::max<std::int64_t> (0, k - turn)) / 48000 * 3;
        for (const LaneId lane : kFollowed)
        {
            const double got = v.lanes[core::laneIndex (lane)];
            if (beats > shape.l)
            {
                worstHeld = std::max (worstHeld, std::abs (got - drawn (shape, lane, shape.l)));
                ++held;
                continue;
            }
            if (nearEdge (beats))
                continue;
            worst = std::max (worst, std::abs (got - drawn (shape, lane, beats)));
            ++ticks;
            wrongTempo = std::max (wrongTempo, std::abs (got - drawn (shape, lane, static_cast<double> (k - k0) / 48000 * 1.5)));
            wrongStart = std::max (wrongStart, std::abs (got - drawn (shape, lane, beats + 0.1)));
        }
        moved = std::max (moved, std::abs (v.lanes[core::laneIndex (LaneId::formant)] - core::laneDef (LaneId::formant)));
    }
    check (ticks > 8000 && worst <= kLaneTol,
           fmt ("Pitch, Volume, Grain (a Sample lane) and Tone (a pattern) follow within %.2e over %d values (target %.3f)", worst, ticks, kLaneTol));
    check (held > 3000 && worstHeld <= 1e-6, fmt ("after the note's 2.5 beats they hold its last values within %.2e, over %d values", worstHeld, held));
    check (moved < 1e-12, "a lane the note does not draw stays at its default");
    check (wrongTempo > 10 * kLaneTol && wrongStart > 10 * kLaneTol,
           fmt ("control: timed at the first tempo only it would be %.3f off, timed 0.1 beat late %.3f off", wrongTempo, wrongStart));

    // the wheel and the bend on top
    r.inst.mod1.target = static_cast<std::int8_t> (LaneId::amp);
    r.clock.bpm = 120;
    auto& w = r.live (60, 0.8, 0);
    const double alone = w.semis;
    r.ctx.wheel[0] = 0.77;
    r.ctx.wheelTouched[0] = true;
    r.ctx.bend = 1;
    w.tick (32, false);
    const double pitchAt = drawn (shape, LaneId::pitch, 32.0 / 24000);
    check (std::abs (w.lanes[core::laneIndex (LaneId::amp)] - 0.77) < 1e-12 && std::abs (w.lanes[core::laneIndex (LaneId::pitch)] - pitchAt) <= kLaneTol
               && std::abs (w.semis - alone - 7) < 0.05,
           fmt ("Mod 1 on Volume plays its own 0.77 and leaves the Pitch curve; the bend adds %.3f semitones (7)", w.semis - alone));
    r.ctx.wheelTouched[0] = false;
    w.tick (64, false);
    check (std::abs (w.lanes[core::laneIndex (LaneId::amp)] - drawn (shape, LaneId::amp, 64.0 / 24000)) <= kLaneTol, "let go, the template's Volume is back");

    // legato: a new key starts the curves again; falling back to a held key does not
    for (std::int64_t k = 96; k <= 24000; k += 32)
        w.tick (k, false);
    const double before = w.lanes[core::laneIndex (LaneId::amp)];
    w.setLivePitch (64, 0.9);
    w.tick (24032, false);
    const double again = w.lanes[core::laneIndex (LaneId::amp)];
    for (std::int64_t k = 24064; k <= 36000; k += 32)
        w.tick (k, false);
    const double later = w.lanes[core::laneIndex (LaneId::amp)];
    w.setLivePitch (60);
    w.tick (36032, false);
    const double back = w.lanes[core::laneIndex (LaneId::amp)];
    check (before > 0.7 && std::abs (again - 0.2) <= kLaneTol && std::abs (back - later) < 0.01 && later > 0.4,
           fmt ("a new legato key starts Volume again (%.3f, then %.3f); going back to the held key carries on (%.3f, %.3f)", before, again, later, back));

    // no template: the defaults, as before
    r.ctx.liveTemplate = nullptr;
    r.ctx.bend = 0;
    auto& plain = r.live (60, 0.8, 0);
    int atDefault = 0;
    for (int li = 0; li < core::kNumLanes; ++li)
        atDefault += std::abs (plain.lanes[li] - core::kLanes[li].def) < 1e-12 ? 1 : 0;
    check (atDefault == core::kNumLanes, fmt ("with no template %d of 12 lanes are at their defaults", atDefault));
}

SL_TEST ("engine", liveTemplateSoundsLikeTheNote)
{
    section ("the live template: a live key at the note's pitch and velocity sounds as the clip's note does, on every engine, with Travel by speed and along a Path");

    struct Mode { const char* name; core::Engine engine; bool lock; };
    const Mode modes[] = { { "Tape", core::Engine::tape, false }, { "Voice", core::Engine::voice, false }, { "Cloud", core::Engine::cloud, false }, { "Lock", core::Engine::cloud, true } };
    int same = 0, differs = 0, cases = 0;
    double worst = 0;
    for (const auto& mode : modes)
        for (const auto travel : { model::TravelKind::speed, model::TravelKind::path })
        {
            ++cases;
            auto shape = shapeNote (travel);
            shape.s = 0;   // the clip's note starts at sample 0, as the key does
            auto inst = core::defaultInst();
            inst.engine = mode.engine;
            inst.lock = mode.lock;
            inst.drift = 0;   // Drift is seeded by the note's own id
            const std::int64_t n = 57600;   // 2.4 of the 2.5 beats at 120 bpm
            std::vector<float> clipL (static_cast<std::size_t> (n)), clipR = clipL, liveL = clipL, liveR = clipL, bareL = clipL, bareR = clipL;
            for (int pass = 0; pass < 3; ++pass)
            {
                rig::VoiceRig r;
                r.setInst (inst);
                r.setSample (rig::sampleOf (signals::tone (signals::midiHz (60), 1.0, 48000), 48000));
                r.setSnapshot (snapshotOf (shape));
                const auto* T = noteOf (*r.snap, "shape");
                r.play (120, 0, true);
                if (pass == 0)
                {
                    auto& v = r.clip (static_cast<std::int32_t> (T - r.snap->notes.data()));
                    r.render (v, clipL, clipR, 0, n, 256);
                    continue;
                }
                r.ctx.liveTemplate = pass == 1 ? T : nullptr;
                auto& v = r.live (67, shape.vel);
                r.render (v, pass == 1 ? liveL : bareL, pass == 1 ? liveR : bareR, 0, n, 256);
            }
            double off = 0, bare = 0, loud = 0;
            for (std::size_t i = 0; i < clipL.size(); ++i)
            {
                off = std::max ({ off, std::abs (static_cast<double> (liveL[i]) - clipL[i]), std::abs (static_cast<double> (liveR[i]) - clipR[i]) });
                bare = std::max (bare, std::abs (static_cast<double> (bareL[i]) - clipL[i]));
                loud = std::max (loud, std::abs (static_cast<double> (clipL[i])));
            }
            worst = std::max (worst, off);
            same += off <= 1e-5 && loud > 0.05 ? 1 : 0;
            differs += bare > 0.05 ? 1 : 0;
            if (off > 1e-5)
                note (fmt ("%s, %s: %.2e off (peak %.3f)", mode.name, travel == model::TravelKind::path ? "Path" : "Speed", off, loud));
        }
    check (same == cases && cases == 8, fmt ("%d of 8 cases: the key's sound is within %.2e of the note's", same, worst));
    check (differs == cases, fmt ("control: without the template %d of 8 sound different", differs));
}

SL_TEST ("engine", liveTemplateLeavesAuditionsAlone)
{
    section ("the live template: holding the mouse on the waveform or on a note plays the sound from there, with none of the template's lanes");

    // A Path template (Travel 0.1 to 0.9) with Pitch and Volume curves; an audition from 0.8 of the Region, on every engine.
    const auto shape = shapeNote (model::TravelKind::path);
    const auto snap = snapshotOf (shape);
    snap->liveTemplate = static_cast<std::int32_t> (noteOf (*snap, "shape") - snap->notes.data());
    const auto plain = snapshotOf (shape);
    const auto sample = rig::sampleOf (signals::rampSource (8, 48000));
    struct Heard
    {
        std::vector<float> L, R;
        double pos = std::nan ("");
    };
    const auto hold = [&sample] (const core::Snapshot& s, core::Engine which, bool lock, bool audition, bool legato)
    {
        auto inst = core::defaultInst();
        inst.engine = which;
        inst.lock = lock;
        inst.liveLegato = legato;
        auto e = std::make_unique<engine::Engine>();
        e->prepare (48000);
        e->setInst (inst);
        e->snapRamps();
        e->setSample (sample.get(), 1);
        e->setSnapshot (&s, 1);
        engine::NoteOnOpts opts;
        opts.startPos = 0.8;
        opts.audition = audition;
        Heard h;
        h.L.resize (9600);
        h.R.resize (9600);
        auto frame = std::make_unique<engine::DisplayFrame>();
        e->noteOn (60, 0.8, opts);
        e->process (h.L.data(), h.R.data(), 64);
        e->fillDisplay (*frame);
        if (frame->numVoices == 1 && frame->voices[0].numHeads > 0)
            h.pos = static_cast<double> (frame->voices[0].heads[0].pos);
        if (legato)
        {   // the next note of a drag, while the first is still held
            opts.startPos = std::numeric_limits<double>::quiet_NaN();
            e->noteOn (64, 0.8, opts);
        }
        e->process (h.L.data() + 64, h.R.data() + 64, 9536);
        return h;
    };
    struct Mode { const char* name; core::Engine engine; bool lock; };
    int same = 0, placed = 0, keysDiffer = 0, runs = 0;
    for (const Mode& m : { Mode { "Tape", core::Engine::tape, false }, Mode { "Voice", core::Engine::voice, false }, Mode { "Cloud", core::Engine::cloud, false },
                           Mode { "Lock", core::Engine::cloud, true } })
        for (const bool legato : { false, true })
        {
            ++runs;
            const auto with = hold (*snap, m.engine, m.lock, true, legato), without = hold (*plain, m.engine, m.lock, true, legato);
            const auto key = hold (*snap, m.engine, m.lock, false, legato);
            same += with.L == without.L && with.R == without.R && rig::rms (with.R, 4800, 9600) > 0.01 ? 1 : 0;
            placed += std::abs (with.pos - 0.8) < 0.002 ? 1 : 0;
            keysDiffer += key.L != with.L ? 1 : 0;
        }
    check (same == runs && runs == 8, fmt ("%d of 8 auditions are bit for bit the audition with no template", same));
    check (placed == runs, fmt ("%d of 8 start at 0.8 of the Region, where the mouse is", placed));
    check (keysDiffer == runs, fmt ("control: %d of 8 keys played there do take the template", keysDiffer));
}

SL_TEST ("engine", liveTemplateFollowsTheSnapshot)
{
    section ("the live template: a held key follows an edit of the note at once, goes to the defaults when the snapshot names none, and forgetVersions lets go of it");

    auto sample = render::monoSample (signals::dc (2.0, 48000, 0.5), 48000);
    auto level = [&sample] (double first, double second, bool secondNamed, bool forget)
    {
        auto inst = core::defaultInst();
        inst.engine = core::Engine::tape;
        auto make = [] (double volume, bool named)
        {
            auto n = model::mkNote (60, 0, 1, "shape");
            n.lane (LaneId::amp) = model::flat (volume);
            auto s = snapshotOf (n);
            for (std::size_t i = 0; i < s->ids.size(); ++i)
                if (named && s->ids[i] == "shape")
                    s->liveTemplate = static_cast<std::int32_t> (i);
            return s;
        };
        const auto a = make (first, true), b = make (second, secondNamed);
        auto made = std::make_unique<engine::Engine>();
        auto& e = *made;
        e.prepare (48000);
        e.setInst (inst);
        e.setSample (sample.get(), 1);
        e.setSnapshot (a.get(), 1);
        std::vector<float> L (4800), R (4800);
        if (forget)
        {
            e.forgetVersions();
            e.setSample (sample.get(), 1);
        }
        e.noteOn (60, 1.0);
        e.process (L.data(), R.data(), 4800);
        const double was = L[4799];
        e.setSnapshot (b.get(), 2);
        e.process (L.data(), R.data(), 4800);
        return std::pair<double, double> { was, static_cast<double> (L[4799]) };
    };
    const auto [half, full] = level (0.4, 0.8, true, false);
    const auto [half2, none] = level (0.4, 0.4, false, false);
    const auto [forgot, after] = level (0.4, 0.4, true, true);
    check (half > 0.01 && std::abs (full / half - 4.0) < 1e-3, fmt ("Volume 0.4 to 0.8 while the key is held: the level goes up %.4f times (4)", full / half));
    check (std::abs (none / half2 - 4.0) < 1e-3, fmt ("no template any more: the key is at the default Volume, 0.8 (%.4f times)", none / half2));
    check (std::abs (forgot / half - 4.0) < 1e-3 && std::abs (after / half - 1.0) < 1e-3, "forgetVersions: no template until the next snapshot");
}
