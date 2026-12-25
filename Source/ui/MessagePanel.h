#pragma once

// A question or a few lines of help over the page (PLUGIN-PLAN 7.14, decisions 25 and 29): a title, some lines, one or two
// buttons. It is a part of StrandLock's window, no window of its own, so nothing in Cubase waits for it. The page behind it is
// dimmed. Escape and a press outside the box close it, as Cancel or OK does; no key says yes. Message thread only.

#include "Controls.h"
#include "Theme.h"

#include <functional>
#include <vector>

namespace sl::ui
{
    class MessagePanel final : public juce::Component
    {
    public:
        struct Message
        {
            juce::String title;
            juce::StringArray lines;      // each one a paragraph
            juce::String doIt;            // the button that does something; empty: there is only the one that closes
            juce::String close;           // "Cancel" or "OK"
            std::function<void()> onDoIt;
        };

        explicit MessagePanel (const Theme&);

        void open (Message);
        void close();
        bool isOpen() const noexcept { return isVisible(); }

        /** Escape closes the panel. Backspace, Delete and Return do nothing while it is open, here or in Cubase. True: the key was the panel's. */
        bool takeKey (const juce::KeyPress&);

        const Message& getMessage() const noexcept { return message; }
        FlatButton& getDoItButton() noexcept { return doIt; }
        FlatButton& getCloseButton() noexcept { return closeButton; }
        juce::Rectangle<int> getBox() const noexcept { return box; }

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;

        static constexpr int widest = 440;

    private:
        juce::TextLayout layoutOf (const juce::String& text, int width) const;

        const Theme& theme;
        Message message;
        FlatButton doIt, closeButton;
        juce::Rectangle<int> box;
        std::vector<juce::Rectangle<int>> lineAreas;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MessagePanel)
    };
}
