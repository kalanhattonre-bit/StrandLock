#include "ModWheelsTab.h"

#include "PluginProcessor.h"

#include "core/Lanes.h"
#include "core/Music.h"
#include "doc/CommandQueue.h"
#include "ui/roll/Drawers.h"
#include "ui/roll/InspectorText.h"

#include <cmath>
#include <memory>
#include <utility>

namespace sl::ui
{
    namespace
    {
        constexpr int kHeight = 26;       // shell.html's buttons and selects at this window height
        constexpr int kTargetWidth = 132; // "Sample: Refresh"
        constexpr int kBend = 2, kSustain = 3;
        constexpr const char* kListening = "Move a wheel or knob";
        constexpr const char* kNoTemplate = "Select a note, then let the keys you play follow its lanes";

        juce::String learnText (int cc) { return "Learn CC " + juce::String (cc); }
    }

    ModWheelsTab::ModWheelsTab (const Theme& t, juce::AudioProcessorValueTreeState& s, StrandLockProcessor& p)
        : TabPanel (t, s), processor (p)
    {
        // shell.html's mods pane: Mod 1 | Mod 2 | Bend, Sustain. Each wheel's controls stay on one line (its .grp), so Mod 2 has
        // the second line and Bend and Sustain fill the first.
        addWheel (0);
        shortSeparator();

        auto b = std::make_unique<roll::ToolSlider> (t, "Bend", -1.0, 1.0, 0.01, 0.0, [] (double v) { return juce::String (v, 2); });
        b->setTitle ("Bend");
        b->onInput = [this] (double v) { send (kBend, v); };
        b->onChange = [this] (double)
        {
            // it springs back when let go
            bend->setValue (0.0);
            send (kBend, 0.0);
        };
        const int bw = b->preferredWidthFor ("-1.00");
        bend = &add (std::move (b), bw, kHeight);

        auto hold = std::make_unique<FlatButton> (t, "Sustain");
        hold->setTooltip ("Hold played notes, like a sustain pedal");
        hold->onClick = [this]
        {
            const bool on = ! sustain->getToggleState();
            sustain->setToggleState (on, juce::dontSendNotification);
            send (kSustain, on ? 1.0 : 0.0);
        };
        const int hw = hold->preferredWidth();
        sustain = &add (std::move (hold), hw, kHeight);

        newRow();
        addWheel (1);

        // the live template
        newRow();
        auto use = std::make_unique<FlatButton> (t, "Use as live template");
        use->setTooltip ("The keys you play follow the lanes of the selected note: its Pitch, Volume, Tone and other lines, from the moment you press a key");
        use->onClick = [this]
        {
            processor.setLiveTemplate (processor.getDocument().rollState().primary);
            sync();
        };
        const int uw = use->preferredWidth();
        useTemplate = &add (std::move (use), uw, kHeight);

        auto clear = std::make_unique<FlatButton> (t, "Clear live template");
        clear->setTooltip ("The keys you play use the lanes' normal values again");
        clear->onClick = [this]
        {
            processor.setLiveTemplate ({});
            sync();
        };
        const int cw = clear->preferredWidth();
        clearTemplate = &add (std::move (clear), cw, kHeight);

        auto says = std::make_unique<Caption> (t, kNoTemplate, Caption::Style::sub);
        const int tw = says->preferredWidth();   // the longest it reads
        templateText = &add (std::move (says), tw, kHeight);

        sync();
    }

    ModWheelsTab::~ModWheelsTab()
    {
        // the window closes: a wheel still learning would take a CC later with nobody looking
        if (processor.getLearningWheel() >= 0)
            processor.learnWheel (-1);
    }

    void ModWheelsTab::addWheel (int wheel)
    {
        auto& w = wheels[(std::size_t) wheel];
        const juce::String name = "Mod " + juce::String (wheel + 1);

        auto slider = std::make_unique<roll::ToolSlider> (theme, name, 0.0, 1.0, 0.01, 0.0, [this, wheel] (double v)
        {
            return wheels[(std::size_t) wheel].atRest ? juce::String ("at rest") : juce::String (v, 2);
        });
        slider->setTitle (name);
        slider->onInput = [this, wheel] (double v)
        {
            auto& mine = wheels[(std::size_t) wheel];
            mine.atRest = false;
            const auto inst = processor.readInst();
            if ((wheel == 1 ? inst.mod2.target : inst.mod1.target) == core::laneIndex (core::LaneId::pan) && std::abs (v - 0.5) < 0.0101)
            {   // Pan's centre is a wheel at 64 (core::wheelOnLane), which no step of the slider is. The track has fewer pixels than
                // steps, so the steps beside the middle count too, or some windows could not reach it.
                mine.slider->setValue (0.5);
                v = 64.0 / 127.0;
            }
            mine.slider->repaint();
            send (wheel, v);
        };
        const int sw = slider->preferredWidthFor ("at rest");
        w.slider = &add (std::move (slider), sw, kHeight);

        auto box = std::make_unique<juce::ComboBox>();
        box->addItem (juce::String::fromUTF8 ("\xe2\x80\x94 off \xe2\x80\x94"), 1);
        for (const auto id : core::kLaneListOrder)
            box->addItem ((core::laneInfo (id).sub ? "Sample: " : "") + juce::String (core::laneInfo (id).name), core::laneIndex (id) + 2);
        box->setTitle ("What " + name + " moves");
        box->setTooltip ("What " + name + " moves on the keys you play live. The clip's own notes keep their lanes");
        box->onChange = [this, wheel]
        {
            const int lane = wheels[(std::size_t) wheel].target->getSelectedId() - 2;
            if (lane >= -1)
                processor.setWheelTarget (wheel, lane);
        };
        w.target = &add (std::move (box), kTargetWidth, kHeight);

        auto learn = std::make_unique<FlatButton> (theme, kListening);
        const int lw = learn->preferredWidth();   // the longest it reads, so nothing moves when it changes
        learn->setTooltip ("Move a wheel or knob on your keyboard to use it for " + name + ". Click again to stop");
        learn->onClick = [this, wheel, name]
        {
            processor.learnWheel (wheel);
            if (processor.getLearningWheel() == wheel)
                toast ("Move the wheel or knob you want for " + name);
            sync();
        };
        w.learn = &add (std::move (learn), lw, kHeight);

        auto letGo = std::make_unique<FlatButton> (theme, "Let go");
        letGo->setTooltip ("Let the lanes rule again");
        letGo->onClick = [this, wheel, name]
        {
            processor.getCommandQueue().push (doc::UiCommand::letGoWheel (wheel));
            auto& mine = wheels[(std::size_t) wheel];
            mine.atRest = true;
            mine.slider->setValue (0.0);
            mine.slider->repaint();
            toast (name + " let go: the lanes rule again");
        };
        const int gw = letGo->preferredWidth();
        w.letGo = &add (std::move (letGo), gw, kHeight);
    }

    void ModWheelsTab::send (int controller, double value)
    {
        processor.getCommandQueue().push (doc::UiCommand::setController (controller, value));
    }

    void ModWheelsTab::toast (const juce::String& text) const
    {
        if (onToast)
            onToast (text, 2400);
    }

    void ModWheelsTab::sync()
    {
        const auto inst = processor.readInst();
        for (int i = 0; i < 2; ++i)
        {
            auto& w = wheels[(std::size_t) i];
            const auto& mod = i == 0 ? inst.mod1 : inst.mod2;

            const int id = mod.target >= 0 && mod.target < core::kNumLanes ? (int) mod.target + 2 : 1;
            if (! w.target->isPopupActive() && w.target->getSelectedId() != id)
                w.target->setSelectedId (id, juce::dontSendNotification);

            const bool listening = processor.getLearningWheel() == i;
            const juce::String text = listening ? juce::String (kListening) : learnText (mod.cc);
            if (w.learn->getButtonText() != text)
                w.learn->setButtonText (text);
            if (w.learn->getToggleState() != listening)
                w.learn->setToggleState (listening, juce::dontSendNotification);

            // The slider follows the audio thread when its value changes, so a wheel moved here while nothing plays stays put;
            // while the mouse holds it, it is the mouse's.
            const float raw = processor.getWheelValue (i);
            const float now = std::isnan (raw) ? -1.0f : raw;
            if (! juce::exactlyEqual (now, w.seen))
            {
                w.seen = now;
                if (! w.slider->isDragging())
                {
                    w.atRest = now < 0.0f;
                    w.slider->setValue (now < 0.0f ? 0.0 : (double) now);
                    w.slider->repaint();
                }
            }
        }

        const auto shape = processor.getLiveTemplate();
        const auto primary = processor.getDocument().rollState().primary;
        useTemplate->setEnabled (! primary.empty() && (shape == nullptr || shape->id != primary));
        clearTemplate->setEnabled (shape != nullptr);
        const auto clip = processor.getDocument().current();
        templateText->setText (shape == nullptr ? juce::String (kNoTemplate)
                                                : "Your keys follow the lanes of " + juce::String (core::noteName (shape->p)) + " at "
                                                      + juce::String (roll::fmtPos (shape->s, clip != nullptr ? clip->beatsPerBar : 4)));

        const float bent = processor.getBendValue();
        if (! juce::exactlyEqual (bent, seenBend))
        {
            seenBend = bent;
            if (! bend->isDragging())
                bend->setValue ((double) bent);
        }
        const bool down = processor.isSustainDown();
        if (down != seenSustain)
        {
            seenSustain = down;
            sustain->setToggleState (down, juce::dontSendNotification);
        }
    }
}
