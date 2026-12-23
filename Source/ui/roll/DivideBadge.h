#pragma once

// The Divide badge (PLUGIN-PLAN 4 M8.5): "\xc3\xb7N" beside the pointer while the wheel's preview is open, with the Slice and
// Repeat switch. A double-click on the number opens a box to type it (the way to type with Keys off, when every key goes
// to Cubase): Enter divides, and Esc or a click anywhere else lets go.
//
// It shows what it is given and says what was done to it; DivideGesture holds the preview and RollView joins the two.

#include "ui/Controls.h"
#include "ui/Theme.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>

namespace sl::ui::roll
{
    class SegButtons;

    class DivideBadge final : public juce::Component
    {
    public:
        explicit DivideBadge (const Theme&);
        ~DivideBadge() override;

        /** What it shows now. */
        void show (int count, bool repeat);
        int getCount() const noexcept { return count; }

        /** 0 Slice, 1 Repeat. */
        std::function<void (int)> onCurves;

        /** Enter in the number box: the text typed. */
        std::function<void (const juce::String&)> onTyped;

        /** The number box closed without Enter. */
        std::function<void()> onTypingLeft;

        bool isTyping() const;

        /** Opens the number box, as a double-click on the number does. */
        void beginTyping();

        /** Types into the box as Kalan does: opens it, puts the text in and presses Enter (the tests). */
        void type (const juce::String& text);

        /** The number box while it is open, else null (the tests). */
        juce::TextEditor* getTextEditor() const;

        juce::Component& getNumber() noexcept;
        SegButtons& getCurves() noexcept { return *curves; }

        int preferredWidth() const;
        static constexpr int height = 32;

        /** How far above the pointer it stands (clear of the cut lines), and how far around it the pointer may stray on its way. */
        static constexpr int gap = 20, reach = 26;

        void paint (juce::Graphics&) override;
        void resized() override;

    private:
        class Number;

        const Theme& theme;
        int count = 1;
        std::unique_ptr<Number> number;
        std::unique_ptr<SegButtons> curves;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DivideBadge)
    };
}
