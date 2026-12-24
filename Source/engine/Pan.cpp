#include "engine/Pan.h"

#include "engine/EngineMath.h"

#include <cmath>

namespace sl::engine
{
    namespace
    {
        constexpr double kPanSlewSeconds = 0.005;   // a full move takes 5 ms at least

        double toward (double from, double to, double maxStep) noexcept { return from + clampJs (to - from, -maxStep, maxStep); }

        bool isOne (const PanGains& g) noexcept { return ! (g.l < 1 || g.l > 1 || g.r < 1 || g.r > 1); }
    }

    PanGains panGains (double v) noexcept
    {
        if (std::abs (v - 0.5) <= 1e-6)
            return { 1, 1 };
        if (v <= 0)
            return { kSqrt2, 0 };
        if (v >= 1)
            return { 0, kSqrt2 };
        return { kSqrt2 * std::cos (v * kPi / 2), kSqrt2 * std::sin (v * kPi / 2) };
    }

    void Pan::init (double sampleRate) noexcept
    {
        a = PanGains();
        b = PanGains();
        maxStep = kSqrt2 * kCtrl / (kPanSlewSeconds * sampleRate);
        first = true;
        active = false;
    }

    void Pan::cut (int ph) noexcept
    {
        if (ph <= 0 || first)
            return;
        b.l = a.l + (b.l - a.l) * ph / kCtrl;
        b.r = a.r + (b.r - a.r) * ph / kCtrl;
    }

    void Pan::tick (double v) noexcept
    {
        const PanGains g = panGains (v);
        if (first)
        {
            a = g;
            b = g;
            first = false;
        }
        else
        {
            a = b;
            b.l = toward (a.l, g.l, maxStep);
            b.r = toward (a.r, g.r, maxStep);
        }
        active = ! (isOne (a) && isOne (b));
    }
}
