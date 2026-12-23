#include "DivideBadge.h"

#include "Drawers.h"

namespace sl::ui::roll
{
    namespace
    {
        constexpr int kPad = 5, kNumberWidth = 50, kGap = 5;

        juce::String badgeText (int n) { return juce::String::charToString ((juce::juce_wchar) 0x00f7) + juce::String (n); }
    }

    //==============================================================================================
    /** The number: a label that becomes a text box on a double-click. Only Enter keeps what was typed. */
    class DivideBadge::Number final : public juce::Label
    {
    public:
        Number (DivideBadge& b, const Theme& t) : badge (b), theme (t)
        {
            setEditable (false, true, true);
            setFont (Theme::px (17.0f, true));
            setJustificationType (juce::Justification::centred);
            setBorderSize (juce::BorderSize<int> (0));
            setMinimumHorizontalScale (1.0f);
            setTooltip ("How many pieces. Double-click to type it");
        }

        void applyColours()
        {
            const auto clear = juce::Colours::transparentBlack;
            setColour (juce::Label::textColourId, theme (Tok::txt));
            setColour (juce::Label::backgroundColourId, clear);
            setColour (juce::Label::outlineColourId, clear);
            setColour (juce::Label::textWhenEditingColourId, theme (Tok::txt));
            setColour (juce::Label::backgroundWhenEditingColourId, clear);
            setColour (juce::Label::outlineWhenEditingColourId, clear);
            setColour (juce::TextEditor::textColourId, theme (Tok::txt));
            setColour (juce::TextEditor::backgroundColourId, clear);
            setColour (juce::TextEditor::outlineColourId, clear);
            setColour (juce::TextEditor::focusedOutlineColourId, clear);
            setColour (juce::TextEditor::highlightColourId, theme (Tok::acc).withAlpha (0.35f));
            setColour (juce::TextEditor::highlightedTextColourId, theme (Tok::txt));
            setColour (juce::CaretComponent::caretColourId, theme (Tok::txt));
        }

        void pressEnter()
        {
            if (auto* box = getCurrentTextEditor())
                textEditorReturnKeyPressed (*box);
        }

    protected:
        void editorShown (juce::TextEditor* ed) override
        {
            if (ed == nullptr)
                return;
            ed->setJustification (juce::Justification::centred);
            ed->setBorder (juce::BorderSize<int> (0));
            ed->setIndents (0, 0);
            ed->setInputRestrictions (3, "0123456789");
            ed->setText (juce::String (badge.getCount()), false);
            ed->setSelectAllWhenFocused (true);
            ed->selectAll();
            badge.repaint();
        }

        void editorAboutToBeHidden (juce::TextEditor*) override { badge.repaint(); }

        void textEditorReturnKeyPressed (juce::TextEditor& ed) override
        {
            const auto text = ed.getText();
            hideEditor (true);   // the box goes first: what follows may take the badge away
            if (badge.onTyped)
                badge.onTyped (text);
        }

        void textEditorEscapeKeyPressed (juce::TextEditor&) override
        {
            // Esc, and (setEditable's last argument) a click anywhere else
            hideEditor (true);
            if (badge.onTypingLeft)
                badge.onTypingLeft();
        }

    private:
        DivideBadge& badge;
        const Theme& theme;
    };

    //==============================================================================================
    DivideBadge::DivideBadge (const Theme& t)
        : theme (t),
          number (std::make_unique<Number> (*this, t)),
          curves (std::make_unique<SegButtons> (t, juce::StringArray ("Slice", "Repeat"), 0))
    {
        number->applyColours();
        number->setText (badgeText (count), juce::dontSendNotification);
        addAndMakeVisible (*number);
        curves->getButton (0).setTooltip ("Each piece plays its own part of the note's lines");
        curves->getButton (1).setTooltip ("Each piece plays all of the note's lines, squeezed to its length");
        curves->onPick = [this] (int i)
        {
            if (onCurves)
                onCurves (i);
        };
        addAndMakeVisible (*curves);
        noKeyboardFocus (*this);
        setSize (preferredWidth(), height);
    }

    DivideBadge::~DivideBadge()
    {
        onTyped = nullptr;
        onTypingLeft = nullptr;
        if (number->isBeingEdited())
            number->hideEditor (true);
    }

    void DivideBadge::show (int n, bool repeat)
    {
        count = n;
        number->applyColours();   // the theme may have changed since the last time
        if (! number->isBeingEdited())
            number->setText (badgeText (n), juce::dontSendNotification);
        curves->setSelected (repeat ? 1 : 0);
        repaint();
    }

    bool DivideBadge::isTyping() const { return number->isBeingEdited(); }

    void DivideBadge::beginTyping() { number->showEditor(); }

    void DivideBadge::type (const juce::String& text)
    {
        beginTyping();
        if (auto* box = getTextEditor())
            box->setText (text, false);
        number->pressEnter();
    }

    juce::TextEditor* DivideBadge::getTextEditor() const { return number->getCurrentTextEditor(); }

    juce::Component& DivideBadge::getNumber() noexcept { return *number; }

    int DivideBadge::preferredWidth() const
    {
        return 2 * kPad + kNumberWidth + kGap + curves->preferredWidth();
    }

    void DivideBadge::resized()
    {
        number->setBounds (kPad, kPad, kNumberWidth, getHeight() - 2 * kPad);
        curves->setBounds (kPad + kNumberWidth + kGap, (getHeight() - 22) / 2, curves->preferredWidth(), 22);
    }

    void DivideBadge::paint (juce::Graphics& g)
    {
        // as the menu's panel: its colour, a line in the ghost's colour (the cuts it belongs to), the accent while typed in
        juce::Path box;
        box.addRoundedRectangle (getLocalBounds().toFloat().reduced (0.75f), 8.0f);
        g.setColour (theme (Tok::menu));
        g.fillPath (box);
        g.setColour (number->isBeingEdited() ? theme (Tok::acc) : theme (Tok::ghost));
        g.strokePath (box, juce::PathStrokeType (1.5f));
    }
}
