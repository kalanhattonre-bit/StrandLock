#pragma once

// Which keys StrandLock keeps (PLUGIN-PLAN 4 M4 "keys", 7.6 decision 3; sl-ui.js's keydown handler). With Keys off,
// every key goes on to Cubase: route () returns false and does nothing. With Keys on, StrandLock keeps the keys it
// gets (M0's rule) and runs its shortcuts, except two that go on to Cubase, with or without a modifier: Space (play and stop) and
// the number pad's 0 (stop; 7.12 decision 21).
//
// The shortcuts with Keys on: Ctrl+Z Undo, Ctrl+Shift+Z and Ctrl+Y Redo, Delete and Backspace delete the selected
// notes, Ctrl+A selects every note, Ctrl+D duplicates, Ctrl+C / Ctrl+V copy and paste lanes, 1 to 9 and 0 pick the mode (on the
// number pad 1 to 8; its 9 does nothing), Escape clears the selection, B arms Slide into, N switches Nodes (M5). (On a Mac, Cmd stands for
// Ctrl.) Alt with a key runs nothing. The other keys go to the live keyboard (LiveKeys, M8.5: the prototype's A to ; note
// keys, Z and X). While the Divide badge is open (M8.5) the digits, Backspace, Enter and Escape are its keys first,
// the number pad's 0 too.
//
// Message thread only. The editor's keyPressed hands every key to route ().

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <utility>

namespace sl::ui
{
    /** What the shortcuts call. An empty function is a shortcut that does nothing yet (the key is still kept). */
    struct KeyActions
    {
        std::function<void()> undo, redo, deleteSelection, selectAll, duplicate, copyLanes, pasteLanes, clearSelection, armLink, toggleNodes;
        std::function<void (int mode)> setMode;

        /** M8.5: a key the open Divide badge takes (true) before any shortcut. */
        std::function<bool (const juce::KeyPress&)> divideKey;

        /** M8.5: a key that is no shortcut, for the live keyboard. */
        std::function<bool (const juce::KeyPress&)> noteKey;
    };

    class KeyRouter
    {
    public:
        KeyRouter() = default;
        explicit KeyRouter (KeyActions a) : actions (std::move (a)) {}

        KeyActions actions;

        /** True when StrandLock keeps the key (it ran a shortcut, or Keys is on); false when it goes on to Cubase. */
        bool route (const juce::KeyPress& key, bool keysOn) const;

        /** Whether route keeps the key, without running anything: with Keys on every key but Space and the number pad's 0
            (which an open Divide badge takes first). */
        static bool keeps (const juce::KeyPress& key, bool keysOn) noexcept;

        /** A key went up (the editor's keyStateChanged). A held B or N repeats its key press until it is let go, and
            only its first press toggles Slide into or Nodes (sl-ui.js ignores repeated keys); after this the next one
            toggles again. */
        void keyReleased() const noexcept { toggleKeyHeld = Shortcut::none; }

        enum class Shortcut { none, undo, redo, deleteSelection, selectAll, duplicate, copyLanes, pasteLanes, clearSelection, armLink, mode,
                              toggleNodes };

        struct Hit
        {
            Shortcut what = Shortcut::none;
            int mode = 0;   // Shortcut::mode: 1 .. 10
        };

        /** The shortcut a key names when Keys is on (none for Space and for keys that are not shortcuts). */
        static Hit shortcutFor (const juce::KeyPress& key);

    private:
        mutable Shortcut toggleKeyHeld = Shortcut::none;   // B or N toggled and is not known to be let go yet
    };
}
