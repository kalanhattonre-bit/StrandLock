// Clock::move: the clock half of sl-engine.js's setTransport (PLUGIN-PLAN 1.10, 8.2 #3, #4). Engine::setTransport does the
// voices' half. M8.5 moved it here, because with triggered patterns two clocks follow the host: the song's and the pattern's.

#include "engine/Clock.h"

#include "core/JsCompat.h"

#include <cmath>
#include <limits>

namespace sl::engine
{
    double Clock::wrapped (double x) const noexcept
    {
        return x < 0 || ! loop || tie ? x : x - Lb * std::floor (x / Lb);
    }

    ClockMove Clock::move (const Transport& t, double sampleRate, std::int64_t k, bool anew) noexcept
    {
        const double newBpm = clampJs (fin (t.bpm, bpm), 10, 999);
        const double beat = fin (t.beat, std::numeric_limits<double>::quiet_NaN());
        const bool hasBeat = beat == beat;
        auto setTempo = [this, newBpm, &t, sampleRate] {
            bpm = newBpm;
            db = newBpm / 60 / sampleRate;
            loop = t.loop;
        };

        ClockMove out;
        if (t.playing && ! playing)
        {
            setTempo();
            anchorBeat = hasBeat ? wrapped (beat) : 0;
            anchorK = k;
            playing = true;
            out.kind = ClockMove::Kind::started;
        }
        else if (! t.playing && playing)
        {
            const double was = loopBeat (uAt (k));
            playing = false;
            setTempo();
            freeBeat0 = hasBeat ? beat : was;
            freeK0 = k;
            out.kind = ClockMove::Kind::stopped;
        }
        else if (t.playing)
        {
            const double cur = uAt (k), curL = loopBeat (cur);
            double d = 0;
            if (hasBeat)
            {
                d = beat - curL;
                if (t.loop)
                    d -= Lb * core::jsRound (d / Lb);
                if (anew || std::abs (d) > 0.1)
                {
                    setTempo();
                    anchorBeat = wrapped (beat);
                    anchorK = k;
                    out.kind = ClockMove::Kind::jumped;
                    return out;
                }
            }
            if (newBpm == bpm && t.loop == loop)
                return out;   // re-sent unchanged: the clock stays exactly as it is
            anchorBeat = cur + d;   // 8.2 #3: re-anchored to the host
            anchorK = k;
            setTempo();
            out.kind = ClockMove::Kind::reanchored;
            out.cur = cur;
            out.d = d;
        }
        else
        {
            if (! hasBeat && newBpm == bpm && t.loop == loop)
                return out;
            const double was = songBeat (k);
            setTempo();
            freeBeat0 = hasBeat ? beat : was;
            freeK0 = k;
        }
        return out;
    }
}
