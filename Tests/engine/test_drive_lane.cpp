// The Drive lane (M8.6 part S4; docs/shaping/drive-spec.md section 1; PLUGIN-PLAN 7.12 decision 11): v x 24 dB on top of the
// Drive knob, note by note. The stage and its knobs are in test_drive.cpp and test_drive_voice.cpp; here:
//
// - what the compiler arms: a note with a Drive line above 0 anywhere (drawn or a pattern), and every note of its slide chain;
// - a flat Drive lane at 0 is no lane at all, bit for bit; a line drawn on one note leaves every other note as it was;
// - the lane and the knob add up; a chain is driven from its first note on; a live key follows the template and the wheel;
// - the peak guard behind a hard-left note with Resonance 1 and a drawn Drive line.

#include "engine/EngineRender.h"
#include "engine/GrainRig.h"
#include "engine/VoiceRig.h"
#include "support/Check.h"
#include "support/TestRegistry.h"
#include "support/TestSignals.h"

#include "core/Inst.h"
#include "core/Lanes.h"
#include "core/Snapshot.h"
#include "engine/Engine.h"
#include "engine/EngineConfig.h"
#include "model/Clip.h"
#include "model/Generators.h"
#include "model/Node.h"
#include "model/SnapshotCompiler.h"
#include "sounds/StarterSounds.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using core::DriveCharacter;
    using core::LaneId;

    constexpr double kSr = 48000.0;

    core::Inst instOf (double db = 0, DriveCharacter character = DriveCharacter::soft)
    {
        core::Inst I = grains::instWith (core::Engine::tape);
        I.outGain = -12;   // the limiter rests
        I.shape.driveAmount = db;
        I.shape.driveChar = character;
        return I;
    }

    model::Note noteOf (const char* id, double s, double l, const model::NodeList& drive = {})
    {
        model::Note n = model::mkNote (60, s, l, id);
        if (! drive.empty())
            n.lane (LaneId::drive) = drive;
        return n;
    }

    model::NodeList line (double from, double to)
    {
        model::NodeList out = model::flat (from);
        out.back().v = to;
        return out;
    }

    std::unique_ptr<core::Snapshot> snapOf (const std::vector<model::Note>& notes)
    {
        model::Clip clip = model::newClip (2);
        for (const auto& n : notes)
            clip.notes.push_back (std::make_shared<const model::Note> (n));
        return model::compileSnapshot (clip, 256);
    }

    struct Take
    {
        std::vector<float> L, R;
        std::int64_t broken = 0;
    };

    Take clipOf (const core::Inst& inst, const engine::SampleData& sound, const core::Snapshot& snap, std::int64_t n)
    {
        auto e = std::make_unique<engine::Engine>();
        e->prepare (kSr);
        e->setRampMs (0);   // the knob is where it is from the first sample on, as a line is
        e->setInst (inst);
        e->setSample (&sound, 1);
        e->setSnapshot (&snap, 1);
        engine::Transport t;
        t.playing = true;
        t.bpm = 120;
        t.beat = 0;
        t.loop = false;
        e->setTransport (t);
        Take out;
        render::Script().run (*e, n, render::fixedBlocks (128), out.L, out.R);
        out.broken = e->stats().nonFinite + e->stats().filterResets;
        return out;
    }

    bool sameRange (const Take& a, const Take& b, std::int64_t from, std::int64_t to)
    {
        for (std::int64_t i = from; i < to; ++i)
        {
            const auto k = static_cast<std::size_t> (i);
            if (std::abs (a.L[k] - b.L[k]) > 0.0f || std::abs (a.R[k] - b.R[k]) > 0.0f)
                return false;
        }
        return true;
    }

    double furthest (const Take& a, const Take& b, std::int64_t from, std::int64_t to)
    {
        double m = 0;
        for (std::int64_t i = from; i < to; ++i)
            m = std::max (m, std::abs (static_cast<double> (a.L[static_cast<std::size_t> (i)]) - b.L[static_cast<std::size_t> (i)]));
        return m;
    }

    std::unique_ptr<engine::SampleData> toneSound() { return grains::mono (signals::tone (signals::midiHz (60), 4.0, kSr), kSr); }
}

SL_TEST ("engine", driveLaneArms)
{
    section ("What a compiled Drive lane arms: its own note, and every note of its slide chain");

    model::Note gen = noteOf ("gen", 0, 1);
    model::GenPatch square;
    square.shape = model::GenShape::square;
    square.d0 = 0.4;
    square.d1 = 0.4;
    gen.genOf (LaneId::drive) = model::makeGen (model::GenKind::pattern, square);
    model::Note first = noteOf ("c1", 3, 1), second = noteOf ("c2", 4, 1), third = noteOf ("c3", 5, 1, line (0, 0.5));
    first.glideTo = "c2";
    second.glideTo = "c3";
    second.p = 62;
    third.p = 64;
    const auto snap = snapOf ({ gen, noteOf ("flat", 1, 1), noteOf ("drawn", 2, 0.5, line (0, 1)), first, second, third, noteOf ("zero", 7, 1, model::flat (0)) });
    std::string own, chains;
    for (const auto& n : snap->notes)
    {
        own += n.driveArmed ? "1" : "0";
        chains += n.chains[0].driveArmed ? "1" : "0";
    }
    check (snap->notes.size() == 7 && own == "1010010" && chains == "1011110",
           fmt ("a pattern, none, a line, a chain of three with the line on its last, a flat 0: the notes %s, their chains %s", own.c_str(), chains.c_str()));
}

SL_TEST ("engine", driveLaneSound)
{
    section ("The Drive lane in the engine: at 0 it is not there, on one note it drives that note only, and it adds to the knob");

    auto sound = toneSound();
    const auto snapWith = [] (const model::NodeList& middle) { return snapOf ({ noteOf ("a", 0, 0.75), noteOf ("b", 1, 0.75, middle), noteOf ("c", 2, 0.75) }); };
    const auto plainSnap = snapWith ({}), flatSnap = snapWith (model::flat (0)), drawnSnap = snapWith (line (1, 0));
    int same = 0, own = 0;
    double heard = 1;
    for (int c = 0; c < 5; ++c)
    {
        const core::Inst I = instOf (0, static_cast<DriveCharacter> (c));
        const Take plain = clipOf (I, *sound, *plainSnap, 72000), flat = clipOf (I, *sound, *flatSnap, 72000), drawn = clipOf (I, *sound, *drawnSnap, 72000);
        same += sameRange (plain, flat, 0, 72000) ? 1 : 0;
        own += sameRange (plain, drawn, 0, 24000) && sameRange (plain, drawn, 48000, 72000) && drawn.broken == 0 ? 1 : 0;
        heard = std::min (heard, furthest (plain, drawn, 24000, 48000));
    }
    check (same == 5, fmt ("%d of 5 Characters: a flat Drive lane at 0 is the sound without one, bit for bit", same));
    check (own == 5 && heard > 1e-3, fmt ("%d of 5: a line on the middle note leaves the notes around it bit for bit; that note is at least %.3f away", own, heard));

    // 12 dB from the lane = 12 dB from the knob, and 6 + 6 of each
    const auto halfSnap = snapOf ({ noteOf ("a", 0, 2, model::flat (0.5)) }), quarterSnap = snapOf ({ noteOf ("a", 0, 2, model::flat (0.25)) });
    const auto bare = snapOf ({ noteOf ("a", 0, 2) });
    const Take knob = clipOf (instOf (12), *sound, *bare, 48000), lane = clipOf (instOf (0), *sound, *halfSnap, 48000),
               both = clipOf (instOf (6), *sound, *quarterSnap, 48000), none = clipOf (instOf (0), *sound, *bare, 48000);
    check (sameRange (knob, lane, 0, 48000) && sameRange (knob, both, 0, 48000) && furthest (knob, none, 0, 48000) > 1e-3,
           "a line at 0.5 is the knob at 12 dB, and 0.25 with the knob at 6 dB as well, bit for bit");

    // the voice: a chain is driven from its first note; the total follows the line
    model::Note first = noteOf ("a", 0, 1), second = noteOf ("b", 1, 1, line (0, 1));
    first.glideTo = "b";
    rig::VoiceRig r;
    r.setInst (instOf (0));
    r.setSample (toneSound());
    r.setSnapshot (snapOf ({ first, second }));
    r.play (120, 0, false);
    auto& v = r.clip (0);
    const bool onAtOnce = v.drive.on() && std::abs (v.driveTotalDb()) <= 0;
    std::vector<float> L (48000), R (48000);
    double top = 0;
    r.render (v, L, R, 0, 47000, 128, {}, [&] (std::int64_t k)
    {
        if (k >= 24000 && k < 47000)
        {
            v.ffChain (k);
            top = std::max (top, v.driveTotalDb());
        }
    });
    r.setSnapshot (snapOf ({ noteOf ("a", 0, 1) }));
    const bool offAlone = ! r.clip (0).drive.on();
    check (onAtOnce && offAlone && top > 20 && top <= 24,
           fmt ("a chain whose second note has the line runs the stage from its first tick, at 0 dB; the line then takes it to %.1f dB", top));
}

SL_TEST ("engine", driveLaneLive)
{
    section ("The Drive lane under live keys: the live template's line, and a mod wheel on Drive");

    auto sound = toneSound();
    const auto drive = static_cast<std::int8_t> (core::laneIndex (LaneId::drive));
    const auto keyOf = [&sound] (const core::Inst& I, const core::Snapshot* snap, double wheel)
    {
        auto e = std::make_unique<engine::Engine>();
        e->prepare (kSr);
        e->setRampMs (0);
        e->setInst (I);
        e->setSample (sound.get(), 1);
        if (snap != nullptr)
            e->setSnapshot (snap, 1);
        render::Script script;
        if (wheel >= 0)
            script.at (0, [wheel] (engine::Engine& on) { on.setController (engine::Ctrl::mod1, wheel); });
        script.at (0, [] (engine::Engine& on) { on.noteOn (60, 1.0); });
        Take out;
        script.run (*e, 24000, render::fixedBlocks (128), out.L, out.R);
        out.broken = e->stats().nonFinite + e->stats().filterResets;
        return out;
    };
    core::Inst I = instOf (0);
    I.mod1.target = drive;
    I.mod2.target = core::kModOff;
    const Take untouched = keyOf (I, nullptr, -1), down = keyOf (I, nullptr, 0), half = keyOf (I, nullptr, 0.5), knob = keyOf (instOf (12), nullptr, -1);
    check (sameRange (untouched, down, 0, 24000) && sameRange (half, knob, 0, 24000) && furthest (half, untouched, 0, 24000) > 1e-3 && half.broken == 0,
           "a wheel on Drive: at the bottom it adds nothing, bit for bit; in the middle it is the knob at 12 dB");

    auto snap = snapOf ({ noteOf ("t", 0, 4, model::flat (0.5)) });
    const Take without = keyOf (instOf (0), snap.get(), -1);
    snap->liveTemplate = 0;
    const Take with = keyOf (instOf (0), snap.get(), -1);
    // a table holds floats, a key's own defaults are doubles: not the same bits
    const double plain = furthest (without, untouched, 0, 24000), driven = furthest (with, knob, 0, 24000), apart = furthest (with, without, 0, 24000);
    check (plain < 1e-6 && driven < 1e-5 && apart > 1e-3,
           fmt ("a key follows the live template's Drive line (%.1e from the knob at 12 dB), and plays plain without it (%.1e); they are %.3f apart", driven, plain, apart));
}

SL_TEST ("drive", driveLanePeakGuard)
{
    section ("The peak guard: a note hard left with Resonance 1, Tone moving and a drawn Drive line, on every starter sound");

    double highest = 0, before = 0;
    int cases = 0, dark = 0;
    std::int64_t broken = 0;
    for (int i = 0; i < sounds::kNumStarters; ++i)
    {
        const auto s = sounds::makeStarterSound (static_cast<sounds::StarterId> (i), 1);
        const auto sound = engine::makeSampleData (s.left, s.right, s.sampleRate, "starter");
        for (int c = 0; c < 5; ++c)
            for (int type = 0; type < 3; ++type)
            {
                model::Note n = noteOf ("a", 0, 4, line (0, 1));
                n.vel = 1;
                n.lane (LaneId::pan) = model::flat (0);
                n.lane (LaneId::tone) = line (0.2, 0.9);
                const auto snap = snapOf ({ n });
                core::Inst I = instOf (type == 0 ? 0.0 : 24.0, static_cast<DriveCharacter> (c));
                I.outGain = type == 1 ? 6 : 0;
                I.shape.driveAutoGain = type != 2;
                I.shape.toneRes = 1;
                I.shape.toneType = static_cast<core::ToneType> (type);
                const Take t = clipOf (I, *sound, *snap, 96000);
                double l = 0, r = 0;
                for (std::size_t k = 0; k < t.L.size(); ++k)
                {
                    l = std::max (l, std::abs (static_cast<double> (t.L[k])));
                    r = std::max (r, std::abs (static_cast<double> (t.R[k])));
                }
                highest = std::max (highest, l);
                before = std::max (before, r);
                dark += l < 0.01 ? 1 : 0;
                broken += t.broken;
                ++cases;
            }
    }
    check (cases == sounds::kNumStarters * 15 && broken == 0 && dark == 0 && before <= 0 && highest <= engine::kOutputClamp && highest > 0.85,
           fmt ("%d cases: the output reaches %.3f (never over %.2f), the right side is silent, nothing is reset", cases, highest, engine::kOutputClamp));
}
