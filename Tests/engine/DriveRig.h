#pragma once

// What the Drive tests share (test_drive.cpp, test_drive_figures.cpp): the signals and the measurements of
// tools/shaping/drive-check.js, ported line by line, and `run`, which plays a signal through a stage as the voice does:
// beginTick once per 32-sample tick, then process for each run of it while the stage is on.

#include "engine/Drive.h"
#include "engine/EngineConfig.h"
#include "engine/EngineMath.h"
#include "support/Measure.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace sl::test::drive
{
    using engine::DriveStage;
    using engine::DriveTick;
    using engine::kCtrl;
    using engine::kPi;
    using Signal = std::vector<double>;

    inline constexpr const char* kNames[] = { "Soft", "Tape", "Harmonic", "Hard", "Fold" };
    inline constexpr const char* kQualities[] = { "Off", "2x", "4x" };

    inline std::size_t at (std::int64_t i) noexcept { return static_cast<std::size_t> (i); }
    inline int lengthOf (const Signal& x) noexcept { return static_cast<int> (x.size()); }

    inline bool sameBits (double a, double b) noexcept { return std::bit_cast<std::uint64_t> (a) == std::bit_cast<std::uint64_t> (b); }
    inline bool sameBits (const Signal& a, const Signal& b) noexcept
    {
        return a.size() == b.size() && std::equal (a.begin(), a.end(), b.begin(), [] (double p, double q) { return sameBits (p, q); });
    }

    /** h = h x 1664525 + 1013904223 (uint32); 0 <= value < 1 */
    struct Lcg
    {
        std::uint32_t h = 1;
        std::uint32_t word() noexcept { return h = h * 1664525u + 1013904223u; }
        double operator()() noexcept { return word() / 4294967296.0; }
    };

    // ---- measures (JS names) ----

    inline double dB (double x) { return 20 * std::log10 (std::abs (x) + 1e-30); }

    inline double rms (const Signal& x, std::int64_t a = 0, std::int64_t b = -1)
    {
        if (b < 0)
            b = lengthOf (x);
        double s = 0;
        for (std::int64_t i = a; i < b; ++i)
            s += x[at (i)] * x[at (i)];
        return std::sqrt (s / static_cast<double> (b - a));
    }

    inline double mean (const Signal& x, std::int64_t a, std::int64_t b)
    {
        double s = 0;
        for (std::int64_t i = a; i < b; ++i)
            s += x[at (i)];
        return s / static_cast<double> (b - a);
    }

    inline double peak (const Signal& x, std::int64_t a = 0, std::int64_t b = -1)
    {
        if (b < 0)
            b = lengthOf (x);
        double s = 0;
        for (std::int64_t i = a; i < b; ++i)
            s = std::max (s, std::abs (x[at (i)]));
        return s;
    }

    inline double maxStep (const Signal& x, std::int64_t a, std::int64_t b)
    {
        double s = 0;
        const std::int64_t last = std::min<std::int64_t> (b, lengthOf (x));
        for (std::int64_t i = std::max<std::int64_t> (1, a); i < last; ++i)
            s = std::max (s, std::abs (x[at (i)] - x[at (i - 1)]));
        return s;
    }

    /** JS spectrum: the 4-term window of grains::spectrum, on doubles. */
    inline Signal spectrum (const Signal& x, std::int64_t start, int order)
    {
        const std::int64_t n = std::int64_t { 1 } << order, size = lengthOf (x);
        std::vector<std::complex<double>> a (at (n));
        for (std::int64_t i = 0; i < n; ++i)
        {
            const double t = 2 * kPi * static_cast<double> (i) / static_cast<double> (n - 1);
            const double v = start + i < size ? x[at (start + i)] : 0.0;
            a[at (i)] = { v * (0.35875 - 0.48829 * std::cos (t) + 0.14128 * std::cos (2 * t) - 0.01168 * std::cos (3 * t)), 0.0 };
        }
        measure::fft (a);
        Signal m (at (n / 2));
        for (std::size_t i = 0; i < m.size(); ++i)
            m[i] = std::abs (a[i]);
        return m;
    }

    /** JS offLinesDb (test_aliasing.cpp has the same on floats): the energy more than 10 Hz from every multiple of f0. */
    inline double offLinesDb (const Signal& x, double sr, double f0, std::int64_t start, int order)
    {
        const Signal m = spectrum (x, start, order);
        const double bin = sr / static_cast<double> (std::int64_t { 1 } << order);
        double total = 0, off = 0;
        for (auto i = static_cast<std::size_t> (std::ceil (20 / bin)); i < m.size(); ++i)
        {
            const double hz = static_cast<double> (i) * bin, k = std::max (1.0, std::floor (hz / f0 + 0.5)), p = m[i] * m[i];
            total += p;
            if (std::abs (hz - k * f0) > 10)
                off += p;
        }
        return 10 * std::log10 (off / total + 1e-30);
    }

    /** JS harmonics: the level of each of the first `count` harmonics in dB, from the energy within 6 Hz of it. */
    inline Signal harmonics (const Signal& x, double sr, double f0, int count, std::int64_t start, int order = 16)
    {
        const Signal m = spectrum (x, start, order);
        const double bin = sr / static_cast<double> (std::int64_t { 1 } << order);
        Signal r;
        for (int k = 1; k <= count; ++k)
        {
            double e = 0;
            for (auto i = static_cast<std::int64_t> (std::floor ((k * f0 - 6) / bin)); static_cast<double> (i) <= (k * f0 + 6) / bin; ++i)
                e += m[at (i)] * m[at (i)];
            r.push_back (10 * std::log10 (e + 1e-30));
        }
        return r;
    }

    // ---- signals ----

    inline Signal sine (double sr, double f, int n, double a = 0.5, double phase = 0)
    {
        Signal x (at (n));
        for (int i = 0; i < n; ++i)
            x[at (i)] = a * std::sin (2 * kPi * f * i / sr + phase);
        return x;
    }

    inline Signal saw (double sr, double f, int n, double level = 0.25)
    {
        Signal x (at (n));
        for (int k = 1; k * f < std::min (19000.0, sr * 0.45); ++k)
        {
            const double w = 2 * kPi * f * k / sr;
            for (int i = 0; i < n; ++i)
                x[at (i)] += std::sin (w * i) / k;
        }
        const double g = level / rms (x);
        for (double& v : x)
            v *= g;
        return x;
    }

    inline Signal pink (int n, std::uint32_t seed, double level)
    {
        Lcg u { seed };
        double b[7] {};
        Signal x (at (n));
        for (int i = -20000; i < n; ++i)
        {
            const double size = std::sqrt (-2 * std::log (u() + 1e-12));
            const double w = size * std::cos (2 * kPi * u());
            b[0] = 0.99886 * b[0] + w * 0.0555179;
            b[1] = 0.99332 * b[1] + w * 0.0750759;
            b[2] = 0.969 * b[2] + w * 0.153852;
            b[3] = 0.8665 * b[3] + w * 0.3104856;
            b[4] = 0.55 * b[4] + w * 0.5329522;
            b[5] = -0.7616 * b[5] - w * 0.016898;
            const double v = b[0] + b[1] + b[2] + b[3] + b[4] + b[5] + b[6] + w * 0.5362;
            b[6] = w * 0.115926;
            if (i >= 0)
                x[at (i)] = v;
        }
        const double g = level / rms (x);
        for (double& v : x)
            v *= g;
        return x;
    }

    // ---- the stage ----

    inline engine::DriveLevels levelsOf (const Signal& l, const Signal& r)
    {
        engine::DriveLevels tables;
        tables.build (lengthOf (l), [&] (int channel, std::int64_t i) { return (channel == 0 ? l : r)[at (i)]; });
        return tables;
    }

    /** JS lref: the level reference of a whole sound */
    inline double levelRef (const Signal& l, const Signal& r) { return levelsOf (l, r).ref (0, static_cast<double> (l.size())); }
    inline double levelRef (const Signal& x) { return levelRef (x, x); }

    inline DriveTick tickOf (int character, int quality, double db, double ref)
    {
        DriveTick t;
        t.character = character;
        t.quality = quality;
        t.db = db;
        t.ref = ref;
        return t;
    }

    struct NoChange
    {
        void operator() (int, DriveTick&) const noexcept {}
    };

    /** Plays l and r (in place) through the stage. change (tick number, values) sets what differs from `base` in that tick;
        splits: run sizes, taken in turn inside the ticks (empty: whole ticks). Returns how many channels broke. */
    template <class Change = NoChange>
    int play (DriveStage& stage, Signal& l, Signal& r, const DriveTick& base, Change&& change = {}, const std::vector<int>& splits = {})
    {
        const int n = lengthOf (l);
        int broken = 0;
        std::size_t q = 0;
        for (int k = 0; k < n; k += kCtrl)
        {
            DriveTick t = base;
            change (k / kCtrl, t);
            stage.beginTick (t);
            const int length = std::min (kCtrl, n - k);
            for (int p = 0; p < length;)
            {
                const int m = splits.empty() ? length : std::min (length - p, splits[q++ % splits.size()]);
                if (stage.on())
                    broken += stage.process (l.data() + k + p, r.data() + k + p, m, p);
                p += m;
            }
        }
        return broken;
    }

    /** JS run with one signal on both channels: the left one back. */
    template <class Change = NoChange>
    Signal run (double sr, const Signal& x, const DriveTick& base, Change&& change = {})
    {
        DriveStage stage;
        stage.prepare (sr);
        Signal l = x, r = x;
        play (stage, l, r, base, change);
        return l;
    }
}
