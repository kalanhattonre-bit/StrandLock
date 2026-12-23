#pragma once

// The computer keyboard as a piano (sl-ui.js KMAP, liveOn, liveOff and app.oct; PLUGIN-PLAN 7.11 decision 8): with Keys on,
// A W S E D F T G Y H U J K O L P ; play 17 keys from C at velocity 0.8, and Z and X move them an octave down and up
// (24 to 96) with the prototype's toast. A held key sounds until it is let go: its repeats do nothing, and an octave
// change leaves it on the pitch it started. When the window loses the keyboard, or Keys goes off, every held key is let go.
//
// JUCE says that a key went up but not which one, so checkHeld () asks the system about each key held (isDown). The
// KeyRouter hands keys here only with Keys on, so with Keys off nothing plays and every key goes to Cubase.
//
// Message thread only.

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <vector>

namespace sl::ui
{
    class LiveKeys
    {
    public:
        static constexpr double velocity = 0.8;
        static constexpr int lowestOctave = 24, highestOctave = 96;

        /** A key goes down or up at a MIDI pitch (doc::UiCommand::keyOn and keyOff, so Rec records it). */
        std::function<void (int pitch, double vel)> onKey;
        std::function<void (int pitch)> offKey;

        std::function<void (const juce::String&)> toast;

        /** Whether the key with this code is down now (juce::KeyPress::isKeyCurrentlyDown unless a test sets it). */
        std::function<bool (int keyCode)> isDown;

        LiveKeys();

        /** How many semitones above C this key plays (0..16), or -1. */
        static int offsetOf (int keyCode) noexcept;

        /** A key press: true when it is one of these keys (a note, or Z and X), with no Ctrl or Alt. A repeat changes nothing. */
        bool press (const juce::KeyPress& key);

        /** A key went up somewhere: lets go of every held key that is no longer down. */
        void checkHeld();

        /** Lets go of every held key. */
        void letGo();

        /** The pitch A plays: 60 (C3) at first. */
        int getOctave() const noexcept { return octave; }

        /** How many note keys are held. */
        int getHeldCount() const noexcept;

    private:
        struct Held
        {
            int code = 0;
            int pitch = -1;   // -1: Z or X (held, so that its repeats do nothing)
        };

        void release (int pitch);

        std::vector<Held> held;
        int octave = 60;
    };
}
