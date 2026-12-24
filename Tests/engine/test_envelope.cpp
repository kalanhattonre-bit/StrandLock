// The amp envelope (M8.6, engine/AmpEnvelope; docs/shaping/shape-spec.md section 1), against its reference
// tools/shaping/shape-ref.js as Tests/fixtures/shaping/envelope.json recorded it, by itself, and in the engine:
//
// - the bend, the falls, the fade steps, the first piece's attack, where a chase counts from, and twelve scripts of calls;
// - at the defaults it is M8.5's own loop bit for bit, at four rates, whatever the run lengths, held, let go, stolen, chased;
// - the figures the spec asks for (its section 8), each with its limit;
// - E9: a chain that goes round for ever takes a new attack at each loop point, the same in every pass, and Play in a later
//   pass lands where playing through is; E10: the lines go on from where they are when a voice takes its place again;
// - a slide chain keeps one envelope, and a note that starts again makes its own.

#include "core/Inst.h"
#include "core/JsonLite.h"
#include "core/Lanes.h"
#include "engine/AmpEnvelope.h"
#include "engine/DisplayFrame.h"
#include "engine/Engine.h"
#include "engine/EngineConfig.h"
#include "engine/EngineRender.h"
#include "engine/GrainRig.h"
#include "engine/VoiceRig.h"
#include "model/Clip.h"
#include "support/Check.h"
#include "support/FixtureJson.h"
#include "support/TestRegistry.h"
#include "support/TestSignals.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using engine::AmpEnvelope;
    using engine::EnvStage;
    using engine::kCtrl;
    namespace amp = engine::amp;

    constexpr double kSr = 48000.0;
    constexpr double kRates[] = { 44100.0, 48000.0, 88200.0, 96000.0 };

    bool sameBits (double a, double b) { return std::bit_cast<std::uint64_t> (a) == std::bit_cast<std::uint64_t> (b); }

    /** The four envelope settings, in ms and 0..1. */
    struct Adsr
    {
        double attack = 8, decay = 300, sustain = 1, release = 60;
    };

    /** M8.5's envelope: the loop that stood at the end of Voice::renderRun, and what release, steal and a chase did. */
    struct M85
    {
        explicit M85 (double sr) : a (1.0 / (0.008 * sr)), r (1.0 / (0.060 * sr)), s (1.0 / (0.005 * sr)), rate (sr) {}

        double a, r, s, rate, env = 0;
        int stage = 1;
        bool done = false;

        void chased()
        {
            env = 0;
            a = 1.0 / (0.010 * rate);
        }

        void release (double step)
        {
            if (stage < 3)
                stage = 3;
            r = step;
        }

        double next()
        {
            if (stage == 1)
            {
                env += a;
                if (env >= 1)
                {
                    env = 1;
                    stage = 2;
                }
            }
            else if (stage >= 3)
            {
                env -= stage == 3 ? r : s;
                if (env <= 0)
                {
                    env = 0;
                    done = true;
                }
            }
            return env;
        }
    };

    /** n samples of an envelope with a steady Sustain, in ticks of 32. */
    void runInto (AmpEnvelope& v, std::vector<double>& out, std::int64_t n, double sustain)
    {
        std::array<double, kCtrl> b {};
        while (n > 0)
        {
            const int m = static_cast<int> (std::min<std::int64_t> (n, kCtrl));
            v.run (b.data(), m, sustain, 0, 0);
            out.insert (out.end(), b.begin(), b.begin() + m);
            n -= m;
        }
    }

    /** A note held for `held` samples, then released, until it is done. */
    std::vector<double> played (double sr, const Adsr& p, std::int64_t held, std::int64_t most)
    {
        AmpEnvelope v;
        v.init (sr, p.attack, p.decay, 0);
        std::vector<double> out;
        runInto (v, out, held, p.sustain);
        v.release (p.release, 0, p.sustain);
        std::array<double, kCtrl> b {};
        while (! v.done && static_cast<std::int64_t> (out.size()) < most)
        {
            v.run (b.data(), kCtrl, p.sustain, 0, 0);
            out.insert (out.end(), b.begin(), b.end());
        }
        return out;
    }

    double largest (const std::vector<double>& a, const std::vector<double>& b, std::size_t atA, std::size_t atB, std::size_t n)
    {
        double worst = 0;
        for (std::size_t i = 0; i < n; ++i)
            worst = std::max (worst, std::abs (a[atA + i] - b[atB + i]));
        return worst;
    }

    //==============================================================================================
    // A chain that closes on itself, by itself: retake () at each closing step (the engine's own kOf: the first sample at or after)

    std::int64_t kOf (double beat, double db) { return static_cast<std::int64_t> (std::ceil (beat / db - 1e-7)); }

    std::vector<double> closingPlayed (double sr, const Adsr& p, double Lb, double db, std::int64_t until, bool retakes = true,
                                       const std::set<std::int64_t>& marks = {}, const std::function<void (std::int64_t, const AmpEnvelope&)>& at = {})
    {
        AmpEnvelope v;
        v.init (sr, p.attack, p.decay, 0);
        std::vector<double> out;
        out.reserve (static_cast<std::size_t> (until));
        std::array<double, kCtrl> b {};
        int pass = 1;
        std::int64_t next = kOf (Lb, db);
        for (std::int64_t k = 0; k < until;)
        {
            if (k == next)
            {
                if (retakes)
                    v.retake (p.attack, p.decay, p.sustain);
                next = kOf (++pass * Lb, db);
            }
            auto mark = marks.lower_bound (k);
            if (mark != marks.end() && *mark == k)
            {
                at (k, v);
                ++mark;
            }
            std::int64_t n = std::min<std::int64_t> ({ kCtrl, until - k, next - k });
            if (mark != marks.end())
                n = std::min (n, *mark - k);
            v.run (b.data(), static_cast<int> (n), p.sustain, 0, 0);
            out.insert (out.end(), b.begin(), b.begin() + static_cast<std::ptrdiff_t> (n));
            k += n;
        }
        return out;
    }

    /** The next level of a copy of it, with no chase fade left: 480 samples of fade are run off beforehand by the caller. */
    double levelNow (AmpEnvelope v, double sustain)
    {
        double x = 0;
        v.run (&x, 1, sustain, 0, 0);
        return x;
    }

    //==============================================================================================
    // In the engine

    core::Inst instOf (const Adsr& p, core::Engine engine = core::Engine::tape)
    {
        core::Inst I = grains::instWith (engine);
        I.shape.ampAttack = p.attack;
        I.shape.ampDecay = p.decay;
        I.shape.ampSustain = p.sustain;
        I.shape.ampRelease = p.release;
        return I;
    }

    std::unique_ptr<engine::SampleData> steady() { return grains::mono (signals::dc (4.0, kSr, 0.4), kSr); }

    model::Clip oneBar (std::vector<model::NotePtr> notes, bool tie)
    {
        model::Clip c = model::newClip (1);
        c.tieAcrossLoop = tie;
        c.notes = std::move (notes);
        return c;
    }

    model::NotePtr noteOf (double p, double s, double l, const char* id) { return std::make_shared<const model::Note> (model::mkNote (p, s, l, id)); }

    /** env of the first voice after every 32 samples from sample `from` on, counted from there (blocks are cut at it). */
    std::vector<double> envFrom (grains::Play& p, std::int64_t skip, std::int64_t n, int* most = nullptr)
    {
        p.render (skip, 256);
        std::vector<double> out;
        p.render (n, kCtrl, [&] (std::int64_t) {
            const auto& f = p.display();
            out.push_back (f.numVoices > 0 ? static_cast<double> (f.voices[0].env) : 0.0);
            if (most != nullptr)
                *most = std::max (*most, static_cast<int> (f.numVoices));
        });
        return out;
    }

    /** The whole-loop note of a 1-bar clip, tied to itself, played from sample K of the song. */
    std::unique_ptr<grains::Play> ringing (const Adsr& p, double bpm, std::int64_t K)
    {
        auto play = std::make_unique<grains::Play> (kSr, instOf (p), steady());
        play->snapshot (render::compileTied (oneBar ({ noteOf (60, 0, 4, "P") }, true), true, 256));
        play->play (bpm, static_cast<double> (K) * bpm / 60.0 / kSr, true);
        return play;
    }
}

SL_TEST ("engine", envelopeAgainstReference)
{
    section ("The amp envelope against its reference (shaping/envelope.json)");

    core::JsonValue doc;
    if (! fixture::load ("shaping/envelope.json", doc))
        return;

    const auto values = fixture::casesOfKind (doc, "values");
    int rows = 0, wrong = 0;
    double worst = 0;
    std::string first;
    const auto same = [&] (double got, const core::JsonValue& w, double absolute, const char* what)
    {
        const double want = fixture::num (w), off = std::abs (got - want), rel = off / std::max (std::abs (want), 1e-300);
        const bool ok = off <= absolute || rel <= 1e-12;
        if (off > absolute)
            worst = std::max (worst, rel);
        if (! ok)
        {
            ++wrong;
            if (first.empty())
                first = fmt ("; first: %s %.17g, want %.17g", what, got, want);
        }
    };
    if (values.size() == 1)
    {
        const auto& v = *values[0];
        const auto n = [] (const core::JsonValue& row, std::size_t i) { return fixture::num (row[i]); };
        for (std::size_t i = 0; i < v["bends"].size(); ++i, ++rows)
            same (amp::bend (n (v["bends"][i], 0)), v["bends"][i][1], 0, "bend");
        for (std::size_t i = 0; i < v["falls"].size(); ++i, ++rows)
        {
            const auto& r = v["falls"][i];
            const double ms = n (r, 0), sr = n (r, 1), len = ms / 1000 * sr;
            const auto f = amp::makeFall (amp::fadeStep (ms, sr, 0), ms);
            same (f.r, r[2], 1e-15, "r");
            same (f.c, r[3], 1e-15, "c");
            const double at[] = { 0, 1, len * 0.1, len * 0.5, len * 0.95, len, len * 2 };
            for (std::size_t j = 0; j < std::size (at); ++j)
                same (amp::fallAt (f, at[j]), r[4 + j], 1e-14, "fallAt");
        }
        for (std::size_t i = 0; i < v["steps"].size(); ++i, ++rows)
        {
            const auto& r = v["steps"][i];
            const double step = amp::fadeStep (n (r, 0), n (r, 1), n (r, 2));
            same (step, r[3], 0, "fadeStep");
            same (amp::effMs (n (r, 0), n (r, 1), step), r[4], 0, "effMs");
            same (static_cast<double> (amp::attackSamples (step)), r[5], 0, "attackSamples");
        }
        for (std::size_t i = 0; i < v["pieces"].size(); ++i, ++rows)
        {
            const auto& r = v["pieces"][i];
            same (amp::firstPieceAttack (n (r, 0), n (r, 1), n (r, 2), n (r, 3), 1.0 / 24000, kSr), r[4], 0, "firstPieceAttack");
        }
        for (std::size_t i = 0; i < v["chases"].size(); ++i, ++rows)
        {
            const auto& r = v["chases"][i];
            const auto q = amp::closingChase (static_cast<std::int64_t> (n (r, 0)), static_cast<std::int64_t> (n (r, 1)), n (r, 2));
            same (static_cast<double> (q.n), r[3], 0, "closingChase n");
            same (static_cast<double> (q.back), r[4], 0, "closingChase back");
            same (q.again ? 1.0 : 0.0, r[5], 0, "closingChase again");
        }
    }
    check (rows == 23 + 92 + 120 + 10 + 96 && wrong == 0, fmt ("%d rows of values, %d wrong (largest relative difference %.2g)%s", rows, wrong, worst, first.c_str()));

    const auto scripts = fixture::casesOfKind (doc, "script");
    int good = 0, compared = 0;
    for (const auto* script : scripts)
    {
        const auto& s = *script;
        const double sr = fixture::num (s["sr"]);
        const int every = static_cast<int> (fixture::num (s["every"]));
        AmpEnvelope v;
        std::array<double, kCtrl> b {};
        std::int64_t i = 0;
        std::size_t at = 0;
        double off = 0;
        for (std::size_t c = 0; c < s["calls"].size(); ++c)
        {
            const auto& call = s["calls"][c];
            const std::string what (call[0].asString());
            const auto arg = [&call] (std::size_t j) { return j < call.size() ? fixture::num (call[j]) : 0.0; };
            if (what == "init")
                v.init (sr, arg (1), arg (2), arg (3));
            else if (what == "release")
                v.release (arg (1), arg (2), arg (3));
            else if (what == "steal")
                v.steal();
            else if (what == "retake")
                v.retake (arg (1), arg (2), arg (3));
            else if (what == "chase")
                v.chase (static_cast<std::int64_t> (arg (1)));
            else if (what == "closing")
                v.chaseClosing (static_cast<std::int64_t> (arg (1)), static_cast<std::int64_t> (arg (2)), arg (3));
            else
            {
                double level = arg (2);
                for (auto left = static_cast<std::int64_t> (arg (1)); left > 0; left -= kCtrl, level += arg (3) * kCtrl)
                {
                    const int n = static_cast<int> (std::min<std::int64_t> (left, kCtrl));
                    v.run (b.data(), n, level, arg (3), 0);
                    for (int j = 0; j < n; ++j)
                        if ((i + j) % every == 0 && at < s["out"].size())
                            off = std::max (off, std::abs (b[static_cast<std::size_t> (j)] - fixture::num (s["out"][at++])));
                    i += n;
                }
            }
        }
        const bool ok = off <= 1e-9 && at == s["out"].size() && at > 300 && v.done == (fixture::num (s["done"]) > 0.5);
        good += ok ? 1 : 0;
        compared += static_cast<int> (at);
        note (fmt ("%s: %d values, at most %.2g away%s", std::string (s["name"].asString()).c_str(), (int) at, off, ok ? "" : " (wrong)"));
    }
    check (good == 12 && scripts.size() == 12, fmt ("%d of 12 scripts of calls are the reference's within 1e-9 (%d values)", good, compared));
}

SL_TEST ("engine", envelopeKeepsM85)
{
    section ("The amp envelope at the defaults: M8.5's own loop, bit for bit");

    signals::Lcg lcg (5);
    std::int64_t samples = 0, bad = 0, control = 0;
    for (const double sr : kRates)
        for (int q = 0; q < 200; ++q)
        {
            AmpEnvelope v, other;
            M85 old (sr);
            const bool shortPiece = q % 5 == 4;
            const double piece = shortPiece ? 47.0 + q : 0.0;
            v.init (sr, 8, 300, piece);
            other.init (sr, 8, 300, piece);
            if (shortPiece)
                old.a = std::max (old.a, std::min (1.0, 1.0 / piece));
            if (q % 4 == 1)
            {
                v.chase (q * 100);   // from 10 ms on, and (q = 1) inside the attack of 8 ms: full at once, as today
                other.chase (q * 100);
                old.chased();
            }
            const int length = static_cast<int> (0.2 * sr);
            const int letGo = static_cast<int> (lcg() * length), stolen = q % 3 == 0 ? static_cast<int> (lcg() * length) : length + 1;
            std::array<double, kCtrl> a {}, c {};
            for (int i = 0; i < length;)
            {
                int n = std::min (1 + static_cast<int> (lcg() * kCtrl), length - i);
                n = std::min (n, kCtrl);
                if (i < letGo)
                    n = std::min (n, letGo - i);
                if (i < stolen)
                    n = std::min (n, stolen - i);
                if (i == letGo && letGo < stolen)
                {
                    v.release (60, q % 2 == 0 ? piece : 0, 1);
                    other.release (61, q % 2 == 0 ? piece : 0, 1);
                    old.release (q % 2 == 0 && piece > 0 ? std::max (old.r, std::min (1.0, 1.0 / piece)) : old.r);
                }
                if (i == stolen)
                {
                    v.steal();
                    other.steal();
                    old.stage = 4;
                }
                v.run (a.data(), n, 1, 0, 0);
                other.run (c.data(), n, 1, 0, 0);
                for (int j = 0; j < n; ++j)
                {
                    const double want = old.next();
                    bad += sameBits (a[static_cast<std::size_t> (j)], want) ? 0 : 1;
                    control += sameBits (c[static_cast<std::size_t> (j)], want) ? 0 : 1;
                }
                samples += n;
                i += n;
            }
            bad += v.done == old.done ? 0 : 1;
        }
    check (bad == 0 && samples > 10000000, fmt ("4 rates, 200 notes each, random run lengths: %lld of %lld samples differ", (long long) bad, (long long) samples));
    check (control > 100000, fmt ("with a Release of 61 ms %lld do (the comparison can fail)", (long long) control));

    // closing steps change nothing at Sustain 100 %: any times, chased or not, released
    std::int64_t steps = 0, moved = 0, halves = 0;
    for (const double sr : kRates)
        for (int q = 0; q < 60; ++q)
        {
            const double att = q % 3 != 0 ? 0.5 * std::pow (6000.0, lcg()) : 8.0, dec = q % 3 != 0 ? std::pow (10000.0, lcg()) : 300.0;
            AmpEnvelope with, without, half;
            for (auto* v : { &with, &without, &half })
            {
                v->init (sr, att, dec, 0);
                if (q % 4 == 1)
                    v->chase (q * 100);
            }
            std::array<double, kCtrl> a {}, b {}, c {};
            const int ticks = static_cast<int> (sr) / kCtrl, end = static_cast<int> (0.8 * sr) / kCtrl;
            for (int t = 0; t < ticks; ++t)
            {
                if (t > 0 && t % (20 + q) == 0)
                {
                    with.retake (att, dec, 1);
                    half.retake (att, dec, 0.5);
                }
                if (t == end)
                {
                    with.release (q % 3 != 0 ? 300 : 60, 0, 1);
                    without.release (q % 3 != 0 ? 300 : 60, 0, 1);
                }
                with.run (a.data(), kCtrl, 1, 0, 0);
                without.run (b.data(), kCtrl, 1, 0, 0);
                half.run (c.data(), kCtrl, 0.5, 0, 0);
                for (std::size_t j = 0; j < a.size(); ++j)
                {
                    ++steps;
                    moved += sameBits (a[j], b[j]) ? 0 : 1;
                    halves += sameBits (c[j], b[j]) ? 0 : 1;
                }
            }
        }
    check (moved == 0 && steps > 15000000, fmt ("closing steps at Sustain 100%%: %lld of %lld samples differ", (long long) moved, (long long) steps));
    check (halves > 1000000, "at Sustain 50% they do (the comparison can fail)");
}

SL_TEST ("engine", envelopeFigures)
{
    section ("The amp envelope: the figures of the spec");

    // the attack, the hold, the release
    {
        const auto x = played (kSr, { 100, 300, 0.5, 60 }, 240000, 260000);
        const auto top = std::find_if (x.begin(), x.end(), [] (double v) { return v >= 1; }) - x.begin();
        check (std::abs (static_cast<double> (top) + 1 - 4800) <= 1, fmt ("Attack 100 ms: full after %lld samples (4800, +- 1)", (long long) (top + 1)));
        const auto held = played (kSr, { 8, 300, 0.5, 60 }, 240000, 260000);
        double off = 0;
        for (std::size_t i = static_cast<std::size_t> (0.309 * kSr); i < 240000; ++i)
            off = std::max (off, std::abs (held[i] - 0.5));
        check (off <= 1e-9 && std::abs (held[4800] - 0.5) > 0.01, fmt ("Sustain 50%% from 309 ms to 5 s: at most %.2g off (at 100 ms it is still at %.3f)", off, held[4800]));
    }
    for (const double sr : kRates)
    {
        const auto held = static_cast<std::int64_t> (sr);
        const auto x = played (sr, { 8, 300, 1, 2000 }, held, 4 * held);
        std::int64_t last = static_cast<std::int64_t> (x.size()) - 1;
        while (last > held && ! (x[static_cast<std::size_t> (last)] > 0))
            --last;
        const double at19 = 20 * std::log10 (x[static_cast<std::size_t> (static_cast<double> (held) + 1.9 * sr)]);
        const double samples = static_cast<double> (last + 2 - held);
        check (std::abs (at19 + 54.3) <= 0.1 && std::abs (samples - 2 * sr) <= 2,
               fmt ("Release 2 s at %.0f Hz: %.2f dB at 1.9 s (-54.3 +- 0.1), over after %.0f samples (%.0f +- 2)", sr, at19, samples, 2 * sr));
    }
    {
        const double ms[] = { 60, 80, 100, 200, 400, 600 }, want[] = { 0, 0.220808, 0.522463, 1.890477, 3.739286, 5 };
        double off = 0;
        for (std::size_t i = 0; i < std::size (ms); ++i)
            off = std::max (off, std::abs (amp::bend (ms[i]) - want[i]));
        check (off <= 5.1e-7, fmt ("the bend at 60, 80, 100, 200, 400 and 600 ms: at most %.2g from the spec's six decimals", off));   // 1e-9 of the reference: the fixture
    }
    {   // the ends of the range
        int good = 0;
        for (const double ms : { 1.0, 5.0, 30.0, 60.0, 61.0, 300.0, 600.0, 5000.0, 20000.0 })
        {
            const auto x = played (kSr, { 8, 300, 1, ms }, 4800, 4800 + static_cast<std::int64_t> (ms * 48) + 4800);
            std::int64_t n = 0;
            while (x[static_cast<std::size_t> (4800 + n)] > 0)
                ++n;
            good += std::abs (static_cast<double> (n + 1) - ms * 48) <= 1.0001 ? 1 : 0;
        }
        check (good == 9, fmt ("Release from 1 ms to 20 s: %d of 9 are over within a sample of their time", good));
    }

    // Sustain moved while a note holds: 100 % to 20 % and back, 20 ms each
    {
        AmpEnvelope v;
        v.init (kSr, 8, 300, 0);
        std::array<double, kCtrl> b {};
        double s = 1, last = 1, step = 0;
        for (int t = 0; t < 3000; ++t)
        {
            const double goal = t < 600 || t >= 1500 ? 1.0 : 0.2;
            double next = s + std::clamp (goal - s, -0.8 / 30, 0.8 / 30);
            if (std::abs (next - goal) < 1e-12)
                next = goal;
            v.run (b.data(), kCtrl, s, (next - s) / kCtrl, 0);
            s = next;
            for (const double x : b)
            {
                step = t > 20 ? std::max (step, std::abs (x - last)) : step;
                last = x;
            }
        }
        check (std::abs (step / 8.3333e-4 - 1) <= 0.01 && sameBits (last, 1), fmt ("Sustain 100%% to 20%% and back in 20 ms: the largest step is %.3g (8.33e-4 +- 1%%), and it is back at exactly 1", step));
    }

    // a note let go inside its attack or its decay does not jump, and rings on from where it is
    {
        struct Case { const char* what; Adsr p; double at, rings; };
        const Case cases[] = { { "a quarter up the attack", { 2000, 300, 1, 2000 }, 0.5, 1.454 }, { "0.9 up the attack", { 2000, 300, 1, 2000 }, 1.8, 1.958 },
                               { "in the decay", { 8, 1000, 0.3, 2000 }, 0.2, 2.0 }, { "held at 30%", { 8, 300, 0.3, 2000 }, 1, 2.0 } };
        for (const auto& c : cases)
        {
            const auto i = static_cast<std::size_t> (c.at * kSr);
            const auto x = played (kSr, c.p, static_cast<std::int64_t> (i), 240000);
            std::size_t n = i;
            while (n < x.size() && x[n] > 0)
                ++n;
            const double rings = static_cast<double> (n + 1 - i) / kSr, jump = std::abs (x[i] - x[i - 1]);
            check (jump < 1e-3 && std::abs (rings - c.rings) <= 0.001, fmt ("let go %s: a step of %.2g, rings %.3f s (%.3f)", c.what, jump, rings, c.rings));
        }
    }
}

SL_TEST ("engine", envelopeChase)
{
    section ("The amp envelope: Play inside a note gives the level that playing through has");

    signals::Lcg lcg (21);
    struct Case { Adsr p; double Lb = 4, bpm = 120; };

    // an ordinary note
    double worst = 0, short10 = 0;
    int places = 0;
    for (const double sr : { 44100.0, 96000.0 })
        for (const Adsr& p : { Adsr { 5000, 10000, 0.4, 60 }, Adsr { 100, 300, 0.5, 60 }, Adsr { 11, 40, 0.2, 60 }, Adsr { 8, 5000, 0, 60 } })
        {
            std::set<std::int64_t> marks;
            for (int q = 0; q < 200; ++q)
                marks.insert (kCtrl * static_cast<std::int64_t> (lcg() * (p.attack + p.decay) * 1.2 / 1000 * sr / kCtrl));
            AmpEnvelope run;
            run.init (sr, p.attack, p.decay, 0);
            std::array<double, kCtrl> b {};
            for (std::int64_t i = 0; i <= *marks.rbegin(); i += kCtrl)
            {
                if (marks.count (i) > 0 && ! (p.attack <= 10 && i < p.attack / 1000 * sr + 1))
                {
                    // the chased envelope 10 ms later, its fade over, against the played one there
                    AmpEnvelope h, g = run;
                    h.init (sr, p.attack, p.decay, 0);
                    h.chase (i);
                    std::vector<double> x, y;
                    runInto (h, x, 1056, p.sustain);
                    runInto (g, y, 1056, p.sustain);
                    worst = std::max (worst, largest (x, y, 992, 992, 64));
                    ++places;
                }
                run.run (b.data(), kCtrl, p.sustain, 0, 0);
            }
        }
    check (worst <= 1e-5 && places > 1000, fmt ("at most %.2g away over %d places, up to 18 s into a note (<= 1e-5)", worst, places));

    // inside an attack of 10 ms or less: full at once, but the decay begins where the attack ends
    double lazy = 0;
    for (const double att : { 0.5, 8.0, 10.0 })
        for (const double dec : { 1.0, 40.0, 300.0 })
            for (int age = 0; age < static_cast<int> (att * 48); age += 5)
            {
                AmpEnvelope h, g;
                h.init (kSr, att, dec, 0);
                h.chase (age);
                g.init (kSr, att, dec, 0);
                std::vector<double> x, y, z;
                runInto (h, x, 4800, 0.2);
                runInto (g, y, 4800 + age, 0.2);
                short10 = std::max (short10, largest (x, y, 528, static_cast<std::size_t> (528 + age), 4272));
                AmpEnvelope early;   // the control: a decay that begins at the play point
                early.init (kSr, 0.02, dec, 0);
                runInto (early, z, 4800, 0.2);
                lazy = std::max (lazy, largest (z, y, 528, static_cast<std::size_t> (528 + age), 4272));
            }
    check (short10 <= 1e-3 && lazy > 0.01, fmt ("inside an attack of 10 ms or less: at most %.2g away from 11 ms on (<= 1e-3); a decay begun at the play point: %.2g", short10, lazy));

    // a chain that goes round for ever, Attack shorter than a pass, exactly one, and longer
    double closing = 0, unaware = 0;
    int n = 0;
    for (const double sr : { 44100.0, 96000.0 })
        for (const Case& c : { Case { { 8, 300, 0, 60 } }, Case { { 100, 500, 0.3, 60 }, 4, 127.3 }, Case { { 500, 5000, 0.2, 60 } }, Case { { 11, 40, 0, 60 }, 1, 171 },
                               Case { { 2000, 500, 0.4, 60 } }, Case { { 1999, 500, 0, 60 } }, Case { { 3000, 900, 0.1, 60 } }, Case { { 10000, 300, 0, 60 }, 4, 133 } })
        {
            const double db = c.bpm / 60 / sr;
            const auto until = static_cast<std::int64_t> (17 * sr);
            std::set<std::int64_t> marks;
            for (int q = 0; q < 200; ++q)
                marks.insert (1 + static_cast<std::int64_t> (lcg() * static_cast<double> (until - 4000)));
            for (int m = 1; kOf (m * c.Lb, db) + 4000 < until; ++m)
                marks.insert (kOf (m * c.Lb, db) + 1);
            closingPlayed (sr, c.p, c.Lb, db, until, true, marks, [&] (std::int64_t k, const AmpEnvelope& v) {
                std::int64_t pass = static_cast<std::int64_t> (std::floor (static_cast<double> (k) * db / c.Lb));
                while (kOf (static_cast<double> (pass + 1) * c.Lb, db) <= k)
                    ++pass;
                while (kOf (static_cast<double> (pass) * c.Lb, db) > k)
                    --pass;
                const std::int64_t next = kOf (static_cast<double> (pass + 1) * c.Lb, db);
                if (next - k < 1200 || (c.p.attack <= 10 && v.st == EnvStage::attack))
                    return;   // the fade must be over before the next closing step; a short attack counts as over
                AmpEnvelope h, straight;
                h.init (sr, c.p.attack, c.p.decay, 0);
                straight.init (sr, c.p.attack, c.p.decay, 0);
                straight.chase (k);
                const auto q = amp::closingChase (pass, h.attackLength(), c.Lb / db);
                const auto kE = kOf (static_cast<double> (pass - q.back) * c.Lb, db);
                if (q.again)
                    h.chaseClosing (k - kE, kE - kOf (static_cast<double> (pass - q.back - q.n) * c.Lb, db), c.p.sustain);
                else
                    h.chase (k - kE);
                AmpEnvelope g = v;
                std::vector<double> x, y, z;
                runInto (h, x, 992, c.p.sustain);
                runInto (g, y, 992, c.p.sustain);
                runInto (straight, z, 992, c.p.sustain);
                closing = std::max (closing, std::abs (levelNow (h, c.p.sustain) - levelNow (g, c.p.sustain)));
                unaware = std::max (unaware, std::abs (levelNow (straight, c.p.sustain) - levelNow (g, c.p.sustain)));
                ++n;
            });
        }
    check (closing <= 1e-4 && n > 2500 && unaware > 0.5,
           fmt ("a chain that goes round for ever: at most %.2g away over %d places in 17 s (<= 1e-4); without the closing steps it would be %.2g", closing, n, unaware));
}

SL_TEST ("engine", envelopeClosingSteps)
{
    section ("The amp envelope of a chain that goes round for ever: every pass from the second on is the same");

    const double db = 2.0 / kSr;
    const std::int64_t T = 96000;
    double same = 0, first = 0;
    for (const Adsr& p : { Adsr { 8, 300, 0, 60 }, Adsr { 8, 300, 0.5, 60 }, Adsr { 100, 500, 0.3, 60 }, Adsr { 500, 2000, 0, 60 }, Adsr { 1500, 10000, 0.2, 60 } })
    {
        const auto x = closingPlayed (kSr, p, 4, db, 5 * T);
        for (std::size_t q = 2; q <= 4; ++q)
            same = std::max (same, largest (x, x, q * static_cast<std::size_t> (T), static_cast<std::size_t> (T), static_cast<std::size_t> (T)));
        first = std::max (first, largest (x, x, 0, static_cast<std::size_t> (T), static_cast<std::size_t> (T)));
    }
    check (same <= 1e-5 && first > 0.1, fmt ("passes 2 to 5 of a 2 s loop, five settings: at most %.2g apart (<= 1e-5); pass 1, which begins at 0, is up to %.2g away", same, first));

    struct Case { Adsr p; double level; };
    for (const Case& c : { Case { { 500, 2000, 0, 60 }, 0.0169 }, Case { { 1500, 10000, 0.2, 60 }, 0.8218 } })
    {
        const auto x = closingPlayed (kSr, c.p, 4, db, 2 * T);
        const double at = x[static_cast<std::size_t> (T - 1)], step = std::abs (x[static_cast<std::size_t> (T)] - at);
        check (std::abs (at - c.level) <= 1e-4 && step < 1e-3,
               fmt ("Attack %.0f, Decay %.0f, Sustain %.1f: %.4f at the closing step (%.4f +- 1e-4), and a step of %.2g there", c.p.attack, c.p.decay, c.p.sustain, at, c.level, step));
    }
}

SL_TEST ("engine", envelopeClosingChain)
{
    section ("E9: a whole-loop note with an envelope: a new attack at each loop point, and Play in a later pass");

    const Adsr p { 100, 500, 0.3, 60 };
    for (const double bpm : { 120.0, 127.3 })
    {
        const double db = bpm / 60 / kSr;
        std::int64_t starts[6] {};
        for (int m = 0; m < 6; ++m)
            starts[m] = kOf (4.0 * m, db);
        auto play = ringing (p, bpm, 0);
        int voices = 0;
        std::vector<std::vector<double>> pass;
        for (int m = 0; m < 5; ++m)
            pass.push_back (envFrom (*play, 0, starts[m + 1] - starts[m], &voices));
        double apart = 0, first = 0;
        const std::size_t n = static_cast<std::size_t> (starts[1] / kCtrl) - 1;
        for (std::size_t j = 0; j < n; ++j)
        {
            for (std::size_t m = 2; m < 5; ++m)
                apart = std::max (apart, std::abs (pass[m][j] - pass[1][j]));
            first = std::max (first, std::abs (pass[0][j] - pass[1][j]));
        }
        // full after 100 ms, and at Sustain before the next loop point
        double before = 0, peakAt = 0, peak = 0;
        for (std::size_t m = 1; m < 5; ++m)
        {
            before = std::max (before, std::abs (pass[m][n - 1] - 0.3));
            const auto top = std::max_element (pass[m].begin(), pass[m].end());
            peak = *top;
            peakAt = std::max (peakAt, std::abs (static_cast<double> (top - pass[m].begin() + 1) * kCtrl - 4800));
        }
        check (voices == 1 && apart <= 1e-4 && first > 0.2, fmt ("%.1f bpm: one voice; passes 2 to 5 at most %.2g apart (<= 1e-4), pass 1 up to %.2g away", bpm, apart, first));
        check (before <= 1e-4 && peak > 0.9999 && peakAt <= 33, fmt ("%.1f bpm: %.2g from 30%% before a loop point, full (%.5f) within %.0f samples of 100 ms after it", bpm, before, peak, peakAt));

        double off = 0, late = 0;
        for (const double ms : { 50.0, 300.0, 1500.0 })
        {
            const std::int64_t K = starts[3] + static_cast<std::int64_t> (ms * 48);
            const auto want = envFrom (*ringing (p, bpm, 0), K, 4800), got = envFrom (*ringing (p, bpm, K), 0, 4800), other = envFrom (*ringing (p, bpm, K + 960), 0, 4800);
            for (std::size_t j = 17; j < want.size(); ++j)   // from 11 ms on
            {
                off = std::max (off, std::abs (want[j] - got[j]));
                late = std::max (late, std::abs (want[j] - other[j]));
            }
        }
        check (off <= 2e-4 && late > 0.01, fmt ("%.1f bpm: Play 50, 300 and 1500 ms into pass 4 is at most %.2g from playing through (<= 2e-4; 20 ms further on: %.2g)", bpm, off, late));
    }

    // an attack as long as the loop, and longer: one envelope covers two passes; and an attack of 8 ms, 2 ms after the loop point
    struct Case { Adsr p; double ms, limit; int pass; bool still = false; };
    for (const Case& c : { Case { { 2000, 500, 0.3, 60 }, 700, 2e-4, 3, true }, Case { { 3000, 500, 0.3, 60 }, 700, 2e-4, 3 }, Case { { 3000, 500, 0.3, 60 }, 1300, 2e-4, 2 },
                           Case { { 3000, 500, 0.3, 60 }, 300, 2e-4, 4 }, Case { { 8, 300, 0.3, 60 }, 2, 1e-3, 3 } })
    {
        const std::int64_t K = c.pass * 96000 + static_cast<std::int64_t> (c.ms * 48);
        const auto want = envFrom (*ringing (c.p, 120, 0), K, 9600), got = envFrom (*ringing (c.p, 120, K), 0, 9600);
        double off = 0, moves = 0;
        for (std::size_t j = 17; j < want.size(); ++j)
        {
            off = std::max (off, std::abs (want[j] - got[j]));
            moves = std::max (moves, std::abs (want[j] - want[17]));
        }
        check (off <= c.limit && (c.still ? moves <= 0 : moves > 0.02),   // as long as the loop: from pass 2 on it is always full
               fmt ("Attack %.0f ms on a 2 s loop, Play %.0f ms into pass %d: at most %.2g away (<= %.0e)", c.p.attack, c.ms, c.pass + 1, off, c.limit));
    }
}

SL_TEST ("engine", envelopeChains)
{
    section ("A slide chain keeps one envelope; a note that starts again makes its own");

    const Adsr p { 50, 200, 0.3, 60 };
    const auto run = [&p] (core::GlideMode mode)
    {
        core::Inst I = instOf (p);
        I.glideMode = mode;
        grains::Play play (kSr, I, steady());
        play.snapshot (render::compileTied (oneBar ({ noteOf (60, 0, 2, "A"), noteOf (67, 2, 1, "B") }, false), false, 256));
        play.play (120, 0, true);
        std::vector<double> top;   // the loudest voice, every 32 samples
        play.render (72000 - 3200, kCtrl, [&] (std::int64_t) {
            const auto& f = play.display();
            double most = 0;
            for (std::int32_t v = 0; v < f.numVoices; ++v)
                most = std::max (most, static_cast<double> (f.voices[v].env));
            top.push_back (most);
        });
        return std::pair { *std::max_element (top.begin() + 1000, top.end()), *std::min_element (top.begin() + 1000, top.end()) };
    };
    const auto slide = run (core::GlideMode::legato), cut = run (core::GlideMode::off);
    check (std::abs (slide.first - 0.3) < 1e-6 && std::abs (slide.second - 0.3) < 1e-6,
           fmt ("two notes that slide: the level stays at Sustain across them (%.6f to %.6f)", slide.second, slide.first));
    check (cut.first > 0.99, fmt ("the same notes with Auto Slide off: the second one attacks again (up to %.4f)", cut.first));
}

SL_TEST ("engine", envelopeRetakeLines)
{
    section ("E10: a voice that takes its place again 7 samples into a tick: Sustain, the filter, Drive (knob and lane) and Pan go on from there");

    rig::VoiceRig r;
    core::Inst I = instOf ({ 8, 20, 0.9, 60 });
    I.shape.toneType = core::ToneType::high;
    I.shape.toneRes = 1;
    I.shape.driveAmount = 12;
    r.setInst (I);
    r.setSample (rig::sampleOf (std::vector<float> (96000, 0.25f), kSr));
    rig::RawNote n;
    n.id = "a";
    n.l = 0.25;
    auto& toneLane = n.lanes[static_cast<std::size_t> (core::laneIndex (core::LaneId::tone))];
    toneLane.set = true;
    toneLane.fn = [] (double u) { return u; };
    auto& driveLane = n.lanes[static_cast<std::size_t> (core::laneIndex (core::LaneId::drive))];
    driveLane.set = true;
    driveLane.fn = [] (double u) { return 0.5 * u; };
    auto& panLane = n.lanes[static_cast<std::size_t> (core::laneIndex (core::LaneId::pan))];
    panLane.set = true;
    panLane.fn = [] (double u) { return u < 0.375 ? 0.0 : 1.0; };   // from side to side, just before the cut
    r.setSnapshot (rig::rawSnapshot ({ n }, 1, false));
    r.play (120, 0, false);
    auto& v = r.clip (0);
    std::vector<float> L (4000), R (4000);
    r.render (v, L, R, 0, 71 * kCtrl, 256);
    I.shape.ampSustain = 0.4;   // the smoother is the engine's; here the whole step falls into one tick
    I.shape.driveAmount = 24;   // and Drive goes 2 dB a tick
    r.setInst (I);
    r.render (v, L, R, 71 * kCtrl, 71 * kCtrl + 7, 256);
    const double before0 = v.sus0, before1 = v.sus1, env = v.ampEnv.env;
    const auto g0 = v.toneFilter.playing().lineStart().g, g1 = v.toneFilter.playing().lineEnd().g;
    const double gi0 = v.drive.tickStart().gi, gi1 = v.drive.tickEnd().gi;
    const auto p0 = v.pan.lineStart(), p1 = v.pan.lineEnd();
    const int at = v.ph;
    v.retakePlace (71 * kCtrl + 7);
    const double wantSus = before0 + (before1 - before0) * at / kCtrl, wantG = g0 + (g1 - g0) * at / kCtrl;
    note (fmt ("Sustain's line %.4f to %.4f, the filter's g %.4f to %.4f", before0, before1, g0, g1));
    check (at == 7 && std::abs (v.toneFilter.playing().lineStart().g - wantG) < 1e-12 && std::abs (g1 - wantG) > 1e-4, "the filter starts at 7/32 of its line");
    check (std::abs (v.sus0 - wantSus) < 1e-12 && std::abs (before1 - wantSus) > 0.1, fmt ("Sustain starts at 7/32 of its line (%.2g away)", std::abs (v.sus0 - wantSus)));
    const double wantGi = gi0 + (gi1 - gi0) * at / kCtrl;
    check (std::abs (v.drive.tickStart().gi / wantGi - 1) < 1e-12 && std::abs (gi1 / wantGi - 1) > 0.05,
           fmt ("Drive starts at 7/32 of its line (%.3f to %.3f, from %.3f)", gi0, gi1, v.drive.tickStart().gi));
    const double wantL = p0.l + (p1.l - p0.l) * at / kCtrl, wantR = p0.r + (p1.r - p0.r) * at / kCtrl;
    check (std::abs (v.pan.lineStart().l - wantL) < 1e-12 && std::abs (v.pan.lineStart().r - wantR) < 1e-12 && std::abs (p1.l - wantL) > 0.1
               && std::abs (p1.r - wantR) > 0.1,
           fmt ("Pan starts at 7/32 of its line (left %.3f to %.3f, from %.3f; the end of the line is %.3f away)", p0.l, p1.l, v.pan.lineStart().l,
                std::abs (p1.l - wantL)));
    check (v.ampEnv.st == EnvStage::attack && std::abs (v.ampEnv.env - env) <= 0, "the envelope starts a new attack from the level it has");
}
