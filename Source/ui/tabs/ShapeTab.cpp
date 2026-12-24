#include "ShapeTab.h"

#include "PluginProcessor.h"
#include "params/ParameterLayout.h"

#include <iterator>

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

        constexpr const char* kCharacterTips[] = {
            "Rounds the sound off gently. Warm, never harsh.",
            "Like pushed tape: thick, with softer highs.",
            "Adds new overtones instead of squashing the sound. Harmonics picks which.",
            "Cuts the tops off flat. Loud, bright and aggressive.",
            "Folds the wave back on itself. Metallic and wild at high Drive."
        };
        constexpr const char* kAutoGainTip = "Keeps the loudness about the same as you turn Drive up, so you hear the colour and not just more volume.";
        constexpr const char* kQualityTip = "How cleanly the drive is worked out. It never delays the sound.";
        constexpr const char* kQualityTips[] = {
            "No clean-up: lightest on the computer, can sound rough on high notes.",
            "Clean for most sounds.",
            "Cleanest, best for high notes and hard drive. Uses the most computer power."
        };

        juce::StringArray labelsOf (P p)
        {
            juce::StringArray a;
            for (int i = 0; i < params::spec (p).numChoices; ++i)
                a.add (params::spec (p).choices[i]);
            return a;
        }

        juce::RangedAudioParameter& paramOf (juce::AudioProcessorValueTreeState& state, P p) { return *state.getParameter (params::spec (p).id); }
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
    DriveStack::DriveStack (const Theme& t, juce::AudioProcessorValueTreeState& state)
        : title (t, "Drive character", Caption::Style::label),
          character (t, paramOf (state, P::driveChar), labelsOf (P::driveChar), juce::String()),
          autoGain (t, state, params::spec (P::driveAutoGain).id, "Auto Gain"),
          quality (t, paramOf (state, P::driveQuality), labelsOf (P::driveQuality), "Quality")
    {
        character.setTitle ("Drive character");
        juce::StringArray tips;
        for (const auto* tip : kCharacterTips)
            tips.add (tip);
        character.setSegmentTooltips (tips);
        addAndMakeVisible (title);
        addAndMakeVisible (character);
        addAndMakeVisible (autoGain);
        addAndMakeVisible (quality);
    }

    void DriveStack::resized()
    {
        // ui-spec section 3: the title in the top 16 px, then two rows of 26 px, 3 px apart
        title.setBounds (0, 0, getWidth(), 16);
        character.setBounds (0, 17, getWidth(), 26);
        autoGain.setBounds (0, 46, juce::jmin (autoGain.preferredWidth(), 76), 26);
        const int x = autoGain.getRight() + 6;
        quality.setBounds (x, 46, getWidth() - x, 26);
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

        addDrive();
        separator();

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

    ShapeTab::~ShapeTab()
    {
        // the panel's items go after this object: nothing of theirs may call back into it
        for (auto* seg : { &driveStack->getCharacter(), &driveStack->getQuality() })
        {
            seg->onUserChange = nullptr;
            seg->onHoverChange = nullptr;
        }
        driveStack->getAutoGain().onUserChange = nullptr;
    }

    void ShapeTab::addDrive()
    {
        driveStack = &add (std::make_unique<DriveStack> (theme, state), DriveStack::width, SampleKnob::preferredHeight);
        bound (P::driveChar);
        bound (P::driveAutoGain);
        bound (P::driveQuality);

        auto& character = driveStack->getCharacter();
        character.onUserChange = [this] (int index)
        {
            actions.commit (std::string ("Drive character: ") + params::spec (P::driveChar).choices[index], { P::driveChar });
        };
        character.onHoverChange = [this] (int index) { actions.hint (characterHint (index)); };

        auto& autoGain = driveStack->getAutoGain();
        autoGain.onUserChange = [this]
        {
            actions.commit (driveStack->getAutoGain().getToggleState() ? "Auto Gain on" : "Auto Gain off", { P::driveAutoGain });
        };
        autoGainFader = std::make_unique<Fader> (autoGain, [this] { return autoGainHint(); }, actions.hint);

        auto& quality = driveStack->getQuality();
        quality.onUserChange = [this] (int index)
        {
            actions.commit (std::string ("Drive quality: ") + params::spec (P::driveQuality).choices[index], { P::driveQuality });
        };
        quality.onHoverChange = [this] (int index) { actions.hint (qualityHint (index)); };
        // its dimming; its hint is each button's
        qualityFader = std::make_unique<Fader> (quality, std::function<juce::String()> (), std::function<void (const juce::String&)> ());

        drive = &shapeKnob (rules::KnobId::drive);
        harmonics = &shapeKnob (rules::KnobId::harmonics);
        driveMix = &shapeKnob (rules::KnobId::driveMix);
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

    juce::String ShapeTab::characterHint (int index) const
    {
        if (index < 0 || index >= (int) std::size (kCharacterTips))
            return {};
        return juce::String (params::spec (P::driveChar).choices[index]) + ": " + kCharacterTips[index];
    }

    juce::String ShapeTab::autoGainHint() const
    {
        const auto& fade = rules::shapeFadeOf (fades, rules::ShapeRule::nothingDriven);
        return fade.faded ? "Auto Gain: does nothing now. " + juce::String (fade.reason) : "Auto Gain: " + juce::String (kAutoGainTip);
    }

    juce::String ShapeTab::qualityHint (int index) const
    {
        if (index < 0 || index >= (int) std::size (kQualityTips))
            return {};
        const auto& fade = rules::shapeFadeOf (fades, rules::ShapeRule::nothingDriven);
        if (fade.faded)
            return "Quality: does nothing now. " + juce::String (fade.reason);
        return "Quality " + juce::String (params::spec (P::driveQuality).choices[index]) + ": " + kQualityTips[index];
    }

    void ShapeTab::syncDrive()
    {
        const auto& off = rules::shapeFadeOf (fades, rules::ShapeRule::nothingDriven);
        const auto& other = rules::shapeFadeOf (fades, rules::ShapeRule::notHarmonic);
        harmonics->setSpec (harmonics->getSpec(), off.faded ? &off : &other);   // with both, "nothing is driven" comes first
        driveMix->setSpec (driveMix->getSpec(), &off);

        autoGainFader->setFaded (off.faded);
        driveStack->getAutoGain().setTooltip (rules::fadeTitle (kAutoGainTip, &off));
        qualityFader->setFaded (off.faded);
        juce::StringArray tips;
        for (const auto* tip : kQualityTips)
            tips.add (rules::fadeTitle (tip, &off));
        driveStack->getQuality().setSegmentTooltips (tips);
        driveStack->getQuality().setCaptionTooltip (rules::fadeTitle (kQualityTip, &off));
    }

    void ShapeTab::sync (bool force)
    {
        const bool changed = settings.update (force);
        const rules::WheelValues wheels { (double) processor.getWheelValue (0), (double) processor.getWheelValue (1) };
        const bool lowers = rules::wheelLowersTone (settings.inst(), wheels), adds = rules::wheelDrives (settings.inst(), wheels);
        if (! changed && lowers == wheelOnTone && adds == wheelOnDrive)
            return;
        wheelOnTone = lowers;
        wheelOnDrive = adds;
        fades = rules::shapeFades (settings.inst(), settings.clip(), wheels);

        const auto& filterOpen = rules::shapeFadeOf (fades, rules::ShapeRule::filterOpen);
        filterFader->setFaded (filterOpen.faded);
        const juce::String tip (rules::fadeTitle (kFilterTypeTip, &filterOpen));
        auto& box = filterStack->getChoice().getBox();
        if (box.getTooltip() != tip)
            box.setTooltip (tip);
        resonance->setSpec (resonance->getSpec(), &filterOpen);
        decay->setSpec (decay->getSpec(), &rules::shapeFadeOf (fades, rules::ShapeRule::noDecay));
        syncDrive();
        picture->setValues (settings.inst().shape);
    }
}
