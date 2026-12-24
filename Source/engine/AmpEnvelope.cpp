// tools/shaping/shape-ref.js: bend, makeFall, fallAt, fadeStep, firstPieceAttack, closingChase and AmpEnvelope, line by line.
// Times are ms / 1000.0, never ms * 0.001: 8 and 60 ms then give M8.5's 0.008 and 0.06 exactly.

#include "engine/AmpEnvelope.h"

#include "core/JsMath.h"
#include "engine/EngineMath.h"

#include <cmath>

namespace sl::engine
{
    namespace amp
    {
        double bend (double ms) noexcept
        {
            if (! (ms > kLineMs))
                return 0;
            if (ms >= kBentMs)
                return kBend;
            const double u = std::log10 (ms / kLineMs);
            const double k = kBend * u * std::sqrt (u);
            return k < 1e-6 ? 0 : k;   // so close to a line that r would lose its digits
        }

        Fall makeFall (double step, double ms) noexcept
        {
            Fall f;
            f.step = step;
            f.k = bend (ms);
            if (! (f.k > 0))
            {
                f.c = -step;
                return f;
            }
            f.r = core::jsExp (-f.k * step);
            f.E = core::jsExp (-f.k);
            f.c = (f.r - 1) * f.E / (1 - f.E);   // from the rounded r, so the fall lands on 0 where it should
            return f;
        }

        double fallAt (const Fall& f, double n) noexcept
        {
            const double x = n * f.step;
            if (x >= 1)
                return 0;
            return f.k > 0 ? (core::jsExp (-f.k * x) - f.E) / (1 - f.E) : 1 - x;
        }

        double fadeStep (double ms, double sr, double pieceSamples) noexcept
        {
            const double own = 1 / ((ms / 1000.0) * sr);
            if (! (pieceSamples > 0))
                return own;
            return jsMax (own, jsMin (1, 1 / pieceSamples));   // a fade is one sample at least
        }

        double effMs (double ms, double sr, double step) noexcept
        {
            const double own = 1 / ((ms / 1000.0) * sr);
            return step > own ? 1000 / (step * sr) : ms;   // fadeStep never gives less than ms's own step
        }

        double firstPieceAttack (double ms, double l, double attackMax, double releaseMax, double db, double sr) noexcept
        {
            if (! (ms > 8) || attackMax > 0 || ! (releaseMax > 0) || ! (db > 0) || releaseMax < 0.25 * l - 1e-3)
                return ms;
            return jsMin (ms, jsMax (8, 0.25 * l / db / sr * 1000));
        }

        std::int64_t attackSamples (double aStep) noexcept
        {
            return static_cast<std::int64_t> (jsMax (1, std::ceil (1 / aStep - 1e-9)));
        }

        ClosingChase closingChase (std::int64_t pass, std::int64_t na, double passSamples) noexcept
        {
            ClosingChase c;
            c.n = static_cast<std::int64_t> (jsMax (1, std::ceil (static_cast<double> (na) / passSamples - 1e-6)));
            c.back = pass % c.n;
            c.again = pass >= c.n;
            return c;
        }
    }

    void AmpEnvelope::init (double sampleRate, double attack, double decay, double attackPieceSamples) noexcept
    {
        sr = sampleRate;
        aStep = amp::fadeStep (attack, sr, attackPieceSamples);
        attackMs = amp::effMs (attack, sr, aStep);
        dec = amp::makeFall (amp::fadeStep (decay, sr, 0), decay);
        sStep = 1 / (kStealSeconds * sr);
        na = amp::attackSamples (aStep);
        aLeft = na;
        again = false;
        fresh = false;
        st = EnvStage::attack;
        e = 0;
        y = 1;
        fade = 1;
        fStep = 0;
        rr = 1;
        rc = 0;
        relMs = 0;
        env = 0;
        done = false;
    }

    void AmpEnvelope::retake (double attack, double decay, double sustain) noexcept
    {
        if (st == EnvStage::release || st == EnvStage::steal)
            return;
        if (st == EnvStage::attack && aLeft > 0)
            return;
        if (fresh)
        {
            e = sustain + (1 - sustain) * y;
            fresh = false;
        }
        if (st == EnvStage::attack)
            e = 1;   // its samples are over; only rounding kept it under 1
        aStep = amp::fadeStep (attack, sr, 0);   // a closing chain has no pieces in it: no attackMax
        attackMs = attack;
        na = amp::attackSamples (aStep);
        dec = amp::makeFall (amp::fadeStep (decay, sr, 0), decay);
        aStep = (1 - e) / static_cast<double> (na);
        aLeft = na;
        again = true;
        y = 1;
        st = EnvStage::attack;
    }

    void AmpEnvelope::chase (std::int64_t age) noexcept
    {
        begin (age, 0);
    }

    void AmpEnvelope::chaseClosing (std::int64_t age, std::int64_t len, double sustain) noexcept
    {
        // the level every new attack begins from
        const double from = sustain + (1 - sustain) * amp::fallAt (dec, jsMax (0, static_cast<double> (len - na)));
        aStep = (1 - from) / static_cast<double> (na);
        again = true;
        begin (age, from);
    }

    void AmpEnvelope::begin (std::int64_t age, double from) noexcept
    {
        fade = 0;
        fStep = 1 / (kChaseFadeSeconds * sr);
        if (attackMs > amp::kChaseSkipAttackMs && age < na)
        {
            st = EnvStage::attack;
            e = jsMin (1, from + static_cast<double> (age) * aStep);
            aLeft = na - age;
            return;
        }
        if (age < na)
        {   // an attack of 10 ms or less: the level is 1 at once, but the decay begins only where that attack ends, as played
            st = EnvStage::attack;
            e = 1;
            aStep = 0;
            aLeft = na - age;
            again = true;
            y = 1;
            return;
        }
        aLeft = 0;
        y = amp::fallAt (dec, static_cast<double> (age - na));
        st = y > 0 ? EnvStage::decay : EnvStage::sustain;
        e = 1;          // run () sets it from y and Sustain before it is read (release () does too)
        fresh = true;
    }

    void AmpEnvelope::release (double ms, double pieceSamples, double sustain) noexcept
    {
        if (st == EnvStage::steal || st == EnvStage::release)
            return;
        // What the curve starts from: a held or decaying note takes the whole Release from where it is; out of an unfinished
        // attack (or a chase fade) the note joins the curve that starts at the full level, at the height it has.
        const double level = st == EnvStage::attack ? 1 : fresh ? sustain + (1 - sustain) * y : e;
        const double step = amp::fadeStep (ms, sr, pieceSamples);
        relMs = amp::effMs (ms, sr, step);
        const amp::Fall f = amp::makeFall (step, relMs);
        rr = f.r;
        rc = f.c * level;
        e = env;   // the fade is in it already
        fade = 1;
        fStep = 0;
        st = EnvStage::release;
    }

    void AmpEnvelope::steal() noexcept
    {
        e = env;
        fade = 1;
        fStep = 0;
        st = EnvStage::steal;
    }

    void AmpEnvelope::fadeOut (double ms) noexcept
    {
        if (st == EnvStage::steal)
            return;
        steal();
        sStep = 1000 / (ms * sr);
    }

    void AmpEnvelope::run (double* out, int n, double s0, double ds, int ph) noexcept
    {
        double lev = e, left = y, f = fade, v = env;
        EnvStage s = st;
        const double fs = fStep, r = dec.r, c = dec.c;
        const bool moving = ds > 0 || ds < 0;
        fresh = false;
        for (int j = 0; j < n; ++j)
        {
            if (s == EnvStage::attack)
            {
                lev += aStep;
                --aLeft;
                if (again ? aLeft <= 0 : lev >= 1)
                {
                    lev = 1;
                    s = EnvStage::decay;
                    left = 1;
                }
                else if (lev > 1)
                {
                    lev = 1;   // rounding, only in an attack begun at a closing step
                }
            }
            else if (s == EnvStage::release)
            {
                lev = lev * rr + rc;
                if (lev <= 0)
                {
                    lev = 0;
                    done = true;
                }
            }
            else if (s == EnvStage::steal)
            {
                lev -= sStep;
                if (lev <= 0)
                {
                    lev = 0;
                    done = true;
                }
            }
            else
            {
                const double sus = moving ? s0 + ds * (ph + j + 1) : s0;
                if (s == EnvStage::decay)
                {
                    left = left * r + c;
                    if (left <= 0)
                    {
                        left = 0;
                        s = EnvStage::sustain;
                    }
                }
                lev = sus + (1 - sus) * left;
            }
            if (f < 1)
            {
                f += fs;
                if (f >= 1)
                    f = 1;
            }
            v = f < 1 ? lev * f : lev;
            out[j] = v;
        }
        e = lev;
        y = left;
        st = s;
        fade = f;
        env = v;
    }
}
