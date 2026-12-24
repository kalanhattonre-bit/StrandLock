// M8.5 P4: the pattern strip above the roll (ui/bank/PatternStrip; PLUGIN-PLAN 4 "M8.5" deliverable 2, 7.11 decisions 10 to 12).
// Every click and drag goes through the slots' own mouse handlers, every sound through the processor.
//   - patternStripSelects: a click shows a slot's pattern in the roll; 0 undo steps.
//   - patternStripMenu: Rename, Duplicate, Paste and Clear are one undo step each, Copy none; what cannot be done is greyed.
//   - patternStripLight: the light is on the slot that plays, on Triggered and on Follow song, and on no other.
//   - patternStripLabels: the trigger notes in Cubase's names follow the zone, and the zone box is one undo step.
//   - patternStripSwitches: Play, Start and the zone write CLPS and change what Cubase's notes play.
//   - patternStripHandle: the handle drags a MIDI clip of one note, its trigger note, as long as the pattern.
//   - patternStripFits: 1100 x 680, 900 x 560 and 200 %; it gives way to a drawer or a tab on a short window.
//   - patternStripTooDetailed: patterns that do not fit together say so in the banner, on Triggered only.
//   - patternStripPictures and the m85_strip_* pictures.

#include "plugin/SongRig.h"
#include "support/Harness.h"

#include "PluginEditor.h"
#include "doc/SnapshotPublisher.h"
#include "model/Bank.h"
#include "model/ClipEdit.h"
#include "model/Generators.h"
#include "model/Presets.h"
#include "model/Tools.h"
#include "state/StateFormat.h"
#include "support/Check.h"
#include "support/TestRegistry.h"
#include "ui/HintBar.h"
#include "ui/MainView.h"
#include "ui/bank/PatternStrip.h"
#include "ui/bank/TriggerClip.h"
#include "ui/roll/Inspector.h"
#include "ui/roll/RollView.h"
#include "ui/roll/SelectionBar.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using ui::MainView;
    using ui::ThemeId;
    using ui::Tok;
    using ui::bank::PatternStrip;
    using ui::roll::MenuItem;

    constexpr double kSr = 48000.0;
    constexpr juce::int64 kBeat = 24000;   // at 120 bpm
    constexpr int kLeft = juce::ModifierKeys::leftButtonModifier, kRight = juce::ModifierKeys::rightButtonModifier;

    model::ClipPtr clipOf (int bars, const std::vector<model::Note>& notes)
    {
        auto c = model::newClip (bars);
        for (const auto& n : notes)
            c.notes.push_back (std::make_shared<const model::Note> (n));
        return std::make_shared<const model::Clip> (std::move (c));
    }

    /** Cubase's name of a note, written here on its own: 0 is C-2, 60 is C3. */
    juce::String cubaseName (int note)
    {
        static const char* const names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        return juce::String (names[note % 12]) + juce::String (note / 12 - 2);
    }

    juce::MouseEvent mouse (juce::Component& c, juce::Point<int> at, int mods, juce::Point<int> pressed)
    {
        const auto time = juce::Time (5000);
        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at.toFloat(), juce::ModifierKeys (mods), juce::MouseInputSource::defaultPressure,
                                 juce::MouseInputSource::defaultOrientation, juce::MouseInputSource::defaultRotation, juce::MouseInputSource::defaultTiltX,
                                 juce::MouseInputSource::defaultTiltY, &c, &c, time, pressed.toFloat(), time, 1, at != pressed);
    }

    /** An editor on a processor, and a host that plays. */
    struct Rig
    {
        StrandLockProcessor proc;
        harness::FakePlayHead head;
        std::unique_ptr<StrandLockEditor> editor;

        explicit Rig (ThemeId theme = ThemeId::dark, int width = 1100, int height = 680, int percent = 100)
        {
            proc.waitForSounds();
            auto& s = proc.getUserSettings();
            s.setTheme (theme);
            s.setUiScalePercent (percent);
            s.setKeysDefault (false);
            head.info.setBpm (120.0);
            head.info.setIsPlaying (true);
            proc.setPlayHead (&head);
            editor = std::make_unique<StrandLockEditor> (proc);
            editor->setLogicalSize (width, height);
            editor->refreshNow();
        }

        ~Rig()
        {
            editor.reset();
            proc.setPlayHead (nullptr);
            proc.releaseResources();
            auto& s = proc.getUserSettings();
            s.setTheme (state::Theme::dark);
            s.setUiScalePercent (100);
        }

        Rig (const Rig&) = delete;
        Rig& operator= (const Rig&) = delete;

        MainView& view() { return editor->getView(); }
        PatternStrip& strip() { return view().getPatternStrip(); }
        ui::roll::RollView& roll() { return view().getRoll(); }
        std::size_t steps() const { return proc.historySize(); }
        std::string undoName() const { return proc.undoLabel().value_or (""); }

        void press (int slot, juce::Point<int> at, int mods)
        {
            auto& c = strip().getSlot (slot);
            c.mouseDown (mouse (c, at, mods, at));
        }
        void release (int slot, juce::Point<int> at, juce::Point<int> pressed)
        {
            auto& c = strip().getSlot (slot);
            c.mouseUp (mouse (c, at, 0, pressed));
        }
        void click (int slot, juce::Point<int> at = { 20, 6 })
        {
            press (slot, at, kLeft);
            release (slot, at, at);
            editor->refreshNow();
        }

        /** A right-click, and the item it chooses (empty: the menu stays open). */
        bool choose (int slot, const std::string& label)
        {
            press (slot, { 20, 6 }, kRight);
            release (slot, { 20, 6 }, { 20, 6 });
            if (label.empty())
                return roll().isMenuOpen();
            for (const auto& m : roll().getMenu())
                if (m.label == label && ! m.disabled)
                {
                    const MenuItem copy = m;
                    roll().chooseMenuItem (copy);
                    return true;
                }
            roll().closeMenu();
            return false;
        }

        bool offers (int slot, const std::string& label)
        {
            choose (slot, {});
            bool on = false;
            for (const auto& m : roll().getMenu())
                on = on || (m.label == label && ! m.disabled);
            roll().closeMenu();
            return on;
        }

        harness::Rendered play (const std::vector<harness::MidiEvent>& events, juce::int64 total)
        {
            proc.waitForSnapshot();
            return harness::render (proc, kSr, total, harness::fixedBlocks (256), events, 256,
                                    [this] (juce::int64 start, int) { head.info.setPpqPosition ((double) start / (double) kBeat); });
        }

        int litSlot()
        {
            int lit = -1, count = 0;
            for (int i = 0; i < model::kBankSlots; ++i)
                if (strip().isSlotLit (i))
                {
                    lit = i;
                    ++count;
                }
            return count > 1 ? -2 : lit;
        }

        juce::Image draw()
        {
            editor->refreshNow();
            return editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.0f);
        }
    };

    const std::string kRename = "Rename\xe2\x80\xa6", kDuplicate = "Duplicate to next empty slot";

    double peakOf (const harness::Rendered& r, juce::int64 from, juce::int64 to)
    {
        double peak = 0.0;
        for (auto i = (std::size_t) from; i < (std::size_t) to && i < r.left.size(); ++i)
            peak = std::max ({ peak, std::abs ((double) r.left[i]), std::abs ((double) r.right[i]) });
        return peak;
    }

    int distance (juce::Colour a, juce::Colour b)
    {
        return std::max ({ std::abs ((int) a.getRed() - (int) b.getRed()), std::abs ((int) a.getGreen() - (int) b.getGreen()), std::abs ((int) a.getBlue() - (int) b.getBlue()) });
    }

    /** The middle of a slot's light in a picture at 100 % is lit. */
    bool looksLit (Rig& r, const juce::Image& image, int slot)
    {
        auto& c = r.strip().getSlot (slot);
        const auto at = r.view().getLocalPoint (&c, r.strip().getLightArea (slot).getCentre());
        return distance (image.getPixelAt (at.x, at.y), ui::palette (r.editor->getThemeId())[Tok::meterOk]) <= 12;
    }

    /** Five patterns, three of them named. */
    void fillBank (StrandLockProcessor& p, int selected)
    {
        const auto clip = [] (const char* id) { return std::make_shared<const model::Clip> (*model::loadClipPreset (id)); };
        auto b = model::bankOf (clip ("legato-lead"));
        b.slots[0].name = "Verse";
        b.slots[1] = { "Refrain", clip ("bloom") };
        b.slots[2] = { "Bridge", clip ("vowel-morph") };
        b.slots[3].clip = clip ("bloom");
        b.slots[5].clip = clip ("legato-lead");
        p.getDocument().replaceBank (b, selected);
    }

    state::Bytes clpsOf (StrandLockProcessor& p)
    {
        const auto blob = songs::saveOf (p);
        for (const auto& c : state::parseContainer (blob.getData(), blob.getSize()).chunks)
            if (c.tag == state::kTagClps && c.payload != nullptr)
                return state::Bytes (c.payload, c.payload + c.payloadLength);
        return {};
    }
}

//==================================================================================================
SL_TEST ("ui", patternStripSelects)
{
    section ("The pattern strip: a click on a slot shows its pattern in the roll and is no undo step");

    Rig r;
    auto& strip = r.strip();
    fillBank (r.proc, 0);
    r.editor->refreshNow();
    const auto steps = r.steps();
    const auto bank = r.proc.getDocument().bank();
    int right = 0;
    for (const int slot : { 1, 2, 5, 15, 4, 0, 3, 6, 7, 8, 9, 10, 11, 12, 13, 14 })
    {
        r.click (slot);
        const auto now = r.proc.getDocument().state();
        const auto& want = bank.slots[(std::size_t) slot].clip;
        int marked = 0;
        for (int i = 0; i < model::kBankSlots; ++i)
            marked += strip.isSlotSelected (i) ? 1 : 0;
        const bool showsIt = want != nullptr ? r.proc.getDocument().current() == want : r.proc.getDocument().current()->notes.empty();
        right += now.selected == slot && showsIt && marked == 1 && strip.isSlotSelected (slot) && model::sameBank (now.bank, bank) ? 1 : 0;
    }
    check (right == 16 && r.steps() == steps, fmt ("%d of 16 clicks select their slot and show its pattern; %d undo steps", right, (int) (r.steps() - steps)));
    check (strip.getSlotName (0) == "Verse" && strip.getSlotName (3) == "4" && strip.isSlotUsed (3) && strip.getSlotName (4) == "5" && ! strip.isSlotUsed (4),
           "a slot shows its name, or its number while it has none; an empty one is marked empty");

    r.click (1);
    const bool named = strip.getStatusText() == "Pattern 2, Refrain";
    r.click (4);
    check (named && strip.getStatusText() == "Pattern 5 (empty)", fmt ("the line under the slots names the one the roll shows (\"%s\")", strip.getStatusText().toRawUTF8()));

    // the next edit is that slot's (a control: this one is a step)
    r.proc.editClip ("Draw", *clipOf (2, { model::mkNote (60, 0, 1, "a") }));
    r.editor->refreshNow();
    check (r.steps() == steps + 1 && strip.isSlotUsed (4) && r.proc.getDocument().bank().slots[1].clip == bank.slots[1].clip,
           "a note drawn there fills that slot, as one undo step");

    // a press and drag beside the handle selects and drags nothing out
    int drags = 0;
    strip.onDragOut = [&drags] (const juce::File&, juce::Component&) { ++drags; return true; };
    r.press (0, { 20, 6 }, kLeft);
    strip.getSlot (0).mouseDrag (mouse (strip.getSlot (0), { 60, 40 }, kLeft, { 20, 6 }));
    r.release (0, { 60, 40 }, { 20, 6 });
    check (drags == 0 && r.proc.getSelectedPattern() == 0, "a press beside the handle only selects");

    // the hint bar and the tooltip say what the slot is
    std::vector<juce::String> hints;
    strip.onHint = [&hints] (const juce::String& text) { hints.push_back (text); };
    auto& slot = strip.getSlot (2);
    slot.mouseEnter (mouse (slot, { 20, 6 }, 0, { 20, 6 }));
    auto* tip = dynamic_cast<juce::TooltipClient*> (&slot);
    const auto tipText = tip != nullptr ? tip->getTooltip() : juce::String();
    slot.mouseMove (mouse (slot, strip.getHandleArea (2).getCentre(), 0, { 0, 0 }));
    slot.mouseExit (mouse (slot, { -1, -1 }, 0, { 0, 0 }));
    check (hints.size() == 3 && hints[0].startsWith ("Pattern 3, Bridge: 4 bars, ") && hints[0].contains ("trigger note is D-2") && hints[0] == tipText
               && hints[1].startsWith ("Drag this onto a MIDI or Instrument track in Cubase") && hints[2].isEmpty(),
           fmt ("the hint bar over a slot: \"%s\"; over its handle: \"%s\"; gone after", hints.empty() ? "" : hints[0].toRawUTF8(), hints.size() < 2 ? "" : hints[1].toRawUTF8()));
}

SL_TEST ("ui", patternStripMenu)
{
    section ("The slot menu: Rename, Duplicate to next empty slot, Paste and Clear are one undo step each, Copy none; the selected slot stays");

    Rig r;
    auto& strip = r.strip();
    fillBank (r.proc, 1);
    r.editor->refreshNow();

    r.choose (2, {});
    std::vector<std::string> labels;
    for (const auto& m : r.roll().getMenu())
        labels.push_back (m.label);
    check (labels == std::vector<std::string> { "Pattern 3, Bridge", kRename, kDuplicate, "Copy", "Paste", "Clear" } && r.proc.getSelectedPattern() == 1,
           fmt ("a right-click opens the slot's menu and selects nothing (%d items)", (int) labels.size()));
    r.roll().closeMenu();
    check (! r.offers (2, "Paste") && ! r.offers (4, kDuplicate) && ! r.offers (4, "Copy") && ! r.offers (4, "Clear") && r.offers (4, kRename) && r.offers (2, kDuplicate),
           "Paste is greyed until a pattern is copied; an empty slot has nothing to duplicate, copy or clear");

    auto steps = r.steps();
    const auto one = [&r, &steps] (const char* label)
    {
        r.editor->refreshNow();
        const bool ok = r.steps() == steps + 1 && r.undoName() == label && r.proc.getSelectedPattern() == 1;
        steps = r.steps();
        return ok;
    };

    // Rename
    auto& field = strip.getNameField();
    const auto namesOnlyOne = [&strip, &field] (int slot)
    {
        // the box says which pattern it names, and no slot shows beside it cut in half
        int hidden = 0, cut = 0;
        for (int i = 0; i < model::kBankSlots; ++i)
        {
            hidden += strip.getSlot (i).isVisible() ? 0 : 1;
            cut += strip.getSlot (i).isVisible() && strip.getSlot (i).getBounds().intersects (field.getBounds()) ? 1 : 0;
        }
        return field.getCaption() == "Pattern " + juce::String (slot + 1) && ! strip.getSlot (slot).isVisible() && hidden < 8 && cut == 0;
    };
    const auto allShow = [&strip]
    {
        int shown = 0;
        for (int i = 0; i < model::kBankSlots; ++i)
            shown += strip.getSlot (i).isVisible() ? 1 : 0;
        return shown == model::kBankSlots;
    };
    r.choose (2, kRename);
    const bool three = namesOnlyOne (2);
    const bool opened = field.isVisible() && field.isBeingEdited() && field.getValue() == "Bridge" && r.view().isTyping() && strip.getLocalBounds().contains (field.getBounds());
    field.type ("  Middle eight ");
    check (opened && one ("Rename pattern 3") && strip.getSlotName (2) == "Middle eight" && ! field.isVisible() && ! r.view().isTyping(),
           fmt ("Rename opens a box on the slot; Enter keeps \"%s\" as one step \"%s\"", strip.getSlotName (2).toRawUTF8(), r.undoName().c_str()));
    const bool backAgain = allShow();
    r.choose (15, kRename);
    const bool sixteen = namesOnlyOne (15);
    field.beginTyping();
    const bool atTheEnd = strip.getLocalBounds().contains (field.getBounds());
    field.type (field.getValue());
    r.editor->refreshNow();
    check (atTheEnd && r.steps() == steps && ! field.isVisible(), "the last slot's box stays inside the strip; the same name again is no step");
    check (three && sixteen && backAgain && allShow(), "the box says which pattern it names (\"Pattern 3\", \"Pattern 16\"), and the slots it covers are hidden until it goes");
    r.choose (0, kRename);
    if (auto* box = field.getTextEditor())
        box->setText ("Verse 2", false);
    r.press (1, { 20, 6 }, kLeft);   // a click elsewhere on the strip keeps what was typed
    r.release (1, { 20, 6 }, { 20, 6 });
    check (one ("Rename pattern 1") && strip.getSlotName (0) == "Verse 2" && ! field.isVisible(), "a click on another slot keeps the typed name too");

    // Duplicate: slot 1's next empty one is 5
    r.choose (0, kDuplicate);
    const auto from = r.proc.getDocument().bank().slots[0].clip;
    check (one ("Duplicate pattern 1") && r.proc.getDocument().bank().slots[4].clip == from && strip.getSlotName (4) == "Verse 2" && r.view().getToastText() == "Pattern 1, Verse 2 copied to slot 5",
           fmt ("Duplicate fills slot 5: \"%s\"", r.view().getToastText().toRawUTF8()));

    // Copy and Paste
    r.choose (2, "Copy");
    const bool copied = r.steps() == steps && r.view().getToastText().startsWith ("Pattern 3, Middle eight copied");
    check (copied && r.offers (7, "Paste"), "Copy is no step, and Paste wakes up");
    r.choose (7, "Paste");
    check (one ("Paste pattern 8") && r.proc.getDocument().bank().slots[7].clip == r.proc.getDocument().bank().slots[2].clip && strip.isSlotUsed (7), "Paste puts it in slot 8, one step");

    // Clear, and Undo of it
    r.choose (7, "Clear");
    const bool cleared = one ("Clear pattern 8") && ! strip.isSlotUsed (7) && strip.getSlotName (7) == "8";
    r.roll().undo();
    check (cleared && strip.isSlotUsed (7), "Clear empties it, one step, and Undo brings it back in the strip too");
    r.roll().redo();
    steps = r.steps();

    // no empty slot left: refused with its toast, no step
    auto full = r.proc.getDocument().bank();
    for (auto& s : full.slots)
        if (! s.used())
            s.clip = clipOf (1, { model::mkNote (60, 0, 1, "x") });
    r.proc.getDocument().replaceBank (full, 1);
    r.editor->refreshNow();
    r.choose (0, kDuplicate);
    r.editor->refreshNow();
    check (r.steps() == steps && r.view().getToastText() == "All 16 patterns are in use. Clear one first", fmt ("with 16 patterns Duplicate says \"%s\"", r.view().getToastText().toRawUTF8()));
}

SL_TEST ("ui", patternStripLight)
{
    section ("The light: on the slot that plays as of the last block, on Triggered and on Follow song, and on no other");

    Rig r;
    fillBank (r.proc, 1);
    r.proc.setBankPlay (model::BankPlay::triggered);
    r.editor->refreshNow();
    check (r.litSlot() == -1, "nothing plays yet: no light");

    int right = 0;
    for (const int slot : { 0, 2, 3, 5 })
    {
        r.play ({ harness::noteOn (300, slot, 100) }, 8 * 256);
        r.editor->refreshNow();
        const auto image = r.draw();
        int drawn = 0;
        for (int i = 0; i < model::kBankSlots; ++i)
            drawn += looksLit (r, image, i) ? 1 : 0;
        right += r.litSlot() == slot && drawn == 1 && looksLit (r, image, slot) ? 1 : 0;
    }
    check (right == 4, fmt ("%d of 4 triggers light their own slot alone, with pattern 2 in the roll", right));

    r.play ({ harness::noteOn (300, 0, 100), harness::noteOn (2000, 2, 100), harness::noteOff (2500, 0) }, 16 * 256);
    r.editor->refreshNow();
    const int second = r.litSlot();
    r.play ({ harness::noteOn (300, 0, 100), harness::noteOff (2500, 0) }, 16 * 256);
    r.editor->refreshNow();
    const int let = r.litSlot();
    r.play ({ harness::noteOn (300, 9, 100) }, 16 * 256);
    r.editor->refreshNow();
    check (second == 2 && let == -1 && r.litSlot() == -1, fmt ("a second trigger takes the light (%d); its note-off puts it out (%d); an empty slot's note lights nothing (%d)", second, let, r.litSlot()));

    r.proc.setBankPlay (model::BankPlay::followSong);
    r.play ({}, 8 * 256);
    r.editor->refreshNow();
    const int song = r.litSlot();
    r.click (5);
    r.play ({ harness::noteOn (300, 2, 100) }, 8 * 256);
    r.editor->refreshNow();
    const int other = r.litSlot();
    r.head.info.setIsPlaying (false);
    r.play ({}, 8 * 256);
    r.editor->refreshNow();
    check (song == 1 && other == 5 && r.litSlot() == -1, fmt ("on Follow song the selected slot is lit while the song runs (%d, then %d), and none when it stops (%d)", song, other, r.litSlot()));
}

SL_TEST ("ui", patternStripLabels)
{
    section ("The trigger notes on the slots, in Cubase's names (C-2 is note 0), follow Trigger notes from");

    Rig r;
    auto& strip = r.strip();
    auto& box = strip.getZoneBox();
    const auto labels = [&r, &strip] (int zone)
    {
        r.editor->refreshNow();
        int right = 0;
        for (int i = 0; i < model::kBankSlots; ++i)
            right += strip.getSlotNote (i) == cubaseName (zone + i) ? 1 : 0;
        return right;
    };
    check (labels (0) == 16 && strip.getSlotNote (0) == "C-2" && strip.getSlotNote (15) == "D#-1" && box.getText() == "C-2 (lowest C)", "a new instance: C-2 to D#-1");

    int ok = 0, tried = 0;
    for (const int zone : { 12, 36, 41, 60, 112, 1 })
    {
        ++tried;
        const auto steps = r.steps();
        box.setSelectedId (zone + 1, juce::sendNotificationSync);
        ok += labels (zone) == 16 && box.getText() == cubaseName (zone) && r.proc.getDocument().bank().triggerZoneStart == zone && r.steps() == steps + 1
                      && r.undoName() == ("Trigger notes from " + cubaseName (zone)).toStdString()
                      && strip.getTriggeredButton().getTooltip().contains (cubaseName (zone) + " to " + cubaseName (zone + 15))
                  ? 1 : 0;
    }
    check (ok == tried, fmt ("%d of %d picks in the box move all 16 names, one undo step each", ok, tried));
    r.roll().undo();
    check (labels (112) == 16 && box.getText() == "E7", fmt ("Undo moves the names and the box back (%s)", box.getText().toRawUTF8()));
    int items = 0;
    for (int id = 1; id <= 128; ++id)
        items += box.getItemText (box.indexOfItemId (id)).isNotEmpty() ? 1 : 0;
    check (items == 113, fmt ("the box offers every note from C-2 to E7 (%d)", items));
}

SL_TEST ("ui", patternStripSwitches)
{
    section ("Play, Start and Trigger notes from: each writes CLPS as one undo step and changes what Cubase's notes play");

    Rig r;
    auto& strip = r.strip();
    // slot 1 is empty for the ear (a note far out of the way), slot 3 has one short note at its bar 1
    model::Bank b = model::bankOf (clipOf (4, { model::mkNote (60, 12, 1, "late") }));
    b.slots[2].clip = clipOf (1, { model::mkNote (60, 0, 0.5, "first") });
    r.proc.getDocument().replaceBank (b, 0);
    r.editor->refreshNow();
    const auto lit = [&strip] { return fmt ("%d%d %d%d", strip.getFollowSongButton().getToggleState(), strip.getTriggeredButton().getToggleState(),
                                            strip.getFromNoteButton().getToggleState(), strip.getLockedButton().getToggleState()); };
    const auto before = lit();
    // from beat 1 the low note 2 is held for 4 beats
    const auto listen = [&r] (int note) { return r.play ({ harness::noteOn (kBeat, note, 100), harness::noteOff (5 * kBeat, note) }, 6 * kBeat); };
    const auto quiet = [] (const harness::Rendered& out, juce::int64 from, juce::int64 to) { return ! (peakOf (out, from, to) > 0.0); };

    const auto asKey = listen (2);
    check (before == "10 10" && clpsOf (r.proc).size() > 5 && clpsOf (r.proc)[0] == 0 && peakOf (asKey, 3 * kBeat, 5 * kBeat) > 0.005,
           fmt ("on Follow song (%s) the note D-2 is a key: it sounds as long as it is held (%.3f)", before.c_str(), peakOf (asKey, 3 * kBeat, 5 * kBeat)));

    auto steps = r.steps();
    strip.getTriggeredButton().onClick();
    auto clps = clpsOf (r.proc);
    const auto fromNote = listen (2);
    check (r.steps() == steps + 1 && r.undoName() == "Play: Triggered" && lit() == "01 10" && clps[0] == 1 && clps[1] == 0 && clps[2] == 0, "Triggered: one step, CLPS play 1");
    check (quiet (fromNote, 0, kBeat) && peakOf (fromNote, kBeat, kBeat * 5 / 4) > 0.02 && quiet (fromNote, 2 * kBeat, 5 * kBeat),
           "now D-2 plays pattern 3: its one short note at once, and then nothing until the pattern comes round");

    steps = r.steps();
    strip.getLockedButton().onClick();
    clps = clpsOf (r.proc);
    const auto lockedOut = listen (2);
    check (r.steps() == steps + 1 && r.undoName() == "Start: Locked to the song" && lit() == "01 01" && clps[1] == 1, "Locked to the song: one step, CLPS start 1");
    check (quiet (lockedOut, 0, 4 * kBeat) && peakOf (lockedOut, 4 * kBeat, 5 * kBeat) > 0.02,
           "the same trigger from beat 1: the pattern is on its own beat 1, so its first note comes with the song's bar 2");

    strip.getZoneBox().setSelectedId (36 + 1, juce::sendNotificationSync);
    strip.getFromNoteButton().onClick();
    clps = clpsOf (r.proc);
    const auto moved = listen (38), oldNote = listen (2);
    check (clps[1] == 0 && clps[2] == 36 && ! (harness::maxDifference (moved, fromNote) > 0.0) && peakOf (oldNote, 3 * kBeat, 5 * kBeat) > 0.005,
           "Trigger notes from C1: D1 plays the pattern as D-2 did, and D-2 is a key again");

    steps = r.steps();
    strip.getFromNoteButton().onClick();
    strip.getTriggeredButton().onClick();
    check (r.steps() == steps, "a click on the lit side is no step");
    strip.getFollowSongButton().onClick();
    check (r.steps() == steps + 1 && lit() == "10 10" && clpsOf (r.proc)[0] == 0, "Follow song: one step, CLPS play 0");

    // a loaded project shows its own switches
    juce::MemoryBlock saved;
    strip.getTriggeredButton().onClick();
    strip.getLockedButton().onClick();
    r.proc.getStateInformation (saved);
    Rig other;
    other.proc.setStateInformation (saved.getData(), (int) saved.getSize());
    other.editor->refreshNow();
    check (other.strip().getTriggeredButton().getToggleState() && other.strip().getLockedButton().getToggleState() && other.strip().getSlotNote (0) == "C1" && other.strip().isSlotUsed (2)
               && ! other.strip().isSlotUsed (1),
           "a saved project opens with its switches, its trigger notes and its slots");
}

SL_TEST ("ui", patternStripHandle)
{
    section ("The handle: a drag takes out a MIDI clip of one note, the slot's trigger note, as long as the pattern");

    Rig r;
    auto& strip = r.strip();
    struct Want { int slot, bars, beatsPerBar; const char* name; };
    const Want wants[] = { { 0, 1, 4, "" }, { 2, 4, 4, "Bridge" }, { 7, 7, 3, "A / B: \"loud\"" }, { 15, 64, 4, "Caf\xc3\xa9" } };
    model::Bank b;
    for (const auto& w : wants)
    {
        auto c = *clipOf (w.bars, { model::mkNote (60, 0, 0.5, "n") });
        c.beatsPerBar = w.beatsPerBar;
        b.slots[(std::size_t) w.slot] = { w.name, std::make_shared<const model::Clip> (c) };
    }
    r.proc.getDocument().replaceBank (b, 1);
    r.editor->refreshNow();
    const auto steps = r.steps();

    std::vector<juce::File> files;
    strip.onDragOut = [&files] (const juce::File& f, juce::Component&) { files.push_back (f); return true; };
    const auto drag = [&r, &strip, &files] (int slot)
    {
        const auto from = strip.getHandleArea (slot).getCentre();
        auto& c = strip.getSlot (slot);
        r.press (slot, from, kLeft);
        c.mouseDrag (mouse (c, from + juce::Point<int> (1, 1), kLeft, from));   // too little to be a drag
        const auto still = files.size();
        for (const int by : { 6, 12, 40 })
            c.mouseDrag (mouse (c, from + juce::Point<int> (by, by), kLeft, from));
        r.release (slot, from + juce::Point<int> (40, 40), from);
        return files.size() == still + 1;
    };

    int right = 0, tempos = 0;
    for (const int zone : { 0, 48 })
    {
        r.proc.setTriggerZoneStart (zone);
        r.editor->refreshNow();
        for (const auto& w : wants)
        {
            const bool once = drag (w.slot);
            const auto file = files.empty() ? juce::File() : files.back();
            juce::MidiFile midi;
            juce::FileInputStream in (file);
            int type = -1;
            const bool read = in.openedOk() && midi.readFrom (in, true, &type);
            int notes = 0, pitch = -1;
            double start = -1.0, length = -1.0;
            juce::String trackName;
            for (int t = 0; read && t < midi.getNumTracks(); ++t)
                for (const auto* e : *midi.getTrack (t))
                {
                    tempos += e->message.isTempoMetaEvent() || e->message.isTimeSignatureMetaEvent() ? 1 : 0;
                    if (e->message.isTrackNameEvent())
                        trackName = e->message.getTextFromTextMetaEvent();
                    if (! e->message.isNoteOn())
                        continue;
                    ++notes;
                    pitch = e->message.getNoteNumber();
                    start = e->message.getTimeStamp() / midi.getTimeFormat();
                    length = e->noteOffObject != nullptr ? (e->noteOffObject->message.getTimeStamp() - e->message.getTimeStamp()) / midi.getTimeFormat() : -1.0;
                }
            const bool good = once && read && midi.getNumTracks() == 1 && notes == 1 && pitch == zone + w.slot && std::abs (start) < 1e-9 && std::abs (length - w.bars * w.beatsPerBar) < 1e-9
                              && trackName == (*w.name == 0 ? "Pattern " + juce::String (w.slot + 1) : juce::String::fromUTF8 (w.name)) && file.hasFileExtension ("mid");
            if (! good)
                note (fmt ("slot %d from zone %d: once %d, read %d, notes %d, pitch %d, length %.3f, track \"%s\", %s", w.slot + 1, zone, once, read, notes, pitch, length, trackName.toRawUTF8(),
                           file.getFullPathName().toRawUTF8()));
            right += good ? 1 : 0;
        }
    }
    check (right == 8 && tempos == 0, fmt ("%d of 8 drags give one note at the slot's pitch and the pattern's length, once each; %d tempo or bar marks in them", right, tempos));
    check (r.steps() == steps + 1 && r.proc.getSelectedPattern() == 1, "a drag selects nothing and is no undo step (the one step is the trigger zone's)");

    // a click on the handle is a click on the slot; an empty slot has none
    const auto from = strip.getHandleArea (2).getCentre();
    const auto count = files.size();
    r.click (2, from);
    const bool selects = r.proc.getSelectedPattern() == 2;
    check (selects && files.size() == count && ! drag (4) && files.size() == count && r.proc.getSelectedPattern() == 4, "a click there without a drag selects the slot; an empty slot drags nothing");

    // let go over StrandLock itself it is no sound to load; another MIDI file still arrives
    const auto other = songs::tempFolder ("strip").getChildFile ("song.mid");
    check (! files.empty() && ! r.editor->isInterestedInFileDrag (juce::StringArray (files.back().getFullPathName())) && r.editor->isInterestedInFileDrag (juce::StringArray (other.getFullPathName())),
           "StrandLock's own window does not take the clip it drags out, and takes other files as before");
}

//==================================================================================================
namespace
{
    /** Every control of the strip is inside it, whole, and clear of the others. Returns what is wrong, or nothing. */
    juce::String misplaced (Rig& r)
    {
        auto& s = r.strip();
        std::vector<juce::Component*> all;
        for (int i = 0; i < model::kBankSlots; ++i)
            all.push_back (&s.getSlot (i));
        for (auto* b : { &s.getFollowSongButton(), &s.getTriggeredButton(), &s.getFromNoteButton(), &s.getLockedButton() })
        {
            if (b->getWidth() < b->preferredWidth())
                return b->getButtonText() + " is cut";
            all.push_back (b);
        }
        all.push_back (&s.getZoneBox());
        all.push_back (&s.getBarsBox());
        for (std::size_t i = 0; i < all.size(); ++i)
        {
            if (! all[i]->isVisible() || all[i]->getWidth() < 40 || ! s.getLocalBounds().contains (all[i]->getBounds()))
                return "control " + juce::String ((int) i) + " at " + all[i]->getBounds().toString();
            if (auto* tip = dynamic_cast<juce::TooltipClient*> (all[i]); tip == nullptr || tip->getTooltip().length() < 40)
                return "control " + juce::String ((int) i) + " has no tooltip";
            for (std::size_t k = 0; k < i; ++k)
                if (all[i]->getBounds().intersects (all[k]->getBounds()))
                    return "control " + juce::String ((int) i) + " on " + juce::String ((int) k);
        }
        if (std::abs (all[0]->getWidth() - all[15]->getWidth()) > 1)
            return "slots of different widths";
        return {};
    }
}

SL_TEST ("ui", patternStripFits)
{
    section ("The strip fits 1100 x 680, 900 x 560 and 200 %, right above the roll; on a short window it gives way to a tab or a drawer");

    struct Size { int width, height, percent; };
    for (const Size s : { Size { 1100, 680, 100 }, Size { 900, 560, 100 }, Size { 1100, 680, 200 }, Size { 900, 560, 75 } })
    {
        Rig r (ThemeId::dark, s.width, s.height, s.percent);
        fillBank (r.proc, 1);
        r.view().setFolded (true);
        r.editor->refreshNow();
        auto& strip = r.strip();
        const auto wrong = misplaced (r);
        const auto roll = r.view().getRollArea();
        // every trigger note is written whole, wherever the notes begin ("C#-2" was cut to "C#-" at 900 px once)
        float widest = 0.0f;
        for (int note = 0; note < 128; ++note)
            widest = juce::jmax (widest, ui::Theme::textWidth (PatternStrip::noteFont(), cubaseName (note)));
        int noteRoom = 1000;
        for (int i = 0; i < model::kBankSlots; ++i)
        {
            const auto a = strip.getNoteArea (i);
            const bool clear = strip.getSlot (i).getLocalBounds().contains (a) && ! a.intersects (strip.getHandleArea (i)) && ! a.intersects (strip.getLightArea (i));
            noteRoom = juce::jmin (noteRoom, clear ? a.getWidth() : 0);
        }
        check (widest > 10.0f && widest <= (float) noteRoom, fmt ("%d x %d at %d %%: the longest note name is %.1f px wide and has %d px", s.width, s.height, s.percent, (double) widest, noteRoom));
        check (strip.isVisible() && wrong.isEmpty() && strip.getHeight() == PatternStrip::height && strip.getBottom() == roll.getY() && strip.getY() == r.view().getTabsArea().getBottom()
                   && strip.getWidth() == roll.getWidth() && roll.getHeight() >= MainView::rollFloor,
               fmt ("%d x %d at %d %%: the strip is %d x %d above a roll of %d px, slots %d px wide%s%s", s.width, s.height, s.percent, strip.getWidth(), strip.getHeight(), roll.getHeight(),
                    strip.getSlot (0).getWidth(), wrong.isEmpty() ? "" : "; ", wrong.toRawUTF8()));
    }

    // a name of 7 letters is whole at 900 px, in the bold font of the slots (drawFittedText may squeeze it to 0.8)
    {
        Rig r (ThemeId::dark, 900, 560);
        const float name = ui::Theme::textWidth (ui::Theme::px (11.0f, true), "Refrain");
        const int room = r.strip().getSlot (1).getWidth() - r.strip().getLightArea (1).getRight() - 5;
        check (name * 0.8f <= (float) room, fmt ("900 px: \"Refrain\" (%.1f px) fits in a slot (%d px)", (double) name, room));
    }

    // a long song on the smallest window: its question and its rows of chips leave the roll hardly any room
    {
        const auto file = songs::tempFolder ("pattern-strip").getChildFile ("long song.wav");
        songs::writeWav16 (file, 1, 44100.0, 240 * 44100, [] (std::int64_t start, int count, float* const* o)
        {
            for (int i = 0; i < count; ++i)
            {
                const double t = (double) (start + i) / 44100.0;
                o[0][i] = (float) ((0.2 + 0.15 * std::sin (0.27 * t)) * std::sin (2.0 * 3.141592653589793 * 110.0 * t));
            }
        });
        Rig r (ThemeId::dark, 900, 560);
        r.view().setFolded (true);
        const bool before = r.strip().isVisible();
        r.proc.loadSoundFile (file);
        r.proc.waitForSounds (60000);
        r.editor->refreshNow();
        r.editor->refreshNow();
        const bool staysSmall = r.strip().isVisible();
        const int smallRoll = r.view().getRollArea().getHeight();
        r.editor->setLogicalSize (900, 680);
        r.editor->refreshNow();
        const int tallRoll = r.view().getRollArea().getHeight();
        check (before && ! staysSmall && smallRoll >= MainView::rollLeast && r.strip().isVisible() && tallRoll >= MainView::rollLeast,
               fmt ("a long song with its question and chips: at 900 x 560 the strip %s and the roll has %d px; at 900 x 680 it %s, over %d px", staysSmall ? "stays" : "gives way", smallRoll,
                    r.strip().isVisible() ? "is back" : "is not back", tallRoll));
    }

    // Diagnostics has the roll's room; a drawer or a tab on a short window
    {
        Rig r (ThemeId::dark, 900, 560);
        auto& view = r.view();
        auto& strip = r.strip();
        view.openTab (MainView::diagTab);
        const bool hiddenOnDiag = ! strip.isVisible();
        view.setFolded (true);
        const bool back = strip.isVisible();
        int gaveWay = 0, kept = 0, wrong = 0;
        for (const int tab : { MainView::sampleTab, MainView::macrosTab, MainView::slidesTab, MainView::copyTab, MainView::soundTab })
            for (int h = 560; h <= 900; h += 20)
            {
                r.editor->setLogicalSize (900, h);
                view.openTab (tab);
                r.editor->refreshNow();
                const bool shown = strip.isVisible();
                (shown ? kept : gaveWay) += 1;
                // it is only ever hidden for an open tab, and the roll never pays for it with less than its floor
                wrong += (! shown && view.getPaneArea().getHeight() == 0) || (view.getPaneArea().getHeight() > 0 && view.getRollArea().getHeight() < MainView::rollFloor)
                                 || (shown && strip.getBottom() != view.getRollArea().getY())
                             ? 1 : 0;
            }
        check (hiddenOnDiag && back && wrong == 0 && gaveWay > 0 && kept > 45, fmt ("900 px wide with a tab open, 560 to 900 px high: shown in %d, gives way in %d, %d wrong", kept, gaveWay, wrong));

        view.setFolded (true);
        r.editor->setLogicalSize (900, 560);
        r.roll().selectAll();
        view.setMode (5);
        r.editor->refreshNow();
        const bool withNotes = strip.isVisible();
        view.getSelectionBar().getDrawerButton (ui::roll::ToolSettings::Drawer::tools).onClick();
        r.editor->refreshNow();
        const bool withDrawer = strip.isVisible();
        const int roll = view.getRollArea().getHeight();
        view.getSelectionBar().getDrawerButton (ui::roll::ToolSettings::Drawer::tools).onClick();
        r.editor->refreshNow();
        check (withNotes && (withDrawer ? roll >= MainView::rollFloor : roll > 0) && strip.isVisible(),
               fmt ("900 x 560 with notes selected it shows; with a drawer open it %s and the roll keeps %d px; the drawer closed, it is there", withDrawer ? "stays" : "gives way", roll));
    }
}

namespace
{
    /** Pattern 2 is a plain one. The 15 others have notes and moving lanes for more than 256 MB together, even at the coarsest. */
    void fillTooDetailed (StrandLockProcessor& p)
    {
        auto heavy = model::newClip (64);
        for (int i = 0; i < 12; ++i)
            heavy.notes.push_back (std::make_shared<const model::Note> (model::mkNote (48 + i, i, 4096, "h" + std::to_string (i))));
        for (int lane = 0; lane < core::kNumLanes; ++lane)
            heavy = model::setGen (heavy, model::Ids::all(), static_cast<core::LaneId> (lane), model::makeGen (model::GenKind::pattern, model::GenPatch {}));
        const auto clip = std::make_shared<const model::Clip> (std::move (heavy));
        model::Bank b;
        for (auto& s : b.slots)
            s.clip = clip;
        b.slots[1] = { "Refrain", std::make_shared<const model::Clip> (*model::loadClipPreset ("bloom")) };
        p.getDocument().replaceBank (b, 1);
    }

    /** The banner is looked at on every eighth tick of the editor's timer. */
    juce::String bannerNow (Rig& r)
    {
        r.proc.waitForSnapshot (120000);
        for (int i = 0; i < 9; ++i)
            r.editor->refreshNow();
        return r.view().getBannerText();
    }
}

SL_TEST ("ui", patternStripTooDetailed)
{
    section ("Patterns that do not fit together in the 256 MB of lane tables: on Triggered the banner says that some are silent, on Follow song it does not");

    Rig r;
    fillBank (r.proc, 1);
    r.proc.setBankPlay (model::BankPlay::triggered);
    const auto plain = bannerNow (r);
    fillTooDetailed (r.proc);
    const auto followSong = bannerNow (r);   // the bank that came in is on Follow song: the selected pattern plays
    r.proc.setBankPlay (model::BankPlay::triggered);
    const auto banner = bannerNow (r);
    check (plain.isEmpty() && followSong.isEmpty() && banner.startsWith ("The patterns together are too detailed to play, so some of them are silent"),
           fmt ("on Triggered: \"%s\"; nothing for a plain bank or on Follow song (\"%s\", \"%s\")", banner.toRawUTF8(), plain.toRawUTF8(), followSong.toRawUTF8()));
    check (r.strip().isVisible() && r.view().getRollArea().getHeight() >= MainView::rollFloor, "the strip and the roll keep their room under the banner");
    r.proc.clearPattern (15);
    r.proc.clearPattern (14);
    check (bannerNow (r).isEmpty(), "two patterns cleared: the rest fits, and the banner is gone");
}

//==================================================================================================
// Pictures.

namespace
{
    enum class Subject { playing, menu, naming, followSong, tooDetailed };

    struct Picture
    {
        juce::Image image;
        bool shows = false;
        std::string what;
    };

    double meanLuminance (const juce::Image& image)
    {
        double sum = 0.0;
        const juce::Image::BitmapData pixels (image, juce::Image::BitmapData::readOnly);
        for (int y = 0; y < image.getHeight(); ++y)
            for (int x = 0; x < image.getWidth(); ++x)
            {
                const auto c = pixels.getPixelColour (x, y);
                sum += (0.2126 * c.getRed() + 0.7152 * c.getGreen() + 0.0722 * c.getBlue()) / 255.0;
            }
        return sum / ((double) image.getWidth() * (double) image.getHeight());
    }

    Picture shoot (Subject subject, ThemeId theme, int width = 1100, int height = 680, int percent = 100)
    {
        Rig r (theme, width, height, percent);
        r.view().setFolded (true);
        if (subject == Subject::tooDetailed)
            fillTooDetailed (r.proc);
        else
            fillBank (r.proc, 1);
        if (subject != Subject::followSong)
            r.proc.setBankPlay (model::BankPlay::triggered);
        Picture out;
        // pattern 3 plays while pattern 2 is in the roll (on Follow song: pattern 2 itself)
        r.play (subject == Subject::followSong ? std::vector<harness::MidiEvent> {} : std::vector<harness::MidiEvent> { harness::noteOn (0, 2, 100) }, kBeat);
        r.editor->refreshNow();
        out.shows = r.litSlot() == (subject == Subject::followSong ? 1 : 2) && r.strip().isSlotSelected (1);
        if (subject == Subject::menu)
        {
            out.shows = r.choose (2, {}) && out.shows;
            out.what = "slot 3's menu";
        }
        else if (subject == Subject::naming)
        {
            r.choose (3, kRename);
            out.shows = r.strip().getNameField().isBeingEdited() && out.shows;
            out.what = "slot 4's name box";
        }
        else if (subject == Subject::tooDetailed)
        {
            out.shows = bannerNow (r).isNotEmpty() && out.shows;
            out.what = "the banner for patterns that do not fit together";
        }
        else
            out.what = subject == Subject::playing ? "pattern 3 plays from its trigger, pattern 2 is in the roll" : "Follow song: pattern 2 plays with the song";
        out.image = r.draw();
        if (percent == 100 && subject == Subject::playing)
            out.shows = out.shows && looksLit (r, out.image, 2) && ! looksLit (r, out.image, 1);
        r.roll().closeMenu();
        r.strip().finishRename();
        return out;
    }
}

SL_TEST ("ui", patternStripPictures)
{
    section ("M8.5 P4's pictures: the strip with a playing slot, dark and light; its menu and its name box; Follow song; the banner");

    for (const auto subject : { Subject::playing, Subject::menu, Subject::naming, Subject::followSong, Subject::tooDetailed })
        for (const auto theme : { ThemeId::dark, ThemeId::light })
        {
            const auto pic = shoot (subject, theme);
            const bool dark = theme == ThemeId::dark;
            const double lum = pic.image.isValid() ? meanLuminance (pic.image) : -1.0;
            check (pic.shows && pic.image.getWidth() == 1100 && pic.image.getHeight() == 680 && (dark ? lum < 0.3 : lum > 0.7),
                   fmt ("%s: %s, mean luminance %.3f", dark ? "dark" : "light", pic.what.c_str(), lum));
        }
}

SL_SNAPSHOT (m85_strip_playing_dark)     { return shoot (Subject::playing, ThemeId::dark).image; }
SL_SNAPSHOT (m85_strip_playing_light)    { return shoot (Subject::playing, ThemeId::light).image; }
SL_SNAPSHOT (m85_strip_playing_dark_200) { return shoot (Subject::playing, ThemeId::dark, 1100, 680, 200).image; }
SL_SNAPSHOT (m85_strip_narrow_dark)      { return shoot (Subject::playing, ThemeId::dark, 900, 560).image; }
SL_SNAPSHOT (m85_strip_narrow_light)     { return shoot (Subject::playing, ThemeId::light, 900, 560).image; }
SL_SNAPSHOT (m85_strip_menu_dark)        { return shoot (Subject::menu, ThemeId::dark).image; }
SL_SNAPSHOT (m85_strip_menu_light)       { return shoot (Subject::menu, ThemeId::light).image; }
// In Release only: JUCE's label asks for the keyboard when its text box opens, and asserts in Debug that it is on a screen. A
// test's editor has no window. patternStripPictures and patternStripMenu check the box in Release.
#if ! JUCE_DEBUG
SL_SNAPSHOT (m85_strip_naming_light)     { return shoot (Subject::naming, ThemeId::light).image; }
#endif
SL_SNAPSHOT (m85_strip_banner_light)     { return shoot (Subject::tooDetailed, ThemeId::light).image; }
SL_SNAPSHOT (m85_strip_follow_dark)      { return shoot (Subject::followSong, ThemeId::dark).image; }
