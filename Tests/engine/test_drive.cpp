// Drive (M8.6 part D, engine/Drive; docs/shaping/drive-spec.md), the stage alone:
//
// - reference: every case of Tests/fixtures/drive/drive.json (made by tools/shaping/drive-ref.js) bit for bit, with the plain
//   path and with SSE2, and the figures that the spec prints with 17 digits (section 11, 1 and 2);
// - bits: nothing is touched while nothing drives, and a tick split into any runs gives the same numbers;
// - the way out and in again, and a tick cut short (Voice::retakePlace);
// - silence, broken input, random settings: finite, bounded, and the two paths agree on every bit;
// - no allocation while it runs (also in group "alloc", which the Debug-CRT job runs).
//
// What the stage sounds like is measured in test_drive_figures.cpp.

#include "engine/DriveRig.h"
#include "support/AllocCounter.h"
#include "support/Check.h"
#include "support/FixtureJson.h"
#include "support/TestRegistry.h"

#include "core/JsonLite.h"

#include <limits>
#include <string>
#include <utility>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using namespace sl::test::drive;
    using core::JsonValue;
    using fixture::num;

    struct Stereo
    {
        Signal l, r;
    };

    /** The fixture's input: frame by frame left = (value - 0.5) x gain, then right = 0.5 x (value - 0.5) x gain. */
    Stereo noiseOf (const JsonValue& c)
    {
        const int n = static_cast<int> (num (c["n"]));
        const double gain = num (c["gain"]);
        Lcg next { static_cast<std::uint32_t> (num (c["seed"])) };
        Stereo s { Signal (at (n)), Signal (at (n)) };
        for (int i = 0; i < n; ++i)
        {
            s.l[at (i)] = (next() - 0.5) * gain;
            s.r[at (i)] = 0.5 * (next() - 0.5) * gain;
        }
        const JsonValue& spoil = c["spoil"];
        for (std::size_t i = 0; i < spoil.size(); ++i)
            (num (spoil[i][1]) > 0.5 ? s.r : s.l)[static_cast<std::size_t> (num (spoil[i][0]))] = num (spoil[i][2]);
        return s;
    }

    /** FNV-1a 32 over the 8 little-endian bytes of every double */
    std::string hashOf (const Stereo& s)
    {
        std::uint32_t h = 0x811c9dc5u;
        for (const Signal* x : { &s.l, &s.r })
            for (const double v : *x)
            {
                const auto bits = std::bit_cast<std::uint64_t> (v);
                for (int b = 0; b < 64; b += 8)
                {
                    h ^= static_cast<std::uint32_t> ((bits >> b) & 0xffu);
                    h *= 0x01000193u;
                }
            }
        return fmt ("%08x", static_cast<unsigned> (h));
    }

    /** One entry of a script: the values it names, and whether it resets the stage first. */
    bool takeChanges (const JsonValue& o, DriveTick& t)
    {
        bool reset = false;
        for (std::size_t i = 0; i < o.size(); ++i)
        {
            const std::string& key = o.keyAt (i);
            const JsonValue& v = o.valueAt (i);
            if (key == "reset")
                reset = v.asBool();
            else if (key == "db")
                t.db = num (v);
            else if (key == "armed")
                t.armed = v.asBool();
            else if (key == "character")
                t.character = static_cast<int> (num (v));
            else if (key == "harmonics")
                t.harmonics = num (v);
            else if (key == "mix")
                t.mix = num (v);
            else if (key == "autoGain")
                t.autoGain = v.asBool();
            else if (key == "quality")
                t.quality = static_cast<int> (num (v));
            else if (key == "ref")
                t.ref = num (v);
            else
                check (false, "drive.json: a script names a value this test does not know: " + key);
        }
        return reset;
    }

    std::vector<int> intsOf (const JsonValue& v)
    {
        std::vector<int> r;
        for (std::size_t i = 0; i < v.size(); ++i)
            r.push_back (static_cast<int> (num (v[i])));
        return r;
    }

    /** play of tools/fixtures/drive.js: the script, the runs inside a tick, and ticks cut short with retake. */
    int playCase (const JsonValue& c, bool scalar, Stereo& s)
    {
        s = noiseOf (c);
        DriveStage stage;
        stage.prepare (num (c["sr"]));
        stage.useScalar (scalar);
        const JsonValue& script = c["script"];
        const std::vector<int> splits = intsOf (c["splits"]), cuts = intsOf (c["cuts"]);
        const int n = lengthOf (s.l);
        DriveTick t;
        int broken = 0;
        std::size_t e = 0, q = 0, z = 0;
        for (int k = 0, tick = 0; k < n; ++tick)
        {
            while (e < script.size() && static_cast<int> (num (script[e][0])) == tick)
                if (takeChanges (script[e++][1], t))
                    stage.reset();
            const int cut = ! cuts.empty() && tick % 3 == 1 ? cuts[z++ % cuts.size()] : kCtrl;
            const int length = std::min (cut, n - k);
            stage.beginTick (t);
            for (int p = 0; p < length;)
            {
                const int m = splits.empty() ? length : std::min (length - p, splits[q++ % splits.size()]);
                if (stage.on())
                    broken += stage.process (s.l.data() + k + p, s.r.data() + k + p, m, p);
                p += m;
            }
            if (length < kCtrl && cut < kCtrl)
                stage.retake (length);
            k += length;
        }
        return broken;
    }

    /** left^2 + right^2, added in order */
    double sumOf (const Stereo& s)
    {
        double sum = 0;
        for (std::size_t i = 0; i < s.l.size(); ++i)
            sum += s.l[i] * s.l[i] + s.r[i] * s.r[i];
        return sum;
    }

    /** The spec's own golden render (section 11, 1). */
    Stereo goldenInput()
    {
        Lcg next { 1 };
        Stereo s { Signal (4800), Signal (4800) };
        for (std::size_t i = 0; i < 4800; ++i)
        {
            s.l[i] = next() - 0.5;
            s.r[i] = 0.5 * (next() - 0.5);
        }
        return s;
    }

    constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
    constexpr double kInf = std::numeric_limits<double>::infinity();
}

SL_TEST ("engine", driveMatchesReference)
{
    section ("Drive against tools/shaping/drive-ref.js: every case of drive/drive.json, bit for bit, plain and SSE2");

    JsonValue doc;
    if (! fixture::load ("drive/drive.json", doc))
        return;
    const auto maths = fixture::casesOfKind (doc, "math"), coefs = fixture::casesOfKind (doc, "coefs");
    const auto levels = fixture::casesOfKind (doc, "levels"), renders = fixture::casesOfKind (doc, "render");
    check (doc["cases"].size() == 122 && maths.size() == 3 && coefs.size() == 5 && levels.size() == 6 && renders.size() == 108,
           fmt ("122 cases: 3 functions, 5 coefs, 6 level tables, 108 renders (%zu: %zu, %zu, %zu, %zu)", doc["cases"].size(), maths.size(), coefs.size(),
                levels.size(), renders.size()));

    for (const JsonValue* c : maths)
    {
        const std::string& fn = (*c)["fn"].asString();
        const JsonValue &args = (*c)["args"], &values = (*c)["values"];
        std::size_t bad = 0;
        for (std::size_t i = 0; i < args.size(); ++i)
        {
            const double a = num (args[i][0]);
            const double got = fn == "pow2" ? engine::drivePow2 (a) : fn == "sin" ? engine::driveSin (a) : engine::driveHardMean (a, num (args[i][1]));
            if (! fixture::same (got, num (values[i])))   // JSON has no -0 (hardMean (-1, 1) gives it): the zeros count as equal here
                ++bad;
        }
        check (bad == 0 && args.size() >= 40 && values.size() == args.size(), fmt ("%s: %zu values, %zu differ", fn.c_str(), args.size(), bad));
    }

    for (const JsonValue* c : coefs)
    {
        const int ch = static_cast<int> (num ((*c)["character"]));
        const JsonValue& rows = (*c)["rows"];
        std::size_t bad = 0;
        for (std::size_t i = 0; i < rows.size(); ++i)
        {
            const JsonValue& r = rows[i];
            const engine::DriveCoefs o = engine::driveCoefs (ch, { num (r[0]), num (r[1]), num (r[2]), num (r[3]), num (r[4]) });
            const double got[] = { o.gi, o.cx, o.cw, o.ce, o.co };
            for (std::size_t k = 0; k < 5; ++k)
                if (! sameBits (got[k], num (r[5 + k])))
                    ++bad;
        }
        check (bad == 0 && rows.size() == 52, fmt ("the numbers of a tick, %s: %zu settings, %zu numbers differ", kNames[ch], rows.size(), bad));
    }

    std::size_t badLevels = 0, readings = 0;
    for (const JsonValue* c : levels)
    {
        const Stereo s = noiseOf (*c);
        const engine::DriveLevels tables = levelsOf (s.l, s.r);
        const std::size_t m = tables.entries();
        if (m != static_cast<std::size_t> (num ((*c)["entries"])) || tables.frames() != lengthOf (s.l))
        {
            ++badLevels;
            continue;
        }
        for (const auto& [k, name] : { std::pair { m - 1, "last" }, std::pair { m / 2, "middle" } })
            if (! sameBits (tables.squares (k), num ((*c)[name][0])) || ! sameBits (tables.sums (k), num ((*c)[name][1])))
                ++badLevels;
        const JsonValue& refs = (*c)["refs"];
        for (std::size_t i = 0; i < refs.size(); ++i, ++readings)
            if (! sameBits (tables.ref (num (refs[i][0]), num (refs[i][1])), num (refs[i][2])))
                ++badLevels;
    }
    check (badLevels == 0 && readings == 120, fmt ("the level reference: 6 sounds, %zu Regions, %zu differ", readings, badLevels));
    check (sameBits (engine::DriveLevels().ref (0, 64), 0.0) && sameBits (levelsOf (Signal (300, 0.5), Signal (300, 0.5)).ref (kNan, 64), 0.0),
           "the level reference is 0 before the tables are built, and for a Region that is not a number");

    for (const bool scalar : { true, false })
    {
        std::size_t bad = 0;
        long long resets = 0;
        std::string first;
        for (const JsonValue* c : renders)
        {
            Stereo s;
            const int broken = playCase (*c, scalar, s);
            resets += broken;
            bool ok = hashOf (s) == (*c)["hash"].asString() && sameBits (sumOf (s), num ((*c)["sum"])) && broken == static_cast<int> (num ((*c)["resets"]));
            const JsonValue& points = (*c)["points"];
            for (std::size_t i = 0; i < points.size(); ++i)
            {
                const auto f = static_cast<std::size_t> (num (points[i][0]));
                if (! sameBits (s.l[f], num (points[i][1])) || ! sameBits (s.r[f], num (points[i][2])))
                {
                    ok = false;
                    if (first.empty())
                        first = fmt ("; the first: \"%s\", frame %zu, left %.17g for %.17g", (*c)["name"].asString().c_str(), f, s.l[f], num (points[i][1]));
                }
            }
            if (! ok)
            {
                ++bad;
                if (first.empty())
                    first = "; the first: \"" + (*c)["name"].asString() + "\"";
            }
        }
        check (bad == 0 && resets > 0, fmt ("%s: %zu renders, %zu differ (%lld broken channels started again)%s", scalar ? "plain" : "SSE2", renders.size(), bad,
                                            resets, first.c_str()));
    }
}

SL_TEST ("engine", driveGoldenFigures)
{
    section ("Drive: the figures of drive-spec.md section 11 that have 17 digits");

    const Stereo input = goldenInput();
    const double ref = levelRef (input.l, input.r);
    check (sameBits (ref, 0.22138604041367296), fmt ("drive: level reference of the golden input %.17g", ref));

    constexpr double want[5][3][3] = {
        { { -0.04951649012297297, -0.22847365417822146, 479.9408804321437 }, { -0.0899598457769009, 0.09094202439827458, 406.9971486678185 }, { 0.09101455587957576, 0.21678449271788675, 433.5057967160964 } },
        { { -0.03613213447589502, -0.18913538719946793, 359.9843805770889 }, { -0.04549634356375878, 0.09040368412097251, 315.2972863491387 }, { 0.1026523791274917, 0.21077355897186678, 331.7484614572616 } },
        { { -0.16261879999257772, -0.21202249739973908, 481.3369936275577 }, { -0.34973694792116405, 0.05764308986111721, 458.1934419630487 }, { 0.038834544522833005, 0.12814353342169896, 456.70945272122316 } },
        { { -0.04707089346222317, -0.22803341891663897, 479.0596479231717 }, { -0.09112741132946733, 0.08624746494660895, 402.79937069680346 }, { 0.05827462280826976, 0.21199812190707823, 426.0978217226499 } },
        { { -0.04619013375633666, -0.23255460624539379, 475.2605720047003 }, { -0.2009582821972143, 0.06028612426324738, 406.6714919035532 }, { -0.06030236430604447, 0.12864152438808318, 405.23822414210713 } }
    };
    for (int ch = 0; ch < 5; ++ch)
        for (int q = 0; q < 3; ++q)
        {
            Stereo s = input;
            DriveStage stage;
            stage.prepare (48000);
            DriveTick base = tickOf (ch, q, 0, ref);
            base.harmonics = 0.3;
            play (stage, s.l, s.r, base, [] (int t, DriveTick& v) { v.db = t < 40 ? 12 : t < 80 ? 30 : t < 120 ? 0 : 6; v.mix = t < 60 ? 1 : 0.7; });
            const double sum = sumOf (s);
            const double* const w = want[ch][q];
            check (sameBits (s.l[1000], w[0]) && sameBits (s.r[4799], w[1]) && sameBits (sum, w[2]),
                   fmt ("drive: %s %s left[1000] %.17g right[4799] %.17g sum %.17g", kNames[ch], kQualities[q], s.l[1000], s.r[4799], sum));
        }

    struct Row { double d; int ch; double gi, cx, cw, ce, co; };
    constexpr Row rows[] = {
        { 3, 0, 4.086595889524861, 0.8911981533522484, 0.030777667956632417, 0, 0 }, { 3, 1, 4.086595889524861, 0.8917549965016496, 0.03177074891215625, 0, 0 },
        { 3, 2, 6.2665706865775, 0.9953367649604384, 0, 0.0021188282943982615, 0.0013870987205277443 }, { 3, 3, 5.009375606514346, 0.8910764829037543, 0.022004915598005655, 0, 0 },
        { 3, 4, 6.996674812672122, 0.8924001494022715, 0.01877556977964498, 0, 0 }, { 60, 0, 778.6847937679698, 0.3131667327371218, 0.07115808514817583, 0, 0 },
        { 60, 1, 778.6847937679698, 0.30633782876995175, 0.09168654016545502, 0, 0 }, { 60, 2, 6.2665706865775, 0.4334844194182709, 0, 0.08105555688256003, 0.05306331784444716 },
        { 60, 3, 954.5168439736404, 0.3134465987259909, 0.07084911334179135, 0, 0 }, { 60, 4, 21.79674731275448, 0.3575952052125451, 0.11566243584178058, 0, 0 } };
    for (const Row& r : rows)
    {
        const engine::DriveCoefs o = engine::driveCoefs (r.ch, { r.d, 0.1, 0.7, 0.3, 1 });
        check (sameBits (o.gi, r.gi) && sameBits (o.cx, r.cx) && sameBits (o.cw, r.cw) && sameBits (o.ce, r.ce) && sameBits (o.co, r.co),
               fmt ("drive: coefs d %g %s gi %.17g cx %.17g cw %.17g ce %.17g co %.17g", r.d, kNames[r.ch], o.gi, o.cx, o.cw, o.ce, o.co));
    }
}

SL_TEST ("engine", driveBypassAndSplits)
{
    section ("Drive: nothing touched while nothing drives; a tick split into any runs gives the same bits");

    const Signal x = pink (12800, 3, 0.2), y = pink (12800, 4, 0.1);
    {
        DriveStage stage;
        stage.prepare (48000);
        Signal l = x, r = y;
        int calls = 0;
        for (int k = 0; k < 12800; k += kCtrl)
        {
            stage.beginTick (tickOf (3, 2, 0, 0.2));
            if (stage.on())
                ++calls;
            stage.process (l.data() + k, r.data() + k, kCtrl, 0);   // even when it is called, it touches nothing
        }
        check (calls == 0 && sameBits (l, x) && sameBits (r, y), fmt ("Drive 0 and not armed: the stage never comes on (%d ticks), both channels bit for bit the input", calls));
    }

    int bad = 0, cases = 0, driven = 0;
    const std::vector<std::vector<int>> patterns { { 1 }, { 7, 3, 11 }, { 31, 1 }, { 5, 32, 13, 2 } };
    for (int ch = 0; ch < 5; ++ch)
        for (int q = 0; q < 3; ++q)
        {
            const auto script = [ch, q] (int t, DriveTick& v)
            {
                v.db = t < 60 ? 0 : t < 150 ? 20 : t < 260 ? 6 : t < 340 ? 0 : 9;
                v.character = t > 200 ? (ch + 1) % 5 : ch;
                v.quality = t > 230 ? (q + 1) % 3 : q;
                v.mix = t > 100 ? 0.6 : 1;
                v.ref = t > 120 ? 0.1 : 0.2;
            };
            const auto played = [&] (const std::vector<int>& splits)
            {
                DriveStage stage;
                stage.prepare (48000);
                Stereo s { x, y };
                play (stage, s.l, s.r, DriveTick(), script, splits);
                return s;
            };
            const Stereo whole = played ({});
            if (sameBits (Signal (whole.l.begin(), whole.l.begin() + 1900), Signal (x.begin(), x.begin() + 1900)) && ! sameBits (whole.l, x))
                ++driven;
            for (const auto& p : patterns)
            {
                const Stereo s = played (p);
                ++cases;
                if (! sameBits (s.l, whole.l) || ! sameBits (s.r, whole.r))
                    ++bad;
            }
        }
    check (bad == 0 && cases == 60 && driven == 15, fmt ("%d cases (everything changing on the way, the stage coming in, going out and coming in again): %d differ", cases, bad));
}

SL_TEST ("engine", driveGoesOutAndCutTicks)
{
    section ("Drive: the stage goes out again, and a tick cut short (Voice::retakePlace)");

    const double sr = 48000;
    const Signal x = saw (sr, 196, 48000);
    const double ref = levelRef (x);
    std::int64_t late = 0;
    int stays = 0;
    double again = -999;
    for (int ch = 0; ch < 5; ++ch)
        for (int q = 0; q < 3; ++q)
        {
            const DriveTick base = tickOf (ch, q, 6, ref);
            const Signal y = run (sr, x, base, [] (int t, DriveTick& v) { v.db = t < 300 ? 6 : 0; });
            std::int64_t e = lengthOf (x);
            while (e > 0 && sameBits (y[at (e - 1)], x[at (e - 1)]))
                --e;
            late = std::max (late, e - 300 * kCtrl);
            const Signal z = run (sr, x, base, [] (int t, DriveTick& v) { v.db = t < 300 ? 6 : 0; v.armed = true; });
            if (q > 0 && sameBits (Signal (z.begin() + 40000, z.end()), Signal (x.begin() + 40000, x.end())))
                ++stays;
            const Signal u = run (sr, x, base, [] (int t, DriveTick& v) { v.db = t < 300 || t >= 335 ? 6 : 0; }), v = run (sr, x, base);
            Signal d (x.size());
            for (std::size_t i = 0; i < d.size(); ++i)
                d[i] = u[i] - v[i];
            again = std::max (again, dB (peak (d, 335 * 32 + 9600 + 24000) / peak (x)));
        }
    check (late <= 27 * 48 && std::abs (static_cast<double> (late) / 48 - 26.0) < 0.2,
           fmt ("drive: the knob goes 6 dB -> 0 under a held note: bit for bit the plain sound from %.1f ms later on (reference 26.0, at most 27)", static_cast<double> (late) / 48));
    check (stays == 0 && again < -60, fmt ("an armed note keeps the stage at 0; a knob that comes back while the stage goes out plays the driven sound again (%.0f dB apart)", again));

    // the tick is cut and a new one begins: the input gain goes on from where its line had got to
    double jump = 0, without = 0, step = 0;
    int cutCount = 0;
    const Signal tone = sine (sr, 220, 38400);
    const auto cutRun = [&] (int ch, bool rule, bool cuts)
    {
        DriveStage stage;
        stage.prepare (sr);
        Signal l = tone, r (38400);
        std::uint32_t seed = 9;
        double last = 0;
        for (int k = 0, t = 0; k < 38400; ++t)
        {
            seed = seed * 1664525u + 1013904223u;
            const int cut = cuts && t % 3 == 1 ? 1 + static_cast<int> (seed % 31u) : kCtrl, n = std::min (cut, 38400 - k);
            DriveTick v = tickOf (ch, 2, t % 40 < 20 ? 0 : 24, t % 120 < 60 ? 0.2 : 0.4);
            v.armed = true;
            v.mix = t % 90 < 45 ? 1 : 0.3;
            stage.beginTick (v);
            stage.process (l.data() + k, r.data() + k, n, 0);
            const double a = stage.tickStart().gi, b = stage.tickEnd().gi;
            if (t > 0)
            {
                double& most = rule ? jump : without;
                most = std::max (most, std::abs (dB (a / last)));
            }
            last = a + (b - a) * n / kCtrl;
            if (n < kCtrl)
                ++cutCount;
            if (n < kCtrl && rule)
                stage.retake (n);
            k += n;
        }
        return l;
    };
    for (const int ch : { 0, 1, 3, 4 })
    {
        const Signal a = cutRun (ch, true, true), b = cutRun (ch, true, false);
        step = std::max (step, maxStep (a, 4800, 38400) / maxStep (b, 4800, 38400));
        cutRun (ch, false, true);
    }
    check (jump < 1e-9 && cutCount > 2500,
           fmt ("drive: a tick cut anywhere while drive, Mix and reference move (%d cuts): the input gain goes on with a step of %.1e dB (at most 1e-9)", cutCount, jump));
    check (without > 1.0, fmt ("negative control: without the rule the input gain steps by %.1f dB", without));
    check (step <= 1.5, fmt ("the largest sample step is %.2f x that of the uncut sound (at most 1.5)", step));
}

SL_TEST ("engine", driveSafe)
{
    section ("Drive: silence, broken input and random settings");

    const double sr = 48000;
    double silent = 0, slowest = 0;
    int broken = 0, bad = 0;
    const double ref = 0.35;
    for (int ch = 0; ch < 5; ++ch)
        for (int q = 0; q < 3; ++q)
        {
            silent = std::max (silent, peak (run (sr, Signal (4800), tickOf (ch, q, 60, 0))));
            Signal x = sine (sr, 1000, 9600);
            std::fill (x.begin() + 4800, x.end(), 0.0);
            const Signal y = run (sr, x, tickOf (ch, q, 24, ref));
            int e = 9599;
            while (e > 4800 && std::abs (y[at (e)]) < 1e-4)
                --e;
            slowest = std::max (slowest, (e - 4800) / 48.0);
            Signal l = sine (sr, 1000, 9600);
            l[4000] = kNan;
            l[4100] = 1e300;
            l[4200] = -kInf;
            Signal r = l;
            DriveStage stage;
            stage.prepare (sr);
            broken += play (stage, l, r, tickOf (ch, q, 24, ref));
            for (const double v : l)
                if (! (std::abs (v) < 1e9))
                    ++bad;
            if (! (peak (l, 6000) > 0.1))
                ++bad;
        }
    check (sameBits (silent, 0.0), fmt ("silence in, silence out at 60 dB with a silent Region (peak %g)", silent));
    check (bad == 0 && broken == 84, fmt ("NaN, 1e300 and infinity in the input: the stage starts again (%d channels, the reference 84) and plays on, %d bad samples", broken, bad));
    check (slowest < 150, fmt ("after a loud 1 kHz note stops dead the output is under -80 dBFS within %.0f ms (reference 100)", slowest));

    double sinOff = 0, powOff = 0;
    for (double u = -400; u <= 400; u += 0.0173)
        sinOff = std::max (sinOff, std::abs (engine::driveSin (u) - std::sin (u)));
    for (double v = -20; v < 20; v += 0.0137)
        powOff = std::max (powOff, std::abs (engine::drivePow2 (v) / std::pow (2.0, v) - 1));
    check (sinOff < 1e-6 && powOff < 1e-12, fmt ("the own sine is within %.1e of the library's, the own 2^x within %.1e", sinOff, powOff));

    // random settings; odd cases hold broken input. Plain and SSE2 play the same.
    Lcg u { 777 };
    const double rates[] = { 44100, 48000, 96000, 192000 }, sizes[] = { 0.0, 1e-310, 1e-6, 0.3, 1.0, 100.0 };
    double worst = 0;
    int unlike = 0, wild = 0, notFinite = 0, cases = 0, hits = 0;
    for (int i = 0; i < 300; ++i, ++cases)
    {
        const double rate = rates[u.word() % 4u], size = sizes[static_cast<std::size_t> (i / 2) % 6u];
        const bool spoil = i % 2 == 1;
        Stereo in { Signal (3200), Signal (3200) };
        for (std::size_t k = 0; k < 3200; ++k)
        {
            in.l[k] = (u() * 2 - 1) * size;
            in.r[k] = k % 700 < 300 ? 0.0 : in.l[k] * 0.5;
        }
        if (spoil)
            for (int k = 0; k < 12; ++k)
            {
                const double values[] = { kNan, kInf, -kInf, 1e300, -1e15, 5e-324, 1e9 };
                const std::size_t where = u.word() % 3200u;
                (u() < 0.5 ? in.l : in.r)[where] = values[u.word() % 7u];
            }
        std::vector<DriveTick> script (100);
        DriveTick v = tickOf (i % 5, i / 5 % 3, u() * 60, 0.2);
        double most = 0;
        for (DriveTick& t : script)
        {
            const double w = u();
            if (w < 0.10)
                v.db = u() < 0.3 ? 0 : u() * 80 - 10;
            else if (w < 0.14)
                v.character = static_cast<int> (u() * 7) - 1;   // also outside the list
            else if (w < 0.18)
                v.quality = static_cast<int> (u() * 5) - 1;
            else if (w < 0.24)
                v.mix = u();
            else if (w < 0.28)
                v.harmonics = u();
            else if (w < 0.32)
                v.autoGain = ! v.autoGain;
            else if (w < 0.40)
                v.ref = u() < 0.2 ? 0 : u();
            else if (w < 0.42)
                v.armed = ! v.armed;
            else if (w < 0.44)
                v.db = v.mix = v.harmonics = v.ref = kNan;
            t = v;
            most = std::max (most, v.ref > 0 ? v.ref : 0.0);
        }
        Stereo out[2] = { in, in };
        int counts[2] {};
        for (std::size_t s = 0; s < 2; ++s)
        {
            DriveStage stage;
            stage.prepare (rate);
            stage.useScalar (s == 0);
            counts[s] = play (stage, out[s].l, out[s].r, v, [&script] (int t, DriveTick& now) { now = script[static_cast<std::size_t> (t)]; }, { 5, 32, 13, 2 });
        }
        hits += counts[0];
        if (counts[0] != counts[1] || (! spoil && (! sameBits (out[0].l, out[1].l) || ! sameBits (out[0].r, out[1].r))))
            ++unlike;
        for (std::size_t k = 0; k < 3200; ++k)
            for (const double* const p : { &out[1].l[k], &out[1].r[k] })
            {
                const double from = p == &out[1].l[k] ? in.l[k] : in.r[k];
                if (! std::isfinite (*p) && std::isfinite (from))
                    ++notFinite;   // a broken sample that comes in while the stage is off stays the voice's business
                if (std::abs (*p) >= 1e9 && ! (std::abs (from) >= 1e9))
                    ++wild;
            }
        if (spoil)
            for (std::size_t k = 0; k < 3200; ++k)   // the NaN's own bits may differ, the numbers may not
                if ((std::isfinite (out[0].l[k]) || std::isfinite (out[1].l[k])) && ! sameBits (out[0].l[k], out[1].l[k]))
                {
                    ++unlike;
                    break;
                }
        if (! spoil)
            worst = std::max (worst, std::max (peak (out[1].l), peak (out[1].r)) / std::max ({ peak (in.l), most, 0.2 }));
    }
    check (unlike == 0 && cases == 300, fmt ("%d random runs: plain and SSE2 differ in %d", cases, unlike));
    check (notFinite == 0 && wild == 0 && hits > 0, fmt ("silent, denormal, loud and broken input: %d samples not finite, %d out of bounds (%d channels started again)", notFinite, wild, hits));
    check (worst < 30 && worst > 0.5, fmt ("without broken input the peak is at most %.1f x the louder of input and level reference (limit 30)", worst));
}

namespace
{
    void driveAllocationCheck()
    {
        section (std::string ("Drive: the audio path allocates nothing (") + alloc::coverage() + ")");

        const Signal x = pink (32, 5, 0.2);
        const engine::DriveLevels tables = levelsOf (x, x);
        DriveStage stage;
        double l[kCtrl] {}, r[kCtrl] {}, sum = 0;
        int ticks = 0;
        alloc::reset();
        {
            const alloc::Scope counting;
            stage.prepare (48000);
            for (int i = 0; i < 6000; ++i)
            {
                for (std::size_t k = 0; k < static_cast<std::size_t> (kCtrl); ++k)
                    l[k] = r[k] = x[k];
                if (i % 1000 == 999)
                    stage.reset();
                if (i % 3000 == 1500)
                    l[7] = kNan;
                DriveTick t = tickOf (i / 40 % 5, i / 90 % 3, i % 400 < 300 ? i % 37 : 0, tables.ref (i % 16, 16));
                t.mix = i % 3 * 0.5;
                stage.beginTick (t);
                const int cut = i % 5 == 2 ? 11 : kCtrl;
                if (stage.on())
                {
                    stage.process (l, r, 5, 0);
                    stage.process (l + 5, r + 5, cut - 5, 5);
                    ++ticks;
                }
                if (cut < kCtrl)
                    stage.retake (cut);
                sum += std::abs (l[3]);
            }
        }
        const alloc::Counts c = alloc::counts();
        check (c.news == 0 && c.deletes == 0, fmt ("0 allocations and 0 frees in %d driven ticks (%lld and %lld)", ticks, c.news, c.deletes));
        check (sum > 0 && ticks > 3000, "and the stage was on for most of them");

        alloc::reset();   // a no-op is not a pass: building the tables does allocate, and is counted
        {
            const alloc::Scope counting;
            const engine::DriveLevels built = levelsOf (x, x);
            sum += built.ref (0, 32);
        }
        check (alloc::counts().news >= 2, "negative control: DriveLevels::build, off the audio thread, is counted");
    }
}

SL_TEST ("engine", driveNoAllocations)
{
    driveAllocationCheck();
}

SL_TEST ("alloc", driveAudioPathNoAllocations)
{
    driveAllocationCheck();
}
