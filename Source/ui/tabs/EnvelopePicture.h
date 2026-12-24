#pragma once

// The Shape tab's picture of the amp envelope (M8.6; docs/shaping/ui-spec.md section 3): Attack up, Decay down to Sustain, the hold,
// and Release after the dashed line where the note ends. The falls are drawn with the engine's own curve (engine/AmpEnvelope), so the
// picture cannot disagree with the sound. The times are squeezed to fit, so it is a shape and not a ruler. Not draggable.

#include "core/Inst.h"
#include "ui/Controls.h"
#include "ui/Theme.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <vector>

namespace sl::ui
{
    class EnvelopePicture final : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        explicit EnvelopePicture (const Theme&);

        static constexpr int width = 82;

        /** What it says: its tooltip, and the hint line while the mouse is on it. */
        static constexpr const char* help = "The shape of every note: Attack up, Decay down to Sustain, hold, then Release after the note ends (the dashed "
                                            "line). Long times are squeezed to fit.";

        /** The curve inside a box usableWidth wide: the four parts' widths, and its points with y = the level, 0..1. */
        struct Shape
        {
            double attack = 0, decay = 0, hold = 0, release = 0;
            std::vector<juce::Point<double>> points;   // x from 0 to usableWidth

            double noteEnd() const noexcept { return attack + decay + hold; }
        };

        static constexpr double usableWidth = 76.0;
        static Shape shapeOf (const core::ShapeSettings&);

        /** The settings now. It redraws only when one of the envelope's four changed. */
        void setValues (const core::ShapeSettings&);
        const core::ShapeSettings& getValues() const noexcept { return values; }

        /** How often a change made it redraw (for the tests). */
        int getRedraws() const noexcept { return redraws; }

        void resized() override;
        void paint (juce::Graphics&) override;

    private:
        const Theme& theme;
        Caption title;
        core::ShapeSettings values;
        Shape shape;
        int redraws = 0;
    };
}
