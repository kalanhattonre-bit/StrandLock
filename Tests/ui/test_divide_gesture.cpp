// Divide on the roll (PLUGIN-PLAN 4 M8.5 "divide (gesture)", 7.11 decision 2): the wheel's preview, its badge, the keys,
// the number box and the selection bar's Divide tool.
//
// - divideWheelCounts: DivideGesture alone (no window): each notch of the wheel is one piece more or fewer, Shift steps the
//   ladder 1, 2, 3, 4, 6, 8, 12 ... 128, smooth scrolling adds up to whole steps; the wheel anywhere else is not taken; a
//   preview is no undo step and no new clip version (what the engine would get).
// - divideCommitAndCancel: a click divides (one step "Divide (N)", the model's own result, the pieces selected); Esc, the
//   pointer off the notes and a count of 1 change nothing; both caps refuse with a toast that names them.
// - divideKeysInTheEditor: a real editor: with Keys on the digits, Backspace, Enter and Escape are the badge's while it
//   shows (and the modes' again after it); with Keys off every key goes to Cubase, and the number box types instead.
// - divideNeverInLaneModes: 500 seeded wheel and key events in each lane mode: no note divided.
// - divideBadgeAndBar: the badge by the pointer, its Slice / Repeat switch (kept for the person), the cut lines, the wheel
//   elsewhere scrolling and zooming as before, and the bar's Divide panel.
// Pictures: m85_divide_* and m85_bar_divide_*.

#include <juce_audio_processors/juce_audio_processors.h>

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "ToolRig.h"

#include "core/Lanes.h"
#include "core/Seeds.h"
#include "model/Clip.h"
#include "model/ClipCodec.h"
#include "model/Tools.h"
#include "support/Check.h"
#include "support/TestRegistry.h"
#include "ui/MainView.h"
#include "ui/roll/DivideGesture.h"
#include "ui/roll/Drawers.h"
#include "ui/roll/Inspector.h"
#include "ui/roll/RollPainter.h"
#include "ui/roll/RollView.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using ui::ThemeId;
    using ui::roll::DivideGesture;
    using ui::roll::ToolSettings;

    constexpr double kNotch = DivideGesture::notch;
    const std::string kDivideSign = "\xc3\xb7";

    model::NotePtr noteOf (double p, double s, double l, const char* id)
    {
        return std::make_shared<const model::Note> (model::mkNote (p, s, l, id));
    }

    model::NotePtr noteIn (const model::Clip& c, const std::string& id)
    {
        for (const auto& n : c.notes)
            if (n->id == id)
                return n;
        return nullptr;
    }

    /** a and b selected in the tests, c not; apart in pitch and time, so a point on one hits nothing else. */
    model::Clip threeNotes()
    {
        model::Clip c = model::newClip (4.0);
        c.notes = { noteOf (60, 0, 2, "a"), noteOf (67, 4, 3, "b"), noteOf (72, 9, 2, "c") };
        return c;
    }

    /** The gesture on a ToolRig: a document, an undo history and the bar's tools, with no window. */
    struct GestureRig
    {
        ToolRig rig;
        DivideGesture divide;

        explicit GestureRig (const model::Clip& clip) : rig (clip), divide (rig.rig.gestures(), *rig.tools)
        {
            rig.select ({ "a", "b" }, "a");
            rig.versions = 0;
        }

        /** A point on a note's line. */
        ui::roll::Point on (const std::string& id)
        {
            auto& g = rig.rig.gestures();
            g.sync();
            const auto n = noteIn (*rig.rig.doc.current(), id);
            return { (n->s + 0.4 * n->l) * g.geometry().beatWidth(), g.geometry().baseYAt (*n, 0.4) };
        }

        bool wheel (const std::string& id, double notches, bool shift = false)
        {
            const auto p = on (id);
            return divide.wheel (p.x, p.y, notches * kNotch, shift);
        }
    };
}

SL_TEST ("ui", divideWheelCounts)
{
    section ("Divide's wheel: the count per notch, Shift's ladder, smooth scrolling, and where the wheel is not taken");

    GestureRig r (threeNotes());
    const auto clip0 = r.rig.rig.doc.current();

    // one notch each: 2, 3 ... 128, then no further; and down again to 1
    int right = 0;
    for (int want = 2; want <= 131; ++want)
        right += r.wheel ("a", 1.0) && r.divide.isOpen() && r.divide.count() == std::min (want, 128) ? 1 : 0;
    for (int want = 127; want >= -2; --want)
        right += r.wheel ("b", -1.0) && r.divide.count() == std::max (want, 1) ? 1 : 0;
    check (right == 260, fmt ("wheel up adds one piece a notch, down takes one away, held to 1 .. 128 (%d of 260)", right));

    // Shift: every count of the ladder up and down, and from counts between them
    const std::vector<int> ladder { 1, 2, 3, 4, 6, 8, 12, 16, 24, 32, 48, 64, 96, 128 };
    std::vector<int> up { r.divide.count() }, down;
    for (int i = 0; i < 13; ++i)
    {
        r.wheel ("a", 1.0, true);
        up.push_back (r.divide.count());
    }
    r.wheel ("a", 1.0, true);
    const bool top = r.divide.count() == 128;
    down.push_back (128);
    for (int i = 0; i < 13; ++i)
    {
        r.wheel ("a", -1.0, true);
        down.push_back (r.divide.count());
    }
    std::reverse (down.begin(), down.end());
    check (up == ladder && down == ladder && top, "Shift + wheel steps through 1, 2, 3, 4, 6, 8, 12, 16, 24, 32, 48, 64, 96, 128, up and down");
    struct Between
    {
        int from, up, down;
    };
    int between = 0;
    const Between rows[] = { { 5, 6, 4 }, { 7, 8, 6 }, { 13, 16, 12 }, { 100, 128, 96 }, { 127, 128, 96 } };
    for (const auto& b : rows)
    {
        r.divide.setCount (b.from);
        r.wheel ("a", 1.0, true);
        const int a = r.divide.count();
        r.divide.setCount (b.from);
        r.wheel ("a", -1.0, true);
        between += a == b.up && r.divide.count() == b.down ? 1 : 0;
    }
    check (between == 5, fmt ("from a count between two of them Shift goes to the next one on its side (%d of 5)", between));

    // smooth scrolling: sixteenths of a notch add up; a step comes with the 16th, not before; turning round starts afresh
    r.divide.cancel();
    int early = 0, whole = 0;
    for (int step = 1; step <= 20; ++step)
    {
        for (int i = 0; i < 15; ++i)
            r.wheel ("a", 1.0 / 16.0);
        early += r.divide.count() != step ? 1 : 0;
        r.wheel ("a", 1.0 / 16.0);
        whole += r.divide.count() == step + 1 ? 1 : 0;
    }
    r.wheel ("a", 0.9);
    r.wheel ("a", -0.9);
    const bool turned = r.divide.count() == 21;
    r.wheel ("a", 3.0);
    check (early == 0 && whole == 20 && turned && r.divide.count() == 24,
           fmt ("a smooth wheel's parts add up to one step a notch (%d of 20 steps, %d early); three notches in one event are three steps", whole, early));

    // elsewhere: on a note that is not selected, on empty space, and below everything
    r.divide.cancel();
    const auto c = r.on ("c"), a = r.on ("a");
    const bool other = r.divide.wheel (c.x, c.y, kNotch, false) || r.divide.isOpen();
    const bool empty = r.divide.wheel (a.x, a.y + 90.0, kNotch, false) || r.divide.isOpen();
    r.wheel ("a", 4.0);
    const bool opened = r.divide.isOpen() && r.divide.count() == 5;
    const bool leaves = ! r.divide.wheel (c.x, c.y, kNotch, false) && ! r.divide.isOpen();
    check (! other && ! empty && opened && leaves, "the wheel over a note that is not selected, or over empty space, is not Divide's (and closes an open preview)");

    check (r.rig.rig.steps == 0 && r.rig.versions == 0 && r.rig.rig.doc.current() == clip0 && r.rig.drawn == 0,
           fmt ("all of that was preview: %d undo steps, %d clip versions for the engine (0 and 0), the clip the same object", r.rig.rig.steps, r.rig.versions));
}

SL_TEST ("ui", divideCommitAndCancel)
{
    section ("Divide's click, Esc and the pointer leaving; one undo step; the caps");

    for (const auto curves : { model::DivideCurves::slice, model::DivideCurves::repeat })
    {
        GestureRig r (threeNotes());
        auto& rig = r.rig.rig;
        r.rig.tools->setDivideCurves (curves);
        const auto clip0 = rig.doc.current();
        const auto before = r.rig.bytes();
        r.wheel ("a", 6.0);
        const auto p = r.on ("b");
        const bool taken = r.divide.press (p.x, p.y);
        const auto want = model::divide (*clip0, { std::string ("a"), std::string ("b") }, 7, curves);
        const auto sel = rig.doc.rollState();
        const bool one = rig.steps == 1 && r.rig.versions == 1 && r.rig.lastLabel() == "Divide (" + kDivideSign + "7)";
        const bool same = r.rig.bytes() == model::encodeClip (want.clip);
        check (taken && one && same && ! r.divide.isOpen() && sel.selected.size() == 14 && sel.primary == "a" && r.rig.lastToast() == "Divided into 14 pieces",
               fmt ("%s: 6 notches and a click divide both selected notes by 7: 1 undo step \"%s\", the model's own result, 14 pieces selected, \"%s\"",
                    curves == model::DivideCurves::slice ? "Slice" : "Repeat", r.rig.lastLabel().c_str(), r.rig.lastToast().c_str()));
        rig.undo();
        check (r.rig.bytes() == before, "one Undo brings the notes back");
    }

    GestureRig r (threeNotes());
    auto& rig = r.rig.rig;
    const auto clip0 = rig.doc.current();
    const auto a = r.on ("a"), b = r.on ("b"), c = r.on ("c");
    r.wheel ("a", 5.0);
    r.divide.cancel();   // Esc
    const bool esc = ! r.divide.isOpen() && ! r.divide.press (a.x, a.y);
    r.wheel ("a", 5.0);
    const bool toOther = r.divide.move (b.x, b.y);           // from one selected note to the other: it stays
    const bool off = ! r.divide.move (b.x, b.y + 60.0);      // and off them it goes
    r.wheel ("a", 5.0);
    const bool onUnselected = ! r.divide.press (c.x, c.y) && ! r.divide.isOpen();
    r.wheel ("a", 5.0);
    const bool onBadge = r.divide.move (b.x, b.y + 60.0, true) && r.divide.count() == 6;   // the view says: on the badge
    // a click there, beside the badge and on no selected note: the preview goes, the click is used up, nothing is divided
    const bool beside = r.divide.press (b.x, b.y + 60.0, true) && ! r.divide.isOpen() && rig.steps == 0 && rig.doc.current() == clip0;
    r.wheel ("a", 5.0);
    const bool besideOther = r.divide.press (c.x, c.y, true) && ! r.divide.isOpen() && rig.steps == 0;
    check (beside && besideOther, "a click beside the badge, on empty roll or on an unselected note, divides nothing");
    r.wheel ("a", 1.0);
    r.wheel ("a", -1.0);
    const bool oneOpen = r.divide.isOpen() && r.divide.count() == 1;
    const bool oneTaken = r.divide.press (a.x, a.y) && ! r.divide.isOpen();
    check (esc && toOther && off && onUnselected && onBadge && oneOpen && oneTaken && rig.steps == 0 && r.rig.versions == 0 && rig.doc.current() == clip0,
           fmt ("Esc, the pointer off the selected notes, a press on another note and a click at 1 change nothing (%d steps, %d versions)", rig.steps,
                r.rig.versions));

    // what the preview was opened on changed under it: a click there is an ordinary click
    r.wheel ("a", 5.0);
    r.rig.select ({ "a" }, "a");
    const bool sel = r.divide.isStale() && ! r.divide.press (a.x, a.y);
    r.wheel ("a", 5.0);
    rig.gestures().setMode (3);
    const bool mode = r.divide.isStale() && ! r.divide.press (a.x, a.y) && ! r.wheel ("a", 1.0);
    rig.gestures().setMode (1);
    check (sel && mode && rig.steps == 0 && r.rig.versions == 0, "another selection or mode ends the preview; a click then divides nothing");
    const bool locked = [&]
    {
        rig.gestures().setMode (5);
        const bool did = r.rig.tools->divide (4);
        rig.gestures().setMode (1);
        return ! did && r.rig.lastToast().find ("Notes stay put") != std::string::npos && rig.doc.current() == clip0;
    }();
    check (locked, "the tool itself refuses in a lane mode, and says that notes stay put there");

    // digits at the state machine: 1 then 2 is 12; Backspace; a new number after the wheel; 0 never starts one; the top is 128
    r.rig.select ({ "a", "b" }, "a");
    std::vector<int> seen;
    r.wheel ("a", 5.0);
    for (const int d : { 0, 1, 2 })
    {
        r.divide.typeDigit (d);
        seen.push_back (r.divide.count());
    }
    r.divide.backspace();
    seen.push_back (r.divide.count());
    r.divide.typeDigit (6);
    seen.push_back (r.divide.count());
    r.wheel ("a", 1.0);
    seen.push_back (r.divide.count());
    for (const int d : { 9, 9, 9 })
        r.divide.typeDigit (d);
    seen.push_back (r.divide.count());
    r.divide.backspace();
    r.divide.backspace();
    r.divide.backspace();
    r.divide.typeDigit (3);
    seen.push_back (r.divide.count());
    r.divide.cancel();
    check (seen == std::vector<int> { 6, 1, 12, 1, 16, 17, 128, 3 }, "digits type the count, Backspace takes the last away, the wheel goes on from it, and 128 is the most");

    // the caps: the notes, and the size of the clip
    {
        model::Clip many = threeNotes();
        for (int i = 0; i < 3900; ++i)
            many.notes.push_back (noteOf (30, 0.004 * i, 0.5, ("m" + std::to_string (i)).c_str()));
        GestureRig m (many);
        const auto before = m.rig.rig.doc.current();
        m.wheel ("a", 127.0);
        const auto at = m.on ("a");
        m.divide.press (at.x, at.y);
        check (m.rig.rig.doc.current() == before && m.rig.rig.steps == 0 && m.rig.versions == 0 && ! m.divide.isOpen()
                   && m.rig.lastToast() == "That would make 4157 notes; the limit is 4096.",
               "past 4096 notes: refused, the clip and the history as they were, \"" + m.rig.lastToast() + "\"");
    }
    {
        // ten full lanes a note, repeated 128 times on 9 notes: 1152 notes, but over 32 MB
        model::Clip heavy = model::newClip (4.0);
        std::vector<std::string> ids;
        for (int i = 0; i < 9; ++i)
        {
            model::Note n = model::mkNote (50.0 + i, i, 1.0, "h" + std::to_string (i));
            for (int li = 0; li < core::kNumLanes; ++li)
            {
                model::NodeList nodes;
                for (int k = 0; k < 128; ++k)
                    nodes.push_back (model::mkNode (k / 127.0, 0.5 + 0.3 * std::sin (k * 0.7 + li + i), model::NodeShape::linear));
                n.lane (static_cast<core::LaneId> (li)) = std::move (nodes);
            }
            ids.push_back (n.id);
            heavy.notes.push_back (std::make_shared<const model::Note> (std::move (n)));
        }
        ToolRig h (heavy);
        h.select (ids, ids.front());
        h.versions = 0;
        h.tools->setDivideCurves (model::DivideCurves::repeat);
        const auto before = h.rig.doc.current();
        const bool did = h.tools->divide (128);
        check (! did && h.rig.doc.current() == before && h.rig.steps == 0 && h.versions == 0 && h.lastToast().find ("the limit is 32 MB") != std::string::npos,
               "past the clip's size: refused with nothing changed, \"" + h.lastToast() + "\"");
    }
}

//==================================================================================================
// In the editor.

namespace
{
    void resetUserSettings (StrandLockProcessor& p)
    {
        auto& s = p.getUserSettings();
        s.setTheme (state::Theme::dark);
        s.setUiScalePercent (100);
        s.setKeysDefault (false);
        s.setDivideRepeats (false);
    }

    /** An editor at 1100 x 680 on a clip, with a and b selected and in view, and the mouse on the roll's canvas. */
    struct EditorRig
    {
        StrandLockProcessor proc;
        std::unique_ptr<StrandLockEditor> editor;

        explicit EditorRig (const model::Clip& clip, ThemeId theme = ThemeId::dark, bool wait = false)
        {
            if (wait)
                proc.waitForSounds();
            resetUserSettings (proc);
            proc.getUserSettings().setTheme (theme);
            editor = std::make_unique<StrandLockEditor> (proc);
            view().setFolded (true);
            proc.editClip ("Start", clip);
            roll().setMenusShown (false);
            doc().setSelection ({ "a", "b" }, std::string ("a"));
            settle();
        }

        ~EditorRig()
        {
            editor.reset();
            resetUserSettings (proc);
        }

        void settle()
        {
            editor->refreshNow();
            roll().setScroll (0.0, geo().cy (64.0) - geo().viewHeight() / 2.0);
            editor->refreshNow();
        }

        ui::MainView& view() { return editor->getView(); }
        ui::roll::RollView& roll() { return editor->getView().getRoll(); }
        const ui::roll::RollGeometry& geo() { return roll().getGeometry(); }
        doc::ClipDocument& doc() { return proc.getDocument(); }

        /** A point on a note's line, in the canvas's pixels. */
        juce::Point<float> on (const std::string& id, double t = 0.4)
        {
            const auto n = noteIn (*doc().current(), id);
            const auto v = geo().toView ((n->s + t * n->l) * geo().beatWidth(), geo().baseYAt (*n, t));
            return { (float) v.x, (float) v.y };
        }

        juce::MouseEvent event (juce::Component& c, juce::Point<float> p, int mods = 0, double timeMs = 5000.0)
        {
            const auto time = juce::Time ((juce::int64) timeMs);
            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), p, juce::ModifierKeys (mods),
                                     juce::MouseInputSource::defaultPressure, juce::MouseInputSource::defaultOrientation,
                                     juce::MouseInputSource::defaultRotation, juce::MouseInputSource::defaultTiltX,
                                     juce::MouseInputSource::defaultTiltY, &c, &c, time, p, time, 1, false);
        }

        /** The wheel over the canvas, as Windows gives it: notches of 120, with Shift or Ctrl. */
        void wheel (juce::Point<float> p, double notches, int mods = 0)
        {
            juce::MouseWheelDetails w;
            w.deltaX = 0.0f;
            w.deltaY = (float) (notches * kNotch);
            w.isReversed = w.isSmooth = w.isInertial = false;
            roll().getCanvas().mouseWheelMove (event (roll().getCanvas(), p, mods), w);
        }

        void hover (juce::Point<float> p) { roll().getCanvas().mouseMove (event (roll().getCanvas(), p)); }

        void click (juce::Point<float> p, double timeMs = 9000.0)
        {
            roll().getCanvas().mouseDown (event (roll().getCanvas(), p, juce::ModifierKeys::leftButtonModifier, timeMs));
            roll().getCanvas().mouseUp (event (roll().getCanvas(), p, 0, timeMs + 40.0));
        }

        bool key (int code, int mods = 0) { return editor->keyPressed (juce::KeyPress (code, juce::ModifierKeys (mods), 0)); }
        std::string label() const { return proc.undoLabel().value_or ("(none)"); }
        bool open() { return roll().getDivide().isOpen() && roll().getDivideBadge().isVisible(); }
        int count() { return roll().getDivide().count(); }
    };
}

SL_TEST ("ui", divideKeysInTheEditor)
{
    section ("Divide's keys in the editor: the badge's with Keys on, all but Backspace Cubase's with Keys off; the number box");

    EditorRig r (threeNotes());
    const auto clip0 = r.doc().current();
    const auto at = r.on ("a");

    // Keys off: nothing is typed, nothing is kept
    r.wheel (at, 4.0);
    const bool shown = r.open() && r.count() == 5;
    int kept = 0, events = 0;
    for (int code = 32; code < 127; ++code)
        for (const int mods : { 0, (int) juce::ModifierKeys::shiftModifier, (int) juce::ModifierKeys::commandModifier })
        {
            kept += r.key (code, mods) ? 1 : 0;
            ++events;
        }
    for (const int code : { juce::KeyPress::returnKey, juce::KeyPress::escapeKey, juce::KeyPress::numberPad7, juce::KeyPress::numberPad0 })
    {
        kept += r.key (code) ? 1 : 0;
        ++events;
    }
    check (shown && kept == 0 && r.open() && r.count() == 5 && r.doc().current() == clip0 && r.view().getMode() == 1,
           fmt ("Keys off: %d of %d key presses kept (0) while the badge shows; the count stays 5, the mode Build", kept, events));
    // T1 (7.14 decision 21): but Backspace, which is the badge's while it shows, and deletes nothing
    const bool backKept = r.key (juce::KeyPress::backspaceKey);
    check (backKept && r.open() && r.count() == 1 && r.doc().current() == clip0, fmt ("Keys off: Backspace takes the badge's digit away (count %d) and no note", r.count()));

    // the number box, which needs no Keys: Enter divides
    r.roll().getDivideBadge().type ("24");
    check (r.label() == "Divide (" + kDivideSign + "24)" && r.doc().current()->notes.size() == 49 && ! r.open(),
           fmt ("Keys off: 24 typed in the badge's box and Enter divide by 24 (\"%s\", %zu notes)", r.label().c_str(), r.doc().current()->notes.size()));
    r.proc.undo();
    r.settle();
    r.doc().setSelection ({ "a", "b" }, std::string ("a"));
    r.wheel (at, 4.0);
    r.roll().getDivideBadge().beginTyping();
    const bool typing = r.view().isTyping() && r.roll().getDivideBadge().getTextEditor() != nullptr;
    r.hover (at + juce::Point<float> (0.0f, 150.0f));   // the mouse may wander while the number is typed
    const bool stays = r.open();
    r.roll().getDivideBadge().type ("");
    check (typing && stays && ! r.open() && r.doc().current()->notes.size() == 3, "while the box is open the pointer may leave; nothing typed divides nothing");

    // Keys on: the digits are the badge's while it shows
    r.editor->setKeysOn (true);
    r.wheel (at, 1.0);
    std::vector<int> seen;
    bool all = true;
    const auto press = [&] (int code) { all = r.key (code) && all; seen.push_back (r.count()); };
    press ('1');
    press ('2');
    press (juce::KeyPress::backspaceKey);
    press ('6');
    press (juce::KeyPress::backspaceKey);
    press (juce::KeyPress::backspaceKey);
    press (juce::KeyPress::numberPad7);
    const bool typed = seen == std::vector<int> { 1, 12, 1, 16, 1, 1, 7 } && all;
    const bool preview = r.doc().current()->notes.size() == 3 && r.view().getMode() == 1 && r.open();
    const auto versionBefore = r.doc().version();
    const bool enter = r.key (juce::KeyPress::returnKey);
    check (typed && preview && enter && r.label() == "Divide (" + kDivideSign + "7)" && r.doc().version() == versionBefore + 1
               && r.doc().current()->notes.size() == 15 && ! r.open(),
           fmt ("Keys on: 1, 2, Backspace, 6, Backspace twice and 7 type the count (the mode stays Build); Enter divides, one step \"%s\", one clip version",
                r.label().c_str()));
    r.key ('3');
    const bool modeKey = r.view().getMode() == 3;
    r.key ('1');
    r.key ('Z', juce::ModifierKeys::commandModifier);
    check (modeKey && r.doc().current()->notes.size() == 3 && r.proc.redoLabel().value_or ("") == "Divide (" + kDivideSign + "7)",
           "with the badge gone 3 picks its mode again, and one Ctrl+Z takes the whole divide back");

    // 9 and 0 are digits of the badge too (M8.6: they pick Drive and Pan when it is gone)
    r.settle();
    r.doc().setSelection ({ "a", "b" }, std::string ("a"));
    r.wheel (at, 1.0);
    r.key ('9');
    const int nine = r.count();
    r.key ('0');
    const int ninety = r.count();
    const bool stillBuild = r.open() && r.view().getMode() == 1;
    r.key (juce::KeyPress::escapeKey);
    const bool stopsCubase = ! r.key (juce::KeyPress::numberPad0);
    r.wheel (at, 1.0);
    r.key ('4');
    const bool padKept = r.key (juce::KeyPress::numberPad0);
    const int forty = r.count();
    r.key (juce::KeyPress::escapeKey);
    check (stopsCubase && padKept && forty == 40, fmt ("the number pad's 0 is a digit of the open badge (4 and 0 are %d), and goes on to Cubase when it is gone", forty));
    r.key ('9');
    const int driveMode = r.view().getMode();
    r.key ('0');
    const int panMode = r.view().getMode();
    r.key ('1');
    check (nine == 9 && ninety == 90 && stillBuild && driveMode == 9 && panMode == 10 && r.view().getMode() == 1,
           fmt ("9 and 0 type %d and %d into the badge; with it gone they pick modes %d and %d", nine, ninety, driveMode, panMode));

    r.settle();
    r.doc().setSelection ({ "a", "b" }, std::string ("a"));
    r.wheel (at, 6.0);
    const bool up = r.open();
    const bool esc = r.key (juce::KeyPress::escapeKey);
    const bool keeps = r.doc().rollState().selected.size() == 2;
    r.key (juce::KeyPress::escapeKey);
    check (up && esc && ! r.open() && keeps && r.doc().rollState().selected.empty() && r.doc().current()->notes.size() == 3,
           "Escape closes the badge and keeps the selection; the next Escape clears the selection, as always");
    r.editor->setKeysOn (false);
}

SL_TEST ("ui", divideNeverInLaneModes)
{
    section ("Divide in the lane modes: 500 seeded wheel and key events in each of them, with Keys on: no note divided");

    EditorRig r (threeNotes());
    r.editor->setKeysOn (true);
    std::int32_t draw = 0;
    const auto rnd = [&draw] { return core::rand01 (core::hash32 (8501, draw++)); };
    // (Backspace and Delete delete the selected notes here, as M4 has it, so they are not among the keys)
    const int keys[] = { '0', '1', '2', '3', '5', '7', '8', '9', juce::KeyPress::returnKey, juce::KeyPress::escapeKey, juce::KeyPress::numberPad4 };
    int modes = 0, events = 0, opened = 0, changed = 0, overNote = 0;
    for (int m = 2; m <= core::kNumModes; ++m)
        for (int sub = 0; sub < (m == 8 ? 4 : 1); ++sub)
        {
            ++modes;
            for (int i = 0; i < 500; ++i)
            {
                // a digit may have changed the mode, Escape the selection: every event starts in the lane mode, both selected
                r.view().setMode (m, sub);
                r.doc().setSelection ({ "a", "b" }, std::string ("a"));
                const auto clip0 = r.doc().current();
                if (rnd() < 0.6)
                {
                    juce::Point<float> p;
                    if (rnd() < 0.5)
                    {
                        r.roll().setScroll (0.0, r.geo().cy (64.0) - r.geo().viewHeight() / 2.0);
                        p = r.on (rnd() < 0.5 ? "a" : "b", 0.2 + 0.6 * rnd());
                        ++overNote;
                    }
                    else
                    {
                        p = { (float) (rnd() * r.geo().viewWidth()), (float) (rnd() * r.geo().viewHeight()) };
                    }
                    r.wheel (p, rnd() * 6.0 - 3.0, rnd() < 0.3 ? (int) juce::ModifierKeys::shiftModifier : 0);
                    opened += r.roll().getDivide().isOpen() || r.roll().getDivideBadge().isVisible() ? 1 : 0;
                    if (rnd() < 0.3)
                        r.click (p, 10000.0 + 1000.0 * events);
                }
                else
                {
                    r.key (keys[(std::size_t) (rnd() * (double) std::size (keys))]);
                }
                ++events;
                changed += r.doc().current() != clip0 ? 1 : 0;
            }
        }
    r.editor->setKeysOn (false);
    note (fmt ("%d lane modes, %d events, %d wheels over a selected note", modes, events, overNote));
    check (modes == 12 && events == 6000 && overNote > 1000 && opened == 0 && changed == 0 && r.doc().current()->notes.size() == 3,
           fmt ("%d previews opened and %d events changed the clip (0 and 0)", opened, changed));

    // the control: the same wheel in Build opens it
    r.view().setMode (1);
    r.settle();
    r.wheel (r.on ("a"), 1.0);
    check (r.open(), "the control: in Build the same wheel over the same note opens the preview");
}

SL_TEST ("ui", divideBadgeAndBar)
{
    section ("Divide in the editor: the badge, its Slice and Repeat switch, the cut lines, the wheel elsewhere, and the bar's panel");

    EditorRig r (threeNotes());
    auto& badge = r.roll().getDivideBadge();
    const auto clip0 = r.doc().current();
    const auto version0 = r.doc().version();
    const auto at = r.on ("b");
    const double x0 = r.geo().scrollX(), y0 = r.geo().scrollY(), bw0 = r.geo().beatWidth();

    r.wheel (at, 6.0);
    const auto canvas = r.roll().getCanvasArea();
    const auto box = badge.getBounds();
    const auto pointer = (at + canvas.getPosition().toFloat()).roundToInt();
    const bool beside = r.open() && r.count() == 7 && canvas.contains (box) && ! box.contains (pointer) && box.expanded (ui::roll::DivideBadge::reach).contains (pointer);
    const bool still = juce::exactlyEqual (r.geo().scrollX(), x0) && juce::exactlyEqual (r.geo().scrollY(), y0);
    check (beside && still && badge.getCount() == 7, "6 notches over a selected note: a badge with 7 beside the pointer, inside the roll, and the roll does not scroll");

    // the cut lines: on both selected notes, where the pieces will start
    const ui::roll::RollPainter painter (r.roll().getPaintState());
    int cuts = 0, right = 0;
    const auto want = model::divide (*clip0, { std::string ("a"), std::string ("b") }, 7).clip;
    for (const char* id : { "a", "b" })
    {
        const auto n = noteIn (*clip0, id);
        const auto xs = painter.divideCuts (*n);
        cuts += (int) xs.size();
        for (const double x : xs)
            for (const auto& q : want.notes)
                right += q->p > n->p - 0.5 && q->p < n->p + 0.5 && q->s > n->s && std::abs (q->s * bw0 - x) < 1e-6 ? 1 : 0;
    }
    check (cuts == 12 && right == 12, fmt ("6 cut lines on each selected note, where the pieces start (%d lines, %d in place)", cuts, right));

    // onto the badge and off everything
    const auto onBadge = badge.getBounds().getCentre().toFloat() - canvas.getPosition().toFloat();
    r.hover (onBadge);
    const bool stays = r.open();
    r.wheel (onBadge, 1.0);
    const bool counts = r.count() == 8 && badge.getBounds() == box;
    badge.getCurves().getButton (1).onClick();
    const bool kept = r.proc.getUserSettings().divideRepeats() && badge.getCurves().getSelected() == 1 && r.open();
    r.hover (at + juce::Point<float> (0.0f, 120.0f));
    check (stays && counts && kept && ! r.open() && ! badge.isVisible() && r.doc().current() == clip0 && r.doc().version() == version0,
           "the badge takes the wheel too, and its Repeat is remembered for the person; off the notes and the badge it goes, and nothing has changed");
    {
        // another window of another project starts with Repeat
        StrandLockProcessor other;
        StrandLockEditor second (other);
        check (second.getView().getRoll().getTools().divideCurves() == model::DivideCurves::repeat, "Repeat holds in another window of StrandLock too");
    }
    r.proc.getUserSettings().setDivideRepeats (false);

    // the wheel elsewhere, and Ctrl + the wheel anywhere
    r.wheel (at + juce::Point<float> (0.0f, 120.0f), -1.0);
    const bool scrolled = ! juce::exactlyEqual (r.geo().scrollY(), y0) && ! r.open();
    r.settle();
    r.wheel (r.on ("b"), 1.0, juce::ModifierKeys::commandModifier);
    const bool zoomed = r.geo().beatWidth() > bw0 && ! r.open();
    r.roll().zoomBy (bw0 / r.geo().beatWidth(), 1.0);
    r.settle();
    check (scrolled && zoomed, "over empty roll the wheel scrolls, and Ctrl + the wheel zooms, also over a selected note");

    // a click divides: the selection holds the pieces
    r.wheel (r.on ("b"), 2.0);
    r.click (r.on ("b"));
    check (r.label() == "Divide (" + kDivideSign + "3)" && r.doc().current()->notes.size() == 7 && r.doc().rollState().selected.size() == 6
               && r.view().getToastText() == "Divided into 6 pieces" && ! r.roll().getGestures().isDragging(),
           fmt ("a click divides: \"%s\", 6 pieces selected, \"%s\"", r.label().c_str(), r.view().getToastText().toRawUTF8()));
    r.proc.undo();
    r.settle();
    r.doc().setSelection ({ "a", "b" }, std::string ("a"));
    r.editor->refreshNow();

    // the bar: Tools, Divide...: a number, the switch, the button
    auto& bar = r.view().getSelectionBar();
    bar.getDrawerButton (ToolSettings::Drawer::tools).onClick();
    auto* drawer = dynamic_cast<ui::roll::ToolsDrawer*> (bar.getOpenDrawer());
    const auto dots = juce::String::charToString ((juce::juce_wchar) 0x2026);
    if (drawer == nullptr)
    {
        check (false, "the Tools drawer opens");
        return;
    }
    drawer->getButton ("Divide" + dots).onClick();
    auto* panel = drawer->getPanel();
    auto* go = panel != nullptr ? panel->findButton ("Divide") : nullptr;
    auto* field = panel != nullptr ? dynamic_cast<ui::roll::InspectorField*> (panel->findChildWithID ("divide-count")) : nullptr;
    if (go == nullptr || field == nullptr)
    {
        check (false, "the Divide panel has its number box and its button");
        return;
    }
    const bool whole = field->getWidth() == field->preferredWidth() && field->getWidth() > 90 && field->getHeight() >= 24;
    field->type ("200");
    const bool most = field->getValue() == "128";
    field->type ("5");
    const bool five = field->getValue() == "5" && panel->getNote()->getText().startsWith ("The 2 notes become 10 pieces");
    go->onClick();
    const bool did = r.label() == "Divide (" + kDivideSign + "5)" && r.doc().current()->notes.size() == 11;
    r.proc.undo();
    r.settle();
    r.view().setMode (3);
    r.editor->refreshNow();
    const bool asleep = ! go->isEnabled() && panel->getNote()->getText().contains ("Notes stay put");
    r.view().setMode (1);
    r.editor->refreshNow();
    check (whole && most && five && did && asleep, "the bar's Divide panel: 200 typed is 128; 5 and the button divide both notes by 5; in a lane mode it is asleep and says why");
}

//==================================================================================================
// Pictures: the badge at 7 with the cuts on two selected notes, a fine divide, and the bar's panel.

namespace
{
    model::Clip pictureClip()
    {
        model::Clip c = threeNotes();
        model::Note a = *c.notes[0];
        a.lane (core::LaneId::pitch) = { model::mkNode (0.0, 0.5), model::mkNode (0.5, 0.6), model::mkNode (1.0, 0.46) };
        a.lane (core::LaneId::amp) = { model::mkNode (0.0, 0.2), model::mkNode (0.3, 1.0), model::mkNode (1.0, 0.4) };
        c.notes[0] = std::make_shared<const model::Note> (std::move (a));
        return c;
    }

    juce::Image shoot (ThemeId theme, int count, bool bar)
    {
        EditorRig r (pictureClip(), theme, true);
        if (bar)
        {
            auto& b = r.view().getSelectionBar();
            b.getDrawerButton (ToolSettings::Drawer::tools).onClick();
            if (auto* drawer = dynamic_cast<ui::roll::ToolsDrawer*> (b.getOpenDrawer()))
                drawer->getButton ("Divide" + juce::String::charToString ((juce::juce_wchar) 0x2026)).onClick();
            r.settle();
        }
        else
        {
            r.wheel (r.on ("b", 0.3), (double) (count - 1));
        }
        return r.editor->createComponentSnapshot (r.editor->getLocalBounds(), true, 1.0f);
    }
}

SL_SNAPSHOT (m85_divide_7_dark)     { return shoot (ThemeId::dark, 7, false); }
SL_SNAPSHOT (m85_divide_7_light)    { return shoot (ThemeId::light, 7, false); }
SL_SNAPSHOT (m85_divide_128_dark)   { return shoot (ThemeId::dark, 128, false); }
SL_SNAPSHOT (m85_bar_divide_dark)   { return shoot (ThemeId::dark, 1, true); }
SL_SNAPSHOT (m85_bar_divide_light)  { return shoot (ThemeId::light, 1, true); }
