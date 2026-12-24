#pragma once

// The editor's commands to the audio thread (PLUGIN-PLAN 1.3): an rt::SpscFifo of plain UiCommands, pushed by
// the message thread (one producer) and drained by processBlock at the start of each block (one consumer).
// Push never blocks or allocates and fails when the queue is full (256 commands waiting: the audio thread has
// stopped, so the command would not be heard anyway).
//
// What processBlock does with each (Integration):
//   auditionOn     engine.noteOn (note, velocity, {startPos})   the piano strip, or holding the mouse on the
//                                                                waveform (startPos = where, 0..1 of the Region)
//   auditionOff    engine.noteOff (note)
//   letGoWheel     engine.releaseController (mod1 or mod2)      "Let go" on the Mod wheels tab
//   allNotesOff    engine.allNotesOff ()
//   previewStart   taken and ignored: Preview (U5, M6) is a switch the audio thread reads every block and turns off
//   previewStop    itself when the host plays (StrandLockProcessor::setPreview), so it is an atomic word, not a command
//   midiLearnArm   MidiRouter reports the next other CC for that wheel (M8); wheel -1 disarms
//   setController  engine.setController (controller, value)     M8 W3: the Mod wheels tab's own wheels, Bend and Sustain
//   rawAuditionOn  engine.rawAuditionOn (startPos)              M7 V4: holding the mouse on the waveform outside the
//                                                                Region (startPos = where, 0..1 of the sound): the sound
//                                                                as recorded from there
//   rawAuditionOff engine.rawAuditionOff ()                      its 30 ms fade out
//   hearNote       kept (the newest one) until the engine has a snapshot of its pattern with at least that clip version, then
//                  engine.hearNote; dropped after 1 s (T1, plan 7.14 decision 6). hearChord is the same with the notes around it
//   hearTone       engine.hearTone (velocity = 0..1, startPos = the pitch, key = again)
//   hearLetGo      engine.hearLetGo ()                           the mouse button is up
//   hearStop       engine.hearStop ()                            silence now

#include "rt/SpscFifo.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <type_traits>

namespace sl::doc
{
    enum class UiCommandKind : std::uint8_t
    {
        auditionOn,
        auditionOff,
        letGoWheel,
        allNotesOff,
        previewStart,
        previewStop,
        midiLearnArm,
        rawAuditionOn,    // M7 V4
        rawAuditionOff,
        setController,    // M8 W3
        hearNote,         // T1
        hearChord,
        hearTone,
        hearLetGo,
        hearStop
    };

    struct UiCommand
    {
        UiCommandKind kind = UiCommandKind::allNotesOff;
        std::int8_t note = 60;           // auditionOn / auditionOff: MIDI note 0..127 (60 = C3)
        std::int8_t wheel = 0;           // letGoWheel, midiLearnArm: 0 = Mod 1, 1 = Mod 2 (midiLearnArm: -1 disarms);
                                         // setController: 0 = Mod 1, 1 = Mod 2, 2 = Bend, 3 = Sustain (engine::Ctrl)
        bool key = false;                // auditionOn / auditionOff: a key played on the piano strip, which Rec records (M8 W3)
        double velocity = 0.8;           // auditionOn: 0..1 (the prototype auditions at 0.7 on the strip, 0.8 on the waveform);
                                         // setController: the value
        double startPos = std::numeric_limits<double>::quiet_NaN();   // auditionOn: 0..1 of the Region, NaN = none

        // T1: hearing notes. stamp is when it was asked for (juce::Time::getMillisecondCounter): Cubase can stop asking for sound
        // while it is stopped, and what waited here since then must not sound when it goes on.
        std::int8_t slot = 0;            // hearNote, hearChord: the pattern
        std::uint32_t idHash = 0;        // the note's id (core::idHash)
        std::uint32_t stamp = 0;
        std::uint64_t clipVersion = 0;   // the document's version that holds the note as it is now

        /** T1: the note with this id in a pattern, as the song plays it; chord: with every note that sounds where it starts. */
        static UiCommand hearNote (int pattern, std::uint32_t noteIdHash, std::uint64_t version, bool chord, std::uint32_t now) noexcept
        {
            UiCommand c;
            c.kind = chord ? UiCommandKind::hearChord : UiCommandKind::hearNote;
            c.slot = static_cast<std::int8_t> (pattern < 0 ? 0 : pattern > 127 ? 127 : pattern);
            c.idHash = noteIdHash;
            c.clipVersion = version;
            c.stamp = now;
            return c;
        }

        /** T1: a plain tone at any pitch; again: a new start, else the tone that sounds moves there. */
        static UiCommand hearTone (double pitch, double vel, bool again, std::uint32_t now) noexcept
        {
            UiCommand c;
            c.kind = UiCommandKind::hearTone;
            c.startPos = pitch;
            c.velocity = vel;
            c.key = again;
            c.stamp = now;
            return c;
        }

        static UiCommand hearLetGo() noexcept
        {
            UiCommand c;
            c.kind = UiCommandKind::hearLetGo;
            return c;
        }

        static UiCommand hearStop() noexcept
        {
            UiCommand c;
            c.kind = UiCommandKind::hearStop;
            return c;
        }

        static UiCommand auditionOn (int midiNote, double vel, double startPosition = std::numeric_limits<double>::quiet_NaN()) noexcept
        {
            UiCommand c;
            c.kind = UiCommandKind::auditionOn;
            c.note = static_cast<std::int8_t> (midiNote < 0 ? 0 : midiNote > 127 ? 127 : midiNote);
            c.velocity = vel;
            c.startPos = startPosition;
            return c;
        }

        static UiCommand auditionOff (int midiNote) noexcept
        {
            UiCommand c;
            c.kind = UiCommandKind::auditionOff;
            c.note = static_cast<std::int8_t> (midiNote < 0 ? 0 : midiNote > 127 ? 127 : midiNote);
            return c;
        }

        /** M8 W3: a key pressed or let go on the piano strip. It plays as an audition does, and Rec records it. */
        static UiCommand keyOn (int midiNote, double vel) noexcept
        {
            UiCommand c = auditionOn (midiNote, vel);
            c.key = true;
            return c;
        }

        static UiCommand keyOff (int midiNote) noexcept
        {
            UiCommand c = auditionOff (midiNote);
            c.key = true;
            return c;
        }

        /** M8 W3: 0 = Mod 1, 1 = Mod 2 (0..1), 2 = Bend (-1..1), 3 = Sustain (0 or 1). */
        static UiCommand setController (int controller, double value) noexcept
        {
            UiCommand c;
            c.kind = UiCommandKind::setController;
            c.wheel = static_cast<std::int8_t> (controller < 0 ? 0 : controller > 3 ? 3 : controller);
            c.velocity = value;
            return c;
        }

        static UiCommand letGoWheel (int wheelIndex) noexcept
        {
            UiCommand c;
            c.kind = UiCommandKind::letGoWheel;
            c.wheel = static_cast<std::int8_t> (wheelIndex == 1 ? 1 : 0);
            return c;
        }

        static UiCommand allNotesOff() noexcept
        {
            UiCommand c;
            c.kind = UiCommandKind::allNotesOff;
            return c;
        }

        static UiCommand previewStart() noexcept
        {
            UiCommand c;
            c.kind = UiCommandKind::previewStart;
            return c;
        }

        static UiCommand previewStop() noexcept
        {
            UiCommand c;
            c.kind = UiCommandKind::previewStop;
            return c;
        }

        static UiCommand midiLearnArm (int wheelIndex) noexcept
        {
            UiCommand c;
            c.kind = UiCommandKind::midiLearnArm;
            c.wheel = static_cast<std::int8_t> (wheelIndex == 0 || wheelIndex == 1 ? wheelIndex : -1);
            return c;
        }

        /** M7 V4: the sound as recorded from where (0..1 of the sound's frames). */
        static UiCommand rawAuditionOn (double where) noexcept
        {
            UiCommand c;
            c.kind = UiCommandKind::rawAuditionOn;
            c.startPos = where;
            return c;
        }

        static UiCommand rawAuditionOff() noexcept
        {
            UiCommand c;
            c.kind = UiCommandKind::rawAuditionOff;
            return c;
        }
    };

    static_assert (std::is_trivially_copyable_v<UiCommand>, "commands cross threads as plain bytes");

    inline constexpr std::size_t kCommandQueueSize = 256;

    using CommandQueue = rt::SpscFifo<UiCommand, kCommandQueueSize>;
}
