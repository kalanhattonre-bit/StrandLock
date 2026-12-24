// The Pan lane (M8.6 part S4; docs/shaping/shape-spec.md section 5; PLUGIN-PLAN 7.12 decisions 15 and 23), against its reference
// tools/shaping/shape-ref.js as Tests/fixtures/shaping/pan.json recorded it, and in the voice, where it is the last stage:
//
// - the gains, what a mod wheel gives, and four scripts of ticks (some cut short) give the reference's numbers;
// - at a side the far channel is exactly silent, in every engine; at the centre nothing changes, bit for bit; a stereo sound
//   keeps its picture at a fixed place;
// - a jump from side to side takes 5 ms, in one note and across a slide;
// - a mod wheel at 64 is exactly the centre (E16), and a live key follows the live template's Pan line.

#include "engine/EngineRender.h"
#include "engine/GrainRig.h"
#include "engine/VoiceRig.h"
#include "support/Check.h"
#include "support/FixtureJson.h"
#include "support/TestRegistry.h"
#include "support/TestSignals.h"

#include "core/Inst.h"
#include "core/Lanes.h"
#include "core/Snapshot.h"
#include "engine/Engine.h"
#include "engine/EngineConfig.h"
#include "engine/EngineMath.h"
#include "engine/Pan.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using core::LaneId;
    using engine::kCtrl;

    constexpr double kSr = 48000.0;

    core::Inst instOf (core::Engine kind = core::Engine::tape)
    {
        core::Inst I = grains::instWith (kind);
        I.outGain = -12;   // the limiter rests
        return I;
    }

    rig::RawNote noteWith (const char* id, double s, double l, std::function<double (double)> pan, core::Engine kind = core::Engine::tape)
    {
        rig::RawNote n = grains::rawNote (id, 60, s, l, kind);
        auto& lane = n.lanes[static_cast<std::size_t> (core::laneIndex (LaneId::pan))];
        lane.set = pan != nullptr;
        lane.fn = std::move (pan);
        return n;
    }

    std::function<double (double)> at (double v) { return [v] (double) { return v; }; }

    struct Take
    {
        std::vector<float> L, R;
    };

    /** The clip from its start at 120 bpm. */
    Take clipOf (const core::Inst& inst, const engine::SampleData& sound, const core::Snapshot& snap, std::int64_t n)
    {
        auto e = std::make_unique<engine::Engine>();
        e->prepare (kSr);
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
        return out;
    }

    /** One live key held; before (e) sets the wheels. */
    Take keyOf (const core::Inst& inst, const engine::SampleData& sound, const core::Snapshot* snap, std::int64_t n, const render::Script::Action& before)
    {
        auto e = std::make_unique<engine::Engine>();
        e->prepare (kSr);
        e->setInst (inst);
        e->setSample (&sound, 1);
        if (snap != nullptr)
            e->setSnapshot (snap, 1);
        render::Script script;
        if (before)
            script.at (0, before);
        script.at (0, [] (engine::Engine& on) { on.noteOn (60, 1.0); });
        Take out;
        script.run (*e, n, render::fixedBlocks (128), out.L, out.R);
        return out;
    }

    double peakOf (const std::vector<float>& x)
    {
        double m = 0;
        for (const float v : x)
            m = std::max (m, std::abs (static_cast<double> (v)));
        return m;
    }

    bool sameTake (const Take& a, const Take& b) { return rig::hashOf (a.L, a.R) == rig::hashOf (b.L, b.R) && a.L.size() == b.L.size(); }

    std::unique_ptr<engine::SampleData> toneSound() { return grains::mono (signals::tone (signals::midiHz (60), 4.0, kSr), kSr); }
}

SL_TEST ("engine", panAgainstReference)
{
    section ("Pan against tools/shaping/shape-ref.js: the gains, the wheel, and scripts of ticks");

    core::JsonValue doc;
    if (! fixture::load ("shaping/pan.json", doc))
        return;
    const auto values = fixture::casesOfKind (doc, "values");
    const auto scripts = fixture::casesOfKind (doc, "script");
    check (values.size() == 1 && scripts.size() == 4, fmt ("%d value case and %d scripts", (int) values.size(), (int) scripts.size()));
    if (values.size() != 1)
        return;

    double off = 0;
    int exact = 0;
    const auto& gains = (*values[0])["gains"];
    for (std::size_t i = 0; i < gains.size(); ++i)
    {
        const auto g = engine::panGains (fixture::num (gains[i][0]));
        const double l = fixture::num (gains[i][1]), r = fixture::num (gains[i][2]);
        off = std::max ({ off, std::abs (g.l - l), std::abs (g.r - r) });
        exact += std::abs (g.l - l) <= 0 && std::abs (g.r - r) <= 0 ? 1 : 0;
    }
    const auto left = engine::panGains (0), right = engine::panGains (1), centre = engine::panGains (0.5);
    const auto isExactly = [] (const engine::PanGains& g, double l, double r) { return std::abs (g.l - l) <= 0 && std::abs (g.r - r) <= 0; };
    check (gains.size() == 19 && off < 1e-12, fmt ("%d places: at most %.1e away (%d to the last bit)", (int) gains.size(), off, exact));
    check (isExactly (left, engine::kSqrt2, 0) && isExactly (centre, 1, 1) && isExactly (right, 0, engine::kSqrt2)
               && isExactly (engine::panGains (static_cast<double> (0.5f) + 9e-7), 1, 1) && ! isExactly (engine::panGains (0.501), 1, 1),
           "the left end is exactly (sqrt 2, 0), the centre exactly (1, 1), the right end exactly (0, sqrt 2)");
    double power = 0;
    for (int i = 0; i <= 1000; ++i)
    {
        const auto g = engine::panGains (i / 1000.0);
        power = std::max (power, std::abs (g.l * g.l + g.r * g.r - 2));
    }
    check (power < 1e-12, fmt ("equal power at 1001 places (%.1e)", power));

    double wheelOff = 0;
    const auto& wheel = (*values[0])["wheel"];
    for (std::size_t cc = 0; cc < wheel.size(); ++cc)
        wheelOff = std::max (wheelOff, std::abs (core::wheelOnLane (LaneId::pan, static_cast<double> (cc) / 127) - fixture::num (wheel[cc])));
    const auto byFloat = engine::panGains (core::wheelOnLane (LaneId::pan, static_cast<double> (64.0f / 127.0f)));
    check (wheel.size() == 128 && wheelOff < 1e-15 && isExactly (byFloat, 1, 1) && std::abs (core::wheelOnLane (LaneId::tone, 0.3) - 0.3) <= 0,
           fmt ("a wheel's 128 values on Pan (%.1e away); 64 is exactly the centre; another lane takes the wheel as it is", wheelOff));

    for (const auto* c : scripts)
    {
        const auto& s = *c;
        engine::Pan pan;
        pan.init (fixture::num (s["sr"]));
        const int every = static_cast<int> (fixture::num (s["every"]));
        std::int64_t i = 0;
        std::size_t got = 0;
        double worst = 0;
        int onWrong = 0;
        for (std::size_t k = 0; k < s["ticks"].size(); ++k)
        {
            const int cut = static_cast<int> (fixture::num (s["ticks"][k][1])), n = cut > 0 ? cut : kCtrl;
            pan.tick (fixture::num (s["ticks"][k][0]));
            onWrong += pan.on() == (fixture::num (s["on"][k]) > 0.5) ? 0 : 1;
            for (int j = 0; j < n; ++j)
                if ((i + j) % every == 0 && got + 1 < s["out"].size())
                {
                    worst = std::max (worst, std::abs ((pan.on() ? pan.left (j + 1) : 1.0) - fixture::num (s["out"][got])));
                    worst = std::max (worst, std::abs ((pan.on() ? pan.right (j + 1) : 1.0) - fixture::num (s["out"][got + 1])));
                    got += 2;
                }
            pan.cut (cut);
            i += n;
        }
        check (worst < 1e-12 && onWrong == 0 && got == s["out"].size() && got > 200,
               fmt ("%s: at most %.1e away over %d gains", s["name"].asString().c_str(), worst, (int) got));
    }
}

SL_TEST ("engine", panInTheVoice)
{
    section ("The Pan lane in a note: the sides, the centre, a stereo sound, and every engine");

    auto sound = toneSound();
    struct Row { const char* name; core::Engine engine; bool lock; };
    const Row rows[] = { { "Tape", core::Engine::tape, false }, { "Voice", core::Engine::voice, false }, { "Cloud", core::Engine::cloud, false }, { "Lock", core::Engine::cloud, true } };
    int silent = 0, centred = 0, mirrored = 0;
    double louder = 0;
    for (const auto& row : rows)
    {
        core::Inst I = instOf (row.engine);
        I.lock = row.lock;
        I.heads = 3;
        I.spread = 0.5;
        const auto snapOf = [&row] (std::function<double (double)> pan)
        {
            auto n = noteWith ("a", 0, 2, std::move (pan), row.engine);
            n.lock = row.lock;
            return rig::rawSnapshot ({ n }, 1, false);
        };
        const Take plain = clipOf (I, *sound, *snapOf (nullptr), 48000), middle = clipOf (I, *sound, *snapOf (at (0.5)), 48000);
        const Take l = clipOf (I, *sound, *snapOf (at (0)), 48000), r = clipOf (I, *sound, *snapOf (at (1)), 48000);
        silent += peakOf (l.R) <= 0 && peakOf (r.L) <= 0 && peakOf (l.L) > 0.01 && peakOf (r.R) > 0.01 ? 1 : 0;
        centred += sameTake (plain, middle) && ! sameTake (plain, l) ? 1 : 0;
        // hard left is the left channel as it was, sqrt 2 louder
        double off = 0;
        for (std::size_t i = 0; i < plain.L.size(); ++i)
            off = std::max (off, std::abs (static_cast<double> (l.L[i]) - engine::kSqrt2 * plain.L[i]));
        louder = std::max (louder, off);
        mirrored += off < 1e-6 ? 1 : 0;
    }
    check (silent == 4, fmt ("%d of 4 engines: hard left the right side is exactly silent, hard right the left side", silent));
    check (centred == 4, fmt ("%d of 4: a Pan line at 0.5 is the sound without one, bit for bit", centred));
    check (mirrored == 4, fmt ("%d of 4: hard left is the left channel times sqrt 2 (%.1e away)", mirrored, louder));

    // a stereo sound at fixed places keeps its correlation
    signals::Signal two;
    two.sampleRate = kSr;
    const auto a = signals::tone (signals::midiHz (60), 4.0, kSr), b = signals::noise (4.0, kSr, 5.0, 0.3);
    std::vector<float> right (a.size());
    for (std::size_t i = 0; i < a.size(); ++i)
        right[i] = 0.6f * a[i] + b[i];
    two.channels = { a, right };
    auto stereo = rig::sampleOf (two);
    const auto corrAt = [&stereo] (std::function<double (double)> pan)
    {
        const Take t = clipOf (instOf(), *stereo, *rig::rawSnapshot ({ noteWith ("a", 0, 4, std::move (pan)) }, 1, false), 72000);
        return grains::corr (t.L.data() + 9600, t.R.data() + 9600, 57600);
    };
    const double middle = corrAt (nullptr);
    double moved = 0;
    for (const double v : { 0.1, 0.35, 0.8 })
        moved = std::max (moved, std::abs (corrAt (at (v)) - middle));
    const double swept = std::abs (corrAt ([] (double u) { return u; }) - middle);
    check (middle > 0.2 && middle < 0.95 && moved < 0.01 && swept > 1e-3,
           fmt ("a stereo sound (correlation %.3f) moves by %.1e at three fixed places (limit 0.01); under a full sweep by %.3f", middle, moved, swept));
}

SL_TEST ("engine", panJumps)
{
    section ("A Pan line that jumps from side to side takes 5 ms, inside a note and across a slide");

    const double step = engine::kSqrt2 / (0.005 * kSr);
    auto steady = rig::sampleOf (std::vector<float> (96000, 0.5f), kSr);
    const auto jump = [] (double u) { return u < 0.5 ? 0.0 : 1.0; };
    const auto one = rig::rawSnapshot ({ noteWith ("a", 0, 2, jump) }, 1, false);
    const auto two = rig::rawSnapshot ({ noteWith ("a", 0, 1, at (0)), noteWith ("b", 1, 1, at (1)) }, 1, true);
    const auto level = clipOf (instOf(), *steady, *rig::rawSnapshot ({ noteWith ("a", 0, 2, nullptr) }, 1, false), 40000);
    const double one0 = std::abs (static_cast<double> (level.L[20000]));
    const char* names[] = { "in a note", "across a slide" };
    const core::Snapshot* snaps[] = { one.get(), two.get() };
    for (int i = 0; i < 2; ++i)
    {
        const Take t = clipOf (instOf(), *steady, *snaps[i], 40000);
        const double most = std::max (rig::maxStep (t.L, 12000, 40000), rig::maxStep (t.R, 12000, 40000)) / one0;
        const bool arrives = std::abs (std::abs (static_cast<double> (t.L[20000])) / one0 - engine::kSqrt2) < 1e-3 && std::abs (static_cast<double> (t.L[38000])) <= 0
                          && std::abs (std::abs (static_cast<double> (t.R[38000])) / one0 - engine::kSqrt2) < 1e-3;
        check (one0 > 0.01 && arrives && most <= step * 1.001 && most > step * 0.9,
               fmt ("%s: the largest step is %.2e of the level (the 5 ms line %.2e)", names[i], most, step));
    }
}

SL_TEST ("engine", panFromTheWheel)
{
    section ("E16: a mod wheel on Pan is centred exactly at 64; a live key follows the live template's Pan line");

    auto sound = toneSound();
    for (int w = 0; w < 2; ++w)
    {
        core::Inst I = instOf();
        I.mod1.target = static_cast<std::int8_t> (w == 0 ? core::laneIndex (LaneId::pan) : -1);
        I.mod2.target = static_cast<std::int8_t> (w == 1 ? core::laneIndex (LaneId::pan) : -1);
        const auto wheel = w == 0 ? engine::Ctrl::mod1 : engine::Ctrl::mod2;
        const auto sent = [wheel] (int cc) { return [wheel, cc] (engine::Engine& e) { e.setController (wheel, cc / 127.0); }; };
        const Take untouched = keyOf (I, *sound, nullptr, 24000, {}), middle = keyOf (I, *sound, nullptr, 24000, sent (64));
        const Take low = keyOf (I, *sound, nullptr, 24000, sent (0)), high = keyOf (I, *sound, nullptr, 24000, sent (127)), beside = keyOf (I, *sound, nullptr, 24000, sent (63));
        check (sameTake (untouched, middle) && ! sameTake (untouched, beside) && peakOf (low.R) <= 0 && peakOf (low.L) > 0.01 && peakOf (high.L) <= 0 && peakOf (high.R) > 0.01,
               fmt ("Mod %d: 64 is the sound of a wheel never touched, 63 is not; 0 silences the right side exactly, 127 the left", w + 1));
    }

    auto shape = rig::rawSnapshot ({ noteWith ("t", 0, 4, at (0)) }, 1, false);
    const Take without = keyOf (instOf(), *sound, shape.get(), 24000, {});
    shape->liveTemplate = 0;
    const Take with = keyOf (instOf(), *sound, shape.get(), 24000, {});
    check (peakOf (without.R) > 0.01 && peakOf (with.R) <= 0 && peakOf (with.L) > 0.01, "with a live template drawn hard left, a key plays hard left");
}
