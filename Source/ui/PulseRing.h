#pragma once

// A ring that pulses three times around a control and goes (T1, plan 7.14 decision 16: the Build button, when a note is
// dragged in a mode where notes stay put). It takes no clicks and changes no layout. Message thread only.

#include "Theme.h"

#include <cmath>

namespace sl::ui
{
    class PulseRing final : public juce::Component,
                            private juce::Timer
    {
    public:
        explicit PulseRing (const Theme& t) : theme (t)
        {
            setInterceptsMouseClicks (false, false);
            setVisible (false);
        }

        /** Three pulses around area (the parent's pixels). */
        void pulse (juce::Rectangle<int> area)
        {
            setBounds (area.expanded (margin));
            step = 0;
            setVisible (true);
            toFront (false);
            startTimerHz (30);
        }

        bool isPulsing() const noexcept { return isTimerRunning(); }

        void paint (juce::Graphics& g) override
        {
            // from strong to nothing, three times
            const float phase = (float) (step % stepsEach) / (float) stepsEach;
            g.setColour (theme (Tok::acc).withMultipliedAlpha (1.0f - phase));
            const auto r = getLocalBounds().toFloat().reduced (1.5f + 3.0f * (1.0f - phase));
            g.drawRoundedRectangle (r, Theme::corner + 2.0f, 2.5f);
        }

    private:
        void timerCallback() override
        {
            if (++step >= pulses * stepsEach)
            {
                stopTimer();
                setVisible (false);
                return;
            }
            repaint();
        }

        static constexpr int margin = 5, pulses = 3, stepsEach = 11;

        const Theme& theme;
        int step = 0;
    };
}
