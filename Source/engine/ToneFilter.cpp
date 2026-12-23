#include "engine/ToneFilter.h"

#include "core/JsCompat.h"
#include "engine/EngineMath.h"

#include <algorithm>
#include <cmath>

namespace sl::engine
{
    namespace tone
    {
        namespace
        {
            double pow2 (double x) noexcept { return std::pow (2.0, x); }   // VoiceTick's
            constexpr std::size_t at (core::ToneType type) noexcept { return static_cast<std::size_t> (type); }
        }

        double closed (core::ToneType type, double v) noexcept
        {
            const double from = kOpenFrom[at (type)];
            if (v <= from)
                return 1;
            const double x = clampJs ((1 - v) / (1 - from), 0, 1);
            return x * x * (3 - 2 * x);
        }

        double resNow (core::ToneType type, double v, double res) noexcept { return res * closed (type, v); }

        double resQ (double rEff) noexcept { return kSqrt1_2 * pow2 (kResOctaves * rEff); }   // 2^0 is 1: Resonance 0 is kSqrt1_2

        double toneHz (core::ToneType type, double v) noexcept
        {
            // the low-pass line is M8.5's own expression (VoiceTick)
            return type == core::ToneType::high ? kHighBase * pow2 ((1 - v) * kHighOct) : 60 * pow2 (v * 8.3);
        }

        double toneLevel (core::ToneType type, double q) noexcept
        {
            return q > kSqrt1_2 ? std::pow (kSqrt1_2 / q, kLevelPow[at (type)]) : 1;   // q is never under kSqrt1_2
        }

        double clampedHz (core::ToneType type, double sr, double v) noexcept
        {
            return clampJs (toneHz (type, v), type == core::ToneType::high ? 1 : 10, sr * 0.45);
        }

        bool isPlain (core::ToneType type, double v, double res) noexcept
        {
            if (type == core::ToneType::high)
                return false;
            const double x = type == core::ToneType::band ? closed (type, v) : resNow (type, v, res);
            return ! (x > 0);   // neither is ever under 0
        }

        Svf svfSet (core::ToneType type, double sr, double v, double res) noexcept
        {
            Svf p;
            const double q = resQ (resNow (type, v, res)), lev = toneLevel (type, q);
            p.g = std::tan (kPi * clampedHz (type, sr, v) / sr);
            p.k = 1 / q;
            if (type == core::ToneType::high)
            {
                p.m0 = lev;
                p.m1 = -p.k * lev;
                p.m2 = -lev;
            }
            else if (type == core::ToneType::band)
            {
                // peak q / 0.7071, so 0 dB at Resonance 0; opens into the low-pass near Tone 1
                const double m = closed (type, v);
                p.m0 = 0;
                p.m1 = m * kSqrt2 * lev;
                p.m2 = (1 - m) * lev;
            }
            else
            {
                p.m0 = 0;
                p.m1 = 0;
                p.m2 = lev;
            }
            return p;
        }

        namespace
        {
            // The two states carried from one form to the other (both are the same low-pass at that moment, so they give the
            // same output to follow). A silent input would give y0, y1 next; each form's state is found from them.

            void svfToBiquad (Biquad& c, const Svf& p) noexcept
            {
                const double d = 1 / (1 + p.g * (p.g + p.k)), a2 = p.g * d, a3 = p.g * a2, a = c.z1, b = c.z2;
                const double y0 = a2 * a + (1 - a3) * b, an = (2 * d - 1) * a - 2 * a2 * b, bn = 2 * a2 * a + (1 - 2 * a3) * b;
                const double y1 = a2 * an + (1 - a3) * bn;
                c.z1 = y0;
                c.z2 = y1 + c.a1 * y0;
            }

            void biquadToSvf (Biquad& c, const Svf& p) noexcept
            {
                const double d = 1 / (1 + p.g * (p.g + p.k)), a2 = p.g * d, a3 = p.g * a2;
                const double y0 = c.z1, y1 = c.z2 - c.a1 * y0;
                const double A = a2, B = 1 - a3;   // y0 = A a + B b
                const double C = a2 * (2 * d - 1) + (1 - a3) * 2 * a2, D = -2 * a2 * a2 + (1 - a3) * (1 - 2 * a3);   // y1 = C a + D b
                const double det = A * D - B * C;
                c.z1 = (y0 * D - B * y1) / det;
                c.z2 = (A * y1 - C * y0) / det;
            }
        }
    }

    //==============================================================================================
    void ToneCore::start (core::ToneType newType, double sampleRate, double v, double res) noexcept
    {
        type = newType;
        sr = sampleRate;
        hz = tone::toneHz (core::ToneType::low, v);
        landed = false;
        for (auto& f : lp)
        {
            f.init();
            f.setLow (sr, hz, kSqrt1_2);
        }
        p0 = tone::svfSet (type, sr, v, res);
        p1 = p0;
        biquad = tone::isPlain (type, v, res);
    }

    void ToneCore::cut (int ph) noexcept
    {
        if (biquad || ph <= 0)
            return;
        const auto here = [ph] (double a, double b) { return a + (b - a) * ph / kCtrl; };
        p1 = { here (p0.g, p1.g), here (p0.k, p1.k), here (p0.m0, p1.m0), here (p0.m1, p1.m1), here (p0.m2, p1.m2) };
        landed = false;   // it may not be on the plain settings yet: one more tick of gliding
    }

    void ToneCore::tick (double v, double res) noexcept
    {
        const bool plain = tone::isPlain (type, v, res);
        p0 = p1;
        p1 = tone::svfSet (type, sr, v, res);
        if (plain && ! biquad && landed)
        {
            // one tick has glided to the plain settings: back to M8.5's filter
            for (auto& f : lp)
            {
                f.setLow (sr, hz, kSqrt1_2);
                tone::svfToBiquad (f, p0);
            }
            biquad = true;
        }
        else if (! plain && biquad)
        {
            for (auto& f : lp)
                tone::biquadToSvf (f, p0);
            biquad = false;
        }
        hz = tone::toneHz (type, v);
        landed = plain;
        if (biquad)
            for (auto& f : lp)
                f.setLow (sr, hz, kSqrt1_2);   // steps at the tick, as M8.5
    }

    bool ToneCore::run (double* buf, int channel, int n, int ph) noexcept
    {
        Biquad& f = lp[channel == 1 ? 1 : 0];
        if (biquad)
            return f.run (buf, n);

        double s1 = f.z1, s2 = f.z2;
        const tone::Svf a = p0, b = p1;
        const double dg = b.g - a.g, dk = b.k - a.k, d0 = b.m0 - a.m0, d1 = b.m1 - a.m1, d2 = b.m2 - a.m2;
        const bool still = ! (dg < 0 || dg > 0 || dk < 0 || dk > 0 || d0 < 0 || d0 > 0 || d1 < 0 || d1 > 0 || d2 < 0 || d2 > 0);
        if (still)
        {
            // the settings stand still (the same sums with the division done once)
            const double d = 1 / (1 + a.g * (a.g + a.k)), a2 = a.g * d, a3 = a.g * a2;
            for (int j = 0; j < n; ++j)
            {
                const double x = buf[j], v3 = x - s2, v1 = d * s1 + a2 * v3, v2 = s2 + a2 * s1 + a3 * v3;
                s1 = 2 * v1 - s1;
                s2 = 2 * v2 - s2;
                buf[j] = a.m0 * x + a.m1 * v1 + a.m2 * v2;
            }
        }
        else
        {
            // g, k and the mix on a straight line across the tick
            for (int j = 0; j < n; ++j)
            {
                const double t = static_cast<double> (ph + j + 1) / kCtrl, g = a.g + dg * t, k = a.k + dk * t;
                const double d = 1 / (1 + g * (g + k)), a2 = g * d, a3 = g * a2;
                const double x = buf[j], v3 = x - s2, v1 = d * s1 + a2 * v3, v2 = s2 + a2 * s1 + a3 * v3;
                s1 = 2 * v1 - s1;
                s2 = 2 * v2 - s2;
                buf[j] = (a.m0 + d0 * t) * x + (a.m1 + d1 * t) * v1 + (a.m2 + d2 * t) * v2;
            }
        }

        // Biquad::run's guard: a state that blew up is reset, its bad samples are silent, and the voice counts it
        bool wasReset = false;
        if (! (s1 > -1e9 && s1 < 1e9 && s2 > -1e9 && s2 < 1e9))
        {
            s1 = 0;
            s2 = 0;
            for (int j = 0; j < n; ++j)
                if (! (buf[j] > -1e9 && buf[j] < 1e9))
                    buf[j] = 0;
            wasReset = true;
        }
        f.z1 = s1;
        f.z2 = s2;
        return wasReset;
    }

    //==============================================================================================
    void ToneFilter::init (double sampleRate) noexcept
    {
        sr = sampleRate;
        now = 0;
        started = false;
        xLeft = 0;
        xLen = std::max (1, static_cast<std::int32_t> (core::jsRound (tone::kTypeFadeSeconds * sr)));
    }

    void ToneFilter::cut (int ph) noexcept
    {
        if (started)
            cores[now].cut (ph);
    }

    void ToneFilter::tick (core::ToneType type, double v, double res) noexcept
    {
        if (! started)
        {
            cores[now].start (type, sr, v, res);
            started = true;
            return;
        }
        if (xLeft > 0)
            cores[1 - now].hold();
        if (type != cores[now].getType() && xLeft == 0)
        {
            // a new type: the old filter stays where it is and fades out over 20 ms, the new one starts from silence and fades
            // in. A change during that fade waits for its end.
            cores[now].hold();
            now = 1 - now;
            xLeft = xLen;
            cores[now].start (type, sr, v, res);
            return;
        }
        cores[now].tick (v, res);
    }

    int ToneFilter::run (double* left, double* right, int n, int ph) noexcept
    {
        int resets = 0;
        if (xLeft <= 0)
        {
            resets += cores[now].run (left, 0, n, ph) ? 1 : 0;
            resets += cores[now].run (right, 1, n, ph) ? 1 : 0;
            return resets;
        }
        double oL[kCtrl], oR[kCtrl];
        const int count = std::min (n, kCtrl);
        std::copy (left, left + count, oL);
        std::copy (right, right + count, oR);
        auto& old = cores[1 - now];
        resets += old.run (oL, 0, count, ph) ? 1 : 0;
        resets += old.run (oR, 1, count, ph) ? 1 : 0;
        resets += cores[now].run (left, 0, count, ph) ? 1 : 0;
        resets += cores[now].run (right, 1, count, ph) ? 1 : 0;
        for (int j = 0; j < count; ++j)
        {
            if (xLeft > 0)
                --xLeft;
            const double w = static_cast<double> (xLeft) / xLen;
            left[j] += (oL[j] - left[j]) * w;
            right[j] += (oR[j] - right[j]) * w;
        }
        return resets;
    }
}
