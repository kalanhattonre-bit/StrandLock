// The Shape tab (M8.6, PLUGIN-PLAN 7.12; docs/shaping/ui-spec.md section 3) in the real editor. Part S1: the Filter group.
//
// - the tab stands right after Sample, is saved by its name ("shape"), and every tab still fits beside the zoom buttons at 900;
// - one row: Filter Type's list on the dials' line, then Resonance; the pane is 84 px, whole at 1100 x 680, and at every height
//   from 560 to 900 it is whole or folded with the roll at its floor or more;
// - both controls are dim, and their hint and tooltip say why, exactly while the filter is fully open everywhere: the notes' Tone
//   lines, the whole-clip offset, the Tone macro and a mod wheel that has moved each count;
// - a drag, a typed value, a double-click and a pick are one host gesture and one undo step each, by their names; a text that is
//   not a number changes nothing; every readout, typed back, gives the same value;
// - the hint reaches the hint line.
// Part S3: the Drive group: Character, Auto Gain, Quality, Drive, Harmonics and Mix, between the two; everything but Character
//   and Drive is dim while nothing is driven, and Harmonics while Character is not Harmonic.
// Part S2: the Envelope group: its picture and four knobs before the Filter on the same row; Decay is dim while Sustain is at 100%;
//   the times read and type as the UI spec writes them; the picture's falls are the engine's own curve, and it redraws only when
//   one of its four values changed. And pictures, dark and light, at 1100 x 680 and 900 x 560.

#include <juce_audio_processors/juce_audio_processors.h>

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "core/Inst.h"
#include "core/Lanes.h"
#include "engine/AmpEnvelope.h"
#include "model/Clip.h"
#include "params/ParamBridge.h"
#include "params/ParamIds.h"
#include "params/ParameterLayout.h"
#include "support/Check.h"
#include "support/TestRegistry.h"
#include "ui/HintBar.h"
#include "ui/MainView.h"
#include "ui/ShapeTabRules.h"
#include "ui/Theme.h"
#include "ui/roll/RollView.h"
#include "ui/tabs/ShapeTab.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using ui::MainView;
    namespace rules = sl::ui::rules;

    constexpr const char* kOpenWhy = "Every note's Tone line is fully open, so the filter does nothing. Draw the Tone lines lower (5) to hear it.";

    struct ShapeRig
    {
        StrandLockProcessor proc;
        std::unique_ptr<StrandLockEditor> editor;

        explicit ShapeRig (ui::ThemeId theme = ui::ThemeId::dark, int width = 1100, int height = 680, int scale = 100)
        {
            proc.waitForSounds();
            proc.setPlayConfigDetails (0, 2, 48000.0, 512);
            proc.prepareToPlay (48000.0, 512);
            auto& s = proc.getUserSettings();
            s.setTheme (theme);
            s.setUiScalePercent (scale);
            s.setKeysDefault (false);
            editor = std::make_unique<StrandLockEditor> (proc);
            editor->setLogicalSize (width, height);
            view().getRoll().setMenusShown (false);
            view().openTab (MainView::shapeTab);
            editor->refreshNow();
        }

        ~ShapeRig()
        {
            editor.reset();
            proc.releaseResources();
            proc.getUserSettings().setTheme (state::Theme::dark);
            proc.getUserSettings().setUiScalePercent (100);
        }

        ShapeRig (const ShapeRig&) = delete;
        ShapeRig& operator= (const ShapeRig&) = delete;

        MainView& view() { return editor->getView(); }
        ui::ShapeTab& tab() { return view().getShapeTab(); }
        float plain (params::P p) { return params::plainValueOf (proc.getParam (p)); }
        std::string undoName() { return proc.undoLabel().value_or (""); }

        /** One block with a controller in it, as Cubase sends a mod wheel. */
        void sendController (int cc, int value)
        {
            juce::AudioBuffer<float> buffer (2, 512);
            buffer.clear();
            juce::MidiBuffer midi;
            midi.addEvent (juce::MidiMessage::controllerEvent (1, cc, value), 0);
            proc.processBlock (buffer, midi);
            proc.hearAudioThread();
        }

        juce::Image picture() { return editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.0f); }
    };

    struct GestureWatch final : juce::AudioProcessorParameter::Listener
    {
        explicit GestureWatch (juce::AudioProcessorParameter& p) : param (p) { param.addListener (this); }
        ~GestureWatch() override { param.removeListener (this); }
        void parameterValueChanged (int, float) override {}
        void parameterGestureChanged (int, bool starting) override { (starting ? begins : ends) += 1; }

        juce::AudioProcessorParameter& param;
        int begins = 0, ends = 0;
    };

    /** Two notes with their Tone lines at v from end to end (1 = the default, fully open). */
    model::Clip clipWithTone (double v)
    {
        model::Clip c = model::newClip (4);
        for (int i = 0; i < 2; ++i)
        {
            model::Note n = model::mkNote (74 + 4 * i, 2.0 * i, 2.0, "n" + std::to_string (i + 1));
            if (v < 1.0)
                for (auto& node : n.lane (core::LaneId::tone))
                    node.v = v;
            c.notes.push_back (std::make_shared<const model::Note> (std::move (n)));
        }
        return c;
    }
}

SL_TEST ("ui", shapeTabStandsAfterSample)
{
    section ("The Shape tab: second in the row, saved by its name, and every tab still fits at 900 px");

    ShapeRig r;
    auto& view = r.view();
    check (MainView::shapeTab == MainView::sampleTab + 1 && r.proc.getUiState().tab == "shape" && view.getOpenTab() == MainView::shapeTab,
           fmt ("Shape is right after Sample and saved as \"%s\"", r.proc.getUiState().tab.c_str()));

    // each tab by its saved name: older projects open on the tab they were saved with
    const std::vector<std::pair<int, std::string>> names { { MainView::sampleTab, "sample" }, { MainView::shapeTab, "shape" }, { MainView::macrosTab, "macros" },
                                                           { MainView::noteTab, "note" },     { MainView::slidesTab, "glide" }, { MainView::copyTab, "copy" },
                                                           { MainView::modsTab, "mods" },     { MainView::soundTab, "sound" },  { MainView::diagTab, "diag" } };
    int named = 0;
    for (const auto& [tab, name] : names)
    {
        view.openTab (tab);
        named += r.proc.getUiState().tab == name ? 1 : 0;
    }
    check (named == (int) names.size() && (int) names.size() == (int) MainView::numTabs, fmt ("%d of %d tabs keep their saved names", named, (int) MainView::numTabs));

    r.editor->setLogicalSize (900, 560);
    r.editor->refreshNow();
    const auto& strip = view.getTabStrip();
    const int last = strip.getX() + strip.tabBounds (MainView::numTabs - 1).getRight();
    const auto& zoom = view.getRoll().getZoomButton (0);
    const int zoomX = view.getLocalArea (zoom.getParentComponent(), zoom.getBounds()).getX();
    const int shapeW = strip.tabBounds (MainView::shapeTab).getWidth();
    check (shapeW > 30 && last < zoomX && last < strip.getRight() + 1, fmt ("at 900 px the tabs end at %d, before the zoom buttons at %d (Shape is %d wide)", last, zoomX, shapeW));
}

SL_TEST ("ui", shapeTabFilterGroup)
{
    section ("The Shape tab's Filter group: one row, 84 px, whole at 1100 x 680");

    ShapeRig r;
    auto& view = r.view();
    auto& tab = r.tab();
    auto& stack = tab.getFilterStack();
    auto& res = tab.getResonance();
    auto& choice = stack.getChoice();
    check (stack.getWidth() == ui::FilterStack::width && stack.getHeight() == 72 && res.getHeight() == 72 && stack.getY() == res.getY()
               && res.getX() == stack.getRight() + ui::TabPanel::gap && choice.getBounds() == juce::Rectangle<int> (0, 23, 104, 26),
           fmt ("Filter Type (%d wide) then Resonance (%d wide) on one row", stack.getWidth(), res.getWidth()));
    const auto& box = choice.getBox();
    check (box.getNumItems() == 3 && box.getItemText (0) == "Low-pass" && box.getItemText (1) == "Band-pass" && box.getItemText (2) == "High-pass"
               && box.getSelectedItemIndex() == 0 && res.readout() == "0%",
           fmt ("the list: %s, %s, %s; Resonance reads \"%s\"", box.getItemText (0).toRawUTF8(), box.getItemText (1).toRawUTF8(), box.getItemText (2).toRawUTF8(),
                res.readout().toRawUTF8()));
    check (view.getPaneArea().getHeight() == 84 && tab.heightFor (view.getPaneArea().getWidth()) == 84 && ! view.isAutoFolded(),
           fmt ("the pane is %d px at 1100 x 680", view.getPaneArea().getHeight()));

    int cases = 0, whole = 0, foldedAway = 0, wrong = 0;
    for (const int w : { 900, 1100 })
        for (int h = 560; h <= 900; h += 20)
        {
            r.editor->setLogicalSize (w, h);
            view.openTab (MainView::shapeTab);
            r.editor->refreshNow();
            ++cases;
            const int pane = view.getPaneArea().getHeight();
            // S3: at 900 the Filter group stands on a second row, so a tall window shows 162 px and a low one the first row
            const bool rows = pane == 84 || (w == 900 && pane == 162);
            whole += rows ? 1 : 0;
            foldedAway += pane == 0 && view.isAutoFolded() ? 1 : 0;
            wrong += (! rows && pane != 0) || view.getRollArea().getHeight() < MainView::rollFloor ? 1 : 0;
        }
    check (cases == 36 && wrong == 0 && whole + foldedAway == cases && whole >= 24, fmt ("%d sizes: whole rows in %d, folded in %d, %d wrong", cases, whole, foldedAway, wrong));

    // the lines between the groups: two on one row; at 900 the second would end the first row with nothing after it, so it goes
    const auto lines = [&r, &tab, &view] (int w) {
        r.editor->setLogicalSize (w, 680);
        view.openTab (MainView::shapeTab);
        r.editor->refreshNow();
        int seen = 0, all = 0;
        for (auto* child : tab.getChildren())
            if (dynamic_cast<ui::Separator*> (child) != nullptr)
            {
                ++all;
                seen += child->isVisible() ? 1 : 0;
            }
        return std::make_pair (all, seen);
    };
    const auto wide = lines (1100), narrow = lines (900), again = lines (1100);
    check (wide == std::make_pair (2, 2) && narrow == std::make_pair (2, 1) && again == wide,
           fmt ("the lines between the groups: %d at 1100 px, %d at 900, %d back at 1100", wide.second, narrow.second, again.second));
}

SL_TEST ("ui", shapeTabDimsAndSaysWhy)
{
    section ("The Shape tab: Filter Type and Resonance are dim exactly while the filter is fully open everywhere, and say why");

    struct Case
    {
        const char* what;
        double line;                       // the notes' Tone lines
        double offset, macro;
        int wheel2;                        // what mod wheel 2 (aimed at Tone from the start) sends, or -1: not moved
        bool pattern;                      // a pattern on the first note's Tone
        bool dim;
    };
    const std::vector<Case> cases {
        { "a new instance's lines", 1.0, 0.0, 0.5, -1, false, true },
        { "the lines drawn at 0.6", 0.6, 0.0, 0.5, -1, false, false },
        { "the whole-clip Tone down", 1.0, -0.2, 0.5, -1, false, false },
        { "the Tone macro down", 1.0, 0.0, 0.3, -1, false, false },
        { "the Tone macro up", 1.0, 0.0, 0.8, -1, false, true },
        { "the macro up as far as the offset is down", 1.0, -0.2, 0.7, -1, false, true },
        { "the lines at 0.9 with the offset up 0.2", 0.9, 0.2, 0.5, -1, false, true },
        { "a pattern on Tone", 1.0, 0.0, 0.5, -1, true, false },
        { "wheel 2 moved down (aimed at Tone)", 1.0, 0.0, 0.5, 40, false, false },
        { "wheel 2 at the top", 1.0, 0.0, 0.5, 127, false, true },
    };

    ShapeRig r;
    auto& tab = r.tab();
    int good = 0;
    for (const auto& c : cases)
    {
        auto clip = clipWithTone (c.line);
        if (c.pattern)
        {
            model::Note n = *clip.notes[0];
            n.genOf (core::LaneId::tone) = model::Gen {};
            clip.notes[0] = std::make_shared<const model::Note> (std::move (n));
        }
        r.proc.editClip ("Case", clip);
        core::InstPatch patch;
        patch.offsets.tone = c.offset;
        patch.macros = std::array<double, 8> { 0.5, 0.5, 0.5, 0.5, 0.5, 0.5, c.macro, 0.5 };
        params::applyPatch (r.proc.getApvts(), patch);
        if (c.wheel2 >= 0)
            r.sendController (2, c.wheel2);
        r.editor->refreshNow();

        const auto& res = tab.getResonance();
        const auto& stack = tab.getFilterStack();
        const auto tip = tab.getFilterStack().getChoice().getBox().getTooltip();
        const juce::String why (kOpenWhy);
        const bool dimLook = res.isFaded() && res.getAlpha() < 0.7f && stack.getAlpha() < 0.7f;
        const bool litLook = ! res.isFaded() && juce::exactlyEqual (res.getAlpha(), 1.0f) && juce::exactlyEqual (stack.getAlpha(), 1.0f);
        const bool says = res.hintText().endsWith (why) && tab.filterTypeHint().endsWith (why) && tip.startsWith ("Does nothing now: " + why)
                       && res.titleText().startsWith ("Does nothing now: " + why);
        const bool silent = ! res.hintText().contains (why) && ! tab.filterTypeHint().contains (why) && ! tip.contains (why)
                         && res.hintText().startsWith ("Resonance: A peak where the filter cuts") && tip.contains ("High-pass: keeps the highs");
        const bool ok = c.dim ? dimLook && says : litLook && silent;
        good += ok ? 1 : 0;
        if (! ok)
            note (fmt ("%s: want %s; Resonance %.2f, Filter Type %.2f, \"%s\"", c.what, c.dim ? "dim" : "lit", (double) res.getAlpha(), (double) stack.getAlpha(),
                       res.hintText().toRawUTF8()));
    }
    check (good == (int) cases.size() && cases.size() == 10, fmt ("%d of %d settings right", good, (int) cases.size()));

    // no clip at all: the live keys play the default line
    core::Inst plain;
    core::Inst darker;
    darker.offsets.tone = -0.1;
    check (rules::filterFullyOpen (plain, nullptr) && ! rules::filterFullyOpen (darker, nullptr), "with no notes the live keys' line counts: open at the default, not with the offset down");

    // the hint line shows it while the mouse is on the control (what the hover calls)
    tab.onHint (tab.getResonance().hintText());
    check (r.view().getHintBar().getHelp() == tab.getResonance().hintText(), "the hint reaches the hint line");
    tab.onHint ({});
}

SL_TEST ("ui", shapeTabGestures)
{
    section ("The Shape tab: every change is one host gesture and one undo step, by its name");

    ShapeRig r;
    r.proc.editClip ("Lower", clipWithTone (0.5));
    r.editor->refreshNow();
    auto& tab = r.tab();
    auto& res = tab.getResonance();
    auto& resParam = r.proc.getParam (params::P::toneRes);
    const auto stepsNow = [&tab] { return (int) tab.getSteps().size(); };

    {
        GestureWatch w (resParam);
        const int before = stepsNow();
        res.press (300.0);
        res.dragTo (300.0 - 34.0, false);   // a fifth of the 170 px
        res.dragTo (300.0 - 51.0, false);   // then 30 %
        res.release();
        check (juce::exactlyEqual (r.plain (params::P::toneRes), 0.3f) && res.readout() == "30%" && w.begins == 1 && w.ends == 1 && stepsNow() == before + 1
                   && r.undoName() == "Resonance",
               fmt ("a drag of 51 px: %s in one gesture (%d / %d), one step \"%s\"", res.readout().toRawUTF8(), w.begins, w.ends, r.undoName().c_str()));
    }
    {
        GestureWatch w (resParam);
        const int before = stepsNow();
        const bool typed = res.type ("35 %");
        check (typed && juce::exactlyEqual (r.plain (params::P::toneRes), 0.35f) && w.begins == 1 && w.ends == 1 && stepsNow() == before + 1,
               fmt ("typed \"35 %%\": %s", res.readout().toRawUTF8()));
        res.type ("loud");
        check (juce::exactlyEqual (r.plain (params::P::toneRes), 0.35f) && res.readout() == "35%" && w.begins == 1 && stepsNow() == before + 1,
               "typed \"loud\": nothing changes and no step is made");
        res.type ("250");
        check (juce::exactlyEqual (r.plain (params::P::toneRes), 1.0f), "typed \"250\": the top, 100%");
        r.view().getRoll().undo();
        r.editor->refreshNow();
        check (juce::exactlyEqual (r.plain (params::P::toneRes), 0.35f) && res.readout() == "35%", "Undo: 35% again, on the knob too");
    }
    {
        const int before = stepsNow();
        res.doubleClick();
        check (juce::exactlyEqual (r.plain (params::P::toneRes), 0.0f) && stepsNow() == before + 1 && r.undoName() == "Reset Resonance",
               fmt ("a double-click: %s, \"%s\"", res.readout().toRawUTF8(), r.undoName().c_str()));
    }

    auto& box = tab.getFilterStack().getChoice().getBox();
    auto& typeParam = r.proc.getParam (params::P::toneType);
    {
        GestureWatch w (typeParam);
        const int before = stepsNow();
        box.setSelectedItemIndex (2, juce::sendNotificationSync);
        check (juce::exactlyEqual (r.plain (params::P::toneType), 2.0f) && w.begins == 1 && w.ends == 1 && stepsNow() == before + 1
                   && r.undoName() == "Filter type: High-pass" && r.proc.readInst().shape.toneType == core::ToneType::high,
               fmt ("High-pass picked in one gesture (%d / %d): one step \"%s\"", w.begins, w.ends, r.undoName().c_str()));
        r.view().getRoll().undo();
        r.editor->refreshNow();
        check (juce::exactlyEqual (r.plain (params::P::toneType), 0.0f) && box.getSelectedItemIndex() == 0, "Undo: Low-pass again, in the list too");
    }

    // every readout, typed back, gives the same value
    const auto spec = rules::knobSpec (rules::KnobId::resonance);
    int same = 0;
    for (int i = 0; i <= 100; ++i)
    {
        const double v = rules::knobQuant (spec, i / 100.0, false);
        const auto back = rules::knobParse (spec, rules::knobText (spec, v));
        same += back.has_value() && std::abs (rules::typedValue (spec, *back) - v) < 1e-12 ? 1 : 0;
    }
    check (same == 101, fmt ("%d of 101 readouts typed back give the same value", same));
}

SL_TEST ("ui", shapeTabEnvelopeGroup)
{
    section ("The Shape tab's Envelope group: the picture and four knobs, before the Filter on one row");

    ShapeRig r;
    auto& tab = r.tab();
    auto& pic = tab.getEnvelopePicture();
    const ui::SampleKnob* knobs[] = { &tab.getAttack(), &tab.getDecay(), &tab.getSustain(), &tab.getRelease() };
    const int wantX[] = { 88, 158, 228, 298 };
    bool placed = pic.getWidth() == 82 && pic.getHeight() == 72;
    for (int i = 0; i < 4; ++i)
        placed = placed && knobs[i]->getX() - pic.getX() == wantX[i] && knobs[i]->getWidth() == 64 && knobs[i]->getY() == pic.getY();
    check (placed && std::abs (tab.getFilterStack().getX() - pic.getX() - 857) <= 6 && tab.getFilterStack().getY() == pic.getY(),
           fmt ("the picture (%d wide), the knobs at %d, %d, %d, %d and Filter Type at %d, all on one row", pic.getWidth(), knobs[0]->getX() - pic.getX(),
                knobs[1]->getX() - pic.getX(), knobs[2]->getX() - pic.getX(), knobs[3]->getX() - pic.getX(), tab.getFilterStack().getX() - pic.getX()));
    check (knobs[0]->readout() == "8 ms" && knobs[1]->readout() == "300 ms" && knobs[2]->readout() == "100%" && knobs[3]->readout() == "60 ms",
           fmt ("a new instance reads %s, %s, %s, %s", knobs[0]->readout().toRawUTF8(), knobs[1]->readout().toRawUTF8(), knobs[2]->readout().toRawUTF8(),
                knobs[3]->readout().toRawUTF8()));

    // Decay is dim exactly while Sustain reads 100 %
    const juce::String why ("Decay falls to the Sustain level, and Sustain is at 100%. Turn Sustain down to hear it.");
    auto& decay = tab.getDecay();
    const bool dimAtFirst = decay.isFaded() && decay.hintText().endsWith (why) && decay.titleText().startsWith ("Does nothing now: " + why);
    tab.getSustain().type ("99");
    const bool litBelow = ! decay.isFaded() && ! decay.hintText().contains (why);
    tab.getSustain().type ("100");
    check (dimAtFirst && litBelow && decay.isFaded() && ! tab.getAttack().isFaded() && ! tab.getSustain().isFaded() && ! tab.getRelease().isFaded(),
           "Decay is dim at Sustain 100% and says why, and lit at 99%; the other three never dim");

    // typing, dragging, undo
    auto& release = tab.getRelease();
    GestureWatch w (r.proc.getParam (params::P::ampRelease));
    const int before = (int) tab.getSteps().size();
    release.type ("1.2 sec");
    check (std::abs (r.plain (params::P::ampRelease) - 1200.0f) < 0.01f && release.readout() == "1.20 s" && w.begins == 1 && w.ends == 1
               && (int) tab.getSteps().size() == before + 1 && r.undoName() == "Release",
           fmt ("typed \"1.2 sec\": %s, one step \"%s\"", release.readout().toRawUTF8(), r.undoName().c_str()));
    r.view().getRoll().undo();
    r.editor->refreshNow();
    check (juce::exactlyEqual (r.plain (params::P::ampRelease), 60.0f) && release.readout() == "60 ms", "Undo: exactly 60 ms again");
    release.type ("2 s");
    release.doubleClick();
    check (juce::exactlyEqual (r.plain (params::P::ampRelease), 60.0f), "a double-click: exactly 60 ms, today's release");

    // every place a drag can land, read and typed back, is the same value; Shift too
    int points = 0, same = 0;
    for (const auto id : { rules::KnobId::attack, rules::KnobId::decay, rules::KnobId::sustain, rules::KnobId::release })
    {
        const auto spec = rules::knobSpec (id);
        for (const bool fine : { false, true })
            for (int i = 0; i <= 170; ++i)
            {
                const double v = std::clamp (rules::knobQuant (spec, rules::fromNorm (spec.range, i / 170.0), fine), spec.range.min, spec.range.max);
                const auto back = rules::knobParse (spec, rules::knobText (spec, v));
                const bool pct = id == rules::KnobId::sustain;
                const double within = pct && fine ? 0.0051 : v >= 9995.0 ? 50.1 : 1e-9;   // the readout's own step is coarser there
                ++points;
                same += back.has_value() && std::abs (rules::typedValue (spec, *back) - v) <= within ? 1 : 0;
            }
    }
    check (points == 4 * 2 * 171 && same == points, fmt ("%d of %d places a drag lands on read and type back as themselves", same, points));

    // the picture: its parts, its falls against the engine's curve, and when it redraws
    core::ShapeSettings s;
    s.ampAttack = 120.0;
    s.ampDecay = 450.0;
    s.ampSustain = 0.5;
    s.ampRelease = 1200.0;
    const auto shape = ui::EnvelopePicture::shapeOf (s);
    const auto fall = engine::amp::makeFall (1.0 / 1200.0, 1200.0);
    double worst = 0.0;
    int checked = 0;
    for (const auto& p : shape.points)
        if (p.x > shape.noteEnd() + 1e-9)
        {
            worst = std::max (worst, std::abs (p.y - 0.5 * engine::amp::fallAt (fall, (p.x - shape.noteEnd()) / shape.release * 1200.0)));
            ++checked;
        }
    const auto widest = [] {
        core::ShapeSettings x;
        x.ampAttack = 10000.0;
        x.ampDecay = 10000.0;
        x.ampSustain = 0.2;
        x.ampRelease = 20000.0;
        return ui::EnvelopePicture::shapeOf (x);
    }();
    const auto plain = ui::EnvelopePicture::shapeOf (core::ShapeSettings {});
    check (checked == 24 && worst < 1e-12 && widest.hold >= 8.0 - 1e-9 && plain.decay <= 0.0 && plain.hold > 50.0 && plain.points.size() == 27,
           fmt ("the picture's Release is the engine's curve (%d points, %.1e off); the hold is %.1f px at the longest times and %.1f at the defaults", checked, worst,
                widest.hold, plain.hold));
    const int drawn = pic.getRedraws();
    r.proc.editClip ("Tone", clipWithTone (0.5));
    r.editor->refreshNow();
    params::setPlainValue (r.proc.getParam (params::P::pitch), params::index (params::P::pitch), 3.0f);
    r.editor->refreshNow();
    const int afterOthers = pic.getRedraws();
    params::setPlainValue (r.proc.getParam (params::P::ampSustain), params::index (params::P::ampSustain), 0.5f);
    r.editor->refreshNow();
    check (afterOthers == drawn && pic.getRedraws() == drawn + 1 && std::abs (pic.getValues().ampSustain - 0.5) < 1e-6,
           fmt ("the picture redraws for its own values only (%d, then %d)", afterOthers - drawn, pic.getRedraws() - drawn));
}

SL_TEST ("ui", shapeTabDriveGroup)
{
    section ("The Shape tab's Drive group: all three groups on one row at 1100 px, what is dim, and one undo step a change");

    ShapeRig r;
    auto& tab = r.tab();
    auto& stack = tab.getDriveStack();
    auto& character = stack.getCharacter();
    auto& autoGain = stack.getAutoGain();
    auto& quality = stack.getQuality();
    auto& drive = tab.getDrive();
    auto& harmonics = tab.getHarmonics();
    auto& mix = tab.getDriveMix();
    const int x0 = tab.getEnvelopePicture().getX(), y0 = tab.getEnvelopePicture().getY();
    const juce::Component* const row[] = { &stack, &drive, &harmonics, &mix, &tab.getFilterStack(), &tab.getResonance() };
    // Harmonics and Resonance are as wide as their names, so the font of the system moves what follows by a few pixels
    const int wantX[] = { 383, 619, 689, 772, 857, 967 }, wantW[] = { 230, 64, 77, 64, 104, 75 }, wantGap[] = { 0, 6, 6, 6, 21, 6 };
    int placed = 0;
    std::string where;
    for (std::size_t i = 0; i < std::size (row); ++i)
    {
        placed += std::abs (row[i]->getX() - x0 - wantX[i]) <= 6 && std::abs (row[i]->getWidth() - wantW[i]) <= (i == 2 || i == 5 ? 6 : 0)
                          && (i == 0 || row[i]->getX() - row[i - 1]->getRight() == wantGap[i]) && row[i]->getY() == y0 && row[i]->getHeight() == 72 ? 1 : 0;
        where += fmt (" %d+%d", row[i]->getX() - x0, row[i]->getWidth());
    }
   #if JUCE_WINDOWS
    constexpr int kFontRoom = 0;
   #else
    constexpr int kFontRoom = 4;   // the Linux job's font is a little wider; the segments share what there is
   #endif
    check (placed == 6 && tab.getResonance().getRight() <= tab.getWidth(), fmt ("%d of 6 stand as the UI spec has them:%s", placed, where.c_str()));
    check (character.preferredWidth() <= character.getWidth() + kFontRoom && quality.preferredWidth() <= quality.getWidth() && autoGain.getRight() < quality.getX()
               && autoGain.getY() == quality.getY() && quality.getBottom() <= stack.getHeight() && character.getBottom() <= autoGain.getY(),
           fmt ("inside the stack: the five characters take %d px of %d, Auto Gain %d, Quality %d of %d", character.preferredWidth(), character.getWidth(),
                autoGain.getWidth(), quality.preferredWidth(), quality.getWidth()));
    check (character.getLabels().joinIntoString (" ") == "Soft Tape Harmonic Hard Fold" && character.getSelected() == 0
               && quality.getLabels().joinIntoString (" ") == "Off 2x 4x" && quality.getSelected() == 1 && autoGain.getToggleState()
               && drive.readout() == "0.0 dB" && harmonics.readout() == "even + odd" && mix.readout() == "100%",
           fmt ("a new instance: Soft, 2x, Auto Gain on, %s, %s, %s", drive.readout().toRawUTF8(), harmonics.readout().toRawUTF8(), mix.readout().toRawUTF8()));

    // what is dim, and why
    const juce::String nothing ("Nothing is driven yet. Turn up Drive, or draw a Drive line on a note (9).");
    const juce::String other ("Only the Harmonic character uses it. Pick Harmonic to hear it.");
    struct Case { float db; int character; const juce::String* harm; bool rest; };
    const Case cases[] = { { 0.0f, 0, &nothing, true }, { 0.0f, 2, &nothing, true }, { 0.5f, 0, &other, false }, { 12.0f, 4, &other, false }, { 12.0f, 2, nullptr, false },
                           { 0.0f, 0, &nothing, true } };
    int good = 0;
    for (const auto& c : cases)
    {
        params::setPlainValue (r.proc.getParam (params::P::driveAmount), params::index (params::P::driveAmount), c.db);
        params::setPlainValue (r.proc.getParam (params::P::driveChar), params::index (params::P::driveChar), (float) c.character);
        r.editor->refreshNow();
        bool ok = harmonics.isFaded() == (c.harm != nullptr) && (c.harm == nullptr || harmonics.hintText().endsWith (*c.harm));
        ok = ok && mix.isFaded() == c.rest && mix.hintText().contains (nothing) == c.rest;
        ok = ok && (autoGain.getAlpha() < 0.7f) == c.rest && tab.autoGainHint().contains (nothing) == c.rest && autoGain.getTooltip().contains (nothing) == c.rest;
        ok = ok && (quality.getAlpha() < 0.7f) == c.rest && tab.qualityHint (2).contains (nothing) == c.rest && quality.getSegmentTooltip (2).contains (nothing) == c.rest;
        ok = ok && ! drive.isFaded() && juce::exactlyEqual (character.getAlpha(), 1.0f) && tab.characterHint (1).startsWith ("Tape: Like pushed tape");
        good += ok ? 1 : 0;
        if (! ok)
            note (fmt ("Drive %.1f, character %d: Harmonics says \"%s\", Mix \"%s\"", (double) c.db, c.character, harmonics.hintText().toRawUTF8(), mix.hintText().toRawUTF8()));
    }
    check (good == (int) std::size (cases), fmt ("%d of %d settings dim what does nothing, and say why", good, (int) std::size (cases)));

    // one gesture and one undo step each, by its name
    const auto stepsNow = [&tab] { return (int) tab.getSteps().size(); };
    {
        GestureWatch w (r.proc.getParam (params::P::driveAmount));
        const int before = stepsNow();
        drive.press (300.0);
        drive.dragTo (300.0 - 57.0, false);   // a third of the 170 px and a little: 12.07 dB
        drive.release();
        check (juce::exactlyEqual (r.plain (params::P::driveAmount), 12.0f) && drive.readout() == "12.0 dB" && w.begins == 1 && w.ends == 1
                   && stepsNow() == before + 1 && r.undoName() == "Drive",
               fmt ("a drag of 57 px: %s, one step \"%s\"", drive.readout().toRawUTF8(), r.undoName().c_str()));
    }
    struct Pick { params::P p; std::function<void()> go; float value; const char* step; };
    const Pick picks[] = { { params::P::driveChar, [&character] { character.choose (1); }, 1.0f, "Drive character: Tape" },
                           { params::P::driveQuality, [&quality] { quality.choose (2); }, 2.0f, "Drive quality: 4x" },
                           { params::P::driveAutoGain, [&autoGain] { autoGain.setToggleState (false, juce::sendNotificationSync); }, 0.0f, "Auto Gain off" },
                           { params::P::driveMix, [&mix] { mix.type ("50"); }, 0.5f, "Drive Mix" },
                           { params::P::driveHarm, [&harmonics] { harmonics.type ("70% odd"); }, 0.7f, "Harmonics" } };
    int right = 0, back = 0;
    for (const auto& pick : picks)
    {
        const float was = r.plain (pick.p);
        GestureWatch w (r.proc.getParam (pick.p));
        const int before = stepsNow();
        pick.go();
        const bool ok = std::abs (r.plain (pick.p) - pick.value) < 1e-6f && w.begins == 1 && w.ends == 1 && stepsNow() == before + 1 && r.undoName() == pick.step;
        right += ok ? 1 : 0;
        if (! ok)
            note (fmt ("%s: %.3f, gestures %d / %d, step \"%s\"", pick.step, (double) r.plain (pick.p), w.begins, w.ends, r.undoName().c_str()));
        r.view().getRoll().undo();
        r.editor->refreshNow();
        back += juce::exactlyEqual (r.plain (pick.p), was) ? 1 : 0;
    }
    check (right == 5 && back == 5 && character.getSelected() == 0 && quality.getSelected() == 1 && autoGain.getToggleState(),
           fmt ("%d of 5 controls change in one gesture and one named step, and Undo takes %d back", right, back));

    // every place a drag can land, read and typed back, is the same value; Harmonics holds on to its middle
    int points = 0, same = 0;
    for (const auto id : { rules::KnobId::drive, rules::KnobId::harmonics, rules::KnobId::driveMix })
    {
        const auto spec = rules::knobSpec (id);
        for (const bool fine : { false, true })
            for (int i = 0; i <= 170; ++i)
            {
                const double v = std::clamp (rules::knobQuant (spec, rules::fromNorm (spec.range, i / 170.0), fine), spec.range.min, spec.range.max);
                const auto typed = rules::knobParse (spec, rules::knobText (spec, v));
                ++points;
                same += typed.has_value() && std::abs (rules::typedValue (spec, *typed) - v) <= (fine && id != rules::KnobId::drive ? 0.0051 : 1e-9) ? 1 : 0;
            }
    }
    const auto spec = rules::knobSpec (rules::KnobId::harmonics);
    const auto lands = [&spec] (double v) { return rules::knobQuant (spec, v, false); };
    check (points == 3 * 2 * 171 && same == points && std::abs (lands (0.515) - 0.5) < 1e-12 && std::abs (lands (0.485) - 0.5) < 1e-12
               && std::abs (lands (0.53) - 0.53) < 1e-12,
           fmt ("%d of %d places a drag lands on read and type back as themselves; Harmonics sticks to the middle within 2%%", same, points));
}

//==================================================================================================
// Pictures for review: the Filter group as a new instance shows it (dim), in use, with its reason in the hint line, and in the
// smallest window.

namespace
{
    juce::Image shapeShot (ui::ThemeId theme, int width, int height, bool used, bool hint = false, int scale = 100)
    {
        ShapeRig r (theme, width, height, scale);
        r.proc.editClip ("Start", clipWithTone (used ? 0.55 : 1.0));
        r.editor->refreshNow();
        if (used)
        {
            // not typed: a text box may take the keyboard only on a real screen (JUCE asserts it)
            params::setPlainValue (r.proc.getParam (params::P::toneRes), params::index (params::P::toneRes), 0.35f);
            r.tab().getFilterStack().getChoice().getBox().setSelectedItemIndex (1, juce::sendNotificationSync);
        }
        r.editor->refreshNow();
        if (hint)
            r.tab().onHint (r.tab().getResonance().hintText());
        return r.picture();
    }
}

SL_SNAPSHOT (m86_shape_s1_default_light)       { return shapeShot (ui::ThemeId::light, 1100, 680, false); }
SL_SNAPSHOT (m86_shape_s1_used_dark)           { return shapeShot (ui::ThemeId::dark, 1100, 680, true); }
SL_SNAPSHOT (m86_shape_s1_used_light)          { return shapeShot (ui::ThemeId::light, 1100, 680, true); }
SL_SNAPSHOT (m86_shape_s1_hint_dark)           { return shapeShot (ui::ThemeId::dark, 1100, 680, false, true); }
SL_SNAPSHOT (m86_shape_s1_narrow_dark)         { return shapeShot (ui::ThemeId::dark, 900, 560, true); }
SL_SNAPSHOT (m86_shape_s1_narrow_light)        { return shapeShot (ui::ThemeId::light, 900, 560, false); }

// Part S2: the Envelope group in use: a long envelope (a slow attack, a fall to half, a 1.2 s tail) and a short, plucked one.
namespace
{
    juce::Image envelopeShot (ui::ThemeId theme, int width, int height, const std::array<float, 4>& adsr, bool hint = false, int scale = 100)
    {
        ShapeRig r (theme, width, height, scale);
        const params::P ids[] = { params::P::ampAttack, params::P::ampDecay, params::P::ampSustain, params::P::ampRelease };
        for (std::size_t i = 0; i < adsr.size(); ++i)
            params::setPlainValue (r.proc.getParam (ids[i]), params::index (ids[i]), adsr[i]);
        r.proc.editClip ("Start", clipWithTone (0.55));
        r.editor->refreshNow();
        if (hint)
            r.tab().onHint (r.tab().getAttack().hintText());
        return r.picture();
    }

    constexpr std::array<float, 4> kLongAdsr { 120.0f, 450.0f, 0.5f, 1200.0f }, kShortAdsr { 0.5f, 90.0f, 0.0f, 30.0f }, kLongest { 10000.0f, 10000.0f, 0.2f, 20000.0f };
}

// Part S3: the Drive group, dim as a new instance has it and in use with Harmonic, with all three groups in every size asked for.
namespace
{
    juce::Image driveShot (ui::ThemeId theme, int width, int height, bool used, int hint = 0, int scale = 100)
    {
        ShapeRig r (theme, width, height, scale);
        if (used)
        {
            const std::pair<params::P, float> values[] = { { params::P::driveAmount, 14.0f }, { params::P::driveChar, 2.0f }, { params::P::driveHarm, 0.7f },
                                                           { params::P::driveMix, 0.8f }, { params::P::ampSustain, 0.6f }, { params::P::toneRes, 0.35f } };
            for (const auto& [p, v] : values)
                params::setPlainValue (r.proc.getParam (p), params::index (p), v);
        }
        r.proc.editClip ("Start", clipWithTone (used ? 0.55 : 1.0));
        r.editor->refreshNow();
        if (hint == 1)
            r.tab().onHint (r.tab().getHarmonics().hintText());
        if (hint == 2)
            r.tab().onHint (r.tab().characterHint (2));
        return r.picture();
    }
}

SL_SNAPSHOT (m86_drive_default_dark)           { return driveShot (ui::ThemeId::dark, 1100, 680, false, 1); }
SL_SNAPSHOT (m86_drive_default_light)          { return driveShot (ui::ThemeId::light, 1100, 680, false); }
SL_SNAPSHOT (m86_drive_used_dark)              { return driveShot (ui::ThemeId::dark, 1100, 680, true, 2); }
SL_SNAPSHOT (m86_drive_used_light)             { return driveShot (ui::ThemeId::light, 1100, 680, true); }
SL_SNAPSHOT (m86_drive_used_dark_200)          { return driveShot (ui::ThemeId::dark, 1100, 680, true, 0, 200); }
SL_SNAPSHOT (m86_drive_narrow_dark)            { return driveShot (ui::ThemeId::dark, 900, 560, true); }
SL_SNAPSHOT (m86_drive_narrow_light)           { return driveShot (ui::ThemeId::light, 900, 560, true); }

// the smallest window with the tab scrolled down: its second row, Filter Type and Resonance
SL_SNAPSHOT (m86_shape_scrolled_narrow_dark)
{
    ShapeRig r (ui::ThemeId::dark, 900, 560);
    params::setPlainValue (r.proc.getParam (params::P::toneType), params::index (params::P::toneType), 1.0f);
    params::setPlainValue (r.proc.getParam (params::P::toneRes), params::index (params::P::toneRes), 0.35f);
    r.proc.editClip ("Start", clipWithTone (0.55));
    r.editor->refreshNow();
    r.view().getPaneViewport().setViewPosition (0, 10000);
    r.editor->refreshNow();
    return r.picture();
}

SL_SNAPSHOT (m86_envelope_long_dark)           { return envelopeShot (ui::ThemeId::dark, 1100, 680, kLongAdsr); }
SL_SNAPSHOT (m86_envelope_long_light)          { return envelopeShot (ui::ThemeId::light, 1100, 680, kLongAdsr); }
SL_SNAPSHOT (m86_envelope_long_dark_200)       { return envelopeShot (ui::ThemeId::dark, 1100, 680, kLongAdsr, false, 200); }
SL_SNAPSHOT (m86_envelope_short_dark)          { return envelopeShot (ui::ThemeId::dark, 1100, 680, kShortAdsr, true); }
SL_SNAPSHOT (m86_envelope_short_light)         { return envelopeShot (ui::ThemeId::light, 1100, 680, kShortAdsr); }
SL_SNAPSHOT (m86_envelope_longest_narrow_light) { return envelopeShot (ui::ThemeId::light, 900, 560, kLongest); }
