// Kalan's first test round, part C, in the window (PLUGIN-PLAN 7.14, decisions 21 to 31), but for the keyboard with Windows' own
// messages (test_keyboard_windows.cpp).
//   - resetQuestion (ui): the button right after Clear all at every width, its question, what closes it, and what stays.
//   - resetFollowsInTheWindow (ui): an open window shows the reset and its Undo.
//   - lowestKeySaysSo (ui): the trigger notes' box: C-2 (lowest C).
//   - deleteSaysWhat (ui): Backspace with Keys off, through the editor: the toast's words, one deletion per press, Ctrl+Z after it.
//   - dropsFromCubase (ui): a clip as text loads its file with the Region on its piece, to the sample, in one undo step.
//   - dropsLongFile (ui): a piece at minute 11 of a file of 12 minutes.
//   - dropsThatCannot (ui): a sound of Cubase's own library, a clip without a file, a file that is gone, a text that is nothing.
//   - the pictures t1c_*.

#include "plugin/SongRig.h"

#include "PluginEditor.h"
#include "model/Bank.h"
#include "model/Clip.h"
#include "model/ClipEdit.h"
#include "state/StateChunks.h"
#include "support/Check.h"
#include "support/TestRegistry.h"
#include "ui/MainView.h"
#include "ui/MessagePanel.h"
#include "ui/bank/PatternStrip.h"
#include "ui/roll/RollView.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using ui::MainView;
    using ui::ThemeId;

    constexpr const char* kLibrarySound = "vstsound:\\\\0123456789ABCDEF0123456789ABCDEF\\Audio Files\\Some Set\\Loops\\Pad_90.wav";
    constexpr const char* kLockedTitle = "This sound is locked inside Cubase's own library";

    struct Rig
    {
        StrandLockProcessor proc;
        std::unique_ptr<StrandLockEditor> editor;

        explicit Rig (ThemeId theme = ThemeId::dark, int width = 1100, int height = 680, int percent = 100)
        {
            proc.waitForSounds();
            auto ui = proc.getUiState();   // a window that opens at this size
            ui.logicalWidth = (std::uint16_t) width;
            ui.logicalHeight = (std::uint16_t) height;
            proc.setUiState (ui);
            auto& s = proc.getUserSettings();
            s.setTheme (theme);
            s.setUiScalePercent (percent);
            s.setKeysDefault (false);
            editor = std::make_unique<StrandLockEditor> (proc);
            editor->setLogicalSize (width, height);
            settle();
        }

        ~Rig()
        {
            editor.reset();
            auto& s = proc.getUserSettings();
            s.setTheme (state::Theme::dark);
            s.setUiScalePercent (100);
            s.setKeysDefault (false);
        }

        Rig (const Rig&) = delete;
        Rig& operator= (const Rig&) = delete;

        MainView& view() { return editor->getView(); }
        ui::MessagePanel& panel() { return view().getMessagePanel(); }
        const juce::String& toast() { return view().getToastText(); }
        std::string undoName() const { return proc.undoLabel().value_or (""); }
        bool key (int code, int mods = 0) { return editor->keyPressed (juce::KeyPress (code, juce::ModifierKeys (mods), 0)); }

        void settle()
        {
            proc.waitForSounds (120000);
            proc.waitForEmbed (120000);
            editor->refreshNow();
            editor->refreshNow();
        }

        void dropText (const juce::String& text)
        {
            editor->textDragEnter (text, 20, 20);
            editor->textDropped (text, 20, 20);
            settle();
        }

        juce::Image picture() { return editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.0f); }
    };

    /** A press outside the question's box, as the mouse makes it. */
    void pressOutside (ui::MessagePanel& panel)
    {
        const juce::Point<float> at (3.0f, 3.0f);
        const auto time = juce::Time (5000);
        panel.mouseDown (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                                           juce::MouseInputSource::defaultPressure, juce::MouseInputSource::defaultOrientation, juce::MouseInputSource::defaultRotation,
                                           juce::MouseInputSource::defaultTiltX, juce::MouseInputSource::defaultTiltY, &panel, &panel, time, at, time, 1, false));
    }

    model::Clip twoNotes()
    {
        model::Clip clip = model::newClip (4);
        clip.notes.push_back (std::make_shared<const model::Note> (model::mkNote (60, 0.0, 2.0, "a")));
        clip.notes.push_back (std::make_shared<const model::Note> (model::mkNote (64, 4.0, 2.0, "b")));
        clip.notes.push_back (std::make_shared<const model::Note> (model::mkNote (67, 8.0, 2.0, "c")));
        return clip;
    }

    juce::File folder()
    {
        static const auto dir = songs::tempFolder ("drops of cubase");
        return dir;
    }

    /** A tone of these frames at this rate, one channel. */
    juce::File toneOf (const char* name, double rate, std::int64_t frames)
    {
        const auto f = folder().getChildFile (name);
        if (! f.existsAsFile())
            songs::writeWav16 (f, 1, rate, frames, [rate] (std::int64_t start, int count, float* const* o)
            {
                for (int i = 0; i < count; ++i)
                    o[0][i] = 0.3f * (float) std::sin (2.0 * 3.141592653589793 * std::fmod (220.0 * (double) (start + i) / rate, 1.0));
            });
        return f;
    }

    juce::String clipText (const juce::File& file, const juce::String& start, const juce::String& end, const juce::String& name = "Take 1")
    {
        return "<region id=\"1\"><name>" + name + "</name><filename>" + file.getFullPathName().replace ("&", "&amp;") + "</filename><start>" + start + "</start><end>"
               + end + "</end></region>";
    }

    juce::String sheet (const juce::String& inside) { return "<?xml version=\"1.0\"?>\r\n<vst-xml version=\"1.0\">" + inside + "</vst-xml>"; }

    /** The frames of the file the Region holds (the engine's own rounding). */
    std::pair<std::int64_t, std::int64_t> regionOf (StrandLockProcessor& p)
    {
        const auto sound = p.getCurrentSound();
        if (sound == nullptr)
            return { -1, -1 };
        const auto [a, b] = p.currentRegion();
        const auto n = (double) sound->frames;
        const auto from = sound->builtIn ? std::int64_t { 0 } : (std::int64_t) p.getSampleRef().file.loadedStartFrame;
        return { from + (std::int64_t) std::floor (a * n), from + (std::int64_t) std::ceil (b * n) };
    }
}

//==================================================================================================
SL_TEST ("ui", resetQuestion)
{
    section ("Reset everything: the button right after Clear all, the question, and what closes it (7.14 decision 25)");

    struct Size { int width, height, percent; const char* words; };
    int right = 0, n = 0;
    for (const auto size : { Size { 1100, 680, 100, "Reset everything" }, Size { 900, 560, 100, "Reset all" }, Size { 1400, 800, 100, "Reset everything" }, Size { 900, 560, 200, "Reset all" } })
    {
        Rig r (ThemeId::dark, size.width, size.height, size.percent);
        auto& view = r.view();
        auto& b = view.getResetButton();
        const auto at = b.getBounds(), clear = view.getClearAllButton().getBounds();
        int covered = 0;
        for (auto* other : { (juce::Component*) &view.getSelectAllButton(), (juce::Component*) &view.getDuplicateButton(), (juce::Component*) &view.getDeleteButton(),
                             (juce::Component*) &view.getClearAllButton(), (juce::Component*) &view.getKitsButton(), (juce::Component*) &view.getClipPresetsButton() })
            covered += other->getBounds().intersects (at) ? 1 : 0;
        const bool ok = b.isVisible() && b.getParentComponent() == &view && b.getButtonText() == size.words && at.getY() == clear.getY() && at.getX() >= clear.getRight()
                        && at.getX() - clear.getRight() < 16 && at.getWidth() >= b.preferredWidth() && covered == 0 && ! r.panel().isOpen();
        ++n;
        right += ok ? 1 : 0;
        if (! ok)
            note (fmt ("%d x %d at %d %%: \"%s\" at %s, Clear all at %s, covers %d", size.width, size.height, size.percent, b.getButtonText().toRawUTF8(), at.toString().toRawUTF8(),
                       clear.toString().toRawUTF8(), covered));
    }
    check (right == n, fmt ("%d of %d sizes: right after Clear all, whole, covering nothing; \"Reset all\" where the row is narrow", right, n));

    Rig r;
    auto& view = r.view();
    r.proc.editClip ("Start", twoNotes());
    r.settle();
    const auto before = songs::saveOf (r.proc);
    const auto steps = r.proc.historySize();
    const auto ask = [&] { view.getResetButton().onClick(); return r.panel().isOpen(); };
    const bool opens = ask();
    const auto& m = r.panel().getMessage();
    const bool words = m.title == "Reset everything?" && m.lines.size() == 1
                       && m.lines[0] == "All 16 patterns, the sound and every setting go back to how StrandLock starts. Undo brings it all back."
                       && r.panel().getDoItButton().getButtonText() == "Reset everything" && r.panel().getCloseButton().getButtonText() == "Cancel";
    check (opens && words && r.panel().getBounds() == view.getLocalBounds() && view.getLocalBounds().contains (r.panel().getBox()), "a click asks, in the plan's words, over the whole page");

    // what closes it, and that no key says yes
    int closed = 0;
    r.panel().getCloseButton().onClick();
    closed += r.panel().isOpen() ? 0 : 1;
    ask();
    const bool escapeKept = r.key (juce::KeyPress::escapeKey);
    closed += r.panel().isOpen() ? 0 : 1;
    ask();
    pressOutside (r.panel());
    closed += r.panel().isOpen() ? 0 : 1;
    ask();
    const bool backKept = r.key (juce::KeyPress::backspaceKey), returnOff = r.key (juce::KeyPress::returnKey), spacePassed = ! r.key (juce::KeyPress::spaceKey);
    const bool still = r.panel().isOpen();
    r.editor->setKeysOn (true);
    const bool returnKept = r.key (juce::KeyPress::returnKey), selectKept = r.key ('A', juce::ModifierKeys::commandModifier);
    const bool stillOn = r.panel().isOpen() && r.proc.getDocument().rollState().selected.empty();
    closed += r.key (juce::KeyPress::escapeKey) && ! r.panel().isOpen() ? 1 : 0;
    r.editor->setKeysOn (false);
    r.settle();
    check (closed == 4 && escapeKept && backKept && returnOff && spacePassed && still && returnKept && selectKept && stillOn,
           fmt ("Cancel, Escape (Keys off and on) and a press outside close it (%d of 4); Return is kept and says nothing; no shortcut runs behind it; Space goes to Cubase", closed));
    check (songs::saveOf (r.proc) == before && r.proc.historySize() == steps, "and nothing has changed");
}

SL_TEST ("ui", resetFollowsInTheWindow)
{
    section ("Reset everything with the window open: the window shows it, the theme, the size and Keys stay, Undo shows what was there");

    // what a new instance saves with this theme and size
    juce::MemoryBlock wanted;
    {
        Rig fresh (ThemeId::light, 1200, 760);
        wanted = songs::saveOf (fresh.proc);
    }
    Rig r (ThemeId::light, 1200, 760);
    auto& view = r.view();
    r.proc.loadStarterSound (sounds::StarterId::pad);
    r.settle();
    r.proc.editClip ("Start", twoNotes());
    view.openTab (MainView::macrosTab);
    view.setMode (4);
    r.editor->setKeysOn (true);
    r.proc.setPreview (true);
    r.proc.setStartMarker (4.0);
    r.proc.setRecArmed (true);
    r.settle();
    const auto before = songs::saveOf (r.proc);
    view.getResetButton().onClick();
    r.panel().getDoItButton().onClick();
    r.settle();
    const auto after = songs::saveOf (r.proc);
    check (after == wanted, fmt ("the project saves what a new instance with this window saves, byte for byte (%d bytes)", (int) after.getSize()));
    if (after != wanted)
    {
        StrandLockProcessor q;
        q.waitForSounds();
        songs::loadInto (q, wanted);
        const auto a = r.proc.getUiState(), b = q.getUiState();
        note (fmt ("now, and wanted: zoom %.4f %.4f, %.4f %.4f; scroll %.4f %.4f, %.4f %.4f; mode %d, %d; tab %s, %s; folded %d, %d; size %dx%d, %dx%d; strip %.4f %.4f, %.4f %.4f; scope %d, %d; copy %d, %d",
                   (double) a.zoomH, (double) a.zoomV, (double) b.zoomH, (double) b.zoomV, a.scrollBeat, (double) a.scrollRow, b.scrollBeat, (double) b.scrollRow, (int) a.mode, (int) b.mode,
                   a.tab.c_str(), b.tab.c_str(), (int) a.folded, (int) b.folded, (int) a.logicalWidth, (int) a.logicalHeight, (int) b.logicalWidth, (int) b.logicalHeight, a.stripViewA, a.stripViewB,
                   b.stripViewA, b.stripViewB, (int) a.scope, (int) b.scope, (int) a.copyMask, (int) b.copyMask));
    }
    check (! r.panel().isOpen() && view.getMode() == 1 && ! r.proc.isPreviewOn() && ! r.proc.getStartMarker().has_value() && ! r.proc.isRecArmed() && r.editor->isKeysOn() && r.proc.getDocument().rollState().selected.empty()
               && r.toast() == "Everything is back to how StrandLock starts. Undo brings it all back." && view.getStrip().headerText().startsWith ("Saw that opens up"),
           fmt ("the question is gone, Build is lit, Preview and Rec are off, the start marker is gone, Keys stays on; \"%s\"", r.toast().toRawUTF8()));
    view.getUndoButton().onClick();
    r.settle();
    check (songs::saveOf (r.proc) == before && view.getMode() == 4 && view.getOpenTab() == MainView::macrosTab && view.getStrip().headerText().startsWith ("Evolving pad"),
           "Undo: every byte is back, and the window shows the mode, the tab and the sound of before");
}

SL_TEST ("ui", lowestKeySaysSo)
{
    section ("Trigger notes from: the box and its menu say what C-2 is (7.14 decision 31)");

    Rig r;
    auto& strip = r.view().getPatternStrip();
    auto& box = strip.getZoneBox();
    const auto whole = box.getText();
    const int need = juce::GlyphArrangement::getStringWidthInt (r.editor->getLookAndFeel().getComboBoxFont (box), whole);
    check (whole == "C-2 (lowest C)" && box.getItemText (box.indexOfItemId (1)) == "C-2 (lowest C)" && box.getItemText (box.indexOfItemId (2)) == "C#-2" && strip.getSlotNote (0) == "C-2" && box.getWidth() >= need + 20,
           fmt ("at 1100 px \"%s\" (%d px for %d px of text); the slots keep the short name", whole.toRawUTF8(), box.getWidth(), need));
    check (box.getTooltip().contains ("C-2 is Cubase's name for the lowest key, MIDI note 0. It is four octaves below C2."), fmt ("the tooltip: \"%s\"", box.getTooltip().toRawUTF8()));

    Rig narrow (ThemeId::dark, 900, 560);
    auto& small = narrow.view().getPatternStrip();
    const auto text = small.getZoneBox().getText();
    check ((text == "C-2" || text == "C-2 (lowest C)") && small.getZoneBox().getRight() <= small.getWidth(),
           fmt ("at 900 px \"%s\", inside the strip", text.toRawUTF8()));
    const auto steps = narrow.proc.historySize();
    narrow.settle();
    check (narrow.proc.historySize() == steps, "showing the short word is no edit");
}

SL_TEST ("ui", deleteSaysWhat)
{
    section ("Backspace and Delete with Keys off, through the editor: what the toast says, one deletion a press, and Ctrl+Z after it (7.14, 21 and 23)");

    Rig r;
    r.proc.editClip ("Start", twoNotes());
    r.settle();
    auto& doc = r.proc.getDocument();
    const auto start = doc.current();
    const int ctrl = juce::ModifierKeys::commandModifier;

    const bool nothing = r.key (juce::KeyPress::backspaceKey) && doc.current() == start;
    r.editor->keyStateChanged (false);
    const bool notYet = ! r.key ('Z', ctrl);
    doc.setSelection ({ "a" }, std::string ("a"));
    const bool one = r.key (juce::KeyPress::backspaceKey) && doc.current()->notes.size() == 2;
    const auto first = r.toast();
    check (nothing && notYet && one && first == "Note deleted. Ctrl+Z brings it back.",
           fmt ("nothing selected: kept, nothing deleted, Ctrl+Z is Cubase's; a note: \"%s\"", first.toRawUTF8()));

    doc.setSelection ({ "b", "c" }, std::string ("b"));
    for (int i = 0; i < 5; ++i)   // still the same press
        (void) r.key (juce::KeyPress::backspaceKey);
    const bool held = doc.current()->notes.size() == 2;
    r.editor->keyStateChanged (false);
    (void) r.key (juce::KeyPress::deleteKey);
    const auto two = r.toast();
    check (held && doc.current()->notes.empty() && two == "2 notes deleted. Ctrl+Z brings them back.", fmt ("held it deletes no more; the next press: \"%s\"", two.toRawUTF8()));

    const bool undone = r.key ('Z', ctrl) && r.key ('Z', ctrl);
    r.settle();
    const bool whole = model::sameClip (*doc.current(), *start);
    const bool again = r.key ('Y', ctrl) && doc.current()->notes.size() == 2;
    const bool space = ! r.key (juce::KeyPress::spaceKey) && ! r.key (juce::KeyPress::spaceKey) && r.key ('Z', ctrl) && doc.current()->notes.size() == 3 && r.key ('Y', ctrl);
    const bool letter = ! r.key ('G'), gone = ! r.key ('Z', ctrl);
    check (undone && whole && again && space && letter && gone && doc.current()->notes.size() == 2,
           "Ctrl+Z twice brings all three back, Ctrl+Y redoes; Space twice changes nothing about that; after another key Ctrl+Z is Cubase's again");
}

SL_TEST ("ui", dropsFromCubase)
{
    section ("Drops: a clip dragged out of Cubase loads its file with the Region on exactly its piece, in one undo step (7.14 decision 28)");

    const auto file = toneOf ("M & tone.wav", 44100.0, 441000);
    const auto other = toneOf ("other.wav", 48000.0, 96000);
    struct Row
    {
        const char* what;
        juce::String text;
        std::int64_t from, to;
        juce::String toast;
        juce::String name;
    };
    const juce::String mine = file.getFileName(), dragged = " The Region is the part you dragged.";
    const auto address = juce::String ("file://") + (file.getFullPathName().startsWithChar ('/') ? "" : "/") + file.getFullPathName().replaceCharacter ('\\', '/').replace (" ", "%20");
    const Row rows[] = {
        { "a clip, in samples", sheet (clipText (file, "44100", "132301")), 44100, 132301, "Loaded " + mine + "." + dragged, mine },
        { "a short one, odd numbers", sheet (clipText (file, "123457", "124001")), 123457, 124001, "Loaded " + mine + "." + dragged, mine },
        { "in seconds", sheet (clipText (file, "1.5", "3.25")), 66150, 143325, "Loaded " + mine + "." + dragged, mine },
        { "a little over the end", sheet (clipText (file, "400001", "443000")), 400001, 441000, "Loaded " + mine + "." + dragged, mine },
        { "numbers that do not fit", sheet (clipText (file, "0", "9000000")), 0, 441000, "Loaded " + mine + ".", mine },
        { "no numbers", "<vst-xml><region filename=\"" + file.getFullPathName().replace ("&", "&amp;") + "\"/></vst-xml>", 0, 441000, "Loaded " + mine + ".", mine },
        { "three clips", sheet (clipText (other, "4800", "52800") + clipText (file, "0", "9999") + clipText (file, "9999", "19999")), 4800, 52800, "Loaded the first of 3 clips." + dragged, other.getFileName() },
        { "a joined clip", sheet ("<region type=\"join\"><name>Glue</name><segment><filename>" + other.getFullPathName() + "</filename><start>0</start><length>7000</length><fileOffset>1000</fileOffset></segment>"
                                  + "<segment><filename>" + file.getFullPathName().replace ("&", "&amp;") + "</filename><start>7000</start><length>7000</length></segment></region>"),
          1000, 8000, "Loaded the first piece of a clip that joins several files." + dragged, other.getFileName() },
        { "a path alone", file.getFullPathName(), 0, 441000, "Loaded " + mine, mine },
        { "a file: address", address, 0, 441000, "Loaded " + mine, mine },
    };
    int right = 0, n = 0;
    for (const auto& row : rows)
    {
        Rig r;
        const auto before = songs::saveOf (r.proc);
        const auto steps = r.proc.historySize();
        const int tab = r.view().getOpenTab();
        r.dropText (row.text);
        const auto sound = r.proc.getCurrentSound();
        const auto [from, to] = regionOf (r.proc);
        const bool loaded = sound != nullptr && ! sound->builtIn && juce::String (sound->name) == row.name && from == row.from && to == row.to;
        const bool step = r.proc.historySize() == steps + 1 && r.undoName() == ("Load " + row.name).toStdString();
        const bool says = r.toast() == row.toast && r.view().getOpenTab() == tab && ! r.panel().isOpen();
        const auto got = r.toast();
        r.proc.undo();
        r.settle();
        const bool ok = loaded && step && says && songs::saveOf (r.proc) == before;
        ++n;
        right += ok ? 1 : 0;
        if (! ok)
            note (fmt ("%s: %lld to %lld, %d undo steps \"%s\", \"%s\"", row.what, (long long) from, (long long) to, (int) (r.proc.historySize() - steps), r.undoName().c_str(), got.toRawUTF8()));
    }
    check (right == n && n == 10, fmt ("%d of %d: the file, its frames from and to, one undo step that takes every byte back, the toast", right, n));

    Rig r;
    r.editor->textDragEnter (sheet (clipText (file, "1", "999")), 5, 5);
    const auto over = r.view().getDropText();
    r.editor->textDragExit (sheet (clipText (file, "1", "999")));
    check (over == "Drop it to load the sound" && r.view().getDropText().isEmpty(), fmt ("while it is over the window: \"%s\"", over.toRawUTF8()));
}

SL_TEST ("ui", dropsLongFile)
{
    section ("Drops: a piece at minute 11 of a file of 12 minutes: the part of 10 minutes that is loaded holds it");

    const double rate = 8000.0;
    const auto file = toneOf ("twelve minutes.wav", rate, (std::int64_t) (720.0 * rate));
    const std::int64_t from = 660 * 8000 + 17, to = from + 4 * 8000 + 5;
    Rig r;
    r.dropText (sheet (clipText (file, juce::String (from), juce::String (to))));
    const auto sound = r.proc.getCurrentSound();
    const auto [a, b] = regionOf (r.proc);
    const auto loadedFrom = (std::int64_t) r.proc.getSampleRef().file.loadedStartFrame;
    check (sound != nullptr && ! sound->builtIn && a == from && b == to && sound->frames == 600 * 8000 && loadedFrom > 0 && loadedFrom + sound->frames <= 720 * 8000,
           fmt ("frames %lld to %lld (asked %lld to %lld); loaded are 10 minutes from frame %lld", (long long) a, (long long) b, (long long) from, (long long) to, (long long) loadedFrom));
    check (r.toast().startsWith ("Loaded twelve minutes.wav. The Region is the part you dragged. StrandLock loaded 10 minutes of the file, from "),
           fmt ("the toast: \"%s\"", r.toast().toRawUTF8()));

    // the project finds the same part again
    const auto saved = songs::saveOf (r.proc);
    StrandLockProcessor again;
    again.waitForSounds();
    songs::loadInto (again, saved);
    again.waitForSounds (120000);
    const auto [c, d] = regionOf (again);
    check (c == from && d == to, "a project saved with it opens with the same piece");

    // a piece in the first minutes keeps the start of the file
    Rig early;
    early.dropText (sheet (clipText (file, "80000", "160000")));
    const auto [e, f] = regionOf (early.proc);
    check (e == 80000 && f == 160000 && early.proc.getSampleRef().file.loadedStartFrame == 0, "a piece near the start loads the first 10 minutes");
}

SL_TEST ("ui", dropsThatCannot)
{
    section ("Drops that bring no sound say why, and what to do (7.14 decisions 29 and 30)");

    Rig r;
    auto& view = r.view();
    const auto sound = r.proc.getCurrentSound();
    const auto steps = r.proc.historySize();
    const int tab = view.getOpenTab();
    const auto untouched = [&] { return r.proc.getCurrentSound() == sound && r.proc.historySize() == steps; };

    // a sound of Cubase's own library, as a file and as text
    const juce::StringArray files { juce::String (kLibrarySound) };
    r.editor->fileDragEnter (files, 5, 5);
    const auto overFile = view.getDropText();
    r.editor->filesDropped (files, 5, 5);
    r.settle();
    const bool asFile = r.panel().isOpen() && r.panel().getMessage().title == kLockedTitle && r.panel().getMessage().lines.size() == 4 && ! r.panel().getDoItButton().isVisible()
                        && r.panel().getCloseButton().getButtonText() == "OK";
    r.panel().getCloseButton().onClick();
    const bool closes = ! r.panel().isOpen();
    r.editor->textDragEnter (kLibrarySound, 5, 5);
    const auto overText = view.getDropText();
    r.dropText (kLibrarySound);
    const bool asText = r.panel().isOpen() && r.panel().getMessage().title == kLockedTitle;
    (void) r.key (juce::KeyPress::escapeKey);
    r.dropText (sheet ("<region><name>Pad</name><filename>" + juce::String (kLibrarySound) + "</filename><start>0</start><end>90000</end></region>"));
    const bool inXml = r.panel().isOpen();
    check (asFile && closes && asText && inXml && untouched() && overFile == overText && overFile == "This sound is locked inside Cubase's library: drop it to see how to bring it in",
           fmt ("a library sound, as a file, as text and in the XML: the three steps; over the window \"%s\"", overFile.toRawUTF8()));
    const auto drops = r.proc.getDiag().snapshot().drops;
    check (drops.size() == 3 && drops[0].what == kLibrarySound && drops[0].bytes < 0, "the Diagnostics page has all three");

    // a good drop takes the help away again
    r.dropText (toneOf ("other.wav", 48000.0, 96000).getFullPathName());
    const bool helpGone = ! r.panel().isOpen() && r.proc.getCurrentSound() != sound;
    r.proc.undo();
    r.settle();
    check (helpGone, "a sound dropped after it closes the help");

    const auto stepsNow = r.proc.historySize();
    r.dropText (sheet ("<region><name>Part 7</name><start>0</start><end>9</end></region>"));
    const auto noFile = r.toast();
    const auto gone = folder().getChildFile ("gone for good.wav");
    r.dropText (sheet (clipText (gone, "0", "9000")));
    const auto notThere = r.toast();
    r.dropText (sheet ("<region><filename>only a name.wav</filename></region>"));
    const auto bare = r.toast();
    r.editor->filesDropped (juce::StringArray (gone.getFullPathName()), 5, 5);
    const auto goneFile = r.toast();
    check (noFile == "Cubase sent a clip without a file: Part 7" && notThere == "Cubase named a file that is not there: gone for good.wav"
               && bare == "Cubase named a file that is not there: only a name.wav" && goneFile == notThere && view.getOpenTab() == tab && r.proc.historySize() == stepsNow,
           fmt ("\"%s\"; \"%s\"; the Diagnostics page stays shut", noFile.toRawUTF8(), notThere.toRawUTF8()));

    // a text that is none of these: the Diagnostics page, and the whole of it in the report
    const auto odd = "Something new from Cubase " + juce::String::repeatedString ("0123456789 ", 600) + "the end";
    r.dropText (odd);
    check (view.getOpenTab() == MainView::diagTab && r.toast() == "Got text that names no sound: the Diagnostics page shows it", fmt ("anything else opens the Diagnostics page: \"%s\"", r.toast().toRawUTF8()));
    const auto report = r.proc.getDiag().reportText();
    check (report.contains (odd) && report.contains (kLibrarySound), fmt ("Copy report carries the whole text (%d characters)", odd.length()));
}

//==================================================================================================
namespace
{
    juce::Image question (ThemeId theme, int width, int height)
    {
        Rig r (theme, width, height);
        r.view().getResetButton().onClick();
        return r.picture();
    }

    juce::Image steps (ThemeId theme, int width, int height)
    {
        Rig r (theme, width, height);
        r.editor->filesDropped (juce::StringArray (juce::String (kLibrarySound)), 5, 5);
        r.settle();
        return r.picture();
    }

    juce::Image page (ThemeId theme, int width, int height)
    {
        Rig r (theme, width, height);
        r.proc.editClip ("Start", twoNotes());
        r.settle();
        return r.picture();
    }
}

SL_SNAPSHOT (t1c_question_dark)         { return question (ThemeId::dark, 1100, 680); }
SL_SNAPSHOT (t1c_question_light)        { return question (ThemeId::light, 1100, 680); }
SL_SNAPSHOT (t1c_question_narrow_light) { return question (ThemeId::light, 900, 560); }
SL_SNAPSHOT (t1c_steps_dark)            { return steps (ThemeId::dark, 1100, 680); }
SL_SNAPSHOT (t1c_steps_light)           { return steps (ThemeId::light, 1100, 680); }
SL_SNAPSHOT (t1c_steps_narrow_dark)     { return steps (ThemeId::dark, 900, 560); }
SL_SNAPSHOT (t1c_row_1100_dark)         { return page (ThemeId::dark, 1100, 680); }
SL_SNAPSHOT (t1c_row_1100_light)        { return page (ThemeId::light, 1100, 680); }
SL_SNAPSHOT (t1c_row_900_dark)          { return page (ThemeId::dark, 900, 560); }
SL_SNAPSHOT (t1c_row_900_light)         { return page (ThemeId::light, 900, 560); }
SL_SNAPSHOT (t1c_locked_overlay_dark)
{
    Rig r;
    r.editor->textDragEnter (kLibrarySound, 5, 5);   // the words over the window while such a drag is over it
    return r.picture();
}
