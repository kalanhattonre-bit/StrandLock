#include "EnvelopePicture.h"

#include "engine/AmpEnvelope.h"
#include "ui/ShapeTabRules.h"

#include <algorithm>
#include <cmath>

namespace sl::ui
{
    namespace
    {
        constexpr int kCurvePoints = 24;   // for each of the two falls

        /** A time squeezed to 0..1: 0 ms to 10 s. */
        double squeezed (double ms) noexcept
        {
            return std::clamp (std::log2 (1.0 + ms / 8.0) / std::log2 (1251.0), 0.0, 1.0);
        }
    }

    EnvelopePicture::EnvelopePicture (const Theme& t)
        : theme (t), title (t, "Envelope", Caption::Style::label), shape (shapeOf (values))
    {
        setTooltip (help);
        title.setInterceptsMouseClicks (false, false);
        addAndMakeVisible (title);
    }

    EnvelopePicture::Shape EnvelopePicture::shapeOf (const core::ShapeSettings& s)
    {
        Shape out;
        const double level = std::clamp (s.ampSustain, 0.0, 1.0);
        const bool falls = level < rules::kFullSustain;
        out.attack = 2.0 + 20.0 * squeezed (s.ampAttack);
        out.decay = falls ? 4.0 + 18.0 * squeezed (s.ampDecay) : 0.0;
        out.release = 4.0 + 20.0 * squeezed (s.ampRelease);
        out.hold = usableWidth - out.attack - out.decay - out.release;

        out.points.reserve ((std::size_t) (2 * kCurvePoints + 3));
        out.points.emplace_back (0.0, 0.0);
        out.points.emplace_back (out.attack, 1.0);
        const auto fall = [&out] (double from, double length, double ms, double top, double bottom)
        {
            const auto f = engine::amp::makeFall (1.0 / kCurvePoints, ms);
            for (int i = 1; i <= kCurvePoints; ++i)
                out.points.emplace_back (from + length * i / kCurvePoints, bottom + (top - bottom) * engine::amp::fallAt (f, i));
        };
        if (falls)
            fall (out.attack, out.decay, s.ampDecay, 1.0, level);
        const double held = falls ? level : 1.0;
        out.points.emplace_back (out.noteEnd(), held);
        fall (out.noteEnd(), out.release, s.ampRelease, held, 0.0);
        return out;
    }

    void EnvelopePicture::setValues (const core::ShapeSettings& s)
    {
        const auto differs = [] (double a, double b) { return a < b || b < a; };
        if (! differs (s.ampAttack, values.ampAttack) && ! differs (s.ampDecay, values.ampDecay) && ! differs (s.ampSustain, values.ampSustain)
            && ! differs (s.ampRelease, values.ampRelease))
            return;
        values = s;
        shape = shapeOf (values);
        ++redraws;
        repaint();
    }

    void EnvelopePicture::resized()
    {
        title.setBounds (0, 0, getWidth(), 16);
    }

    void EnvelopePicture::paint (juce::Graphics& g)
    {
        const juce::Rectangle<float> box (0.5f, 17.5f, (float) getWidth() - 1.0f, 53.0f);
        g.setColour (theme (Tok::roll));
        g.fillRoundedRectangle (box, 4.0f);
        g.setColour (theme (Tok::line));
        g.drawRoundedRectangle (box, 4.0f, 1.0f);

        constexpr float left = 3.0f, bottom = 68.0f, height = 46.0f;
        const auto at = [] (juce::Point<double> p) { return juce::Point<float> (left + (float) p.x, bottom - height * (float) p.y); };
        juce::Path line;
        line.startNewSubPath (at (shape.points.front()));
        for (std::size_t i = 1; i < shape.points.size(); ++i)
            line.lineTo (at (shape.points[i]));
        juce::Path ribbon (line);
        ribbon.closeSubPath();   // it starts and ends on the bottom line
        const auto blue = theme (Tok::laneAmp);
        g.setColour (blue.withMultipliedAlpha (theme.number (Tok::aAct)));
        g.fillPath (ribbon);

        const float end = left + (float) shape.noteEnd();
        const float dashes[] = { 2.0f, 3.0f };
        g.setColour (theme (Tok::dim));
        g.drawDashedLine (juce::Line<float> (end, bottom - height, end, bottom), dashes, 2, 1.0f);

        g.setColour (blue);
        g.strokePath (line, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
}
