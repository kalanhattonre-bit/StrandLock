#pragma once

// The engine's beat clock (sl-engine.js uAt, loopBeat, songBeat, kOf, effLen and the fields they read;
// PLUGIN-PLAN 1.2: "Engine private, int64 sample counters, double beats"). The Engine owns one and changes it in
// setTransport and setSnapshot; every voice reads it through its VoiceContext (Voice.h).
//
// Playing: the unwrapped song beat at sample k is anchorBeat + (k - anchorK) db. Stopped: a free clock runs from
// freeBeat0 at freeK0 (live Scatter and synced Refresh while Cubase is stopped).

#include "core/Snapshot.h"
#include "engine/EngineConfig.h"
#include "engine/EngineMath.h"

#include <cmath>
#include <cstdint>
#include <limits>

namespace sl::engine
{
    /** setTransport's argument (plan 1.10; HostSync makes it once per block and at a cycle wrap inside one). */
    struct Transport
    {
        bool playing = false;
        double beat = std::numeric_limits<double>::quiet_NaN();   // the song beat at this sample (host ppq minus
                                                                  // the clip's offsetBeats); NaN = none
        double bpm = 120.0;                                       // NaN = keep the engine's tempo (JS fin (t.bpm, this.bpm))
        bool loop = true;                                         // the clip's loop setting
        double patternBeat = std::numeric_limits<double>::quiet_NaN();   // M8.5: the beat of the pattern a trigger holds (host ppq
                                                                         // minus its patternOrigin); NaN = it runs on as it is
    };

    /** What Clock::move did. */
    struct ClockMove
    {
        enum class Kind : std::uint8_t { none, started, stopped, jumped, reanchored };
        Kind kind = Kind::none;
        double cur = 0, d = 0;   // reanchored: the beat the old clock had, and how far the host was from it
    };

    struct Clock
    {
        bool playing = false;
        bool loop = true;
        double bpm = 120;
        double db = 2.0 / kDefaultSampleRate;   // beats per sample: bpm / 60 / sr
        double anchorBeat = 0;                  // unwrapped song beat at sample anchorK (playing)
        std::int64_t anchorK = 0;
        double freeBeat0 = 0;                   // the free-running beat clock while stopped
        std::int64_t freeK0 = 0;
        double Lb = 16;                         // the clip length in beats: max (1, bars) x max (1, beatsPerBar)
        bool tie = false;                       // F3 (M8): the snapshot's tieAcrossLoop (setSnapshot)
        bool once = false;                      // M8.5: a triggered pattern with its loop off: it ends at Lb

        /** F3: notes hold on and slide over the loop end while the clip loops with tieAcrossLoop on. */
        bool ties() const noexcept { return loop && tie; }

        /** uAt (k): the unwrapped song beat at sample k. */
        double uAt (std::int64_t k) const noexcept { return anchorBeat + static_cast<double> (k - anchorK) * db; }

        /** loopBeat (u): the beat inside the clip. C++ change (8.2 #4): a negative beat is never wrapped into the
            clip, so nothing plays before bar 1 (the prototype floor-wraps it with loop on). */
        double loopBeat (double u) const noexcept
        {
            if (! loop || u < 0)
                return u;
            return u - Lb * std::floor (u / Lb);
        }

        /** songBeat (k): the clip's beat while playing, the free clock's while stopped. */
        double songBeat (std::int64_t k) const noexcept
        {
            return playing ? loopBeat (uAt (k)) : freeBeat0 + static_cast<double> (k - freeK0) * db;
        }

        /** kOf (U): the first sample at or after unwrapped beat U (a pure function of the anchor, so block sizes
            never change it). */
        std::int64_t kOf (double U) const noexcept
        {
            return anchorK + toInt64 (std::ceil ((U - anchorBeat) / db - 1e-7));
        }

        /** effLen (X): the length a note plays; with loop on it is cut at the clip end (the prototype). F3 (M8): with
            the tie on, a note that starts inside the clip holds on over the loop end into the next pass for its whole
            length, at most one loop, so it has ended when its own next start comes round. */
        double effLen (const core::NoteSnap& X) const noexcept
        {
            if (tie && loop && X.s >= 0 && X.s < Lb)
                return jsMin (X.l, Lb);
            return loop || once ? jsMin (X.l, Lb - X.s) : X.l;
        }

        /** Where a transport's beat goes on the clock. 8.2 #4: a negative beat is never wrapped into the clip (JS: loop ?
            floor-wrap : max (0, b)). F3 (M8): with the tie on the clock keeps the song's own beat, so the loop passes count from
            bar 1 and a note held over the loop end from the pass before a Play or a jump is chased there. The clip's beat, the
            starts and the sound are the same either way (every rule compares beats modulo the clip); only the pass numbers
            differ. */
        double wrapped (double beat) const noexcept;

        /** The clock half of setTransport at sample k. Starting: anchored at the beat. Playing: a beat more than 0.1 beat off is a
            jump; a tempo or loop change re-anchors to the host. Stopped: the free clock. anew: another pattern has just been
            taken up, with its own length, offset and tie, so any beat of the host counts as a jump. */
        ClockMove move (const Transport& transport, double sampleRate, std::int64_t k, bool anew = false) noexcept;
    };
}
