#include "MessagePanel.h"

#include <cmath>
#include <utility>

namespace sl::ui
{
    namespace
    {
        constexpr int kPad = 18, kTitleHeight = 22, kLineGap = 7, kButtonHeight = 28, kButtonPad = 14;
    }

    MessagePanel::MessagePanel (const Theme& t)
        : theme (t), doIt (t, {}), closeButton (t, {})
    {
        for (auto* b : { &doIt, &closeButton })
        {
            b->setFontPx (13.0f);
            b->setPadX ((float) kButtonPad);
            addAndMakeVisible (*b);
        }
        doIt.setToggleState (true, juce::dontSendNotification);   // filled with the accent
        doIt.onClick = [this]
        {
            const auto action = message.onDoIt;
            close();
            if (action)
                action();
        };
        closeButton.onClick = [this] { close(); };
        setVisible (false);
    }

    void MessagePanel::open (Message m)
    {
        message = std::move (m);
        doIt.setButtonText (message.doIt);
        doIt.setVisible (message.doIt.isNotEmpty());
        closeButton.setButtonText (message.close);
        resized();
        setVisible (true);
        toFront (false);
        repaint();
    }

    void MessagePanel::close()
    {
        setVisible (false);
        message.onDoIt = nullptr;
    }

    bool MessagePanel::takeKey (const juce::KeyPress& key)
    {
        if (! isOpen())
            return false;
        if (key.isKeyCode (juce::KeyPress::escapeKey))
        {
            close();
            return true;
        }
        return key.isKeyCode (juce::KeyPress::backspaceKey) || key.isKeyCode (juce::KeyPress::deleteKey) || key.isKeyCode (juce::KeyPress::returnKey);
    }

    void MessagePanel::mouseDown (const juce::MouseEvent& e)
    {
        if (! box.contains (e.getPosition()))
            close();
    }

    juce::TextLayout MessagePanel::layoutOf (const juce::String& text, int width) const
    {
        juce::AttributedString s;
        s.append (text, Theme::px (13.0f), theme (Tok::txt));
        s.setWordWrap (juce::AttributedString::byWord);
        juce::TextLayout layout;
        layout.createLayout (s, (float) width);
        return layout;
    }

    void MessagePanel::resized()
    {
        const int width = juce::jmin (widest, getWidth() - 40);
        if (width <= 2 * kPad)
            return;
        int y = kPad + kTitleHeight + kLineGap;
        lineAreas.clear();
        for (const auto& line : message.lines)
        {
            const int h = (int) std::ceil (layoutOf (line, width - 2 * kPad).getHeight());
            lineAreas.emplace_back (kPad, y, width - 2 * kPad, h);
            y += h + kLineGap;
        }
        y += 6;
        const int height = y + kButtonHeight + kPad;
        box = juce::Rectangle<int> (width, height).withCentre (getLocalBounds().getCentre());
        for (auto& area : lineAreas)
            area.translate (box.getX(), box.getY());

        // the button that closes stands at the right, the one that does it beside it
        const int closeWidth = juce::jmax (72, closeButton.preferredWidth());
        closeButton.setBounds (box.getRight() - kPad - closeWidth, box.getY() + y, closeWidth, kButtonHeight);
        const int doWidth = doIt.preferredWidth();
        doIt.setBounds (closeButton.getX() - 8 - doWidth, box.getY() + y, doWidth, kButtonHeight);
    }

    void MessagePanel::paint (juce::Graphics& g)
    {
        g.fillAll (theme (Tok::bg).withAlpha (0.6f));
        const auto r = box.toFloat();
        g.setColour (theme (Tok::menu));
        g.fillRoundedRectangle (r, 8.0f);
        g.setColour (theme (Tok::btnb));
        g.drawRoundedRectangle (r.reduced (0.5f), 8.0f, 1.0f);
        g.setColour (theme (Tok::txt));
        g.setFont (Theme::px (15.0f, true));
        g.drawText (message.title, box.reduced (kPad, 0).withTrimmedTop (kPad).withHeight (kTitleHeight), juce::Justification::centredLeft, true);
        for (std::size_t i = 0; i < lineAreas.size(); ++i)
            layoutOf (message.lines[(int) i], lineAreas[i].getWidth()).draw (g, lineAreas[i].toFloat());
    }
}
