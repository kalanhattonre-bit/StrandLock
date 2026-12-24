// M8 W3 on screen (PLUGIN-PLAN 7.10 decisions 1 and 3; shell.html's Rec button and "mods" pane):
// - the Rec button before Undo: a click arms Rec (red, with the prototype's toast), a second one ends it; Undo is ready
//   while a pass runs, and takes the whole pass;
// - the Mod wheels tab: 13 targets a wheel (the 12 lanes and off), a pick is one undo step; Learn CC listens, says so and
//   stops on a second click; the sliders play through the CommandQueue and follow the wheels on the keyboard; Let go; the
//   bend springs back; Sustain;
// - a note recorded while a note is dragged on the roll waits for the drag, and neither loses the other;
// - M8 W4, the live template: the tab's last line and the note's right-click menu pick and clear it, the text names the note,
//   and the note wears a LIVE tag on the roll;
// - pictures: the tab at rest, listening and played, dark and light, and the narrow window with Rec armed; a live template.

#include <juce_audio_processors/juce_audio_processors.h>

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "core/Lanes.h"
#include "model/Clip.h"
#include "model/ClipEdit.h"
#include "support/Check.h"
#include "support/Harness.h"
#include "support/TestRegistry.h"
#include "ui/MainView.h"
#include "ui/Theme.h"
#include "ui/roll/Drawers.h"
#include "ui/roll/RollGestures.h"
#include "ui/roll/RollView.h"
#include "ui/tabs/ModWheelsTab.h"

#include <cmath>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using core::LaneId;
    using ui::MainView;

    struct WheelRig
    {
        StrandLockProcessor proc;
        harness::FakePlayHead head;
        std::unique_ptr<StrandLockEditor> editor;
        juce::AudioBuffer<float> buffer { 2, 480 };
        juce::MidiBuffer midi;
        juce::int64 pos = 0;

        explicit WheelRig (ui::ThemeId theme = ui::ThemeId::dark, int width = 1100, int height = 680)
        {
            proc.waitForSounds();
            auto& s = proc.getUserSettings();
            s.setTheme (theme);
            s.setUiScalePercent (100);
            s.setKeysDefault (false);
            model::Clip c = model::newClip (4);
            c.notes.push_back (std::make_shared<const model::Note> (model::mkNote (60, 8, 2, "n1")));
            proc.editClip ("Start", std::move (c));
            head.info.setBpm (120.0);
            head.info.setIsPlaying (true);
            proc.setPlayHead (&head);
            proc.setPlayConfigDetails (0, 2, 48000.0, 480);
            proc.prepareToPlay (48000.0, 480);
            editor = std::make_unique<StrandLockEditor> (proc);
            editor->setLogicalSize (width, height);
            view().getRoll().setMenusShown (false);
            view().openTab (MainView::modsTab);
            editor->refreshNow();
        }

        ~WheelRig()
        {
            editor.reset();
            proc.setPlayHead (nullptr);
            proc.releaseResources();
            proc.getUserSettings().setTheme (state::Theme::dark);
        }

        WheelRig (const WheelRig&) = delete;
        WheelRig& operator= (const WheelRig&) = delete;

        MainView& view() { return editor->getView(); }
        ui::ModWheelsTab& tab() { return view().getModWheelsTab(); }
        std::string label() { return proc.undoLabel().value_or ("none"); }

        /** Blocks of 480 samples with these messages in the first one, then the editor's timer. */
        void run (int blocks, std::vector<juce::MidiMessage> messages = {})
        {
            for (int b = 0; b < blocks; ++b)
            {
                midi.clear();
                if (b == 0)
                    for (const auto& m : messages)
                        midi.addEvent (m, 0);
                head.info.setPpqPosition ((double) pos / 24000.0);
                proc.processBlock (buffer, midi);
                pos += 480;
            }
            proc.hearAudioThread();
            editor->refreshNow();
        }

        juce::Image picture() { return editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.0f); }
    };

    /** x on a ToolSlider's track for a value 0..1 of its range (valueAt's inverse, found by looking). */
    float xFor (const ui::roll::ToolSlider& s, double value)
    {
        float best = 0.0f;
        double off = 1e9;
        for (int x = 0; x < s.getWidth(); ++x)
            if (const double d = std::abs (s.valueAt ((float) x) - value); d < off)
            {
                off = d;
                best = (float) x;
            }
        return best;
    }

    /** Scrolls the roll so the clip's note (C3 at beat 8) is in the middle of it. */
    void showNote (WheelRig& r)
    {
        auto& roll = r.view().getRoll();
        const auto& geo = roll.getGestures().geometry();
        roll.setScroll (0.0, geo.cy (60.0) - geo.viewHeight() * 0.5);
        r.editor->refreshNow();
    }

    /** How many pixels of the roll have the accent colour (the LIVE tag's fill). */
    int accentOnRoll (WheelRig& r, ui::ThemeId theme = ui::ThemeId::dark)
    {
        const auto image = r.picture();
        const auto area = r.editor->getLocalArea (&r.view().getRoll().getCanvas(), r.view().getRoll().getCanvas().getLocalBounds());
        const auto want = ui::palette (theme)[ui::Tok::acc];
        int count = 0;
        for (int y = area.getY(); y < area.getBottom(); ++y)
            for (int x = area.getX(); x < area.getRight(); ++x)
                count += image.getPixelAt (x, y) == want ? 1 : 0;
        return count;
    }

    juce::Image modsTemplate (ui::ThemeId theme, int width = 1100, int height = 680)
    {
        WheelRig r (theme, width, height);
        r.proc.getDocument().setSelection ({ "n1" }, "n1");
        r.editor->refreshNow();
        r.tab().getUseTemplateButton().onClick();
        showNote (r);
        return r.picture();
    }

    juce::Image modsPlayed (ui::ThemeId theme, int width = 1100, int height = 680)
    {
        WheelRig r (theme, width, height);
        r.proc.setWheelTarget (1, core::laneIndex (core::LaneId::refresh));
        r.view().getRecButton().onClick();
        r.run (4, { juce::MidiMessage::controllerEvent (1, 1, 90), juce::MidiMessage::pitchWheel (1, 12000), juce::MidiMessage::controllerEvent (1, 64, 127) });
        r.tab().getLearnButton (1).onClick();
        r.editor->refreshNow();
        return r.picture();
    }
}

SL_TEST ("ui", recButton)
{
    section ("The Rec button: a click arms Rec, lit in the warning colour, with the prototype's toast; a second click ends the pass; Undo takes it whole");

    WheelRig r;
    auto& rec = r.view().getRecButton();
    auto& undo = r.view().getUndoButton();
    check (rec.isVisible() && rec.getButtonText() == "Rec" && ! rec.getToggleState() && rec.getRight() < undo.getX()
               && rec.getTooltip() == "Record what you play on the keys, the wheels and the bend",
           "it stands before Undo, unlit");
    rec.onClick();
    const auto picture = r.picture();
    const auto at = r.view().getBounds().getPosition() + rec.getPosition() + juce::Point<int> (5, rec.getHeight() / 2);
    const auto fill = picture.getPixelAt (at.x, at.y);
    const auto want = ui::palette (ui::ThemeId::dark)[ui::Tok::warn];
    check (r.proc.isRecArmed() && rec.getToggleState() && fill == want && r.view().getToastText().startsWith ("Armed: press Play"),
           fmt ("armed: filled #%s (the warning colour), toast \"%s\"", fill.toDisplayString (false).toRawUTF8(), r.view().getToastText().toRawUTF8()));

    r.run (10, { juce::MidiMessage::noteOn (1, 64, (juce::uint8) 100) });
    r.run (10, { juce::MidiMessage::noteOff (1, 64) });
    const auto during = r.proc.getDocument().current()->notes.size();
    check (during == 2 && r.proc.getRecPassNotes() == 1 && undo.isEnabled() && undo.getTooltip().contains ("Record (1 note)"),
           fmt ("the played note joins the clip at once (%d notes), and Undo already names the pass: \"%s\"", (int) during, undo.getTooltip().toRawUTF8()));
    r.run (10, { juce::MidiMessage::noteOn (1, 67, (juce::uint8) 100) });
    r.run (10, { juce::MidiMessage::noteOff (1, 67) });
    undo.onClick();
    check (r.proc.getDocument().current()->notes.size() == 1 && r.view().getToastText() == "Undo: Record (2 notes)" && r.proc.isRecArmed(),
           fmt ("Undo while it records takes both notes and says so: \"%s\"; Rec stays on", r.view().getToastText().toRawUTF8()));
    rec.onClick();
    r.editor->refreshNow();
    check (! r.proc.isRecArmed() && ! rec.getToggleState(), "a second click ends it");
}

SL_TEST ("ui", modWheelsTab)
{
    section ("The Mod wheels tab: targets, Learn CC, Let go, the sliders, the bend and Sustain");

    WheelRig r;
    auto& tab = r.tab();
    check (r.view().getOpenTab() == MainView::modsTab && tab.isVisible() && ! tab.getSlider (0).getBounds().isEmpty()
               && tab.getTargetBox (0).getNumItems() == 13 && tab.getTargetBox (1).getNumItems() == 13
               && tab.getTargetBox (0).getText() == "Vibrato" && tab.getTargetBox (1).getText() == "Tone"
               && tab.getTargetBox (0).getItemText (core::kNumLanes) == "Sample: Refresh" && tab.getTargetBox (0).getItemText (7) == "Drive"
               && tab.getTargetBox (0).getItemText (8) == "Pan" && tab.getLearnButton (0).getButtonText() == "Learn CC 1"
               && tab.getLearnButton (1).getButtonText() == "Learn CC 2" && tab.getSlider (0).getValueText() == "at rest",
           "13 targets each (off and the 12 lanes), Mod 1 on Vibrato and CC 1, Mod 2 on Tone and CC 2, both at rest");

    bool together = true;
    for (const int width : { 1100, 900 })
    {
        r.editor->setLogicalSize (width, 680);
        for (int w = 0; w < 2; ++w)
            for (const juce::Component* c : { (const juce::Component*) &tab.getTargetBox (w), (const juce::Component*) &tab.getLearnButton (w), (const juce::Component*) &tab.getLetGoButton (w) })
                together = together && c->getY() == tab.getSlider (w).getY() && c->getRight() <= tab.getWidth();
        together = together && tab.getSlider (1).getY() > tab.getSlider (0).getY() && tab.getSustainButton().getY() == tab.getSlider (0).getY();
    }
    r.editor->setLogicalSize (1100, 680);
    check (together, "each wheel's controls are on one line, at 1100 and at 900 pixels");

    // every target of both wheels, one step each, and Undo
    int steps = 0, stored = 0;
    for (int w = 0; w < 2; ++w)
        for (int i = 0; i <= core::kNumLanes; ++i)
        {
            const int lane = i == 0 ? -1 : core::laneIndex (core::kLaneListOrder[i - 1]);
            const auto before = r.proc.historySize();
            const auto inst = r.proc.readInst();
            const int was = w == 0 ? inst.mod1.target : inst.mod2.target;
            tab.getTargetBox (w).setSelectedItemIndex (i, juce::sendNotificationSync);
            const auto now = r.proc.readInst();
            stored += (w == 0 ? now.mod1.target : now.mod2.target) == lane ? 1 : 0;
            steps += (int) (r.proc.historySize() - before) == (was == lane ? 0 : 1) && r.label() == (w == 0 ? "Mod 1 target" : "Mod 2 target") ? 1 : 0;
        }
    check (stored == 26 && steps == 26, fmt ("%d of 26 picks reach the audio thread's instrument, %d are one undo step \"Mod 1 target\" or \"Mod 2 target\"", stored, steps));
    r.proc.undo();
    r.editor->refreshNow();
    check (tab.getTargetBox (1).getText() == "Sample: Grain", "Undo: the menu follows (" + tab.getTargetBox (1).getText().toStdString() + ")");

    // Learn CC
    auto& learn = tab.getLearnButton (0);
    learn.onClick();
    const bool listening = learn.getToggleState() && learn.getButtonText() == "Move a wheel or knob" && r.view().getToastText() == "Move the wheel or knob you want for Mod 1";
    learn.onClick();
    const bool stopped = ! learn.getToggleState() && learn.getButtonText() == "Learn CC 1";
    learn.onClick();
    r.run (2, { juce::MidiMessage::controllerEvent (1, 21, 50) });
    check (listening && stopped && learn.getButtonText() == "Learn CC 21" && ! learn.getToggleState() && r.label() == "Learn CC",
           "Learn CC listens and says so, a second click stops it, and CC 21 becomes Mod 1's (\"" + learn.getButtonText().toStdString() + "\")");

    // the wheel on the keyboard moves the slider; the slider moves the wheel; Let go
    r.run (2, { juce::MidiMessage::controllerEvent (1, 21, 127) });
    auto& slider = tab.getSlider (0);
    const auto followed = slider.getValueText();
    slider.dragTo (xFor (slider, 0.5));
    slider.release();
    r.run (2);
    const float played = r.proc.getWheelValue (0);
    const auto dragged = slider.getValue();
    tab.getLetGoButton (0).onClick();
    r.run (2);
    check (followed == "1.00" && std::abs ((double) played - dragged) < 1e-6 && std::abs (dragged - 0.5) < 0.02,
           fmt ("CC 21 at 127 shows 1.00; dragging the slider to %.2f plays %.2f", dragged, (double) played));
    check (std::isnan (r.proc.getWheelValue (0)) && slider.getValueText() == "at rest" && r.view().getToastText() == "Mod 1 let go: the lanes rule again",
           "Let go: the wheel is free, and the slider is at rest");

    // aimed at Pan the middle of the slider is the centre, exactly as a wheel at 64 is; aimed at another lane it is what it says
    const auto middleOf = [&] (LaneId lane)
    {
        r.proc.setWheelTarget (0, core::laneIndex (lane));
        r.run (1);
        slider.dragTo (xFor (slider, 0.9));
        slider.dragTo (xFor (slider, 0.5));
        slider.release();
        const auto shown = slider.getValue();
        r.run (2);
        return std::pair { shown, (double) r.proc.getWheelValue (0) };
    };
    const auto pan = middleOf (LaneId::pan);
    const auto panText = slider.getValueText();
    const auto vib = middleOf (LaneId::vib);
    check (std::abs (pan.second - 64.0 / 127.0) < 1e-7 && std::abs (core::wheelOnLane (LaneId::pan, pan.second) - 0.5) < 1e-7 && std::abs (pan.first - 0.5) < 1e-9
               && panText == "0.50",
           fmt ("Mod 1 on Pan, the slider's middle: it says %s and plays %.6f, the centre (%.7f)", panText.toRawUTF8(), pan.second, core::wheelOnLane (LaneId::pan, pan.second)));
    check (std::abs (vib.second - vib.first) < 1e-6 && std::abs (vib.second - 0.5) < 0.0101 && std::abs (vib.second - 64.0 / 127.0) > 1e-3,
           fmt ("on Vibrato the same place plays %.2f, what it says", vib.second));
    tab.getLetGoButton (0).onClick();
    r.run (1);

    // the bend springs back; Sustain
    auto& bend = tab.getBendSlider();
    bend.dragTo (xFor (bend, 1.0));
    r.run (1);
    const float bent = r.proc.getBendValue();
    bend.release();
    r.run (1);
    tab.getSustainButton().onClick();
    r.run (1);
    const bool down = r.proc.isSustainDown() && tab.getSustainButton().getToggleState();
    r.run (1, { juce::MidiMessage::controllerEvent (1, 64, 0) });
    check (std::abs (bent - 1.0f) < 1e-6f && std::abs (r.proc.getBendValue()) < 1e-6f && std::abs (bend.getValue()) < 1e-9,
           fmt ("Bend plays %.2f while held and springs back to 0", (double) bent));
    check (down && ! tab.getSustainButton().getToggleState(), "Sustain holds, and a pedal that comes up lets it go");
}

SL_TEST ("ui", recWaitsForADrag)
{
    section ("A note recorded while a note is dragged on the roll: both edits stay, each its own undo step");

    WheelRig r;
    r.view().setFolded (true);
    r.editor->refreshNow();
    r.view().getRecButton().onClick();
    auto& g = r.view().getRoll().getGestures();
    const auto& geo = g.geometry();
    const double x = 9.0 * geo.beatWidth(), y = geo.cy (60.0);
    const auto noteOf = [&r] (int key) -> model::NotePtr
    {
        for (const auto& n : r.proc.getDocument().current()->notes)
            if (n->p > key - 0.5 && n->p < key + 0.5)
                return n;
        return nullptr;
    };
    g.pointerDown (x, y, {}, 1000.0);
    r.run (5, { juce::MidiMessage::noteOn (1, 72, (juce::uint8) 100) });
    r.run (5, { juce::MidiMessage::noteOff (1, 72) });
    const bool waited = g.isDragging() && noteOf (72) == nullptr;
    g.pointerMove (x + geo.beatWidth(), y, {});
    g.pointerMove (x + 2.0 * geo.beatWidth(), y, {});
    g.pointerUp();
    const auto moveLabel = r.label();
    r.run (1);
    const auto moved = noteOf (60), recorded = noteOf (72);
    check (waited && moved != nullptr && recorded != nullptr && std::abs (moved->s - 10.0) < 1e-9 && moveLabel == "Move notes" && r.label() == "Record (1 note)",
           fmt ("the drag moved its note to beat %.2f and the played note joined after it (\"%s\", then \"%s\")", moved != nullptr ? moved->s : -1.0, moveLabel.c_str(), r.label().c_str()));
}

SL_TEST ("ui", liveTemplateOnScreen)
{
    section ("The live template on screen: the Mod wheels tab's buttons and text, the note's right-click menu, and its LIVE tag on the roll");

    WheelRig r;
    auto& tab = r.tab();
    auto& use = tab.getUseTemplateButton();
    auto& clear = tab.getClearTemplateButton();
    const auto idle = tab.getTemplateText();
    check (use.isVisible() && use.getButtonText() == "Use as live template" && clear.getButtonText() == "Clear live template" && ! use.isEnabled() && ! clear.isEnabled()
               && use.getY() > tab.getSlider (1).getY() && clear.getY() == use.getY() && idle.startsWith ("Select a note"),
           "with nothing selected both buttons are off, and the text says to select a note: \"" + idle.toStdString() + "\"");

    r.proc.getDocument().setSelection ({ "n1" }, "n1");
    r.editor->refreshNow();
    const bool ready = use.isEnabled() && ! clear.isEnabled();
    showNote (r);
    const int none = accentOnRoll (r);
    const auto steps = r.proc.historySize();
    use.onClick();
    r.editor->refreshNow();
    const int tagged = accentOnRoll (r);
    check (ready && r.proc.getInstState().liveTemplate == "n1" && r.proc.historySize() == steps + 1 && r.label() == "Live template" && ! use.isEnabled() && clear.isEnabled()
               && tab.getTemplateText() == "Your keys follow the lanes of C3 at 3.1.1" && r.view().getToastText() == "The keys you play now follow this note's lanes",
           "a selected note: one click, one undo step, and the text names it: \"" + tab.getTemplateText().toStdString() + "\"");
    check (tagged > none + 100, fmt ("the note wears its LIVE tag: %d accent pixels on the roll, %d before", tagged, none));

    clear.onClick();
    r.editor->refreshNow();
    check (r.proc.getInstState().liveTemplate.empty() && r.label() == "Clear live template" && tab.getTemplateText() == idle && ! clear.isEnabled() && accentOnRoll (r) <= none,
           "Clear live template: one undo step, and the tag goes");

    // the right-click menu on the note
    auto& roll = r.view().getRoll();
    const auto& geo = roll.getGestures().geometry();
    const auto pressNote = [&]
    {
        const auto v = juce::Point<double> (8.5 * geo.beatWidth() - geo.scrollX(), geo.cy (60.0) - geo.scrollY());
        roll.rightPress (v.toFloat(), 1000.0);
        const auto& items = roll.getMenu();
        return items.empty() ? std::string() : items.back().label;
    };
    const auto first = pressNote();
    if (! roll.getMenu().empty())
    {
        const auto item = roll.getMenu().back();   // a copy: the choice clears the menu
        roll.chooseMenuItem (item);
    }
    r.editor->refreshNow();
    const bool byMenu = r.proc.getInstState().liveTemplate == "n1";
    const auto second = pressNote();
    check (first == "Use as live template" && byMenu && second == "Clear live template", "the note's right-click menu ends with \"" + first + "\", then with \"" + second + "\"");

    // deleting the note
    r.proc.editClip ("Delete", model::removeNotes (*r.proc.getDocument().current(), "n1"));
    r.editor->refreshNow();
    check (tab.getTemplateText() == idle && ! clear.isEnabled() && ! use.isEnabled(), "deleting the note: the tab says there is none");
}

SL_SNAPSHOT (w4_template_dark_100)     { return modsTemplate (ui::ThemeId::dark); }
SL_SNAPSHOT (w4_template_light_100)    { return modsTemplate (ui::ThemeId::light); }
SL_SNAPSHOT (w4_template_narrow_900x680) { return modsTemplate (ui::ThemeId::dark, 900, 680); }

SL_SNAPSHOT (w3_mods_dark_100)        { WheelRig r; return r.picture(); }
SL_SNAPSHOT (w3_mods_played_dark_100)  { return modsPlayed (ui::ThemeId::dark); }
SL_SNAPSHOT (w3_mods_played_light_100) { return modsPlayed (ui::ThemeId::light); }
SL_SNAPSHOT (w3_rec_narrow_900x560)    { return modsPlayed (ui::ThemeId::dark, 900, 560); }
