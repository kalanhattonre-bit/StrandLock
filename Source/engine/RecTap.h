#pragma once

// RecTap: what Rec hears (PLUGIN-PLAN 1.3, 7.10 decision 2, 8.2 #10). It stands between MidiRouter and the Engine: every
// call goes on to the engine, and while Rec is armed and the clip plays each one also becomes a RecEvent with its exact
// sample, the clip's beat there, and the bend, both wheels and the pedal as they are then. doc/Recorder takes the events
// on the message thread and builds the notes. The prototype sampled the wheels on a 30 ms page timer instead.
//
// The audio thread only pushes into the queue: it never waits. A full queue drops the event and counts it, and the count
// travels with the next event that fits, so the Recorder knows where the gap is.
//
// Besides the keys and the wheels it reports what the clock does: it starts, stops, jumps, and goes round the loop end.
// Those follow the engine's own rules (Engine::setTransport): a beat more than 0.1 beat off is a jump, a Cubase cycle that
// fits the clip is not.
//
// M8.5: a trigger note is no key, so it is never an event. With Play on Triggered the clip's beat is the selected pattern's:
// its own while a trigger holds it, and else the song's (Engine::recClock). A trigger that moves it is a jump.
//
// While Rec is off it costs one test per call. No JUCE, no allocation.

#include "engine/Engine.h"
#include "rt/SpscFifo.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <type_traits>

namespace sl::engine
{
    enum class RecKind : std::uint8_t
    {
        begin,     // the clock starts, or Rec is armed while it runs
        noteOn,
        noteOff,
        control,   // the bend, a wheel or the pedal moved
        wrap,      // the clip went round its loop end: beat is 0 from here
        jump,      // the position moved: beat is where it was, to where it is now
        allOff,    // CC120, CC123
        end        // the clock stopped
    };

    struct RecEvent
    {
        RecKind kind = RecKind::end;
        std::uint8_t note = 0;            // noteOn, noteOff: 0..127
        bool sustain = false;             // the pedal, after this event
        std::uint32_t session = 0;        // which arming of Rec it belongs to
        std::uint32_t dropped = 0;        // events lost before this one, since the plugin was made
        std::int64_t sample = 0;          // the engine's sample it happened on
        double beat = 0.0;                // the clip's beat there
        double to = 0.0;                  // jump: the new beat
        double velocity = 0.0;            // noteOn: 0..1
        double bend = 0.0;                // -1..1
        double wheel[2] = { 0.0, 0.0 };   // 0..1, NaN while the lanes rule
        double step = 0.0;                // 30 ms in beats at this tempo: the prototype's time between two readings
    };

    static_assert (std::is_trivially_copyable_v<RecEvent>, "events cross threads as plain bytes");

    using RecQueue = rt::SpscFifo<RecEvent, 8192>;

    class RecTap
    {
    public:
        explicit RecTap (Engine& e) noexcept : engine (e) {}

        RecTap (const RecTap&) = delete;
        RecTap& operator= (const RecTap&) = delete;

        //==========================================================================================
        // Message thread.

        /** Rec on. The number of this session: events of an older one are not this recording's. */
        std::uint32_t arm() noexcept
        {
            const std::uint32_t session = (word.load (std::memory_order_relaxed) >> 1) + 1u;
            word.store ((session << 1) | 1u, std::memory_order_release);
            return session & 0x7fffffffu;
        }

        /** Rec off (any thread). */
        void disarm() noexcept { word.fetch_and (~1u, std::memory_order_acq_rel); }

        bool isArmed() const noexcept { return (word.load (std::memory_order_acquire) & 1u) != 0; }

        /** The events, for the one consumer (the Recorder). */
        RecQueue& getQueue() noexcept { return queue; }

        /** The clip's beat at the end of the last block played while armed. */
        double lastBeat() const noexcept { return shownBeat.load (std::memory_order_relaxed); }

        /** Events a full queue has dropped since the plugin was made. */
        std::uint32_t droppedEvents() const noexcept { return lost.load (std::memory_order_relaxed); }

        //==========================================================================================
        // Audio thread. beginBlock first, then the engine's calls as MidiRouter makes them.

        void beginBlock() noexcept
        {
            const std::uint32_t now = word.load (std::memory_order_acquire);
            if (now == seen)
                return;
            seen = now;
            on = (now & 1u) != 0;
            running = false;
            if (on && engine.isPlaying())
                start();
        }

        /** The engine is about to stop at once (reset, prepareToPlay, releaseResources; the audio thread is idle then):
            the keys held end here. */
        void interrupted() noexcept
        {
            if (running)
                push (RecKind::end, beatNow());
            running = false;
        }

        void setTransport (const Transport& t) noexcept
        {
            moving ([this, &t] { engine.setTransport (t); }, kJitter);
        }

        /** M8.5: Play on Triggered or Follow song, and the selected pattern. */
        void setBankPlay (bool triggered, int selected) noexcept
        {
            moving ([this, triggered, selected] { engine.setBankPlay (triggered, selected); }, kSameBeat);
        }

        void triggerPattern (int slot, double beat) noexcept
        {
            moving ([this, slot, beat] { engine.triggerPattern (slot, beat); }, kSameBeat);
        }

        void releasePattern (int slot) noexcept
        {
            moving ([this, slot] { engine.releasePattern (slot); }, kSameBeat);
        }

        void noteOn (double p, double velocity) noexcept
        {
            engine.noteOn (p, velocity);
            if (running)
                push (velocity > 0.0 ? RecKind::noteOn : RecKind::noteOff, beatNow(), 0.0, p, velocity);
        }

        void noteOff (double p) noexcept
        {
            engine.noteOff (p);
            if (running)
                push (RecKind::noteOff, beatNow(), 0.0, p);
        }

        void allNotesOff() noexcept
        {
            if (running)
                push (RecKind::allOff, beatNow());
            moving ([this] { engine.allNotesOff(); }, kSameBeat);   // on Triggered the pattern's clock ends with its trigger
        }

        void setController (Ctrl controller, double value) noexcept
        {
            engine.setController (controller, value);
            if (running)
                push (RecKind::control, beatNow());
        }

        void releaseController (Ctrl controller) noexcept
        {
            engine.releaseController (controller);
            if (running)
                push (RecKind::control, beatNow());
        }

        void process (float* L, float* R, int n) noexcept
        {
            if (! running)
            {
                engine.process (L, R, n);
                return;
            }
            const double was = engine.clipBeat();
            engine.process (L, R, n);
            if (engine.clipLoops() && engine.clipBeat() < was)
                wrapped();
            shownBeat.store (beatNow(), std::memory_order_relaxed);
        }

    private:
        double beatNow() const noexcept { return aheadOfLoop ? 0.0 : engine.clipBeat(); }

        /** How far the clip's beat may be from where it was without a jump: the host's position by the engine's own rule, and
            a trigger, which changes from one clock to another, not at all. */
        static constexpr double kJitter = 0.1, kSameBeat = 1e-6;

        /** A call that may start, stop or move the clip's clock, and what Rec has to know of it. */
        template <class Change>
        void moving (Change&& change, double tolerance) noexcept
        {
            if (! on)
            {
                change();
                return;
            }
            const double was = engine.clipBeat(), wasShown = beatNow();
            change();
            if (! running)
            {
                if (engine.isPlaying())
                    start();
                return;
            }
            if (! engine.isPlaying())
            {
                push (RecKind::end, wasShown);
                running = false;
                return;
            }
            const double now = engine.clipBeat(), length = engine.clipLength();
            double d = now - was;
            if (engine.clipLoops())
                d -= length * std::round (d / length);
            if (std::abs (d) > tolerance)
            {
                aheadOfLoop = false;
                push (RecKind::jump, wasShown, now);
            }
            else if (engine.clipLoops() && now < was - length * 0.5)
            {
                wrapped();   // a small step forward over the loop end (a tempo change follows the host)
            }
            else if (engine.clipLoops() && now > was + length * 0.5)
            {
                aheadOfLoop = true;   // a small step back over it: that loop end was reported already
            }
        }

        void start() noexcept
        {
            running = true;
            aheadOfLoop = false;
            push (RecKind::begin, beatNow());
            shownBeat.store (beatNow(), std::memory_order_relaxed);
        }

        void wrapped() noexcept
        {
            if (! aheadOfLoop)
                push (RecKind::wrap, 0.0);
            aheadOfLoop = false;
        }

        void push (RecKind kind, double beat, double to = 0.0, double note = 0.0, double velocity = 0.0) noexcept
        {
            RecEvent e;
            e.kind = kind;
            e.note = static_cast<std::uint8_t> (note > 0.0 ? (note < 127.0 ? note + 0.5 : 127.0) : 0.0);
            e.sustain = engine.isSustained();
            e.session = seen >> 1;
            e.dropped = lost.load (std::memory_order_relaxed);
            e.sample = engine.sampleTime();
            e.beat = beat;
            e.to = to;
            e.velocity = velocity;
            e.bend = engine.bendNow();
            e.wheel[0] = engine.wheelNow (0);
            e.wheel[1] = engine.wheelNow (1);
            e.step = 0.03 * engine.tempo() / 60.0;
            if (! queue.push (e))
                lost.fetch_add (1u, std::memory_order_relaxed);
        }

        Engine& engine;
        RecQueue queue;
        std::atomic<std::uint32_t> word { 0 };   // bit 0: Rec is on; above it the session's number
        std::atomic<std::uint32_t> lost { 0 };
        std::atomic<double> shownBeat { 0.0 };

        // audio thread
        std::uint32_t seen = 0;
        bool on = false;
        bool running = false;       // on, and the clock runs
        bool aheadOfLoop = false;   // the clock stepped back over a loop end already reported: 0 until it passes it again
    };
}
