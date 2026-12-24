#include "ShapeTab.h"

#include "PluginProcessor.h"
#include "params/ParameterLayout.h"

namespace sl::ui
{
    namespace
    {
        using params::P;

        constexpr const char* kFilterTypeTip = "Low-pass: keeps the lows. Lower Tone lines = darker.\n"
                                               "Band-pass: keeps a band around the Tone line. The middle of the sound, like a telephone.\n"
                                               "High-pass: keeps the highs. Lower Tone lines = thinner.";

        constexpr const char* kFilterTypeHint = "Filter Type: Low-pass keeps the lows (lower Tone lines = darker), Band-pass keeps a band around the "
                                                "Tone line, High-pass keeps the highs (lower Tone lines = thinner).";
    }

    //==============================================================================================
    FilterStack::FilterStack (const Theme& t, juce::AudioProcessorValueTreeState& state)
        : title (t, "Filter type", Caption::Style::label),
          choice (t, state, params::spec (P::toneType).id, juce::String(), width)
    {
        choice.getBox().setTitle ("Filter type");
        choice.getBox().setTooltip (kFilterTypeTip);
        addAndMakeVisible (title);
        addAndMakeVisible (choice);
    }

    void FilterStack::resized()
    {
        // as a knob: its name in the top 16 px, the list where the dial sits (centred 36 px down)
        title.setBounds (0, 0, getWidth(), 16);
        choice.setBounds (0, 23, getWidth(), 26);
    }

    //==============================================================================================
    ShapeTab::ShapeTab (const Theme& t, juce::AudioProcessorValueTreeState& s, StrandLockProcessor& p)
        : TabPanel (t, s), processor (p), settings (p)
    {
        actions.commit = [this] (const std::string& label, const std::vector<P>& changed)
        {
            const bool pushed = processor.pushUndoStep (label, changed);
            if (pushed)
                steps.push_back (label);
            sync();
            return pushed;
        };
        actions.hint = [this] (const juce::String& text)
        {
            if (onHint)
                onHint (text);
        };
        actions.toast = [this] (const juce::String& text, int ms)
        {
            if (onToast)
                onToast (text, ms);
        };

        // The row, left to right (docs/shaping/ui-spec.md section 3).
        // Envelope: its picture over the four knobs' line.
        picture = &add (std::make_unique<EnvelopePicture> (t), EnvelopePicture::width, SampleKnob::preferredHeight);
        pictureHover = std::make_unique<HoverWatch> (*picture, [this] (bool over)
        {
            actions.hint (over ? juce::String (EnvelopePicture::help) : juce::String());
        });
        attack = &shapeKnob (rules::KnobId::attack);
        decay = &shapeKnob (rules::KnobId::decay);
        sustain = &shapeKnob (rules::KnobId::sustain);
        release = &shapeKnob (rules::KnobId::release);
        separator();

        // Drive (S3: its stack and three knobs) goes here, with a separator () after it.

        // Filter: its type over the list, and Resonance.
        {
            auto stack = std::make_unique<FilterStack> (t, s);
            stack->getChoice().onUserChange = [this]
            {
                actions.commit ("Filter type: " + filterStack->getChoice().getBox().getText().toStdString(), { P::toneType });
            };
            bound (P::toneType);
            filterStack = &add (std::move (stack), FilterStack::width, SampleKnob::preferredHeight);
            filterFader = std::make_unique<Fader> (*filterStack, [this] { return filterTypeHint(); }, actions.hint);
        }
        resonance = &shapeKnob (rules::KnobId::resonance);

        sync (true);
    }

    SampleKnob& ShapeTab::shapeKnob (rules::KnobId id)
    {
        auto k = std::make_unique<SampleKnob> (theme, state, id, actions);
        k->onChange = [this] { sync(); };
        bound (k->getSpec().param);
        const int w = k->preferredWidth();
        return add (std::move (k), w, SampleKnob::preferredHeight);
    }

    juce::String ShapeTab::filterTypeHint() const
    {
        const auto& fade = rules::shapeFadeOf (fades, rules::ShapeRule::filterOpen);
        if (fade.faded)
            return "Filter Type: does nothing now. " + juce::String (fade.reason);
        return kFilterTypeHint;
    }

    void ShapeTab::sync (bool force)
    {
        const bool changed = settings.update (force);
        const rules::WheelValues wheels { (double) processor.getWheelValue (0), (double) processor.getWheelValue (1) };
        const bool lowers = rules::wheelLowersTone (settings.inst(), wheels);
        if (! changed && lowers == wheelOnTone)
            return;
        wheelOnTone = lowers;
        fades = rules::shapeFades (settings.inst(), settings.clip(), wheels);

        const auto& filterOpen = rules::shapeFadeOf (fades, rules::ShapeRule::filterOpen);
        filterFader->setFaded (filterOpen.faded);
        const juce::String tip (rules::fadeTitle (kFilterTypeTip, &filterOpen));
        auto& box = filterStack->getChoice().getBox();
        if (box.getTooltip() != tip)
            box.setTooltip (tip);
        resonance->setSpec (resonance->getSpec(), &filterOpen);
        decay->setSpec (decay->getSpec(), &rules::shapeFadeOf (fades, rules::ShapeRule::noDecay));
        picture->setValues (settings.inst().shape);
    }
}
