// The Tone filter (M8.6, engine/ToneFilter; docs/shaping/shape-spec.md section 4), against its reference
// tools/shaping/shape-ref.js as Tests/fixtures/shaping/filter.json recorded it, and by itself:
//
// - every setting (types, Tone, Resonance, four rates) and seven scripts of ticks give the reference's numbers;
// - M8.5's sound: Low-pass with no Resonance, and Low-pass and Band-pass fully open at any Resonance, are Biquad::setLow and
//   run bit for bit at four rates, Tone moving, whatever the run lengths;
// - the figures the spec asks for: High-pass flat at Tone 1, the highest gain at Resonance 1, ringing out, the change between
//   the two forms, the corner of a type change;
// - the guard resets a broken state and counts it; a tick cut short goes on from where its line had got to, in the filter
//   and in a voice.

#include "core/Inst.h"
#include "core/JsonLite.h"
#include "core/Lanes.h"
#include "engine/Biquad.h"
#include "engine/EngineConfig.h"
#include "engine/EngineMath.h"
#include "engine/ToneFilter.h"
#include "engine/VoiceRig.h"
#include "support/Check.h"
#include "support/FixtureJson.h"
#include "support/TestRegistry.h"
#include "support/TestSignals.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <string>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using core::ToneType;
    using engine::kCtrl;
    using engine::ToneCore;
    using engine::ToneFilter;
    namespace tone = engine::tone;

    constexpr double kRates[] = { 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 };
    constexpr ToneType kTypes[] = { ToneType::low, ToneType::band, ToneType::high };
    constexpr const char* kNames[] = { "Low-pass", "Band-pass", "High-pass" };

    double dB (double x) { return 20.0 * std::log10 (std::max (x, 1e-300)); }
    bool sameBits (double a, double b) { return std::bit_cast<std::uint64_t> (a) == std::bit_cast<std::uint64_t> (b); }

    /** The fixture's saw: 110 Hz (165 on the right), half scale, counted in whole numbers. */
    double saw (std::int64_t i, std::int64_t sr, bool right)
    {
        return 0.5 * (2.0 * static_cast<double> ((i * (right ? 165 : 110)) % sr) / static_cast<double> (sr) - 1.0);
    }

    std::vector<double> sawOf (int n, int sr)
    {
        std::vector<double> x ((std::size_t) n);
        for (int i = 0; i < n; ++i)
            x[(std::size_t) i] = saw (i, sr, false);
        return x;
    }

    std::vector<double> sineOf (double hz, int n, double sr, double amp)
    {
        std::vector<double> x ((std::size_t) n);
        for (int i = 0; i < n; ++i)
            x[(std::size_t) i] = amp * std::sin (engine::kTau * hz * i / sr);
        return x;
    }

    double peakOf (const std::vector<double>& x, std::size_t from = 0)
    {
        double m = 0;
        for (std::size_t i = from; i < x.size(); ++i)
            m = std::max (m, std::abs (x[i]));
        return m;
    }

    using OfTime = std::function<double (int)>;

    /** x through a ToneFilter, its settings read at each tick (type as a number), in whole ticks or random run lengths. */
    std::vector<double> filtered (std::vector<double> x, double sr, const OfTime& type, const OfTime& v, const OfTime& res, bool split = false)
    {
        ToneFilter f;
        f.init (sr);
        signals::Lcg lcg (11);
        const int n = static_cast<int> (x.size());
        std::array<double, kCtrl> other {};
        for (int i = 0; i < n; i += kCtrl)
        {
            f.tick (static_cast<ToneType> (static_cast<int> (type (i))), v (i), res (i));
            for (int ph = 0; ph < kCtrl && i + ph < n;)
            {
                const int want = split ? 1 + static_cast<int> (lcg() * kCtrl) : kCtrl;
                const int run = std::min ({ want, kCtrl - ph, n - i - ph });
                other.fill (0.0);
                f.run (x.data() + i + ph, other.data(), run, ph);
                ph += run;
            }
        }
        return x;
    }

    OfTime always (double x) { return [x] (int) { return x; }; }

    /** M8.5's own low-pass over x: setLow at every tick, then run. */
    std::vector<double> lowOfM85 (std::vector<double> x, double sr, const OfTime& v)
    {
        engine::Biquad f;
        f.init();
        const int n = static_cast<int> (x.size());
        for (int i = 0; i < n; i += kCtrl)
        {
            f.setLow (sr, 60 * std::pow (2.0, v (i) * 8.3), engine::kSqrt1_2);
            f.run (x.data() + i, std::min (kCtrl, n - i));
        }
        return x;
    }

    int differing (const std::vector<double>& a, const std::vector<double>& b)
    {
        int bad = a.size() == b.size() ? 0 : 1000000;
        for (std::size_t i = 0; i < std::min (a.size(), b.size()); ++i)
            bad += sameBits (a[i], b[i]) ? 0 : 1;
        return bad;
    }

    /** |H| of the state-variable settings at f: s = j tan (pi f / sr) / g, H = (m0 (s^2 + k s + 1) + m1 s + m2) / (s^2 + k s + 1). */
    double gainAt (const tone::Svf& p, double f, double sr)
    {
        const double s = std::tan (engine::kPi * f / sr) / p.g, re = 1 - s * s, im = p.k * s;
        return std::hypot (p.m0 * re + p.m2, p.m0 * im + p.m1 * s) / std::hypot (re, im);
    }

    /** The largest third difference of x in [from, to): how sharp its sharpest corner is. */
    double corner (const std::vector<double>& x, std::size_t from, std::size_t to)
    {
        double m = 0;
        for (std::size_t i = std::max<std::size_t> (3, from); i < std::min (to, x.size()); ++i)
            m = std::max (m, std::abs (x[i] - 3 * x[i - 1] + 3 * x[i - 2] - x[i - 3]));
        return m;
    }
}

SL_TEST ("engine", filterTypesReference)
{
    section ("The Tone filter against its reference (shaping/filter.json)");

    core::JsonValue doc;
    if (! fixture::load ("shaping/filter.json", doc))
        return;

    const auto settings = fixture::casesOfKind (doc, "settings");
    int rows = 0, wrong = 0;
    double worst = 0;
    std::string first;
    if (settings.size() == 1 && (*settings[0])["rates"].size() == 6)
    {
        const auto& s = *settings[0];
        const std::size_t perRate = s["rows"].size() / 6;
        for (std::size_t i = 0; i < s["rows"].size(); ++i)
        {
            const auto& r = s["rows"][i];
            const double sr = fixture::num (s["rates"][i / perRate]);
            const auto type = static_cast<ToneType> (static_cast<int> (fixture::num (r[0])));
            const double v = fixture::num (r[1]), res = fixture::num (r[2]);
            const auto p = tone::svfSet (type, sr, v, res);
            const double got[] = { tone::closed (type, v), tone::toneHz (type, v), tone::isPlain (type, v, res) ? 1.0 : 0.0, p.g, p.k, p.m0, p.m1, p.m2 };
            ++rows;
            for (std::size_t k = 0; k < 8; ++k)
            {
                const double want = fixture::num (r[3 + k]), off = std::abs (got[k] - want) / std::max (std::abs (want), 1e-9);
                worst = std::max (worst, off);
                if (! (off <= 1e-12))
                {
                    ++wrong;
                    if (first.empty())
                        first = fmt ("; first: rate %.0f type %d Tone %g Resonance %g value %d: %.17g, want %.17g", sr, (int) type, v, res, (int) k, got[k], want);
                }
            }
        }
    }
    check (rows == 648 && wrong == 0, fmt ("%d of 648 settings within 1e-12 of the reference (worst %.2g, %d wrong)%s", rows, worst, wrong, first.c_str()));

    const auto renders = fixture::casesOfKind (doc, "render");
    int good = 0, compared = 0;
    for (const auto* c : renders)
    {
        const auto& r = *c;
        const double sr = fixture::num (r["sr"]);
        const auto rate = static_cast<std::int64_t> (sr);
        const int every = static_cast<int> (fixture::num (r["every"]));
        ToneFilter f;
        f.init (sr);
        std::int64_t i = 0;
        std::size_t at = 0;
        double off = 0;
        int resets = 0;
        for (std::size_t k = 0; k < r["ticks"].size(); ++k)
        {
            const auto& t = r["ticks"][k];
            f.tick (static_cast<ToneType> (static_cast<int> (fixture::num (t[0]))), fixture::num (t[1]), fixture::num (t[2]));
            const int cut = static_cast<int> (fixture::num (t[3])), n = cut > 0 ? cut : kCtrl;
            std::array<double, kCtrl> L {}, R {};
            for (int j = 0; j < n; ++j)
            {
                L[(std::size_t) j] = saw (i + j, rate, false);
                R[(std::size_t) j] = saw (i + j, rate, true);
            }
            resets += f.run (L.data(), R.data(), n, 0);
            if (cut > 0)
                f.cut (cut);
            for (int j = 0; j < n; ++j)
                if ((i + j) % every == 0)
                {
                    off = std::max (off, std::abs (L[(std::size_t) j] - fixture::num (r["out"][at])));
                    off = std::max (off, std::abs (R[(std::size_t) j] - fixture::num (r["out"][at + 1])));
                    at += 2;
                }
            i += n;
        }
        const bool ok = off <= 1e-9 && at == r["out"].size() && at > 600 && resets == 0;
        good += ok ? 1 : 0;
        compared += static_cast<int> (at);
        note (fmt ("%s: %d values, at most %.2g away", std::string (r["name"].asString()).c_str(), (int) at, off));
    }
    check (good == 9 && renders.size() == 9, fmt ("%d of 9 scripts of ticks are the reference's within 1e-9 (%d values)", good, compared));
}

SL_TEST ("engine", filterTypesKeepsM85)
{
    section ("The Tone filter: M8.5's low-pass bit for bit where nothing new is asked for");

    int badLow = 0, badOpen = 0, control = 0, samples = 0;
    for (const double sr : kRates)
    {
        const auto x = sawOf (24000, static_cast<int> (sr));
        const OfTime moving = [] (int i) { return 0.5 + 0.5 * std::sin (i / 7000.0); };
        const auto old = lowOfM85 (x, sr, moving);
        badLow += differing (filtered (x, sr, always (0), moving, always (0), true), old);
        control += differing (filtered (x, sr, always (0), moving, always (0.2), true), old) > 20000 ? 1 : 0;
        samples += 24000;
        const auto open = lowOfM85 (x, sr, always (1));
        for (const double type : { 0.0, 1.0 })
            for (const double res : { 0.0, 0.5, 1.0 })
                badOpen += differing (filtered (x, sr, always (type), always (1), always (res)), open);
    }
    check (badLow == 0 && samples == 144000, fmt ("Low-pass, no Resonance, Tone moving, random run lengths, 6 rates: %d of %d samples differ", badLow, samples));
    check (badOpen == 0, fmt ("Low-pass and Band-pass at Tone 1, Resonance 0, 0.5 and 1, 6 rates: %d samples differ", badOpen));
    check (control == 6, "with a Resonance of 20 % most samples do differ (the comparison can fail)");

    // any type, Resonance 1, Tone jumping: the run lengths never matter
    const auto x = sawOf (60000, 48000);
    const OfTime jumping = [] (int i) { return (i / 3000) % 2 != 0 ? 0.9 : 0.35; };
    const OfTime types = [] (int i) { return static_cast<double> ((i / 20000) % 3); };
    const int bad = differing (filtered (x, 48000.0, types, jumping, always (1)), filtered (x, 48000.0, types, jumping, always (1), true));
    check (bad == 0, fmt ("three types at Resonance 1, Tone jumping, whole ticks against random run lengths: %d of 60000 samples differ", bad));
}

SL_TEST ("engine", filterTypesFigures)
{
    section ("The Tone filter: the figures of the spec");

    // High-pass at Tone 1 is out of the way
    double flat = 0;
    for (const double sr : kRates)
        for (const double res : { 0.0, 0.5, 1.0 })
        {
            const auto p = tone::svfSet (ToneType::high, sr, 1.0, res);
            for (double f = 20; f <= 20000; f *= 1.01)
                flat = std::max (flat, std::abs (dB (gainAt (p, f, sr))));
        }
    check (flat <= 0.1, fmt ("High-pass at Tone 1: at most %.3f dB off flat, 20 Hz to 20 kHz, any Resonance, 6 rates (0.1)", flat));

    // the highest gain anywhere at Resonance 1
    const double wantTop[] = { 16.3, 14.4, 15.1 };
    for (std::size_t t = 0; t < 3; ++t)
    {
        double top = 0;
        for (int i = 0; i <= 100; ++i)
        {
            const auto p = tone::svfSet (kTypes[t], 48000.0, i / 100.0, 1.0);
            for (double f = 20; f < 21000; f *= 1.005)
                top = std::max (top, gainAt (p, f, 48000.0));
        }
        check (std::abs (dB (top) - wantTop[t]) <= 0.1, fmt ("%s, Resonance 1: the highest gain anywhere is %.2f dB (%.1f)", kNames[t], dB (top), wantTop[t]));
    }

    // a square tuned to the resonance stops: it rings out, and never got out of hand
    for (std::size_t t = 0; t < 3; ++t)
    {
        double left = 0, loudest = 0;
        for (const double sr : kRates)
            for (int step = 0; step <= 10; ++step)
                for (const double res : { 0.0, 1.0 })
                {
                    const double v = step / 10.0, hz = std::min (tone::toneHz (kTypes[t], v), sr / 5);
                    const int n = static_cast<int> (sr);
                    std::vector<double> b ((std::size_t) (2 * n));
                    for (int i = 0; i < n; ++i)
                        b[(std::size_t) i] = std::sin (engine::kTau * hz * i / sr) >= 0 ? 0.9 : -0.9;
                    ToneCore f;
                    f.start (kTypes[t], sr, v, res);
                    f.run (b.data(), 0, 2 * n, 0);
                    loudest = std::max (loudest, peakOf (b));
                    left = std::max (left, peakOf (b, (std::size_t) (2 * n - 480)));
                }
        check (dB (left) < -90 && loudest < 30, fmt ("%s: 1 s after a square tuned to it stops, %.0f dB is left (-90); the loudest it got %.1f dB", kNames[t], dB (left), dB (loudest)));
    }

    // the two forms are one filter: changing between them nine times under a saw
    {
        double worst = 0;
        for (const double sr : kRates)
            for (int step = 0; step <= 20; ++step)
            {
                const auto x = sawOf (9600, static_cast<int> (sr));
                const OfTime almost = [] (int i) { return (i / 960) % 2 != 0 ? 1e-12 : 0.0; };
                const auto a = filtered (x, sr, always (0), always (step / 20.0), almost), b = filtered (x, sr, always (0), always (step / 20.0), always (0));
                for (std::size_t i = 0; i < a.size(); ++i)
                    worst = std::max (worst, std::abs (a[i] - b[i]));
            }
        check (worst < 1e-7, fmt ("changing between the plain and the state-variable form 9 times moves no sample by more than %.2g (1e-7)", worst));
    }

    // the type switched under a 220 Hz sine
    {
        const double pairs[][2] = { { 0, 1 }, { 1, 2 }, { 2, 0 }, { 0, 2 }, { 2, 1 }, { 1, 0 } };
        const double sr = 48000.0;
        double worst = 0, hard = 0;
        int switches = 0;
        const auto src = sineOf (220, 24000, sr, 0.8);
        for (const double res : { 0.0, 1.0 })
            for (const double v : { 0.3, 0.6, 1.0 })
                for (const auto& pair : pairs)
                {
                    const double from = pair[0], to = pair[1];
                    const auto out = filtered (src, sr, [from, to] (int i) { return i < 12000 ? from : to; }, always (v), always (res));
                    const double level = std::max (peakOf (std::vector<double> (out.begin() + 9000, out.begin() + 12000)), peakOf (out, 20000));
                    const double own = std::max (corner (sineOf (220, 9000, sr, level), 100, 9000) + 1e-9, 1e-4);
                    worst = std::max (worst, corner (out, 11990, 14000) / own);
                    // the control: the new type at once, with no fade
                    auto cut = out;
                    const auto next = filtered (src, sr, always (to), always (v), always (res));
                    for (std::size_t i = 12000; i < cut.size(); ++i)
                        cut[i] = next[i];
                    hard = std::max (hard, corner (cut, 11990, 14000) / own);
                    ++switches;
                }
        check (worst < 60 && hard > 5 * worst && switches == 36, fmt ("the type switched under a sine, %d times: the sharpest corner is %.1f x the sine's own (60); with no fade %.0f x", switches, worst, hard));
    }

    // Tone jumping at Resonance 1 overshoots little (a gliding biquad reached +26 dB over)
    for (std::size_t t = 0; t < 3; ++t)
    {
        const auto x = sawOf (48000, 48000);
        const auto type = always (static_cast<double> (t));
        const double jump = peakOf (filtered (x, 48000.0, type, [] (int i) { return (i / 6000) % 2 != 0 ? 0.75 : 0.25; }, always (1)));
        const double held = std::max (peakOf (filtered (x, 48000.0, type, always (0.25), always (1))), peakOf (filtered (x, 48000.0, type, always (0.75), always (1))));
        check (dB (jump / held) < 3, fmt ("%s, Resonance 1, Tone jumping 8 times a second: a peak of %.1f dB, %.1f dB held still (3 dB over at most)", kNames[t], dB (jump), dB (held)));
    }
}

SL_TEST ("engine", filterTypesGuardAndCut)
{
    section ("The Tone filter: the guard, and a tick cut short");

    // the guard, in both forms
    int caught = 0, clean = 0;
    for (const double res : { 0.0, 1.0 })
        for (const double bad : { std::numeric_limits<double>::quiet_NaN(), 1e12 })
        {
            ToneFilter f;
            f.init (48000.0);
            f.tick (ToneType::low, 0.5, res);
            std::array<double, kCtrl> L {}, R {};
            L.fill (0.25);
            R.fill (0.25);
            L[5] = bad;
            const int resets = f.run (L.data(), R.data(), kCtrl, 0);
            bool finite = true;
            for (int j = 0; j < kCtrl; ++j)
                finite = finite && std::abs (L[(std::size_t) j]) < 1e9 && std::abs (R[(std::size_t) j]) < 1e9;
            caught += resets == 1 && finite ? 1 : 0;
            f.tick (ToneType::low, 0.5, res);
            L.fill (0.25);
            R.fill (0.25);
            clean += f.run (L.data(), R.data(), kCtrl, 0) == 0 && std::isfinite (L[kCtrl - 1]) ? 1 : 0;
        }
    check (caught == 4 && clean == 4, fmt ("a NaN and a 1e12 in each form: caught and counted once in %d of 4, playing on in %d of 4", caught, clean));

    // the line goes on from where it had got to
    {
        ToneFilter f;
        f.init (48000.0);
        std::array<double, kCtrl> L {}, R {};
        f.tick (ToneType::high, 0.2, 1.0);
        f.run (L.data(), R.data(), kCtrl, 0);
        f.tick (ToneType::high, 0.8, 1.0);
        const auto a = f.playing().lineStart(), b = f.playing().lineEnd();
        f.run (L.data(), R.data(), 7, 0);
        f.cut (7);
        f.tick (ToneType::high, 0.8, 1.0);
        const auto c = f.playing().lineStart();
        const auto here = [] (double from, double to) { return from + (to - from) * 7.0 / 32.0; };
        const double off = std::max ({ std::abs (c.g - here (a.g, b.g)), std::abs (c.k - here (a.k, b.k)), std::abs (c.m0 - here (a.m0, b.m0)),
                                       std::abs (c.m1 - here (a.m1, b.m1)), std::abs (c.m2 - here (a.m2, b.m2)) });
        check (off < 1e-12 && std::abs (c.g - b.g) > 0.1, fmt ("cut after 7 samples: the next tick starts at 7/32 of the old line (%.2g away; without it %.3f)", off, std::abs (c.g - b.g)));
    }

    // the plain form does not glide: a cut changes nothing
    {
        const auto x = sawOf (640, 48000);
        std::vector<double> plain = x, cut = x;
        for (const bool withCut : { false, true })
        {
            ToneFilter f;
            f.init (48000.0);
            auto& y = withCut ? cut : plain;
            std::array<double, kCtrl> other {};
            int i = 0;
            for (int k = 0; i < 640; ++k)
            {
                f.tick (ToneType::low, 0.3 + 0.03 * (k % 20), 0.0);
                const int n = std::min (7 + k % 20, 640 - i);
                f.run (y.data() + i, other.data(), n, 0);
                if (withCut)
                    f.cut (n);
                i += n;
            }
        }
        check (differing (plain, cut) == 0, "with no Resonance a tick cut short plays M8.5's bits");
    }
}

SL_TEST ("engine", filterTypesInAVoice)
{
    section ("The Tone filter in a voice: the instrument's Filter Type and Resonance reach it");

    const auto render = [] (ToneType type, double res, double line)
    {
        rig::VoiceRig r;
        core::Inst I = core::defaultInst();
        I.engine = core::Engine::tape;
        I.shape.toneType = type;
        I.shape.toneRes = res;
        r.setInst (I);
        std::vector<float> mono (96000);
        for (std::size_t i = 0; i < mono.size(); ++i)
            mono[i] = static_cast<float> (saw (static_cast<std::int64_t> (i), 48000, false));
        r.setSample (rig::sampleOf (std::move (mono), 48000.0));
        rig::RawNote n;
        n.id = "a";
        n.l = 2;
        n.lanes[(std::size_t) core::laneIndex (core::LaneId::tone)].set = true;
        n.lanes[(std::size_t) core::laneIndex (core::LaneId::tone)].value = line;
        r.setSnapshot (rig::rawSnapshot ({ n }, 1, false));
        r.play (120, 0, false);
        auto& v = r.clip (0);
        std::vector<float> L (24000), R (24000);
        r.render (v, L, R, 0, 24000, 256);
        struct Out { std::uint32_t hash; double rms; };
        return Out { rig::hashOf (L, R), rig::rms (L, 4800, 24000) };
    };

    const auto low = render (ToneType::low, 0, 0.5), res = render (ToneType::low, 0.7, 0.5), band = render (ToneType::band, 0, 0.5), high = render (ToneType::high, 0, 0.5);
    check (low.hash != res.hash && low.hash != band.hash && low.hash != high.hash && band.hash != high.hash,
           "at Tone 0.5 Resonance, Band-pass and High-pass each change the sound");
    check (high.rms < 0.7 * low.rms && high.rms > 0.01 * low.rms && band.rms < low.rms && band.rms > 0.01 * low.rms,
           fmt ("a 110 Hz saw keeps its bottom in Low-pass (RMS %.3f) and loses it in High-pass (%.3f); Band-pass %.3f", low.rms, high.rms, band.rms));
    const auto open = render (ToneType::low, 0, 1), openRes = render (ToneType::low, 1, 1), openBand = render (ToneType::band, 1, 1);
    check (open.hash == openRes.hash && open.hash == openBand.hash, "with the Tone line fully open Resonance and Band-pass change no bit");

    // a voice that takes its place again 7 samples into a tick (Voice::retakePlace): the filter goes on from there
    {
        rig::VoiceRig r;
        core::Inst I = core::defaultInst();
        I.engine = core::Engine::tape;
        I.shape.toneType = ToneType::high;
        I.shape.toneRes = 1;
        r.setInst (I);
        r.setSample (rig::sampleOf (std::vector<float> (96000, 0.25f), 48000.0));
        rig::RawNote n;
        n.id = "a";
        n.l = 0.25;   // 6000 samples: Tone moves far inside one tick
        auto& toneLane = n.lanes[(std::size_t) core::laneIndex (core::LaneId::tone)];
        toneLane.set = true;
        toneLane.fn = [] (double u) { return u; };
        r.setSnapshot (rig::rawSnapshot ({ n }, 1, false));
        r.play (120, 0, false);
        auto& v = r.clip (0);
        std::vector<float> L (4000), R (4000);
        r.render (v, L, R, 0, 71 * kCtrl + 7, 256);
        const auto a = v.toneFilter.playing().lineStart(), b = v.toneFilter.playing().lineEnd();
        const int at = v.ph;
        v.retakePlace (71 * kCtrl + 7);
        const auto c = v.toneFilter.playing().lineStart();
        const auto here = [at] (double from, double to) { return from + (to - from) * at / kCtrl; };
        const double off = std::max ({ std::abs (c.g - here (a.g, b.g)), std::abs (c.k - here (a.k, b.k)), std::abs (c.m0 - here (a.m0, b.m0)),
                                       std::abs (c.m1 - here (a.m1, b.m1)), std::abs (c.m2 - here (a.m2, b.m2)) });
        check (at == 7 && off < 1e-12 && std::abs (c.g - b.g) > 1e-4,
               fmt ("a voice taking its place again %d samples into a tick: the filter starts at %d/32 of its line (%.2g away; the line's end is %.2g away)", at, at, off,
                    std::abs (c.g - b.g)));
    }
}

SL_TEST ("engine", filterCoreUsedAgain)
{
    section ("The Tone filter: a filter core used again (a type change takes the one that rested) is as a new one");

    // every way a core can have been used, then every way it can be started: the output and its lines, bit for bit
    int differ = 0, runs = 0, control = 0;
    for (const ToneType usedAs : kTypes)
        for (const double usedRes : { 0.0, 0.7 })
            for (const ToneType type : kTypes)
                for (const double res : { 0.0, 0.7 })
                {
                    ToneCore again, fresh, dirty;
                    std::array<double, kCtrl> x {};
                    signals::Lcg lcg (17);
                    for (ToneCore* c : { &again, &dirty })
                    {
                        c->start (usedAs, 44100.0, 0.3, usedRes);
                        for (int t = 0; t < 41; ++t)
                        {
                            c->tick (0.3 + 0.01 * t, t < 30 ? usedRes : 0.0);   // the end glides onto the plain settings
                            for (double& v : x)
                                v = lcg() - 0.5;
                            for (const int channel : { 0, 1 })
                                c->run (x.data(), channel, kCtrl, 0);
                        }
                    }
                    again.start (type, 48000.0, 0.6, res);
                    fresh.start (type, 48000.0, 0.6, res);
                    for (int t = 0; t < 60; ++t)
                    {
                        const double v = 0.6 + 0.005 * t, r = t < 20 ? res : 0.35 - res / 2;
                        for (ToneCore* c : { &again, &fresh, &dirty })
                            if (t > 0)
                                c->tick (v, r);
                        std::array<double, kCtrl> a {}, b {}, d {};
                        for (std::size_t i = 0; i < a.size(); ++i)
                            a[i] = b[i] = d[i] = lcg() - 0.5;
                        for (const int channel : { 0, 1 })
                        {
                            auto p = a, q = b, s = d;
                            again.run (p.data(), channel, kCtrl, 0);
                            fresh.run (q.data(), channel, kCtrl, 0);
                            dirty.run (s.data(), channel, kCtrl, 0);
                            for (std::size_t i = 0; i < p.size(); ++i)
                            {
                                differ += sameBits (p[i], q[i]) ? 0 : 1;
                                control += sameBits (s[i], q[i]) ? 0 : 1;
                                ++runs;
                            }
                        }
                    }
                }
    check (differ == 0 && runs == 36 * 60 * 2 * kCtrl, fmt ("used in 6 ways, started in 6: %d of %d samples differ from a new core", differ, runs));
    check (control > 100000, fmt ("the control: a core that is not started again differs in %d", control));
}

SL_TEST ("engine", filterTypesCost)
{
    section ("The Tone filter: what it costs (printed, not judged)");

    const auto time = [] (double type, const OfTime& v, double res)
    {
        double best = 1e9;
        const auto x = sawOf (96000, 48000);
        for (int pass = 0; pass < 5; ++pass)
        {
            ToneFilter f;
            f.init (48000.0);
            auto L = x, R = x;
            const auto t0 = std::chrono::steady_clock::now();
            for (int i = 0; i < 96000; i += kCtrl)
            {
                f.tick (static_cast<ToneType> (static_cast<int> (type)), v (i), res);
                f.run (L.data() + i, R.data() + i, kCtrl, 0);
            }
            best = std::min (best, std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count());
        }
        return best / 192000.0 * 1e9;
    };
    const OfTime moving = [] (int i) { return 0.5 + 0.4 * std::sin (i / 3000.0); };
    const double plain = time (0, moving, 0), held = time (0, always (0.5), 0.5), low = time (0, moving, 0.5), high = time (2, moving, 0.5);
    note (fmt ("ns a sample a channel, the tick with it: M8.5's low-pass %.1f; with Resonance, held still %.1f, Tone moving %.1f; High-pass moving %.1f", plain, held, low, high));
    check (plain > 0 && held > 0 && low > 0 && high > 0, "each was measured");
}
