#pragma once

// The Pan stage (M8.6), the last one in the voice: an equal-power balance of the voice's stereo output, moved by the Pan
// lane. A port of Pan in tools/shaping/shape-ref.js (docs/shaping/shape-spec.md section 5): the same rules and constants.

#include "engine/EngineConfig.h"

namespace sl::engine
{
    /** The two gains of a place: 1 and 1 in the middle, +3 dB and exact silence at a side. */
    struct PanGains
    {
        double l = 1, r = 1;
    };

    /** v: 0 = left, 0.5 = the centre, 1 = right. Within 1e-6 of the centre it is exactly 1 and 1: a drawn centre comes back
        from a Float32 table. */
    PanGains panGains (double v) noexcept;

    class Pan
    {
    public:
        /** A voice starts: its first tick begins at its place, with no way to go. */
        void init (double sampleRate) noexcept;

        /** Voice::retakePlace in the middle of a tick, before its new tick: the line ends where it has got to. */
        void cut (int ph) noexcept;

        /** Once per tick: a straight line to the place v, no faster than 5 ms from side to side. */
        void tick (double v) noexcept;

        /** False while both gains stay at 1 for the whole tick: the voice then runs the loop it had before M8.6. */
        bool on() const noexcept { return active; }

        /** The gains at sample k (1 .. kCtrl) of the tick. */
        double left (int k) const noexcept { return a.l + (b.l - a.l) * (static_cast<double> (k) / kCtrl); }
        double right (int k) const noexcept { return a.r + (b.r - a.r) * (static_cast<double> (k) / kCtrl); }

        const PanGains& lineStart() const noexcept { return a; }
        const PanGains& lineEnd() const noexcept { return b; }

    private:
        PanGains a, b;          // the gains at the tick's start and end
        double maxStep = 0;     // how far a gain may go in one tick
        bool first = true;
        bool active = false;
    };
}
