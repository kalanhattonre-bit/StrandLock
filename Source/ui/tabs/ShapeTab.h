#pragma once

// The Shape tab (M8.6, PLUGIN-PLAN 7.12; docs/shaping/ui-spec.md section 3): how each note is shaped after the grains, in
// three groups on one row: Envelope, Drive and Filter. Part S1 built the Filter group (Filter Type and Resonance), S2 the
// Envelope group (its picture and four knobs); the place for Drive is marked in the constructor. The knobs are the
// Sample tab's (one undo step a gesture, typing,
// hints). A control that has nothing to do now is dim and its hint and tooltip say why (ShapeTabRules). Message thread only.

#include "EnvelopePicture.h"
#include "SampleControls.h"
#include "SampleTab.h"
#include "TabPanel.h"
#include "ui/ShapeTabRules.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

class StrandLockProcessor;

namespace sl::ui
{
    /** FILTER TYPE over its list, as tall as a knob, with the list on the dials' line. */
    class FilterStack final : public juce::Component
    {
    public:
        FilterStack (const Theme&, juce::AudioProcessorValueTreeState&);

        ChoiceBox& getChoice() noexcept { return choice; }

        void resized() override;

        static constexpr int width = 104;

    private:
        Caption title;
        ChoiceBox choice;
    };

    class ShapeTab final : public TabPanel
    {
    public:
        ShapeTab (const Theme&, juce::AudioProcessorValueTreeState&, StrandLockProcessor&);

        /** Dims what has nothing to do with the settings and the notes now (MainView: on the editor's timer and after
            every edit). */
        void sync (bool force = false);

        std::function<void (const juce::String&)> onHint;
        std::function<void (const juce::String&, int)> onToast;

        // For the tests.
        FilterStack& getFilterStack() const noexcept { return *filterStack; }
        SampleKnob& getResonance() const noexcept { return *resonance; }
        EnvelopePicture& getEnvelopePicture() const noexcept { return *picture; }
        SampleKnob& getAttack() const noexcept { return *attack; }
        SampleKnob& getDecay() const noexcept { return *decay; }
        SampleKnob& getSustain() const noexcept { return *sustain; }
        SampleKnob& getRelease() const noexcept { return *release; }

        /** The hint line while the mouse is on Filter Type. */
        juce::String filterTypeHint() const;

        /** The undo steps the tab's controls made, in order (their labels). */
        const std::vector<std::string>& getSteps() const noexcept { return steps; }

    private:
        SampleKnob& shapeKnob (rules::KnobId id);

        StrandLockProcessor& processor;
        TabActions actions;
        SettingsWatch settings;
        rules::ShapeFades fades;
        bool wheelOnTone = false;   // a mod wheel holds Tone down now
        std::vector<std::string> steps;
        FilterStack* filterStack = nullptr;
        SampleKnob* resonance = nullptr;
        EnvelopePicture* picture = nullptr;
        SampleKnob *attack = nullptr, *decay = nullptr, *sustain = nullptr, *release = nullptr;
        std::unique_ptr<HoverWatch> pictureHover;
        std::unique_ptr<Fader> filterFader;   // Filter Type's dimming and its hint
    };
}
