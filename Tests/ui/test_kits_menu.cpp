// M8.5 P2 on screen:
//   - kitsMenu (ui): the third preset menu beside Clip presets; it lists the person's kits alone; a click loads one as one undo
//     step; the cross asks first; a dropped .slkit loads; the save box with its Link only switch and the 20-50 MB question's words.
//   - dividePanelCountsTheBank (ui): the Divide panel warns past the notes the other patterns leave.
//   - kitPictures (ui) and the m85_kit_* pictures: the menu and the save box, dark and light, and in the narrow window.

#include "plugin/SongRig.h"

#include "PluginEditor.h"
#include "model/Bank.h"
#include "model/Presets.h"
#include "state/PresetFiles.h"
#include "support/Check.h"
#include "support/TestRegistry.h"
#include "ui/MainView.h"
#include "ui/PresetMenus.h"
#include "ui/roll/RollView.h"
#include "ui/roll/SelectionBar.h"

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
    using ui::roll::MenuItem;

    const char* const kSaveKit = "Save the whole instrument as my kit\xe2\x80\xa6";

    struct Rig
    {
        StrandLockProcessor proc;
        std::unique_ptr<StrandLockEditor> editor;

        explicit Rig (ThemeId theme = ThemeId::dark, int width = 1100, int height = 680)
        {
            proc.waitForSounds();
            auto& s = proc.getUserSettings();
            s.setTheme (theme);
            s.setUiScalePercent (100);
            s.setKeysDefault (false);
            editor = std::make_unique<StrandLockEditor> (proc);
            editor->setLogicalSize (width, height);
            settle();
        }

        ~Rig()
        {
            editor.reset();
            proc.getUserSettings().setTheme (state::Theme::dark);
        }

        Rig (const Rig&) = delete;
        Rig& operator= (const Rig&) = delete;

        MainView& view() { return editor->getView(); }
        ui::roll::RollView& roll() { return view().getRoll(); }
        ui::PresetSaveBox& box() { return view().getPresetMenus().getSaveBox(); }
        juce::Component& button() { return view().getKitsButton(); }
        void openMenu() { view().getKitsButton().onClick(); }

        void settle()
        {
            proc.waitForSounds (60000);
            proc.waitForPresetSaves (60000);
            editor->refreshNow();
            editor->refreshNow();
        }

        void choose (const MenuItem* item)
        {
            if (item != nullptr)
            {
                const MenuItem copy = *item;
                roll().chooseMenuItem (copy);
            }
            settle();
        }

        /** The item, or the row's button beside this label (at 0 the label's own). */
        const MenuItem* item (const std::string& label, std::size_t beside = 0)
        {
            for (const auto& m : roll().getMenu())
            {
                if (m.label == label)
                    return &m;
                for (std::size_t i = 0; i < m.row.size(); ++i)
                    if (m.row[i].label == label && i + beside < m.row.size())
                        return &m.row[i + beside];
            }
            return nullptr;
        }
    };

    juce::File smallSound()
    {
        static const juce::File file = []
        {
            const auto f = songs::tempFolder ("kits-menu").getChildFile ("a tone.wav");
            songs::writeWav16 (f, 1, 44100.0, 3 * 44100, [] (std::int64_t start, int count, float* const* o)
            {
                for (int i = 0; i < count; ++i)
                    o[0][i] = 0.3f * (float) std::sin (2.0 * 3.141592653589793 * 220.0 * (double) (start + i) / 44100.0);
            });
            return f;
        }();
        return file;
    }

    /** Three patterns, the second selected. */
    void fillBank (StrandLockProcessor& p)
    {
        const auto clip = [] (const char* id) { return std::make_shared<const model::Clip> (*model::loadClipPreset (id)); };
        model::Bank b = model::bankOf (clip ("legato-lead"));
        b.slots[1] = { "Refrain", clip ("bloom") };
        b.slots[2] = { "Bridge", clip ("vowel-morph") };
        p.getDocument().replaceBank (b, 1);
    }

    /** Two kits for the menu to list. */
    void makeSome()
    {
        static const bool done = []
        {
            StrandLockProcessor p;
            p.waitForSounds();
            p.saveKit ("Night drive", StrandLockProcessor::PresetKeep::automatic);
            fillBank (p);
            p.loadStarterSound (sounds::StarterId::pad);
            p.waitForSounds();
            p.saveKit ("Glass garden", StrandLockProcessor::PresetKeep::automatic);
            p.waitForPresetSaves();
            return true;
        }();
        juce::ignoreUnused (done);
    }

    bool insideItsBox (ui::PresetSaveBox& box)
    {
        bool in = true;
        for (const juce::Component* b : { (const juce::Component*) &box.getLinkOnly(), (const juce::Component*) &box.getSaveButton(), (const juce::Component*) &box.getCancelButton() })
            in = in && (! b->isVisible() || box.getBox().contains (b->getBounds()));
        return in;
    }
}

//==================================================================================================
SL_TEST ("ui", kitsMenu)
{
    section ("Kits: a third preset menu, the person's whole instruments; a click loads one as one undo step; the save box says what goes in");

    makeSome();
    Rig rig;
    for (const int width : { 1100, 900 })
    {
        rig.editor->setLogicalSize (width, width == 900 ? 560 : 680);
        rig.settle();
        auto& view = rig.view();
        if (width == 900)
            view.getClearAllButton().onClick();   // its longer words (a second click would clear)
        const auto kits = view.getKitsButton().getBounds(), clips = view.getClipPresetsButton().getBounds(), clear = view.getClearAllButton().getBounds();
        check (view.getKitsButton().isVisible() && view.getSelectionRowArea().contains (kits) && kits.getRight() < clips.getX() && kits.getX() > clear.getRight() && kits.getY() == clips.getY(),
               fmt ("%d px: Kits (x %d..%d) stands beside Clip presets (from %d), clear of Clear all (to %d)", width, kits.getX(), kits.getRight(), clips.getX(), clear.getRight()));
    }
    rig.editor->setLogicalSize (1100, 680);
    rig.settle();

    rig.openMenu();
    int plain = 0, rows = 0;
    for (const auto& m : rig.roll().getMenu())
    {
        plain += m.kind == MenuItem::Kind::item ? 1 : 0;
        rows += m.kind == MenuItem::Kind::row ? 1 : 0;
    }
    check (rig.roll().isMenuOpen() && plain == 1 && rows >= 2 && rig.item ("Glass garden") != nullptr && rig.item ("Night drive") != nullptr && rig.item (kSaveKit) != nullptr
               && rig.item ("Bloom") == nullptr && rig.item ("Vowel voice") == nullptr,
           fmt ("the menu lists the person's kits (%d) and Save, and no preset", rows));

    const auto steps = rig.proc.historySize();
    rig.choose (rig.item ("Glass garden"));
    const auto now = rig.proc.getDocument().state();
    check (! rig.roll().isMenuOpen() && rig.proc.getSampleRef().starterId == "pad" && now.selected == 1 && now.bank.slots[2].name == "Bridge" && rig.proc.historySize() == steps + 1
               && rig.view().getToastText().startsWith ("Glass garden loaded: its sound, every setting and its patterns"),
           fmt ("a click loads the whole instrument as one undo step: \"%s\"", rig.view().getToastText().toRawUTF8()));
    rig.openMenu();
    check (rig.item ("Glass garden")->on && ! rig.item ("Night drive")->on, "the menu marks it");
    rig.roll().closeMenu();
    rig.view().getStrip().getPresetsButton().onClick();
    bool marked = false;
    for (const auto& m : rig.roll().getMenu())
        marked = marked || m.on;
    check (! marked && rig.item ("Glass garden") == nullptr, "the Sound presets menu does not list or mark it");
    rig.roll().closeMenu();

    // The save box.
    const auto open = [&rig]
    {
        rig.openMenu();
        rig.choose (rig.item (kSaveKit));
    };
    auto& box = rig.box();
    open();
    check (box.isOpen() && box.getKind() == state::PresetKind::kit && box.getName().startsWith ("My kit ") && ! box.getLinkOnly().isVisible()
               && box.getText() == "All 3 patterns, every setting and the sound. \"Evolving pad\" is a built-in sound, so the kit plays on any computer as it is.",
           fmt ("the box: \"%s\"", box.getText().toRawUTF8()));
    box.close();
    rig.proc.loadSoundFile (smallSound());
    rig.settle();
    open();
    const auto held = box.getText();
    box.getLinkOnly().onClick();
    check (box.getLinkOnly().isVisible() && held.contains ("The kit holds \"a tone.wav\" (0.3 MB)") && box.getText().contains ("The kit names \"a tone.wav\" and holds no copy")
               && box.getLinkOnly().getTooltip().startsWith ("The kit names") && insideItsBox (box) && rig.view().getLocalBounds().contains (box.getBox() + box.getPosition()),
           fmt ("a file of its own: \"%s\"; with Link only: \"%s\"", held.toRawUTF8(), box.getText().toRawUTF8()));
    box.setName ("menu link");
    box.save();
    rig.settle();
    const auto link = state::presetFile (state::PresetKind::kit, "menu link");
    check (! box.isOpen() && link.existsAsFile() && link.getSize() < 60000 && rig.view().getToastText().contains ("only names the sound file"), fmt ("Save writes it (%d bytes)", (int) link.getSize()));
    open();
    box.setName ("menu link");
    const bool replaces = box.getSaveButton().getButtonText() == "Replace";
    box.save();
    rig.settle();
    check (replaces && link.getSize() > 264000, fmt ("without the switch it holds the sound (%d bytes)", (int) link.getSize()));

    // The cross asks, and removes.
    rig.openMenu();
    rig.choose (rig.item ("menu link", 1));
    const bool asks = rig.roll().isMenuOpen() && rig.item ("Remove \"menu link\"") != nullptr && link.existsAsFile();
    rig.choose (rig.item ("Remove \"menu link\""));
    check (asks && ! link.existsAsFile(), "the cross asks first, then the file goes");

    // A dropped kit loads as one.
    const auto night = state::presetFile (state::PresetKind::kit, "Night drive");
    rig.editor->filesDropped (juce::StringArray (night.getFullPathName()), 10, 10);
    rig.settle();
    check (rig.proc.undoLabel().value_or ("") == "Kit: Night drive" && rig.proc.getSelectedPattern() == 0 && rig.proc.getSampleRef().starterId == "sawopen", "a .slkit dropped on the window loads");
}

SL_TEST ("ui", dividePanelCountsTheBank)
{
    section ("The Divide panel and its ghost count the notes the other patterns hold (4096 over the whole bank)");

    Rig rig;
    auto& p = rig.proc;
    model::Clip many = model::newClip (64.0);
    for (int i = 0; i < 4060; ++i)
        many.notes.push_back (std::make_shared<const model::Note> (model::mkNote (36 + i % 48, (i % 512) * 0.5, 0.25, "m" + std::to_string (i))));
    auto bank = model::bankOf (p.getDocument().current());   // Strand Demo's 26 notes
    bank.slots[1].clip = std::make_shared<const model::Clip> (many);
    p.getDocument().replaceBank (bank, 0);
    const auto id = p.getDocument().current()->notes[0]->id;
    p.getDocument().setSelection ({ id });
    rig.settle();
    auto& tools = rig.roll().getTools();
    tools.settings().divide.count = 11;   // 4060 + 26 + 10 = 4096
    const auto fits = tools.dividePreview();
    const bool ghost = tools.previewDivide().has_value();
    tools.settings().divide.count = 12;
    const auto over = tools.dividePreview();
    const auto words = tools.refusal (over);
    check (! fits.refused && ghost && over.refused && ! tools.previewDivide().has_value() && words == "That would make 4097 notes over all patterns; the limit is 4096.",
           fmt ("divided by 11 it fits, by 12 the panel says \"%s\"", words.toRawUTF8()));
    const auto steps = p.historySize();
    const bool divided = tools.divide (12);
    check (! divided && p.historySize() == steps && rig.view().getToastText() == words, "and Divide refuses with the same words");
    check (tools.divide (11) && p.getDocument().current()->notes.size() == 36, "by 11 it divides, and the bank is full");
}

//==================================================================================================
// Pictures.

namespace
{
    enum class Subject { menu, box, linkOnly };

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

    Picture shoot (Subject subject, ThemeId theme, int width = 1100, int height = 680)
    {
        makeSome();
        Picture out;
        Rig rig (theme, width, height);
        rig.view().setFolded (true);
        fillBank (rig.proc);
        if (subject == Subject::menu)
        {
            rig.proc.loadKitFile (state::presetFile (state::PresetKind::kit, "Glass garden"));
            rig.settle();
            rig.openMenu();
            const auto* on = rig.item ("Glass garden");
            out.shows = rig.roll().isMenuOpen() && on != nullptr && on->on;
            out.what = "the Kits menu, Glass garden marked";
        }
        else
        {
            rig.proc.loadSoundFile (smallSound());
            rig.settle();
            rig.box().open (state::PresetKind::kit, rig.button());
            rig.box().setName ("Morning kit");
            if (subject == Subject::linkOnly)
                rig.box().getLinkOnly().onClick();
            out.shows = rig.box().isOpen() && insideItsBox (rig.box());
            out.what = fmt ("the kit's save box: \"%s\"", rig.box().getText().toRawUTF8());
        }
        rig.editor->refreshNow();
        out.image = rig.editor->createComponentSnapshot (rig.editor->getLocalBounds(), true, 1.0f);
        return out;
    }
}

SL_TEST ("ui", kitPictures)
{
    section ("M8.5 P2's pictures, dark and light: the Kits menu, its save box, Link only");

    for (const auto subject : { Subject::menu, Subject::box, Subject::linkOnly })
        for (const auto theme : { ThemeId::dark, ThemeId::light })
        {
            const auto pic = shoot (subject, theme);
            const bool dark = theme == ThemeId::dark;
            const double lum = pic.image.isValid() ? meanLuminance (pic.image) : -1.0;
            check (pic.shows && pic.image.getWidth() == 1100 && pic.image.getHeight() == 680 && (dark ? lum < 0.3 : lum > 0.7),
                   fmt ("%s: %s, mean luminance %.3f", dark ? "dark" : "light", pic.what.c_str(), lum));
        }
}

SL_SNAPSHOT (m85_kit_menu_dark)         { return shoot (Subject::menu, ThemeId::dark).image; }
SL_SNAPSHOT (m85_kit_menu_light)        { return shoot (Subject::menu, ThemeId::light).image; }
SL_SNAPSHOT (m85_kit_menu_narrow_dark)  { return shoot (Subject::menu, ThemeId::dark, 900, 560).image; }
SL_SNAPSHOT (m85_kit_box_dark)          { return shoot (Subject::box, ThemeId::dark).image; }
SL_SNAPSHOT (m85_kit_box_light)         { return shoot (Subject::box, ThemeId::light).image; }
SL_SNAPSHOT (m85_kit_link_only_light)   { return shoot (Subject::linkOnly, ThemeId::light).image; }
SL_SNAPSHOT (m85_kit_box_narrow_dark)   { return shoot (Subject::box, ThemeId::dark, 900, 560).image; }
