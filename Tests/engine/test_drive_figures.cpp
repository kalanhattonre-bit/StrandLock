// What Drive (M8.6 part D, engine/Drive) sounds like, measured: the rows of docs/shaping/drive-spec.md section 9 that have a
// criterion, and the test sounds of section 11. Every figure is printed with the reference's own (tools/shaping/drive-check.js)
// and held to it as section 11 says: aliasing within 1 dB, the test sounds within 0.1, the rest within 0.2 (half a step more
// where the spec prints whole dB), and to the criterion. Group "drive": too long for the sanitizers, whose job runs
// test_drive.cpp. Times are in group "cpu".

#include "engine/DriveRig.h"
#include "sounds/StarterSounds.h"
#include "support/Check.h"
#include "support/TestRegistry.h"

#include <array>
#include <chrono>
#include <initializer_list>
#include <map>
#include <string>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using namespace sl::test::drive;

    constexpr int kSoft = 0, kTape = 1, kHarmonic = 2, kHard = 3, kFold = 4;

#if defined(_WIN32)
    constexpr bool kGateTimes = true;
#else
    constexpr bool kGateTimes = false;
#endif

    /** A figure against the reference's (within tol) and against its limit. */
    void figure (const std::string& what, double got, double want, double tol, bool withinLimit, const std::string& limit)
    {
        check (std::abs (got - want) <= tol && withinLimit, fmt ("drive: %s: %.2f (reference %.2f, within %.1f; %s)", what.c_str(), got, want, tol, limit.c_str()));
    }

    /** The value furthest from 0 so far, and where it was. */
    struct Furthest
    {
        double v = 0;
        std::string name;
        void see (double x, const std::string& where)
        {
            if (name.empty() || std::abs (x) > std::abs (v))
            {
                v = x;
                name = where;
            }
        }
    };

    struct TestSound
    {
        const char* name;
        Signal x;
        double refDb;   // drive-spec.md section 11, 4
    };

    /** The test sounds of the spec (section 11, 3): one hit in 2 s, a drum loop, a pluck; 96,000 samples at 48 kHz. */
    std::vector<TestSound> testSounds()
    {
        const int n = 96000;
        const double sr = 48000;
        Lcg u { 5 };
        Signal nz (at (n)), one (at (n)), loop (at (n)), pluck (at (n));
        for (double& v : nz)
            v = u() * 2 - 1;
        const auto hit = [&nz] (double t, std::size_t i) { return 0.9 * std::exp (-t / 0.03) * (0.6 * std::sin (2 * kPi * 90 * t) + 0.4 * nz[i]); };
        for (int i = 0; i < n; ++i)
        {
            one[at (i)] = hit (i / sr, at (i));
            loop[at (i)] = hit ((i % 12000) / sr, at (i));
            double s = 0;
            for (int k = 1; k * 196 < 16000; ++k)
                s += std::sin (2 * kPi * k * 196 * i / sr) / k;
            pluck[at (i)] = 0.8 * std::exp (-i / sr / 0.15) * s * 2 / kPi;
        }
        return { { "one hit in 2 s", one, -14.2 }, { "drum loop", loop, -13.9 }, { "pluck", pluck, -13.5 } };
    }
}

SL_TEST ("drive", driveAutoGain)
{
    section ("Drive: Auto Gain on pink noise, every Character, Quality and Mix (within 1.5 dB of the dry RMS)");

    const int n = 1 << 16;
    const Signal x = pink (n, 12, 0.125);
    const double xRef = levelRef (x);
    const auto change = [] (const Signal& y, const Signal& z) { return dB (rms (y, 4800) / rms (z, 4800)); };
    Furthest worst;
    double untouched = 0;
    int cases = 0;
    for (int ch = 0; ch < 5; ++ch)
    {
        std::string line;
        for (const double level : { -30.0, -18.0, -6.0 })
        {
            const Signal z = pink (n, 11, std::pow (10.0, level / 20));
            const double ref = levelRef (z);
            for (const double db : { 0.0, 1.0, 3.0, 12.0, 24.0, 36.0, 60.0 })
            {
                const double d = change (run (48000, z, tickOf (ch, 2, db, ref)), z);
                worst.see (d, fmt ("%s %g dB at %g dBFS", kNames[ch], db, level));
                if (db < 0.5)
                    untouched = std::max (untouched, std::abs (d));
                line += fmt (" %.2f", d);
                ++cases;
            }
            line += " |";
        }
        note (fmt ("drive: %s, -30 | -18 | -6 dBFS, drive 0 1 3 12 24 36 60:%s", kNames[ch], line.c_str()));
    }
    figure (fmt ("the worst of %d cases on pink noise, dB (%s)", cases, worst.name.c_str()), std::abs (worst.v), 1.24, 0.2, std::abs (worst.v) <= 1.5 && untouched < 1e-9, "at most 1.5, and 0 at drive 0");

    Furthest rates;
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
        for (int q = 0; q < 3; ++q)
            for (int ch = 0; ch < 5; ++ch)
                for (const double mix : { 0.5, 1.0 })
                    for (const double db : { 12.0, 24.0, 36.0, 60.0 })
                    {
                        DriveTick t = tickOf (ch, q, db, xRef);
                        t.mix = mix;
                        rates.see (change (run (sr, x, t), x), fmt ("%g kHz %s %s %g dB Mix %g %%", sr / 1000, kQualities[q], kNames[ch], db, mix * 100));
                    }
    figure (fmt ("360 cases at 44.1, 48 and 96 kHz, every Quality, Mix 50 and 100 %%, dB (%s)", rates.name.c_str()), std::abs (rates.v), 1.49, 0.2, std::abs (rates.v) <= 1.5, "at most 1.5");

    Furthest mixes, harm;
    for (int ch = 0; ch < 5; ++ch)
        for (const double mix : { 0.25, 0.75 })
            for (const double db : { 2.0, 12.0, 36.0 })
            {
                DriveTick t = tickOf (ch, 2, db, xRef);
                t.mix = mix;
                mixes.see (change (run (48000, x, t), x), kNames[ch]);
            }
    for (const double h : { 0.0, 0.25, 0.75, 1.0 })
        for (const double db : { 12.0, 36.0, 60.0 })
        {
            DriveTick t = tickOf (kHarmonic, 2, db, xRef);
            t.harmonics = h;
            harm.see (change (run (48000, x, t), x), fmt ("%g", h));
        }
    figure ("Mix 25 and 75 %, dB", std::abs (mixes.v), 0.90, 0.2, std::abs (mixes.v) <= 1.5, "at most 1.5");
    figure ("Harmonic at every Harmonics, dB", std::abs (harm.v), 0.35, 0.2, std::abs (harm.v) <= 1.5, "at most 1.5");

    double up = -99, top = 0;
    for (int ch = 0; ch < 5; ++ch)
    {
        std::string line;
        for (const double db : { 3.0, 12.0, 24.0, 36.0, 60.0 })
        {
            DriveTick t = tickOf (ch, 2, db, xRef);
            t.autoGain = false;
            const Signal y = run (48000, x, t);
            const double d = change (y, x);
            up = std::max (up, d);
            top = std::max (top, peak (y) / xRef);
            line += fmt (" %.1f", d);
        }
        note (fmt ("drive: Auto Gain off, %s: louder by%s dB at drive 3 12 24 36 60", kNames[ch], line.c_str()));
    }
    figure ("Auto Gain off, louder by at most, dB", up, 11.2, 0.2, up <= 14, "at most 14");
    figure ("Auto Gain off, the peak over the level reference, dB", dB (top), 20.7, 0.2, true, "bounded");
}

SL_TEST ("drive", driveLevelOnSounds)
{
    section ("Drive: the level on hits, a loop, a pluck and the starter sounds (Auto Gain on, 2x)");

    constexpr double dbs[] = { 3, 12, 24, 36, 60 };
    constexpr double want[3][5][5] = {
        { { -0.21, -1.08, -0.56, 0.46, 2.53 }, { -0.25, -1.21, -0.31, 0.91, 3.22 }, { 0.00, -0.08, -0.28, -0.56, -0.82 }, { -0.22, -1.22, -0.20, 1.06, 3.07 }, { -0.23, -1.49, -0.99, -0.81, -0.50 } },
        { { -0.21, -1.10, -0.55, 0.50, 2.59 }, { -0.22, -1.08, -0.18, 1.07, 3.36 }, { 0.02, 0.11, 0.06, -0.13, -0.42 }, { -0.23, -1.26, -0.16, 1.11, 3.13 }, { -0.24, -1.52, -0.99, -0.82, -0.49 } },
        { { -0.12, -0.92, -0.44, 0.60, 2.74 }, { -0.10, -0.18, 1.04, 2.50, 5.02 }, { -0.02, -0.28, -0.57, -0.83, -0.93 }, { -0.13, -1.11, -0.06, 1.23, 3.30 }, { -0.19, -1.42, -0.82, -0.61, -0.17 } }
    };
    const std::vector<TestSound> made = testSounds();
    std::map<std::string, Furthest> seen;
    /* the change of the RMS of both channels, dB; group + "36", "60" and "peak" keep the furthest */
    const auto measured = [&seen] (const std::string& group, const std::string& name, double sr, const Signal& l, const Signal& r, double ref, int ch, double db)
    {
        DriveStage stage;
        stage.prepare (sr);
        Signal a = l, b = r;
        play (stage, a, b, tickOf (ch, 1, db, ref));
        const double d = dB (std::hypot (rms (a), rms (b)) / std::hypot (rms (l), rms (r)));
        const std::string id = fmt ("%s, %s %g dB", name.c_str(), kNames[ch], db);
        seen[group + (db > 36 ? "60" : "36")].see (d, id);
        seen[group + "peak"].see (std::min (0.0, dB (std::max (peak (a), peak (b)) / std::max (peak (l), peak (r)))), id);
        return d;
    };
    for (std::size_t s = 0; s < made.size(); ++s)
    {
        const TestSound& t = made[s];
        const double ref = levelRef (t.x);
        figure (fmt ("%s, the level reference, dBFS", t.name), dB (ref), t.refDb, 0.05 + 0.05, true, "0.05, and half a step");
        for (int ch = 0; ch < 5; ++ch)
        {
            std::string line;
            double off = 0;
            for (std::size_t k = 0; k < 5; ++k)
            {
                const double d = measured (s == 2 ? "p" : "h", t.name, 48000, t.x, t.x, ref, ch, dbs[k]);
                off = std::max (off, std::abs (d - want[s][ch][k]));
                line += fmt (" %.2f", d);
            }
            check (off <= 0.1, fmt ("drive: %s, %s, RMS change at 3 12 24 36 60 dB:%s (at most %.3f dB from the reference, limit 0.1)", t.name, kNames[ch], line.c_str(), off));
        }
    }
    int starters = 0;
    for (const auto id : { sounds::StarterId::sawopen, sounds::StarterId::saw, sounds::StarterId::square, sounds::StarterId::pad, sounds::StarterId::vowel,
                           sounds::StarterId::pluck, sounds::StarterId::beat, sounds::StarterId::noise })
    {
        const sounds::StarterSound sound = sounds::makeStarterSound (id, 1);
        const Signal l (sound.left.begin(), sound.left.end()), r (sound.right.begin(), sound.right.end());
        const double ref = levelRef (l, r);
        const auto n = static_cast<std::ptrdiff_t> (std::min<std::size_t> (88200, l.size()));
        const Signal a (l.begin(), l.begin() + n), b (r.begin(), r.begin() + n);
        std::string line;
        for (int ch = 0; ch < 5; ++ch)
        {
            line += fmt ("  %s", kNames[ch]);
            for (const double db : dbs)
                line += fmt (" %.1f", measured (id == sounds::StarterId::square ? "q" : "s", fmt ("starter %d", static_cast<int> (id)), 44100, a, b, ref, ch, db));
        }
        note (fmt ("drive: starter %d, reference %.1f dBFS:%s", static_cast<int> (id), dB (ref), line.c_str()));
        ++starters;
    }
    check (starters == 8, "all eight starter sounds were measured");
    const auto say = [&seen] (const char* key, double ref, double limit, const char* what)
    {
        const Furthest& f = seen[key];
        figure (fmt ("%s, dB (%s)", what, f.name.c_str()), f.v, ref, 0.2, std::abs (f.v) <= limit, fmt ("limit %g", limit));
    };
    say ("h36", -1.5, 2, "one hit and the drum loop, 3 to 36 dB, RMS");
    say ("h60", 3.4, 3.5, "the same at 60 dB, RMS");
    say ("hpeak", -7.0, 8, "the same, how far the loudest peak comes down");
    say ("p36", 2.5, 3, "the pluck, 3 to 36 dB, RMS");
    say ("p60", 5.0, 5.5, "the pluck at 60 dB, RMS");
    say ("s36", 3.6, 4, "the starter sounds without Square, 3 to 36 dB, RMS");
    say ("s60", 3.9, 4.5, "the same at 60 dB, RMS");
    say ("q36", -1.7, 3.5, "Square, 3 to 36 dB, RMS");
    say ("q60", -5.4, 6.5, "Square at 60 dB, RMS");

    // the pluck's tail, 1 to 1.5 s in
    const Signal& p = made[2].x;
    const double pRef = levelRef (p);
    struct Tail { int ch; double db, want; };
    for (const Tail& t : { Tail { kSoft, 24, 10.5 }, Tail { kSoft, 36, 18.9 }, Tail { kHard, 36, 20.3 }, Tail { kHard, 60, 39.3 } })
        figure (fmt ("the pluck's tail on %s at %g dB comes up by, dB", kNames[t.ch], t.db),
                dB (rms (run (48000, p, tickOf (t.ch, 1, t.db, pRef)), 48000, 72000) / rms (p, 48000, 72000)), t.want, 0.2, true, "known, accepted");

    // Play pressed half a second into a note
    const int sr = 44100;
    Signal note220 = sine (sr, 220, 3 * sr, 0.8);
    for (int i = 0; i < 3 * sr; ++i)
        note220[at (i)] *= std::exp (-i / (0.5 * sr));
    const double nRef = levelRef (Signal (note220.begin(), note220.begin() + sr));
    const std::int64_t from = 32 * 690;
    const Signal whole = run (sr, note220, tickOf (kSoft, 2, 24, nRef)), chased = run (sr, Signal (note220.begin() + from, note220.end()), tickOf (kSoft, 2, 24, nRef));
    const auto apart = [&] (double t)
    {
        double s = 0;
        for (auto i = static_cast<std::int64_t> (std::floor (t * sr)); static_cast<double> (i) < (t + 0.02) * sr; ++i)
            s = std::max (s, std::abs (whole[at (from + i)] - chased[at (i)]));
        return dB (s / rms (whole, from, from + 4410));
    };
    const double soon = apart (0.005), later = apart (0.3);
    check (soon < -30 && later < -60 && soon > -45, fmt ("drive: Play pressed inside the note: %.0f dB apart after 5 ms (reference -32, limit -30), %.0f dB after 0.3 s (reference -193, limit -60)", soon, later));

    DriveTick quiet = tickOf (kHard, 2, 60, 0);
    quiet.autoGain = false;
    const double floorPeak = dB (peak (run (sr, pink (sr, 9, 0.1), quiet)));
    figure ("a silent Region, Hard at 60 dB, Auto Gain off, noise at -20 dBFS: the peak, dBFS", floorPeak, -43, 0.7, floorPeak <= dB (0.001 / 0.38 * 3), "held by the -60 dBFS floor");

    // the tables between their points, and silence round a sound
    const Signal a = pink (10000, 5, 0.1), b = pink (10000, 6, 0.2);
    const engine::DriveLevels tables = levelsOf (a, b);
    const auto exact = [&] (std::int64_t first, std::int64_t last)
    {
        double s = 0, m = 0;
        for (std::int64_t i = first; i < last; ++i)
        {
            s += (a[at (i)] * a[at (i)] + b[at (i)] * b[at (i)]) / 2;
            m += (std::abs (a[at (i)]) + std::abs (b[at (i)])) / 2;
        }
        return s / (1.2533141373155003 * m);
    };
    const double onPoints = std::abs (tables.ref (1024, 8192) / exact (1024, 9216) - 1), between = std::abs (dB (tables.ref (1000, 6000) / exact (1000, 7000)));
    Signal padded (80000);
    std::copy (a.begin(), a.end(), padded.begin() + 5000);
    const double wide = std::abs (dB (levelRef (padded) / levelRef (a))), oneSide = std::abs (dB (levelRef (a, Signal (10000)) / levelRef (a)));
    check (tables.entries() == 41 && onPoints < 1e-12 && between < 0.1 && wide < 1e-9 && oneSide < 1e-9,
           fmt ("drive: the level tables: at their points within %.1e, between them %.4f dB off; silence round the sound moves it %.1e dB, one silent channel %.1e dB", onPoints, between, wide, oneSide));
}

SL_TEST ("drive", driveHarmonics)
{
    section ("Drive: the harmonics of the five Characters, Harmonic's even and odd, no DC");

    const double sr = 48000;
    const int n = 80000;
    const Signal si = sine (sr, 110, n);
    const double siRef = levelRef (si);
    constexpr double want[2][5][8] = {   // harmonics 2 to 9 of a 110 Hz sine against the 1st; -120: under -100
        { { -120, -18, -120, -31, -120, -44, -120, -56 }, { -21, -18, -32, -31, -43, -44, -54, -56 }, { -14, -14, -23, -23, -40, -39, -64, -61 },
          { -120, -14, -120, -32, -120, -32, -120, -35 }, { -120, -18, -120, -47, -120, -83, -120, -120 } },
        { { -120, -12, -120, -19, -120, -24, -120, -30 }, { -25, -12, -29, -19, -32, -24.5, -36, -30 }, { -7, -8, -17, -17, -34, -33, -58, -55 },
          { -120, -10, -120, -15, -120, -19, -120, -23 }, { -120, -6, -120, -26, -120, -53, -120, -86 } }
    };
    std::array<std::array<Signal, 5>, 2> heard;
    for (std::size_t d = 0; d < 2; ++d)
        for (std::size_t ch = 0; ch < 5; ++ch)
        {
            const double db = d == 0 ? 12 : 24;
            const Signal h = harmonics (run (sr, si, tickOf (static_cast<int> (ch), 2, db, siRef)), sr, 110, 9, 9000);
            std::string line;
            double off = 0;
            for (std::size_t k = 1; k < 9; ++k)
            {
                const double v = h[k] - h[0], w = want[d][ch][k - 1];
                heard[d][ch].push_back (std::max (-60.0, v));
                line += fmt (" %.0f", std::max (-120.0, v));
                off = std::max (off, w < -100 ? (v < -100 ? 0.0 : 99.0) : std::abs (v - w));
            }
            check (off <= 1.0, fmt ("drive: %s at %g dB, harmonics 2 to 9 of a 110 Hz sine:%s dB (at most %.1f from the reference's whole numbers, limit 1)", kNames[ch], db, line.c_str(), off));
        }
    double least = 1e9;
    std::string who;
    for (std::size_t d = 0; d < 2; ++d)
        for (std::size_t p = 0; p < 5; ++p)
            for (std::size_t q = p + 1; q < 5; ++q)
            {
                double most = 0;
                for (std::size_t k = 0; k < 8; ++k)
                    most = std::max (most, std::abs (heard[d][p][k] - heard[d][q][k]));
                if (most < least)
                {
                    least = most;
                    who = fmt ("%s and %s at %d dB", kNames[p], kNames[q], d == 0 ? 12 : 24);
                }
            }
    figure (fmt ("every pair of Characters differs in some harmonic by, dB (%s)", who.c_str()), least, 6.2, 0.2, least >= 6, "at least 6");

    const Signal x = sine (sr, 200, n);
    const double xRef = levelRef (x);
    for (const double h : { 0.0, 1.0 })
        for (const double db : { 6.0, 12.0, 24.0, 36.0, 60.0 })
        {
            DriveTick t = tickOf (kHarmonic, 2, db, xRef);
            t.harmonics = h;
            const Signal a = harmonics (run (sr, x, t), sr, 200, 5, 9000);
            const auto power = [&a] (std::size_t k) { return std::pow (10.0, a[k] / 10); };
            const double r = 10 * std::log10 ((power (1) + power (3)) / (power (2) + power (4)));
            check (h > 0.5 ? r <= -20 : r >= 20, fmt ("drive: Harmonic, 200 Hz sine, %g dB, Harmonics %g %%: 2nd + 4th over 3rd + 5th %.0f dB (%s; the reference 115 or more)",
                                                     db, h * 100, r, h > 0.5 ? "at most -20" : "at least 20"));
        }

    const Signal sa = saw (sr, 110, n);
    Signal pulse (at (n)), tremolo = sa;
    for (int i = 0; i < n; ++i)
    {
        pulse[at (i)] = std::fmod (i * 110 / sr, 1.0) < 0.15 ? 0.6 : -0.6 * 0.15 / 0.85;
        tremolo[at (i)] *= 1 + 0.5 * std::sin (2 * kPi * 3 * i / sr);
    }
    double dc = -999;
    for (const Signal* s : std::initializer_list<const Signal*> { &x, &pulse, &sa, &tremolo })
    {
        const double ref = levelRef (*s), dry = mean (*s, 24000, 72000);
        for (int ch = 0; ch < 5; ++ch)
            for (const double h : { 0.0, 1.0 })
                for (const double db : { 12.0, 36.0, 60.0 })
                {
                    if (ch != kHarmonic && h > 0.5)
                        continue;   // Harmonics moves nothing there
                    DriveTick t = tickOf (ch, 2, db, ref);
                    t.harmonics = h;
                    const Signal y = run (sr, *s, t);
                    dc = std::max (dc, dB ((mean (y, 24000, 72000) - dry) / rms (y)));
                }
    }
    figure ("DC left after 0.5 s against the RMS, dB", dc, -70, 0.7, dc < -50, "under -50");

    Signal loud = x;
    for (double& v : loud)
        v *= 100;
    double blow = 0;
    for (const double h : { 0.0, 0.5, 1.0 })
        for (const double db : { 24.0, 60.0 })
        {
            DriveTick t = tickOf (kHarmonic, 2, db, xRef);
            t.harmonics = h;
            blow = std::max (blow, peak (run (sr, loud, t)) / peak (loud));
        }
    check (blow < 1.01 && std::abs (blow - 0.76) < 0.02, fmt ("drive: Harmonic with a signal 40 dB above the level reference: the peak is at most %.2f x the input's (reference 0.76)", blow));
}

SL_TEST ("drive", driveAliasing)
{
    section ("Drive aliasing: the stage alone, the reference at the test tone's level, energy off the harmonic lines (Hard, 24 dB, 5 kHz, 4x: at most -60 dB)");

    struct Row
    {
        double sr;
        bool isSaw;
        double hard[3];         // Hard at 24 dB: 4x, 2x, Off
        double others[4][2];    // Soft, Tape, Harmonic, Fold at 24 dB: 4x, 2x (whole dB)
        double pushed[3];       // Hard 4x at 12, 36, 60 dB (whole dB)
    };
    constexpr Row rows[] = {
        { 44100, false, { -66.4, -55.0, -13.7 }, { { -91, -60 }, { -73, -46 }, { -88, -87 }, { -95, -95 } }, { -75, -52, -46 } },
        { 44100, true, { -67.2, -44.2, -18.5 }, { { -73, -49 }, { -63, -48 }, { -93, -37 }, { -91, -51 } }, { -72, -55, -50 } },
        { 48000, false, { -67.8, -51.6, -13.9 }, { { -91, -56 }, { -76, -47 }, { -90, -88 }, { -96, -96 } }, { -77, -58, -47 } },
        { 48000, true, { -68.6, -45.0, -18.6 }, { { -74, -50 }, { -62, -48 }, { -93, -39 }, { -92, -55 } }, { -73, -56, -52 } },
        { 96000, false, { -80.6, -55.2, -26.2 }, { { -90, -83 }, { -89, -66 }, { -90, -90 }, { -91, -91 } }, { -85, -66, -53 } },
        { 96000, true, { -72.3, -53.6, -23.6 }, { { -88, -60 }, { -76, -54 }, { -86, -85 }, { -87, -87 } }, { -81, -63, -57 } }
    };
    for (const Row& row : rows)
    {
        const auto start = static_cast<std::int64_t> (std::floor (0.5 * row.sr));
        const int n = static_cast<int> (start) + 65536;
        const double f0 = row.isSaw ? 1987 : 5000;
        const Signal x = row.isSaw ? saw (row.sr, f0, n) : sine (row.sr, f0, n);
        const double ref = levelRef (x);
        const std::string id = fmt ("%g kHz, %s", row.sr / 1000, row.isSaw ? "1987 Hz saw" : "5 kHz sine");
        const auto off = [&] (int ch, int q, double db) { return offLinesDb (run (row.sr, x, tickOf (ch, q, db, ref)), row.sr, f0, start, 16); };
        const double h4 = off (kHard, 2, 24), h2 = off (kHard, 1, 24), h0 = off (kHard, 0, 24);
        figure (id + ", Hard 24 dB, 4x, dB", h4, row.hard[0], 1, row.isSaw || h4 <= -63, row.isSaw ? "printed" : "at most -60, with 3 to spare");
        figure (id + ", Hard 24 dB, 2x, dB", h2, row.hard[1], 1, true, "printed");
        figure (id + ", Hard 24 dB, Off, dB", h0, row.hard[2], 1, true, "printed");
        std::string line;
        double most = 0;
        for (std::size_t k = 0; k < 4; ++k)
        {
            constexpr int others[] = { kSoft, kTape, kHarmonic, kFold };
            const double a = off (others[k], 2, 24), b = off (others[k], 1, 24);
            most = std::max ({ most, std::abs (a - row.others[k][0]), std::abs (b - row.others[k][1]) });
            line += fmt (" %s %.1f / %.1f", kNames[others[k]], a, b);
        }
        for (std::size_t k = 0; k < 3; ++k)
        {
            const double db = k == 0 ? 12 : k == 1 ? 36 : 60, a = off (kHard, 2, db);
            most = std::max (most, std::abs (a - row.pushed[k]));
            line += fmt (", Hard 4x %g dB %.1f", db, a);
        }
        check (most <= 1.5, fmt ("drive: %s, 4x / 2x at 24 dB:%s (at most %.1f dB from the reference's whole numbers, limit 1.5)", id.c_str(), line.c_str(), most));
    }
}

SL_TEST ("drive", driveFlatness)
{
    section ("Drive: the response just above drive 0 (an impulse, 0.05 dB of drive; within 0.5 dB up to 16 kHz)");

    const double want[3][2] = { { 0.314, 0.021 }, { 0.226, 0.015 }, { 0.015, 0.001 } };
    const double rates[] = { 44100, 48000, 96000 };
    constexpr int n = 16384;
    for (std::size_t s = 0; s < 3; ++s)
        for (int q = 1; q < 3; ++q)
        {
            const double sr = rates[s];
            double worst = 0;
            for (int ch = 0; ch < 5; ++ch)
            {
                Signal x (at (n));
                x[64] = 1e-3;
                const Signal y = run (sr, x, tickOf (ch, q, 0.05, 0.25));
                std::vector<std::complex<double>> a (at (n));
                for (std::size_t i = 0; i < a.size(); ++i)
                    a[i] = { y[i], 0.0 };
                measure::fft (a);
                for (int f = 20; f <= 16000; f += 20)
                    worst = std::max (worst, std::abs (dB (std::abs (a[static_cast<std::size_t> (std::floor (f * n / sr + 0.5))]) / 1e-3)));
            }
            const double ref = want[s][q - 1];
            check (std::abs (worst - ref) < 0.01 && worst <= 0.5, fmt ("drive: %g kHz %s: within %.3f dB from 20 Hz to 16 kHz (reference %.3f, at most 0.5)", sr / 1000, kQualities[q], worst, ref));
        }
}

SL_TEST ("drive", driveFeel)
{
    section ("Drive: a struck note keeps its attack at a little drive; the push of a lopsided wave; bright and dark noise");

    const double sr = 48000;
    const int n = 96000, m = 9600;
    std::vector<TestSound> made = testSounds();
    Signal piano (at (n));
    for (int k = 1; k <= 24; ++k)
    {
        const double f = 130.8 * k * std::sqrt (1 + 0.0004 * k * k), a = 0.5 / k, tau = 1.2 / (1 + 0.15 * k);
        for (int i = 0; i < n; ++i)
        {
            const double t = i / sr;
            piano[at (i)] += a * std::exp (-t / tau) * std::sin (2 * kPi * f * t);
        }
    }
    struct Struck { const char* name; const Signal* x; };
    double at3 = 0, at6 = 0, fold6 = 0;
    for (const auto& [name, x] : { Struck { "piano-like note", &piano }, Struck { "pluck", &made[2].x }, Struck { "one hit", &made[0].x } })
    {
        const double ref = levelRef (*x), top = peak (*x, 0, m);
        const Signal head (x->begin(), x->begin() + m);
        std::string line;
        for (int ch = 0; ch < 5; ++ch)
        {
            line += fmt (" | %s", kNames[ch]);
            for (const int db : { 1, 3, 6, 9, 12 })
            {
                const double d = dB (peak (run (sr, head, tickOf (ch, 1, db, ref))) / top);
                if (db == 3)
                    at3 = std::min (at3, d);
                if (db == 6)
                    (ch == kFold ? fold6 : at6) = std::min (ch == kFold ? fold6 : at6, d);
                line += fmt (" %.1f", d);
            }
        }
        note (fmt ("drive: %s, first peak against dry at 1 3 6 9 12 dB%s", name, line.c_str()));
    }
    figure ("a struck note's first peak at 3 dB, down by, dB", -at3, 1.6, 0.2, at3 > -2, "at most 2");
    figure ("the same at 6 dB", -at6, 3.4, 0.2, at6 > -4, "at most 4");
    figure ("the same on Fold at 6 dB", -fold6, 6.9, 0.2, fold6 > -8, "at most 8");

    Signal pulse (14400), voice (14400);
    for (int i = 0; i < 14400; ++i)
    {
        pulse[at (i)] = 0.3 * (std::fmod (i * 137 / sr, 1.0) < 0.15 ? 0.85 : -0.15);
        const double p = 2 * kPi * 150 * i / sr;
        voice[at (i)] = 0.2 * (std::sin (p) + 0.6 * std::sin (2 * p + 1.2) + 0.4 * std::sin (3 * p + 2));
    }
    const auto push = [&] (const Signal& x, int ch, std::int64_t length)
    {
        const Signal y = run (sr, x, tickOf (ch, 1, 24, levelRef (x)));
        return dB (mean (y, 960, 960 + length) / rms (y, 960, 960 + length));
    };
    const auto periods = static_cast<std::int64_t> (std::floor (10 * sr / 137 + 0.5));
    double pulsed = -999, folded = -999, voiced = -999;
    for (int ch = 0; ch < 5; ++ch)
    {
        const double a = push (pulse, ch, periods), b = push (voice, ch, 3200);
        (ch == kFold ? folded : pulsed) = std::max (ch == kFold ? folded : pulsed, a);
        voiced = std::max (voiced, b);
    }
    figure ("the push of a 15 % pulse at 24 dB, from 20 ms on, dB of the RMS", pulsed, -24, 0.7, pulsed < -18, "under -18");
    figure ("the same on Fold", folded, -14, 0.7, folded < -12, "under -12");
    figure ("the same for a voice-like wave", voiced, -28, 0.7, voiced < -26, "under -26");

    Lcg u { 9 };
    Signal white (48000), brown (48000);
    for (double& v : white)
        v = 0.2 * (u.word() / 2147483648.0 - 1);
    double s = 0;
    for (double& v : brown)
    {
        s = 0.9975 * s + (u.word() / 2147483648.0 - 1);
        v = 0.01 * s;
    }
    constexpr double want[2][2][4] = { { { -0.6, -1.2, -1.5, -1.9 }, { -1.4, -3.3, -4.0, -4.4 } }, { { -1.5, -2.2, -2.0, -1.8 }, { -1.3, -1.3, -0.4, 0.1 } } };
    for (std::size_t w = 0; w < 2; ++w)
    {
        const Signal& x = w == 0 ? white : brown;
        const double ref = levelRef (x);
        std::string line;
        double off = 0;
        for (int ch = 0; ch < 5; ++ch)
        {
            line += fmt (" | %s", kNames[ch]);
            for (std::size_t k = 0; k < 4; ++k)
            {
                const double d = dB (rms (run (sr, x, tickOf (ch, 1, k == 0 ? 6 : 12.0 * static_cast<double> (k), ref))) / rms (x));
                line += fmt (" %.1f", d);
                if (ch <= kTape)
                    off = std::max (off, std::abs (d - want[w][ch][k]));
            }
        }
        check (off <= 0.2, fmt ("drive: %s noise, RMS at 6 12 24 36 dB%s (Soft and Tape at most %.2f dB from the reference, limit 0.2)", w == 0 ? "white" : "brown", line.c_str(), off));
    }
}

SL_TEST ("drive", drivePeaksAtZero)
{
    section ("Drive: a note with a Drive lane, where the lane is 0 (the stage on, total 0: flat in level, not in peaks)");

    const double sr = 48000;
    const Signal played[] = { saw (sr, 196, 96000), testSounds()[1].x, pink (96000, 8, 0.1) };
    const char* const names[] = { "saw", "drum loop", "pink noise" };
    constexpr double want[3][2] = { { 1.74, 1.83 }, { 1.33, 1.24 }, { -0.54, 0.30 } };
    for (std::size_t s = 0; s < 3; ++s)
        for (int q = 1; q < 3; ++q)
        {
            const Signal& x = played[s];
            DriveTick t = tickOf (kSoft, q, 0, levelRef (x));
            t.armed = true;
            const Signal y = run (sr, x, t);
            const double p = dB (peak (y, 4800) / peak (x, 4800)), r = dB (rms (y, 4800) / rms (x, 4800));
            figure (fmt ("%s, %s, peaks over the plain sound, dB (RMS %.2f)", names[s], kQualities[q], r), p, want[s][q - 1], 0.2, p <= 2.5 && std::abs (r) <= 0.06, "at most 2.5, RMS within 0.06");
        }
}

SL_TEST ("drive", driveSteps)
{
    section ("Drive: no step larger than 1.5 x the largest step around it, at any change of any setting");

    const double sr = 48000;
    const int from = 300, n = 32 * 700;
    const std::int64_t k0 = from * 32;
    int cases = 0;
    std::map<std::string, Furthest> groups;
    Furthest worst;
    const auto test = [&] (const char* group, const std::string& id, const Signal& y)
    {
        const double s = maxStep (y, k0 - 8, k0 + 32 * 25), a = std::max (maxStep (y, k0 - 4800, k0 - 8), maxStep (y, k0 + 32 * 60, k0 + 32 * 60 + 4800));
        ++cases;
        groups[group].see (s / a, id);
        worst.see (s / a, std::string (group) + ", " + id);
    };
    for (const double f : { 110.0, 440.0, 1000.0 })
        for (const double phase : { 0.0, 1.2 })
        {
            const Signal x = sine (sr, f, n, 0.5, phase);
            const double ref = levelRef (x);
            for (int ch = 0; ch < 5; ++ch)
                for (int q = 0; q < 3; ++q)
                    for (const bool autoGain : { true, false })
                    {
                        DriveTick b = tickOf (ch, q, 18, ref);
                        b.autoGain = autoGain;
                        DriveTick armed = b;
                        armed.armed = true;
                        const std::string id = fmt ("%g Hz %s %s Auto Gain %s", f, kNames[ch], kQualities[q], autoGain ? "on" : "off");
                        for (const double db : { 3.0, 24.0, 60.0 })
                        {
                            const auto rises = [db, from] (int t, DriveTick& v) { v.db = t < from ? 0 : db; };
                            const int goes = from - 28 - static_cast<int> (std::ceil (db / 2));
                            test ("drive starts inside the note", id + fmt (" %g dB", db), run (sr, x, b, rises));
                            test ("the lane leaves 0", id + fmt (" %g dB", db), run (sr, x, armed, rises));
                            test ("the lane reaches 0", id + fmt (" %g dB", db), run (sr, x, armed, [db, from] (int t, DriveTick& v) { v.db = t < from ? db : 0; }));
                            test ("the stage goes out", id + fmt (" %g dB", db), run (sr, x, b, [db, goes] (int t, DriveTick& v) { v.db = t < goes ? db : 0; }));
                        }
                        DriveTick driven = b;
                        driven.db = 24;
                        if (autoGain)
                        {
                            for (int c = 0; c < 5; ++c)
                                if (c != ch)
                                    test ("Character", id + " -> " + kNames[c], run (sr, x, b, [ch, c, from] (int t, DriveTick& v) { v.character = t < from ? ch : c; }));
                            for (int o = 0; o < 3; ++o)
                                if (o != q)
                                    test ("Quality", id + " -> " + kQualities[o], run (sr, x, b, [q, o, from] (int t, DriveTick& v) { v.quality = t < from ? q : o; }));
                            test ("Auto Gain", id, run (sr, x, driven, [from] (int t, DriveTick& v) { v.autoGain = t < from; }));
                            test ("Mix", id, run (sr, x, driven, [from] (int t, DriveTick& v) { v.mix = t < from ? 0 : 1; }));
                            if (ch == kHarmonic)
                                test ("Harmonics", id, run (sr, x, driven, [from] (int t, DriveTick& v) { v.harmonics = t < from ? 0 : 1; }));
                        }
                        test ("the level reference", id + " / 10", run (sr, x, b, [from] (int t, DriveTick& v) { v.ref = t < from ? 0.35 : 0.035; }));
                        test ("the level reference", id + " x 10", run (sr, x, b, [from] (int t, DriveTick& v) { v.ref = t < from ? 0.035 : 0.35; }));
                    }
        }
    for (const auto& [name, f] : groups)
        note (fmt ("drive: %s: largest %.2f (%s)", name.c_str(), f.v, f.name.c_str()));
    check (cases == 3258 && groups.size() == 10, fmt ("3258 changes in 10 groups (%d in %zu)", cases, groups.size()));
    figure (fmt ("the largest step at a change, x the largest around it (%s)", worst.name.c_str()), worst.v, 1.15, 0.05, worst.v <= 1.5, "at most 1.5");

    Furthest start;
    for (const double attack : { 0.5, 8.0 })
        for (const double f : { 110.0, 440.0, 1000.0 })
            for (const double phase : { 0.0, 0.8, kPi / 2 })
            {
                const Signal x = sine (sr, f, 9600, 0.5, phase);
                const double ref = levelRef (x);
                for (int ch = 0; ch < 5; ++ch)
                    for (int q = 0; q < 3; ++q)
                        for (const double db : { 12.0, 36.0 })
                        {
                            Signal y = run (sr, x, tickOf (ch, q, db, ref));
                            for (int i = 0; i < 9600; ++i)
                                y[at (i)] *= std::min (1.0, (i + 1) / (attack * 48));
                            const double r = maxStep (y, 1, 600) / std::max (maxStep (y, 4800, 9600), peak (y, 4800, 9600) / (attack * 48));
                            start.see (r, fmt ("%s %s %g Hz, attack %g ms, %g dB", kNames[ch], kQualities[q], f, attack, db));
                        }
            }
    figure (fmt ("a note's start, also cut in at a peak of the wave, x the settled sound's (%s)", start.name.c_str()), start.v, 1.35, 0.05, start.v <= 1.5, "at most 1.5");
}

SL_TEST ("cpu", driveCpu)
{
    section ("CPU: the Drive stage alone, ns per stereo sample; 16 driven voices (printed; the goal at 4x and 96 kHz is a third of a core)");

    const int n = 96000;
    const Signal x = pink (n, 2, 0.2);
    const double ref = levelRef (x);
    double sink = 0, most = 0;
    const auto cost = [&] (double sr, int ch, int q, bool scalar, bool changing)
    {
        double best = 1e300;
        Signal l (x.size()), r (x.size());
        for (int turn = 0; turn < 4; ++turn)
        {
            l = x;
            r = x;
            DriveStage stage;
            stage.prepare (sr);
            stage.useScalar (scalar);
            const auto t0 = std::chrono::steady_clock::now();
            // the drive moves in every tick, as under a lane: the numbers of a tick are worked out each time
            play (stage, l, r, tickOf (ch, q, 24, ref), [&] (int t, DriveTick& v) { v.db = 24 + (t & 1); if (changing) v.quality = t / 5 % 2 == 0 ? q : 1; });
            best = std::min (best, std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count());
            sink += l[777];
        }
        return best / n * 1e9;
    };
    int figures = 0;
    for (const double sr : { 48000.0, 96000.0 })
        for (int q = 0; q < 3; ++q)
        {
            std::string line;
            for (int ch = 0; ch < 5; ++ch)
            {
                const double ns = cost (sr, ch, q, false, false), share = ns * 1e-9 * sr * 16 * 100;
                line += fmt ("  %s %.0f ns (%.1f %%)", kNames[ch], ns, share);
                if (q == 2 && sr > 90000)
                    most = std::max (most, share);
                ++figures;
            }
            note (fmt ("drive: %g kHz %s, ns per stereo sample (16 voices, %% of a core):%s", sr / 1000, kQualities[q], line.c_str()));
        }
    std::string plain;
    for (int ch = 0; ch < 5; ++ch)
        plain += fmt ("  %s %.0f", kNames[ch], cost (96000, ch, 2, true, false));
    note (fmt ("drive: 96 kHz 4x on the plain path, ns:%s; Soft crossfading 4x and 2x all the time: %.0f ns", plain.c_str(), cost (96000, kSoft, 2, false, true)));
    check (figures == 30 && std::isfinite (sink), "30 figures");
    note (fmt ("drive: 16 voices at 4x and 96 kHz take at most %.1f %% of a core (goal: under 33.3 %%)", most));
    if (kGateTimes)
        check (most < 100, fmt ("16 driven voices at 4x and 96 kHz run faster than real time (%.1f %% of a core)", most));
    else
        note ("not gated on this platform (the plan gates CPU on Windows)");
}
