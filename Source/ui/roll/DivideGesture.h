#pragma once

// Divide on the roll (PLUGIN-PLAN 4 M8.5 deliverable 1, 7.11 decision 2): a pure state machine beside RollGestures. With
// the pointer over a selected note in Build, the mouse wheel opens a preview: a count N, which the view shows as a badge
// and as cut lines on every selected note. The wheel changes N by one a notch (Shift steps through the musical counts),
// digits type it, a click or Enter divides, and Esc or leaving the selected notes lets go.
//
// The preview is only this state: the clip, the undo history and the engine know nothing of it until commit (), which is
// one SelectionTools::divide and one undo step. In a lane mode nothing opens (notes are locked there), so the wheel does
// what it always does.
//
// Points are roll pixels (RollGeometry's). Message thread only.

#include "RollGestures.h"
#include "SelectionBar.h"

#include "model/Clip.h"

#include <array>
#include <string>
#include <vector>

namespace sl::ui::roll
{
    class DivideGesture
    {
    public:
        DivideGesture (RollGestures& gestures, SelectionTools& selectionTools) noexcept : g (gestures), tools (selectionTools) {}

        DivideGesture (const DivideGesture&) = delete;
        DivideGesture& operator= (const DivideGesture&) = delete;

        /** JUCE's wheel delta for one notch of a mouse wheel on Windows (120 of its units: 0.5 x 120 / 256). */
        static constexpr double notch = 0.234375;

        /** The counts Shift + the wheel steps through. */
        static constexpr std::array<int, 14> ladder { 1, 2, 3, 4, 6, 8, 12, 16, 24, 32, 48, 64, 96, 128 };

        /** n after steps notches: one each (held to 1..128), or the next counts of the ladder. */
        static int stepped (int n, int steps, bool onLadder) noexcept;

        bool isOpen() const noexcept { return open; }

        /** N, 1..128. */
        int count() const noexcept { return n; }

        /** The point is over a selected note in Build (what a click there would hit first, as RollGeometry::hitNote). */
        bool isOverSelected (double x, double y);

        /** The wheel moved at a point: true when Divide takes it. It takes it over a selected note in Build, or anywhere the
            view says the open preview still holds (its badge). delta is JUCE's deltaY; what is less than a notch adds up. */
        bool wheel (double x, double y, double delta, bool shift, bool onBadge = false);

        /** The pointer moved with no button down: off the selected notes (and off the badge) the preview goes. True while it
            is open. */
        bool move (double x, double y, bool onBadge = false);

        /** A left press: true when it was the preview's. Over a selected note it divides; beside the badge, off the selected
            notes, the preview goes and nothing else happens. Anywhere else the preview goes, and the press does what it
            always does. */
        bool press (double x, double y, bool onBadge = false);

        // The keys while the badge shows (Keys on): digits type N, Backspace takes the last one away.
        void typeDigit (int digit);
        void backspace();

        /** The number box: N as typed (held to 1..128). */
        void setCount (int count);

        /** Divides the selected notes by N: one undo step "Divide (\xc3\xb7N)". A count of 1 changes nothing and adds no step.
            The preview goes either way. True when the clip changed. */
        bool commit();

        /** The preview goes with nothing changed. */
        void cancel() noexcept;

        /** The clip, the selection or the mode is not what the preview opened on (Undo, a key, Rec, a project): it no longer
            shows what a click would do. */
        bool isStale() const;

    private:
        void openAt();

        RollGestures& g;
        SelectionTools& tools;
        bool open = false;
        int n = 1;
        bool typing = false;     // the digits so far were typed: the next one goes after them
        double part = 0.0;       // the part of a notch the wheel has moved
        model::ClipPtr clip;     // what the preview opened on
        std::vector<std::string> selected;
    };
}
