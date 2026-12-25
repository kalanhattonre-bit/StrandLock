#pragma once

// Who has the computer keyboard (PLUGIN-PLAN 7.14, decisions 22 and 23). A press on StrandLock's window takes the keyboard,
// as in any plug-in. With Keys off StrandLock uses only Backspace and Delete. Space, the number pad's transport keys and Ctrl+S
// go on to Cubase while StrandLock keeps the keyboard (so the Backspace after them is still StrandLock's), and at any other key
// the keyboard goes back to Cubase with it.
//
// JUCE posts a key that nobody in StrandLock takes to the parent window, the frame Cubase put around StrandLock: that is how
// the key itself reaches Cubase. This class does the other half: it remembers the window of Cubase that had the keyboard
// before StrandLock, and gives the keyboard back to it.
//
// It is the only place that calls Windows about the keyboard. On Linux every function does nothing. Message thread only.

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace sl::host
{
    class KeyboardHandover
    {
    public:
        /** editor: the component that takes StrandLock's keys. */
        explicit KeyboardHandover (juce::Component& editor);

        /** A window that closes while it, or the frame around it, has the keyboard gives it back to Cubase's window that had it
            (never to the frame, which closes too). */
        ~KeyboardHandover();

        /** Looks who has the keyboard, and remembers it when it is a window of Cubase: not StrandLock's own (nor another open
            StrandLock's), and not the frame around StrandLock, which only passes the keyboard through while a press opens it. The
            editor calls it on its timer and when it is put into a window. */
        void look();

        /** Gives the keyboard back to the window that had it. Another window must not come in front of StrandLock's by that:
            when it would, or when nobody is known to have had the keyboard, the frame around StrandLock gets it. True when the
            keyboard was StrandLock's and went to another window. */
        bool handBack();

        /** The keyboard is in StrandLock's window (or in one inside it). */
        bool isOurs() const;

        /** Whether the key that is going down now is one of these (JUCE's keyStateChanged does not say which key moved). */
        static bool isBackspaceOrDeleteDown();
        static bool isUndoOrRedoDown();   // Ctrl with Z or Y
        static bool isEscapeDown();
        static bool isReturnDown();
        static bool isSpaceDown();

        /** The key that is really pressed. Inside Cubase JUCE names the number pad's digits and signs by the character they type,
            so its 0 looks like the 0 above the letters; Windows' own key state tells them apart. Every other key is given back
            as it came. */
        static juce::KeyPress asPressed (const juce::KeyPress&);

        /** What a JUCE list that is open asks for a key it has no use for: JUCE keeps every key while a list is open, so the
            editor closes the list, passes the key on itself (passOn) and gives the keyboard back. True when an editor took
            care of it. The editor whose window has the keyboard is asked. */
        std::function<bool (const juce::KeyPress&)> onListKey;
        static bool offerListKey (const juce::KeyPress&);

        /** Posts the key to the frame around StrandLock, as JUCE does with a key that nobody took. */
        void passOn (const juce::KeyPress&);

    private:
        juce::Component& editor;
        void leave();             // the window goes away: the keyboard goes back

        void* window = nullptr;   // StrandLock's window (JUCE's, inside the frame), as of the last look ()
        void* frame = nullptr;    // the one Cubase put around it
        bool hadIt = false;       // whether StrandLock had the keyboard then

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KeyboardHandover)
    };
}
