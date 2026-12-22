#pragma once

// The Mod wheels tab (PLUGIN-PLAN 7.10 decision 3; shell.html's "mods" pane, sl-ui.js's MIDI section). Two wheels; each
// moves one lane of the keys played live (never the clip's own notes): any of the 10 lanes, the Sample lanes too.
//
// For each wheel: a slider that shows where the wheel is and moves it, what it moves, Learn CC (the next wheel or knob that
// moves on the keyboard becomes its CC; a second click stops that) and Let go (the lanes rule again). Then the bend, which
// springs back, and Sustain. The target and the CC are the project's (INST), one undo step a change. The wheels' positions
// go to the audio thread through the CommandQueue, and Rec records them.
//
// The last line is the live template (M8 W4, A4, 7.10 decision 4): the keys played live follow the lanes of a note of the
// clip. "Use as live template" takes the selected note (the primary one), "Clear live template" lets it go, and the text
// says which note it is. The wheels and the bend act on top of it. Message thread only.

#include "TabPanel.h"

#include <array>

class StrandLockProcessor;

namespace sl::ui
{
    namespace roll
    {
        class ToolSlider;
    }

    class ModWheelsTab final : public TabPanel
    {
    public:
        ModWheelsTab (const Theme&, juce::AudioProcessorValueTreeState&, StrandLockProcessor&);
        ~ModWheelsTab() override;

        /** Shows the targets and CCs the project holds and the wheels as the audio thread plays them (MainView: after every
            roll event and on the editor's timer). */
        void sync();

        std::function<void (const juce::String&, int)> onToast;

        // For the tests. wheel: 0 = Mod 1, 1 = Mod 2.
        roll::ToolSlider& getSlider (int wheel) noexcept { return *wheels[(std::size_t) wheel].slider; }
        juce::ComboBox& getTargetBox (int wheel) noexcept { return *wheels[(std::size_t) wheel].target; }
        FlatButton& getLearnButton (int wheel) noexcept { return *wheels[(std::size_t) wheel].learn; }
        FlatButton& getLetGoButton (int wheel) noexcept { return *wheels[(std::size_t) wheel].letGo; }
        roll::ToolSlider& getBendSlider() noexcept { return *bend; }
        FlatButton& getSustainButton() noexcept { return *sustain; }
        FlatButton& getUseTemplateButton() noexcept { return *useTemplate; }
        FlatButton& getClearTemplateButton() noexcept { return *clearTemplate; }
        const juce::String& getTemplateText() const noexcept { return templateText->getText(); }

    private:
        struct Wheel
        {
            roll::ToolSlider* slider = nullptr;
            juce::ComboBox* target = nullptr;
            FlatButton* learn = nullptr;
            FlatButton* letGo = nullptr;
            float seen = -1.0f;     // the audio thread's value the slider follows (-1: the lanes rule)
            bool atRest = true;     // the readout says "at rest"
        };

        void addWheel (int wheel);
        void send (int controller, double value);
        void toast (const juce::String& text) const;

        StrandLockProcessor& processor;
        std::array<Wheel, 2> wheels;
        roll::ToolSlider* bend = nullptr;
        FlatButton* sustain = nullptr;
        FlatButton* useTemplate = nullptr;
        FlatButton* clearTemplate = nullptr;
        Caption* templateText = nullptr;
        float seenBend = 0.0f;
        bool seenSustain = false;
    };
}
