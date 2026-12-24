#pragma once

// The ruler over the roll (PLUGIN-PLAN 4 M4, 7.6 R2; sl-ui.js drawRuler, shell.html #rulerWrap): a tick at every
// beat, a taller one with the bar's number at every bar, scrolled with the roll. While Cubase plays, a small
// triangle in the playhead colour marks where the playhead is (the prototype's triangle marks where its own Play
// starts; in the plugin Cubase's transport decides that, so the triangle follows the playhead instead).
// T1 (plan 7.14 decisions 9, 10 and 12): a press sets StrandLock's own start marker, a larger triangle in the same colour, and
// Preview plays from there; a drag moves it; a right-click takes it away. The Ruler only says what the mouse asks for: RollView
// (RollStart.cpp) does it.

#include "RollGeometry.h"

#include "ui/Theme.h"

#include <functional>
#include <optional>

namespace sl::ui::roll
{
    class Ruler final : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        Ruler (const Theme&, const RollGeometry&);

        /** The playhead in beats while Cubase plays (nothing while stopped). */
        void setPlayhead (std::optional<double> beat);

        /** The start marker in beats, or none. */
        void setMarker (std::optional<double> beat);

        /** The beat of the pattern under x: the nearest line of the grid (in beats; 0 = Free: exactly there). Nothing before bar 1
            or past the pattern's end. */
        std::optional<double> beatAt (double x, double gridBeats) const;

        std::function<void()> onPress;                  // any press, before anything else
        std::function<double()> grid;                   // the Grid in beats, 0 = Free
        std::function<void (double beat)> onMarker;     // the marker goes to this beat
        std::function<void()> onPlay;                   // play from the marker: at the press, and at the end of a drag that moved it
        std::function<void()> onRemove;                 // a right-click

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;

    private:
        double gridFor (const juce::MouseEvent&) const;
        void repaintMark (std::optional<double> beat);

        const Theme& theme;
        const RollGeometry& geo;
        std::optional<double> playhead, marker;
        std::optional<double> pressed;   // the beat the held press put the marker at last
        bool moved = false;              // the held press has moved it since
    };
}
