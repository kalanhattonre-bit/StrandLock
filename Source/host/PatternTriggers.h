#pragma once

// The trigger zone and the triggered pattern's place in time (M8.5; PLUGIN-PLAN 1.10 "Triggered play", 4 "M8.5", 7.11 decisions
// 3, 5 and 11). With the bank's Play on Triggered, 16 notes of the keyboard each hold one pattern. MidiRouter asks here whether a
// note is a trigger, and HostSync's block says where the song is.
//
// - One pattern plays at a time, and the newest trigger wins. The note-off of an older one does nothing. A note pressed twice and
//   let go once is still down.
// - The pattern's beat is the time minus its patternOrigin. Start From the note: the origin is the trigger's own moment, so the
//   pattern starts at its bar 1. Locked to the song: the origin is the song's bar 1 plus the pattern's offsetBeats. A pattern
//   whose loop is off counts whole lengths from there: the trigger starts at the song's place in it, and it plays on to its end.
// - The time is the host's position. While the host is stopped, or gives none, it is counted in samples from the trigger on:
//   StrandLock can be played then too. Locked starts at the place where the song stands.
// - From the note, the pattern goes on from its note-on whatever the song does while the note is held: at a cycle's end, or when
//   the position is moved, the origin moves along. Locked follows the song there.
// - When the host stops, the pattern stops, whether or not the note-off comes. While Preview plays there are no triggers: the
//   selected pattern plays then, and a note in the zone plays nothing.
//
// Audio thread: plain arithmetic, no allocation.

#include "HostSync.h"

#include "engine/EngineConfig.h"

#include <array>
#include <cstdint>
#include <limits>
#include <optional>

namespace sl::host
{
    /** How the bank plays now (the processor sets it before each block). */
    struct TriggerSettings
    {
        bool on = false;       // Play on Triggered
        bool locked = false;   // Start: Locked to the song
        int zoneStart = 0;     // the zone's first note: 0 .. 112
        std::array<double, engine::kPatternSlots> offsets {};   // each pattern's offsetBeats
        std::array<double, engine::kPatternSlots> once {};      // the length in beats of a pattern whose loop is off; 0: it loops
    };

    class PatternTriggers
    {
    public:
        struct Start
        {
            int slot = 0;
            double beat = 0.0;   // where the pattern starts
        };

        /** Before beginBlock. Play back on Follow song lets the pattern go. */
        void set (const TriggerSettings& now) noexcept;

        /** The block HostSync planned, of n samples. */
        void beginBlock (const BlockTransport& block, int n, double sampleRate) noexcept;

        /** Every key is up, and the time starts again (AudioProcessor::reset, prepareToPlay). */
        void reset() noexcept;

        /** Every trigger is let go (all notes off). */
        void letGo() noexcept;

        //==========================================================================================
        // MidiRouter, at sample `at` of the block.

        /** The note is in the zone, and Play is on Triggered. */
        bool takes (int note) const noexcept { return settings.on && note >= settings.zoneStart && note < settings.zoneStart + engine::kPatternSlots; }

        /** The note went down as a trigger and is not up yet (its note-off is no key's, also when the zone has moved since). */
        bool isDown (int note) const noexcept { return note >= 0 && note < 128 && down[static_cast<std::size_t> (note)] > 0; }

        /** A trigger's note-on: the pattern to start, and where. Nothing while Preview plays. */
        std::optional<Start> press (int note, int at) noexcept;

        /** A trigger's note-off: the slot to release, or -1 when another trigger has taken over (or the note is still down). */
        int lift (int note) noexcept;

        /** The held pattern's beat at the block's first sample, and at the host's cycle wrap inside it (call it there, once: the
            presses after it are in the new pass). NaN when none is held. */
        double beatAtStart() const noexcept;
        double beatAtWrap() noexcept;

        /** The slot held, or -1. */
        int heldSlot() const noexcept { return held; }

    private:
        double timeAt (int at) const noexcept;
        double lockedOrigin (int slot, double time) const noexcept;

        /** A host position this far from where the last block ended is a jump (the engine's rule), and not jitter. */
        static constexpr double kJumpBeats = 0.1;

        TriggerSettings settings;
        std::array<std::uint8_t, 128> down {};   // how often each note was pressed and not let go
        int held = -1;                           // the slot that plays
        int heldNote = -1;                       // its trigger
        double patternOrigin = 0.0;              // the time of the pattern's beat 0

        // This block's time: the host's position, or our own count.
        bool previewing = false, rolling = false, onHost = false;
        double startsAt = 0.0, endsAt = 0.0;     // at the first sample, and at the next block's
        double beatsPerSample = 0.0;
        double cursor = std::numeric_limits<double>::quiet_NaN();   // the host's position, also while it is stopped
        int wrapAt = -1;
        double wrapsTo = 0.0;
        bool wrapped = false;
    };
}
