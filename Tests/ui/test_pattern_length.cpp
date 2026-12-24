// M9 R5: the Bars box of the pattern strip (ui/bank/PatternStrip), and the notes past the end of a pattern that was made shorter
// (model::pastTheEnd).
//   - patternLengthBox: 1 to 32 in four columns of eight; it follows the pattern on screen for every slot, Undo, Redo, a clip preset,
//     a kit and a loaded project; an older clip's 48 bars are shown too.
//   - patternLengthEdit: a change is one undo step, "Bars", and changes nothing but the length; a take ends as before a clip preset.
//   - patternLengthEmpty: an empty pattern takes a length, keeps it in the project, and still looks and reads as empty.
//   - patternLengthHides: the notes past a new, earlier end are kept and counted in a toast, and nothing draws, hits, selects or
//     changes them; back at the old length the clip is the same bytes.
//   - patternLengthSilent: they are silent, and they change nothing in the sound of the others (slides, pieces).
//   - patternLengthPlaying: a change while Cubase plays: the playhead stands where the song says before and after it.
//   - patternLengthDoubles: 8 bars, Select all, Duplicate fills bars 5 to 8.
//   - patternLengthFits and the m9_bars_* pictures.

#include "plugin/SongRig.h"
#include "support/Harness.h"

#include "PluginEditor.h"
#include "model/Bank.h"
#include "model/ClipCodec.h"
#include "model/ClipEdit.h"
#include "model/Glides.h"
#include "model/Presets.h"
#include "state/PresetFiles.h"
#include "support/Check.h"
#include "support/TestRegistry.h"
#include "ui/MainView.h"
#include "ui/bank/PatternStrip.h"
#include "ui/roll/BoxSelect.h"
#include "ui/roll/RollView.h"
#include "ui/roll/SelectionBar.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using ui::MainView;
    using ui::ThemeId;
    using ui::bank::PatternStrip;

    constexpr double kSr = 48000.0;
    constexpr juce::int64 kBeat = 24000;   // at 120 bpm

    model::Clip clipOf (int bars, const std::vector<model::Note>& notes)
    {
        auto c = model::newClip (bars);
        for (const auto& n : notes)
            c.notes.push_back (std::make_shared<const model::Note> (n));
        return c;
    }

    model::ClipPtr shared (model::Clip c) { return std::make_shared<const model::Clip> (std::move (c)); }

    struct Rig
    {
        StrandLockProcessor proc;
        harness::FakePlayHead head;
        std::unique_ptr<StrandLockEditor> editor;
        std::vector<juce::String> toasts;   // the strip's own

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
            view().setFolded (true);
            strip().onToast = [this] (const juce::String& text, int) { toasts.push_back (text); };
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
        juce::ComboBox& box() { return strip().getBarsBox(); }
        model::ClipPtr clip() const { return proc.getDocument().current(); }
        std::size_t selected() const { return proc.getDocument().rollState().selected.size(); }
        std::string undoName() const { return proc.undoLabel().value_or (""); }

        /** This bank as a project the host just loaded: Undo starts from here. */
        void open (const model::Bank& bank, int slot)
        {
            proc.getDocument().replaceBank (bank, slot);
            songs::loadInto (proc, songs::saveOf (proc));
            proc.waitForSounds (60000);
            editor->refreshNow();
        }

        /** Chooses a length in the box, as its menu does. */
        void choose (int bars)
        {
            box().setSelectedId (bars, juce::sendNotificationSync);
            editor->refreshNow();
        }

        /** The box after the page caught up with the document. */
        juce::String shows()
        {
            editor->refreshNow();
            return box().getText();
        }

        juce::Image draw()
        {
            editor->refreshNow();
            return editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.0f);
        }
    };

    std::array<float, params::kNumParams> plainValues (StrandLockProcessor& p)
    {
        std::array<float, params::kNumParams> v {};
        for (std::size_t i = 0; i < v.size(); ++i)
            v[i] = songs::plainOf (p, static_cast<params::P> (i));
        return v;
    }

    bool samePixels (const juce::Image& a, const juce::Image& b, juce::Rectangle<int> area)
    {
        if (a.getBounds() != b.getBounds() || area.isEmpty() || ! a.getBounds().contains (area))
            return false;
        const juce::Image::BitmapData pa (a, juce::Image::BitmapData::readOnly), pb (b, juce::Image::BitmapData::readOnly);
        for (int y = area.getY(); y < area.getBottom(); ++y)
            for (int x = area.getX(); x < area.getRight(); ++x)
                if (pa.getPixelColour (x, y) != pb.getPixelColour (x, y))
                    return false;
        return true;
    }

    /** Six notes in 4 bars: one that reaches over bar 2's end, and three that start after it. */
    model::Clip sixNotes()
    {
        return clipOf (4, { model::mkNote (60, 0, 2, "a"), model::mkNote (64, 4, 2, "b"), model::mkNote (67, 7, 2, "over"),
                            model::mkNote (62, 8, 1.5, "c"), model::mkNote (65, 10, 2, "d"), model::mkNote (69, 14, 2, "e") });
    }
}

//==================================================================================================
SL_TEST ("ui", patternLengthBox)
{
    section ("The Bars box: 1 to 32 in four columns of eight; it follows the pattern on screen, whatever brings it there");

    Rig r;
    {
        std::vector<int> ids, breaks;
        for (juce::PopupMenu::MenuItemIterator it (*r.box().getRootMenu()); it.next();)
        {
            const auto& item = it.getItem();
            ids.push_back (item.text == juce::String (item.itemID) ? item.itemID : -1);
            if (item.shouldBreakAfter)
                breaks.push_back (item.itemID);
        }
        bool inOrder = ids.size() == 32;
        for (std::size_t i = 0; inOrder && i < ids.size(); ++i)
            inOrder = ids[i] == (int) i + 1;
        check (inOrder && breaks == std::vector<int> { 8, 16, 24 }, fmt ("%d entries, 1 to 32 in order, in %d columns of eight", (int) ids.size(), (int) breaks.size() + 1));
        check (r.box().getTitle() == "Bars" && ! r.box().isTextEditable()
                   && r.box().getTooltip() == "How long this pattern is, 1 to 32 bars. Notes past the end are kept, and come back when you make it longer.",
               "its name for screen readers, its tooltip, and no typing");
    }

    // every slot has its own length; slot 7 is empty
    model::Bank bank;
    for (int i = 0; i < model::kBankSlots; ++i)
        if (i != 6)
            bank.slots[(std::size_t) i].clip = shared (clipOf (i == 15 ? 32 : 2 * i + 1, { model::mkNote (60, 0, 1, "n") }));
    r.open (bank, 0);
    int right = 0;
    for (int i = model::kBankSlots - 1; i >= 0; --i)
    {
        r.strip().select (i);
        right += r.shows() == juce::String (i == 6 ? 4 : i == 15 ? 32 : 2 * i + 1) ? 1 : 0;
    }
    check (right == 16, fmt ("%d of 16 slots show their own length (an empty one 4)", right));

    // Undo, Redo and a clip preset
    r.strip().select (2);
    r.choose (8);
    const auto chosen = r.shows();
    r.roll().undo();
    const auto undone = r.shows();
    r.roll().redo();
    const auto redone = r.shows();
    r.proc.loadClipPreset ("pluck-decay");
    const auto preset = r.shows();
    check (chosen == "8" && undone == "5" && redone == "8" && preset == "2",
           fmt ("chosen %s, Undo %s, Redo %s, the clip preset Pluck Decay %s", chosen.toRawUTF8(), undone.toRawUTF8(), redone.toRawUTF8(), preset.toRawUTF8()));

    // a kit
    r.choose (7);
    const bool saved = r.proc.saveKit ("bars box", StrandLockProcessor::PresetKeep::automatic) && r.proc.waitForPresetSaves (60000);
    r.choose (3);
    const auto between = r.shows();
    const bool asked = r.proc.loadKitFile (state::presetFile (state::PresetKind::kit, "bars box")) != 0;
    r.proc.waitForSounds (60000);
    r.strip().select (2);
    check (saved && between == "3" && asked && r.shows() == "7", fmt ("a kit brings its lengths: %s, then %s", between.toRawUTF8(), r.shows().toRawUTF8()));

    // a loaded project, also a length the menu does not have
    for (const int bars : { 1, 7, 32, 48 })
    {
        auto c = sixNotes();
        c.bars = bars;
        r.proc.editClip ("length", std::move (c));
        const auto want = model::encodeClip (*r.clip());
        const auto blob = songs::saveOf (r.proc);
        Rig other;
        const auto fresh = other.shows();
        songs::loadInto (other.proc, blob);
        other.proc.waitForSounds (60000);
        check (fresh == "4" && other.shows() == juce::String (bars) && other.clip()->bars == bars && model::encodeClip (*other.clip()) == want,
               fmt ("%d bars saved and loaded: the box says %s, and the clip is the same bytes", bars, other.shows().toRawUTF8()));
    }
}

//==================================================================================================
SL_TEST ("ui", patternLengthEdit)
{
    section ("Bars is one undo step that changes the length of the pattern on screen and nothing else; a take ends as before a clip preset");

    Rig r;
    auto c = sixNotes();
    c.tieAcrossLoop = false;
    c.offsetBeats = 0.5;
    model::Bank bank = model::bankOf (shared (*model::loadClipPreset ("bloom")));
    bank.slots[3] = { "Refrain", shared (std::move (c)) };
    r.open (bank, 3);
    r.editor->refreshNow();
    const auto before = r.clip();
    const auto other = r.proc.getDocument().bank().slots[0].clip;
    const auto values = plainValues (r.proc);
    const auto steps = r.proc.historySize();
    r.choose (8);
    auto back = *r.clip();
    const int now = back.bars;
    back.bars = before->bars;
    const auto after = r.proc.getDocument().bank();
    check (now == 8 && model::encodeClip (back) == model::encodeClip (*before) && after.slots[0].clip == other && after.slots[3].name == "Refrain"
               && std::memcmp (values.data(), plainValues (r.proc).data(), sizeof (values)) == 0,
           "4 to 8 bars: the clip but for its length is the same bytes, and so are the name, the other pattern and every parameter");
    check (r.proc.historySize() == steps + 1 && r.undoName() == "Bars" && r.toasts.empty(), fmt ("one undo step, \"%s\", and no toast", r.undoName().c_str()));
    r.strip().setBars (8);
    check (r.proc.historySize() == steps + 1, "the same length again is no step");
    r.roll().undo();
    check (model::encodeClip (*r.clip()) == model::encodeClip (*before), "Undo brings the old length back, byte for byte");

    // a take that is running, then the box or a clip preset
    const auto take = [] (bool withBox, std::vector<std::string>& labels)
    {
        Rig q;
        q.proc.editClip ("start", clipOf (4, { model::mkNote (48, 12, 1, "old") }));
        q.proc.setRecArmed (true);
        q.proc.waitForSnapshot();
        int block = 0;
        harness::render (q.proc, kSr, 6 * kBeat, harness::fixedBlocks (256), { harness::noteOn (kBeat, 60, 100), harness::noteOff (2 * kBeat, 60) }, 256,
                         [&] (juce::int64 start, int)
                         {
                             if (++block % 8 == 0)
                                 q.proc.hearAudioThread();
                             q.head.info.setPpqPosition ((double) start / (double) kBeat);
                             if (start / 256 == 4 * kBeat / 256)
                             {
                                 if (withBox)
                                     q.choose (8);
                                 else
                                     q.proc.loadClipPreset ("bloom");
                             }
                         });
        const bool armed = q.proc.isRecArmed();
        while (q.proc.canUndo())
        {
            labels.push_back (q.undoName());
            q.proc.undo();
        }
        return armed;
    };
    std::vector<std::string> box, preset;
    const bool armedBox = take (true, box), armedPreset = take (false, preset);
    const auto at = [] (const std::vector<std::string>& v, const std::string& label) { return std::find (v.begin(), v.end(), label) - v.begin(); };
    const auto iBox = at (box, "Bars");
    check (box.size() == preset.size() && box.size() >= 3 && iBox < (std::ptrdiff_t) box.size() - 1 && preset[(std::size_t) iBox].rfind ("Clip preset", 0) == 0
               && std::equal (box.begin() + iBox + 1, box.end(), preset.begin() + iBox + 1) && armedBox == armedPreset,
           fmt ("in a take: %d steps with the box and %d with a clip preset, the take's own step (\"%s\") before it both times; Rec stays as it was", (int) box.size(), (int) preset.size(),
                iBox + 1 < (std::ptrdiff_t) box.size() ? box[(std::size_t) iBox + 1].c_str() : ""));
}

//==================================================================================================
SL_TEST ("ui", patternLengthEmpty)
{
    section ("An empty pattern takes a length: used, saved and loaded, and it still looks and reads as empty");

    Rig r;
    model::Bank bank = model::bankOf (shared (sixNotes()));
    r.open (bank, 4);
    const auto plain = r.draw();
    const auto slot = r.view().getLocalArea (&r.strip().getSlot (4), r.strip().getSlot (4).getLocalBounds());
    const auto steps = r.proc.historySize();
    r.strip().setBars (4);
    const bool untouched = ! r.proc.getDocument().bank().slots[4].used() && r.proc.historySize() == steps;
    r.choose (6);
    const auto drawn = r.draw();
    const auto held = r.proc.getDocument().bank().slots[4];
    check (untouched && held.used() && held.clip->bars == 6 && held.clip->notes.empty() && r.proc.historySize() == steps + 1 && r.undoName() == "Bars",
           "4 on an empty pattern changes nothing; 6 makes it a pattern of 6 bars without notes, one step");
    check (samePixels (plain, drawn, slot) && r.strip().getStatusText() == "Pattern 5 (empty)" && r.strip().slotText (4, false).startsWith ("Pattern 5 is empty, 6 bars long. ")
               && ! r.strip().isSlotLit (4),
           fmt ("its slot is drawn as before, the line says \"%s\", the hint \"%s\"", r.strip().getStatusText().toRawUTF8(), r.strip().slotText (4, false).toRawUTF8()));

    // control: with a note it looks and reads as a pattern
    const auto blob = songs::saveOf (r.proc);
    r.proc.editClip ("Draw", clipOf (6, { model::mkNote (60, 0, 1, "x") }));
    check (! samePixels (plain, r.draw(), slot) && r.strip().getStatusText() == "Pattern 5" && r.shows() == "6", "a note drawn there makes it a pattern to see, still 6 bars long");

    Rig other;
    songs::loadInto (other.proc, blob);
    other.proc.waitForSounds (60000);
    const auto loaded = other.proc.getDocument().bank().slots[4];
    check (other.shows() == "6" && loaded.used() && loaded.clip->bars == 6 && loaded.clip->notes.empty() && other.strip().getStatusText() == "Pattern 5 (empty)",
           "saved and loaded: 6 bars, no notes, empty to look at");

    // the first pattern is saved in a place of its own
    other.open ({}, 0);
    other.choose (12);
    Rig third;
    songs::loadInto (third.proc, songs::saveOf (other.proc));
    third.proc.waitForSounds (60000);
    check (third.shows() == "12" && third.clip()->notes.empty() && third.strip().getStatusText() == "Pattern 1 (empty)", "an empty first pattern keeps its 12 bars too");
}

//==================================================================================================
SL_TEST ("ui", patternLengthHides)
{
    section ("Notes past a new, earlier end: kept and counted, but not drawn, hit, selected or changed; longer again, the same bytes");

    Rig r;
    auto& doc = r.proc.getDocument();
    r.proc.editClip ("six", sixNotes());
    r.roll().edited();
    const auto before = model::encodeClip (*r.clip());
    const auto geoAt = [&r] (const char* id)
    {
        for (const auto& n : r.clip()->notes)
            if (n->id == id)
                return r.roll().getGeometry().hitNote (*r.clip(), {}, (n->s + 0.5) * r.roll().getGeometry().beatWidth(), r.roll().getGeometry().cy (n->p)) != nullptr;
        return false;
    };
    const auto boxed = [&r] { return ui::roll::notesInBox (r.roll().getGeometry(), *r.clip(), false, ui::roll::SelectBox::between (0.0, 0.0, 1.0e6, 1.0e6)).size(); };
    const bool hit4 = geoAt ("c") && geoAt ("e");
    const auto boxed4 = boxed();
    r.roll().selectAll();
    const auto all4 = r.selected();
    doc.setSelection ({ "b", "d" }, std::string ("d"));

    r.choose (2);
    check (r.toasts.size() == 1 && r.toasts[0] == "3 notes past bar 2 are kept. Make the pattern longer to see them again.",
           fmt ("4 to 2 bars says \"%s\"", r.toasts.empty() ? "" : r.toasts[0].toRawUTF8()));
    const auto st = doc.rollState();
    check (r.clip()->notes.size() == 6 && st.selected == std::vector<std::string> { "b" } && st.primary == "b", "all six notes are kept; the selected note that went out of sight is let go");
    check (hit4 && ! geoAt ("c") && ! geoAt ("e") && geoAt ("b") && boxed4 == 6 && boxed() == 3, fmt ("a press and a box find only what is in sight (%d of 6)", (int) boxed()));

    // drawn: the same picture as the clip without them, and another one than with one of them in sight
    r.roll().clearSelection();
    const auto area = r.view().getRollArea();
    const auto hidden = r.draw();
    model::Clip only = clipOf (2, { model::mkNote (60, 0, 2, "a"), model::mkNote (64, 4, 2, "b"), model::mkNote (67, 7, 2, "over") });
    r.proc.editClip ("without", only);
    const auto without = r.draw();
    only.notes.push_back (std::make_shared<const model::Note> (model::mkNote (62, 7.5, 0.25, "extra")));
    r.proc.editClip ("one more", only);
    const auto oneMore = r.draw();
    r.proc.undo();
    r.proc.undo();
    r.editor->refreshNow();
    check (samePixels (hidden, without, area) && ! samePixels (hidden, oneMore, area), "the roll is drawn exactly as if the pattern held only the three notes in sight");

    // Select all, Delete, a recipe with nothing selected, Clear all
    r.roll().selectAll();
    const auto all2 = r.selected();
    const auto recipeOn = r.roll().getTools().recipeIds();
    r.roll().clearSelection();
    const auto recipeNone = r.roll().getTools().recipeIds();
    r.roll().selectAll();
    r.roll().deleteSelection();
    const auto left = r.clip()->notes.size();
    const bool rest = std::all_of (r.clip()->notes.begin(), r.clip()->notes.end(), [] (const model::NotePtr& n) { return n->s >= 8.0; });
    r.roll().undo();
    check (all4 == 6 && all2 == 3 && left == 3 && rest, fmt ("Select all takes %d notes at 4 bars and %d at 2; Delete then leaves the %d out of sight", (int) all4, (int) all2, (int) left));
    check (! recipeOn.isAll() && recipeOn.list().size() == 3 && ! recipeNone.isAll() && recipeNone.list().size() == 3, "a recipe changes no note out of sight either");
    r.roll().clearAll();
    const bool cleared = r.clip()->notes.empty();
    r.roll().undo();
    check (cleared && r.clip()->notes.size() == 6, "Clear all clears everything");

    r.toasts.clear();
    r.choose (4);
    check (model::encodeClip (*r.clip()) == before && r.toasts.empty() && r.roll().getTools().recipeIds().isAll(), "back to 4 bars: the same bytes as before, and nothing to say");
    r.choose (3);
    check (r.toasts.size() == 1 && r.toasts[0] == "1 note past bar 3 is kept. Make the pattern longer to see it again.", fmt ("one note: \"%s\"", r.toasts.empty() ? "" : r.toasts[0].toRawUTF8()));

    // Undo and Redo: a note selected at 4 bars is let go when Redo hides it
    r.roll().undo();
    doc.setSelection ({ "e" }, std::string ("e"));
    r.roll().redo();
    check (r.clip()->bars == 3 && r.selected() == 0, "Redo of the shorter length lets go of the note it hides");

    // a slider that pushes a selected note over the end (Humanize) keeps its selection, and the note is still there to take back
    r.roll().undo();
    doc.setSelection ({ "e" }, std::string ("e"));
    auto pushed = *r.clip();
    auto moved = sixNotes().notes.back();
    auto late = std::make_shared<model::Note> (*moved);
    late->s = 16.01;
    pushed.notes.back() = late;
    r.proc.editClip ("Humanize", std::move (pushed));
    const bool kept = r.selected() == 1 && doc.rollState().selected[0] == "e";
    r.roll().clearSelection();
    r.roll().selectAll();
    check (kept && r.selected() == 5, "a selected note pushed over the end stays selected; let go, it is out of reach");
}

//==================================================================================================
namespace
{
    enum class Hidden { asIs, without };

    /** Two bars to the notes' ears: a chord that ends on bar 2's end, where notes out of sight begin: other pitches to slide to, a
        piece (Restart), a link into them and one out of them. */
    model::Clip songClip (int bars, bool tie, Hidden what)
    {
        std::vector<model::Note> notes { model::mkNote (55, 0, 1, "start"), model::mkNote (60, 6, 2, "end"), model::mkNote (50, 3, 2, "linked") };
        if (what == Hidden::asIs)
        {
            notes[2].glideTo = "far";
            notes.push_back (model::mkNote (67, 8, 2, "next"));
            auto piece = model::mkNote (60, 8, 0.25, "piece");
            piece.sample.restart = true;
            notes.push_back (piece);
            auto back = model::mkNote (62, 12, 2, "far");
            back.glideTo = "start";
            notes.push_back (back);
        }
        auto c = clipOf (bars, notes);
        c.tieAcrossLoop = tie;
        return c;
    }

    harness::Rendered renderClip (model::Clip clip, int glideMode)
    {
        StrandLockProcessor p;
        harness::FakePlayHead head;
        p.waitForSounds();
        songs::setPlain (p, params::P::glideMode, (float) glideMode);
        p.editClip ("song", std::move (clip));
        head.info.setBpm (120.0);
        head.info.setIsPlaying (true);
        p.setPlayHead (&head);
        p.waitForSnapshot();
        auto out = harness::render (p, kSr, 20 * kBeat, harness::fixedBlocks (256), {}, 256, [&head] (juce::int64 start, int) { head.info.setPpqPosition ((double) start / (double) kBeat); });
        p.setPlayHead (nullptr);
        p.releaseResources();
        return out;
    }

    bool sameSound (const harness::Rendered& a, const harness::Rendered& b)
    {
        return ! a.left.empty() && a.left.size() == b.left.size() && a.right.size() == b.right.size()
            && std::memcmp (a.left.data(), b.left.data(), a.left.size() * sizeof (float)) == 0
            && std::memcmp (a.right.data(), b.right.data(), a.right.size() * sizeof (float)) == 0;
    }

    double peakOf (const std::vector<float>& x)
    {
        double peak = 0.0;
        for (const float v : x)
            peak = std::max (peak, std::abs ((double) v));
        return peak;
    }
}

SL_TEST ("ui", patternLengthSilent)
{
    section ("Notes past the end are silent, and no slide or piece of the others hears them: the sound is that of the pattern without them, bit for bit");

    // the rules, in the model
    for (const bool tie : { true, false })
    {
        core::Inst inst = core::defaultInst();
        inst.glideMode = core::GlideMode::always;
        const auto with = model::computeGlides (songClip (2, tie, Hidden::asIs), inst), plain = model::computeGlides (songClip (2, tie, Hidden::without), inst);
        const auto longer = model::computeGlides (songClip (4, tie, Hidden::asIs), inst);
        bool same = with.size() == plain.size();
        for (std::size_t i = 0; same && i < with.size(); ++i)
            same = with[i].first == plain[i].first && with[i].second.toId == plain[i].second.toId && std::abs (with[i].second.d - plain[i].second.d) < 1e-12;
        const auto* end = longer.find ("end");
        const auto* linked = longer.find ("linked");
        check (same && end != nullptr && linked != nullptr && linked->toId == "far",
               fmt ("tie %s: %d slides at 2 bars, the same as without the notes; at 4 bars \"end\" and \"linked\" slide into them", tie ? "on" : "off", (int) with.size()));
    }
    auto once = songClip (2, true, Hidden::asIs);
    once.loop = false;
    check (model::notesPastTheEnd (songClip (2, true, Hidden::asIs)) == 3 && model::notesPastTheEnd (songClip (4, true, Hidden::asIs)) == 0 && model::notesPastTheEnd (once) == 0,
           "3 notes are past the end at 2 bars, none at 4, and none in a clip that does not go round (they play there)");

    int same = 0, cases = 0;
    for (const bool tie : { true, false })
        for (const int glideMode : { 1, 2 })
        {
            const auto with = renderClip (songClip (2, tie, Hidden::asIs), glideMode), plain = renderClip (songClip (2, tie, Hidden::without), glideMode);
            ++cases;
            const bool good = sameSound (with, plain) && peakOf (with.left) > 0.01;
            same += good ? 1 : 0;
            if (! good)
                note (fmt ("tie %d, Auto Slide %d: peaks %.4f and %.4f", tie ? 1 : 0, glideMode, peakOf (with.left), peakOf (plain.left)));
        }
    const auto four = renderClip (songClip (4, true, Hidden::asIs), 1), two = renderClip (songClip (2, true, Hidden::asIs), 1);
    check (same == 4 && cases == 4 && ! sameSound (four, two), fmt ("%d of %d songs of two and a half passes sound as if the notes were not there; at 4 bars they are heard", same, cases));
}

//==================================================================================================
SL_TEST ("ui", patternLengthPlaying)
{
    section ("A new length while Cubase plays: nothing stops, and the playhead stands where the song says before and after it");

    Rig r;
    r.proc.editClip ("song", sixNotes());
    r.editor->refreshNow();
    r.proc.waitForSnapshot();

    struct Change { int atBeat, bars; };
    const Change changes[] = { { 18, 8 }, { 27, 2 }, { 38, 3 } };
    int bars = 4, seen = 0, wrong = 0, moved = 0;
    double lastChange = 0.0;
    std::size_t next = 0;
    const auto sound = harness::render (r.proc, kSr, 50 * kBeat, harness::fixedBlocks (256), {}, 256, [&] (juce::int64 start, int)
    {
        const double beat = (double) start / (double) kBeat;
        if (next < std::size (changes) && beat >= (double) changes[next].atBeat)
        {
            const double wasAt = std::fmod (beat, 4.0 * bars);
            bars = changes[next++].bars;
            r.choose (bars);
            r.proc.waitForSnapshot();
            lastChange = beat;
            moved += std::abs (std::fmod (beat, 4.0 * bars) - wasAt) > 0.5 ? 1 : 0;   // the two lengths put the playhead in two places
        }
        else if (start % (256 * 40) == 0 && beat > lastChange + 0.25)
        {
            r.editor->refreshNow();
            const auto at = r.roll().getPlayhead();
            const double want = std::fmod (beat, 4.0 * bars), length = 4.0 * bars;
            double off = at ? std::abs (*at - want) : 100.0;
            off = std::min (off, std::abs (length - off));   // just before or after the loop point
            ++seen;
            if (off > 0.1)
            {
                ++wrong;
                note (fmt ("song beat %.3f at %d bars: the playhead is at %.3f, wanted %.3f", beat, bars, at.value_or (-1.0), want));
            }
        }
        r.head.info.setPpqPosition (beat);
    });
    check (next == 3 && moved == 3 && seen > 80 && wrong == 0, fmt ("4, 8, 2 and 3 bars in one song: %d looks at the playhead, %d of them off by more than a tenth of a beat", seen, wrong));

    // it goes on sounding: every stretch of 8 beats after a change has something to hear
    int heard = 0;
    for (const auto& c : changes)
    {
        const auto from = sound.left.begin() + (std::ptrdiff_t) (c.atBeat * kBeat);
        heard += peakOf (std::vector<float> (from, from + (std::ptrdiff_t) (9 * kBeat))) > 0.01 ? 1 : 0;
    }
    check (heard == 3 && r.clip()->notes.size() == 6, fmt ("the pattern plays on after %d of 3 changes", heard));
}

//==================================================================================================
SL_TEST ("ui", patternLengthDoubles)
{
    section ("The musician's way to double a pattern: 8 bars, Select all, Duplicate fills bars 5 to 8");

    Rig r;
    r.proc.editClip ("demo", *model::loadClipPreset ("strand-demo"));
    r.roll().edited();
    const auto notes = r.clip()->notes;
    r.roll().selectAll();
    r.roll().duplicate();
    const auto refused = r.view().getToastText();
    const bool none = r.clip()->notes.size() == notes.size();
    r.choose (8);
    r.roll().selectAll();
    r.roll().duplicate();
    r.editor->refreshNow();
    const auto now = r.clip()->notes;
    int copies = 0;
    for (const auto& n : notes)
        copies += std::any_of (now.begin(), now.end(), [&n] (const model::NotePtr& m)
                  { return std::abs (m->s - n->s - 16.0) < 1e-9 && std::abs (m->p - n->p) < 1e-9 && std::abs (m->l - n->l) < 1e-9; }) ? 1 : 0;
    check (none && refused == "No room after the selection: add bars first", fmt ("at 4 bars there is no room (\"%s\")", refused.toRawUTF8()));
    check (now.size() == 2 * notes.size() && copies == (int) notes.size() && r.selected() == notes.size() && model::notesPastTheEnd (*r.clip()) == 0,
           fmt ("at 8 bars %d of the demo's %d notes have a copy 4 bars later, and the copies are selected", copies, (int) notes.size()));
}

//==================================================================================================
namespace
{
    const char* const kLongName = "The long refrain with everything in it";

    void fillStrip (Rig& r, bool triggered)
    {
        auto b = model::bankOf (shared (*model::loadClipPreset ("legato-lead")));
        b.slots[0].name = "Verse";
        b.slots[1] = { kLongName, shared (*model::loadClipPreset ("strand-demo")) };
        r.proc.getDocument().replaceBank (b, 1);
        r.proc.setBankPlay (triggered ? model::BankPlay::triggered : model::BankPlay::followSong);
        r.editor->refreshNow();
    }

    /** Draws the open menu under its box, as JUCE's PopupMenu draws a combo box's menu with column breaks (its own look and feel
        calls). Returns where, in the editor; empty when it does not fit there. */
    juce::Rectangle<int> paintMenuOpen (juce::Image& image, Rig& r, int hoverId)
    {
        auto& box = r.box();
        auto& lf = box.getLookAndFeel();
        juce::Label label;
        label.setSize (juce::jmax (1, box.getWidth() - 24), juce::jmax (1, box.getHeight() - 2));
        const auto options = lf.getOptionsForComboBoxPopupMenu (box, label);
        juce::PopupMenu menu (*box.getRootMenu());

        struct Item { juce::PopupMenu::Item item; juce::Rectangle<int> area; };
        std::vector<Item> items;
        const int border = lf.getPopupMenuBorderSizeWithOptions (options);
        int x = border, y = border, columnWidth = 0, bottom = 0;
        std::size_t columnStart = 0;
        for (juce::PopupMenu::MenuItemIterator it (menu); it.next();)
        {
            auto item = it.getItem();
            item.isTicked = item.itemID == box.getSelectedId();
            int w = 0, h = 0;
            lf.getIdealPopupMenuItemSizeWithOptions (item.text, item.isSeparator, options.getStandardItemHeight(), w, h, options);
            columnWidth = juce::jmax (columnWidth, w);
            items.push_back ({ item, { x, y, 0, h } });
            y += h;
            bottom = juce::jmax (bottom, y);
            if (item.shouldBreakAfter || item.itemID == StrandLockProcessor::kMostBars)
            {
                for (; columnStart < items.size(); ++columnStart)
                    items[columnStart].area.setWidth (columnWidth);
                x += columnWidth + 2 * border;
                y = border;
                columnWidth = 0;
            }
        }
        const auto boxArea = r.editor->getLocalArea (&box, box.getLocalBounds());
        const juce::Rectangle<int> area (juce::jmin (boxArea.getX(), image.getWidth() - x - 6), boxArea.getBottom(), x, bottom + border);
        if (! image.getBounds().contains (area))
            return {};
        juce::Graphics g (image);
        g.setOrigin (area.getTopLeft());
        g.reduceClipRegion (0, 0, area.getWidth(), area.getHeight());
        lf.drawPopupMenuBackgroundWithOptions (g, area.getWidth(), area.getHeight(), options);
        for (const auto& i : items)
            lf.drawPopupMenuItemWithOptions (g, i.area, i.item.itemID == hoverId, i.item, options);
        return area;
    }

    juce::Image shootStrip (ThemeId theme, int width, int height, int percent, bool triggered)
    {
        Rig r (theme, width, height, percent);
        fillStrip (r, triggered);
        return r.draw();
    }

    juce::Image shootMenu (ThemeId theme)
    {
        Rig r (theme);
        fillStrip (r, true);
        auto image = r.draw();
        paintMenuOpen (image, r, 8);
        return image;
    }

    juce::Image shootShorter()
    {
        Rig r;
        r.proc.editClip ("demo", *model::loadClipPreset ("strand-demo"));
        r.roll().edited();
        r.strip().onToast = [&r] (const juce::String& text, int ms) { r.view().showToast (text, ms); };
        r.choose (2);
        return r.draw();
    }
}

SL_TEST ("ui", patternLengthFits)
{
    section ("The strip's second row with Bars at its right end: 900 and 1100 px, 100 and 200 %, a long name, Follow song and Triggered");

    struct Size { int width, height, percent; };
    for (const Size s : { Size { 900, 560, 100 }, Size { 1100, 680, 100 }, Size { 900, 560, 200 }, Size { 1100, 680, 200 } })
        for (const bool triggered : { false, true })
        {
            Rig r (ThemeId::dark, s.width, s.height, s.percent);
            fillStrip (r, triggered);
            auto& strip = r.strip();
            const auto zone = strip.getZoneBox().getBounds(), name = strip.getStatus().getBounds(), label = strip.getBarsLabel().getBounds(), box = r.box().getBounds();
            const bool order = zone.getRight() < name.getX() && name.getRight() < label.getX() && label.getRight() < box.getX() && box.getRight() == strip.getWidth() - 8;
            const bool whole = zone.getWidth() == (s.width > 900 ? 112 : 62) && label.getWidth() >= strip.getBarsLabel().preferredWidth() && box.getWidth() >= 40
                            && box.getHeight() == zone.getHeight() && box.getY() == zone.getY() && strip.getLocalBounds().contains (box);
            const auto number = ui::Theme::textWidth (ui::Theme::px (11.0f, true), "32");
            const bool longName = strip.getStatusText() == "Pattern 2, " + juce::String (kLongName) && strip.getStatus().isVisible() && name.getWidth() >= 60
                               && (s.width > 900 || name.getWidth() < strip.getStatus().preferredWidth());
            check (order && whole && longName && strip.getBarsLabel().isVisible() && r.box().isVisible() && number <= (float) (box.getWidth() - 24 - 10),
                   fmt ("%d x %d at %d %%, %s: trigger notes to %d, the name %d..%d (all of it needs %d), BARS %d..%d, the box %d..%d of %d", s.width, s.height, s.percent,
                        triggered ? "Triggered" : "Follow song", zone.getRight(), name.getX(), name.getRight(), strip.getStatus().preferredWidth(), label.getX(), label.getRight(), box.getX(),
                        box.getRight(), strip.getWidth()));

            // "Pattern 1" is shorter than the least a cut name gets, and is shown whole
            r.proc.getDocument().replaceBank (model::bankOf (shared (sixNotes())), 0);
            r.editor->refreshNow();
            check (strip.getStatusText() == "Pattern 1" && strip.getStatus().isVisible() && strip.getStatus().getWidth() == strip.getStatus().preferredWidth()
                       && strip.getStatus().getRight() < strip.getBarsLabel().getX(),
                   fmt ("a short name stands there whole, %d px", strip.getStatus().getWidth()));
        }

    for (const auto theme : { ThemeId::dark, ThemeId::light })
    {
        Rig r (theme, 900, 560);
        fillStrip (r, true);
        auto image = r.draw();
        const auto plain = image.createCopy();
        const auto area = paintMenuOpen (image, r, 8);
        check (area.getWidth() > area.getHeight() / 2 && ! samePixels (image, plain, area), fmt ("the open menu fits the smallest window: %d x %d px", area.getWidth(), area.getHeight()));
    }
}

SL_SNAPSHOT (m9_bars_strip_dark)       { return shootStrip (ThemeId::dark, 1100, 680, 100, true); }
SL_SNAPSHOT (m9_bars_strip_light)      { return shootStrip (ThemeId::light, 1100, 680, 100, false); }
SL_SNAPSHOT (m9_bars_narrow_dark)      { return shootStrip (ThemeId::dark, 900, 560, 100, true); }
SL_SNAPSHOT (m9_bars_narrow_light)     { return shootStrip (ThemeId::light, 900, 560, 100, true); }
SL_SNAPSHOT (m9_bars_narrow_dark_200)  { return shootStrip (ThemeId::dark, 900, 560, 200, true); }
SL_SNAPSHOT (m9_bars_menu_dark)        { return shootMenu (ThemeId::dark); }
SL_SNAPSHOT (m9_bars_menu_light)       { return shootMenu (ThemeId::light); }
SL_SNAPSHOT (m9_bars_shorter_dark)     { return shootShorter(); }
