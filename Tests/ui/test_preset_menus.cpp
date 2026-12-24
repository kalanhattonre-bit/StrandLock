// M8 W2's controls on screen (PLUGIN-PLAN 7.10 decisions 5 and 6, U4):
//   - presetMenusStayApart (ui): the two menus list the 20 and the 18 built-in presets, then the person's own files; a click
//     loads one as one undo step; the mouse on a clip preset draws its ghost and changes nothing; the cross asks before
//     a file goes.
//   - presetSaveBox (ui): the save box's words, its Link only switch, the 20-50 MB question, Replace, and that it closes.
//   - presetPictures (ui) and the w2_* pictures: both menus, the save box with its switch, the question, the paste
//     control in the Sound tab, and the line that asks for the sound file. Dark and light.

#include "plugin/SongRig.h"

#include "PluginEditor.h"
#include "model/ClipCodec.h"
#include "model/Presets.h"
#include "state/PresetFiles.h"
#include "support/Check.h"
#include "support/FixtureJson.h"
#include "support/TestRegistry.h"
#include "ui/MainView.h"
#include "ui/PresetMenus.h"
#include "ui/SoundBanner.h"
#include "ui/roll/RollView.h"
#include "ui/tabs/SoundTab.h"

#include <cmath>
#include <memory>
#include <string>
#include <utility>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using ui::MainView;
    using ui::ThemeId;
    using ui::roll::MenuItem;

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
            editor->refreshNow();
            editor->refreshNow();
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
        std::vector<std::uint8_t> clip() { return model::encodeClip (*proc.getDocument().current()); }
        void settle()
        {
            proc.waitForSounds (60000);
            proc.waitForPresetSaves (60000);
            editor->refreshNow();
            editor->refreshNow();
        }
        juce::Image picture() { return editor->createComponentSnapshot (editor->getLocalBounds(), true, 1.0f); }
    };

    /** The menu item (or row button) with this label, or null. */
    const MenuItem* itemNamed (const std::vector<MenuItem>& menu, const std::string& label)
    {
        for (const auto& m : menu)
        {
            if (m.label == label)
                return &m;
            for (const auto& b : m.row)
                if (b.label == label)
                    return &b;
        }
        return nullptr;
    }

    int indexOf (const std::vector<MenuItem>& menu, const std::string& label)
    {
        for (std::size_t i = 0; i < menu.size(); ++i)
        {
            if (menu[i].label == label)
                return (int) i;
            for (const auto& b : menu[i].row)
                if (b.label == label)
                    return (int) i;
        }
        return -1;
    }

    void click (Rig& rig, const std::string& label)
    {
        if (const auto* m = itemNamed (rig.roll().getMenu(), label))
        {
            const MenuItem copy = *m;
            rig.roll().chooseMenuItem (copy);
        }
        rig.settle();
    }

    /** A click on the small cross beside one of the person's presets (other tests' presets may be listed too). */
    void clickCross (Rig& rig, const std::string& preset)
    {
        for (const auto& m : rig.roll().getMenu())
            if (m.row.size() == 2 && m.row[0].label == preset && m.row[1].label == "\xc3\x97")
            {
                const MenuItem cross = m.row[1];
                rig.roll().chooseMenuItem (cross);
                break;
            }
        rig.settle();
    }

    int itemsOf (const std::vector<MenuItem>& menu)
    {
        int n = 0;
        for (const auto& m : menu)
            n += m.kind == MenuItem::Kind::item ? 1 : 0;
        return n;
    }

    const char* const kSaveSound = "Save this sound as my preset\xe2\x80\xa6";
    const char* const kSaveClip = "Save these notes as my clip preset\xe2\x80\xa6";

    /** A 21.2 MB file (4 minutes, mono 16-bit): StrandLock asks about it. Made once per run. */
    juce::File bigSong()
    {
        static const juce::File file = []
        {
            const auto f = songs::tempFolder ("preset-menus").getChildFile ("big song.wav");
            songs::writeWav16 (f, 1, 44100.0, 240 * 44100, [] (std::int64_t start, int count, float* const* o)
            {
                for (int i = 0; i < count; ++i)
                {
                    const double t = (double) (start + i) / 44100.0;
                    o[0][i] = (float) ((0.2 + 0.15 * std::sin (0.27 * t)) * std::sin (2.0 * 3.141592653589793 * 110.0 * t));
                }
            });
            return f;
        }();
        return file;
    }

    juce::File smallSound()
    {
        static const juce::File file = []
        {
            const auto f = songs::tempFolder ("preset-menus-small").getChildFile ("a tone.wav");
            songs::writeWav16 (f, 1, 44100.0, 3 * 44100, [] (std::int64_t start, int count, float* const* o)
            {
                for (int i = 0; i < count; ++i)
                    o[0][i] = 0.3f * (float) std::sin (2.0 * 3.141592653589793 * 220.0 * (double) (start + i) / 44100.0);
            });
            return f;
        }();
        return file;
    }

    /** Two presets of each kind for the menus to list. */
    void makeSome()
    {
        static const bool done = []
        {
            StrandLockProcessor p;
            p.waitForSounds();
            p.saveSoundPreset ("Glass choir", StrandLockProcessor::PresetKeep::automatic);
            p.saveSoundPreset ("Rusty bell", StrandLockProcessor::PresetKeep::automatic);
            p.loadClipPreset ("legato-lead");
            p.saveClipPreset ("Verse lead");
            p.waitForPresetSaves();
            return true;
        }();
        juce::ignoreUnused (done);
    }
}

//==================================================================================================
SL_TEST ("ui", presetMenusStayApart)
{
    section ("Sound presets and Clip presets are two menus (U4), each with My presets; a click is one undo step, the mouse on a clip draws its ghost");

    makeSome();
    Rig rig;
    auto& roll = rig.roll();
    auto& soundButton = rig.view().getStrip().getPresetsButton();
    auto& clipButton = rig.view().getClipPresetsButton();
    check (soundButton.isEnabled() && clipButton.isVisible() && rig.view().getSelectionRowArea().contains (clipButton.getBounds())
               && clipButton.getX() > rig.view().getClearAllButton().getRight() + 60 && clipButton.getRight() < rig.view().getFreehandButton().getX(),
           fmt ("the two buttons: Sound presets under the sound, Clip presets in the selection row (x %d..%d)", clipButton.getX(), clipButton.getRight()));

    soundButton.onClick();
    auto menu = roll.getMenu();
    int found = 0;
    for (const auto& p : model::soundPresets())
        found += itemNamed (menu, p.name) != nullptr ? 1 : 0;
    check (roll.isMenuOpen() && found == 20 && itemsOf (menu) == 21 && itemNamed (menu, "Glass choir") != nullptr && itemNamed (menu, "Rusty bell") != nullptr
               && itemNamed (menu, "Verse lead") == nullptr && itemNamed (menu, "Bloom") == nullptr && itemNamed (menu, kSaveSound) != nullptr,
           fmt ("Sound presets: the %d built-in ones, the person's two, Save; no clip among them", found));
    const auto clip0 = rig.clip();
    const auto steps0 = rig.proc.historySize();
    click (rig, "Evolving pad, drifting");
    check (! roll.isMenuOpen() && rig.proc.getSampleRef().starterId == "pad" && rig.clip() == clip0 && rig.proc.historySize() == steps0 + 1
               && rig.view().getToastText().startsWith ("Evolving pad, drifting loaded"),
           fmt ("a click loads it as one undo step, and the toast says \"%s\"", rig.view().getToastText().toRawUTF8()));
    soundButton.onClick();
    menu = roll.getMenu();
    check (itemNamed (menu, "Evolving pad, drifting")->on && ! itemNamed (menu, "Vowel voice")->on, "the menu marks the one loaded last");
    click (rig, "Glass choir");
    soundButton.onClick();
    check (rig.proc.undoLabel().value_or ("") == "My preset: Glass choir" && itemNamed (roll.getMenu(), "Glass choir")->on
               && ! itemNamed (roll.getMenu(), "Evolving pad, drifting")->on,
           "one of the person's own loads and is marked");

    // The clip menu, with the ghost of the one under the mouse.
    clipButton.onClick();
    menu = roll.getMenu();
    found = 0;
    for (const auto& p : model::clipPresets())
        found += itemNamed (menu, p.name == "Scatter 1/8T" ? "Scatter 1/8 triplet" : p.name) != nullptr ? 1 : 0;
    check (found == 18 && itemsOf (menu) == 19 && itemNamed (menu, "Verse lead") != nullptr && itemNamed (menu, "Glass choir") == nullptr
               && itemNamed (menu, "Vowel voice") == nullptr && itemNamed (menu, kSaveClip) != nullptr,
           fmt ("Clip presets: the %d built-in ones, the person's one, Save; no sound among them", found));
    const auto before = rig.clip();
    const auto steps = rig.proc.historySize();
    const auto submits = rig.proc.getSnapshotPublisher().stats().submitted;
    roll.menuHover (indexOf (menu, "Bloom"));
    const auto ghost = roll.getGhosts().getClip();
    const bool bloom = ghost != nullptr && model::encodeClip (*ghost) == model::encodeClip (*model::loadClipPreset ("bloom"));
    roll.menuHover (indexOf (menu, "Verse lead"), 0);
    const auto mine = roll.getGhosts().getClip();
    check (bloom && mine != nullptr && mine->notes.size() == model::loadClipPreset ("legato-lead")->notes.size() && rig.clip() == before
               && rig.proc.historySize() == steps && rig.proc.getSnapshotPublisher().stats().submitted == submits,
           "the mouse on Bloom, and on the person's own, draws its notes dashed: no undo step, nothing sent to the engine");
    click (rig, "Verse lead");
    check (rig.proc.getDocument().current()->notes.size() == 10 && rig.proc.undoLabel().value_or ("") == "My clip: Verse lead" && ! roll.getGhosts().isShown(),
           "a click loads it as one undo step and takes the ghost away");

    // The cross asks first, in its place; Keep keeps; Remove removes.
    clipButton.onClick();
    clickCross (rig, "Verse lead");
    menu = roll.getMenu();
    const bool asks = roll.isMenuOpen() && itemNamed (menu, "Remove \"Verse lead\"") != nullptr && itemNamed (menu, "Keep") != nullptr;
    const auto file = state::presetFile (state::PresetKind::clip, "Verse lead");
    click (rig, "Keep");
    const bool kept = file.existsAsFile();
    clipButton.onClick();
    const bool ordinary = itemNamed (roll.getMenu(), "Remove \"Verse lead\"") == nullptr;
    const auto bytes = [&file] { juce::MemoryBlock m; file.loadFileAsData (m); return m; }();
    clickCross (rig, "Verse lead");
    click (rig, "Remove \"Verse lead\"");
    check (asks && kept && ordinary && ! file.existsAsFile(), "the cross asks before the file goes; Keep keeps it, Remove takes it away");
    file.replaceWithData (bytes.getData(), bytes.getSize());   // for the pictures
}

SL_TEST ("ui", presetMenusFit)
{
    section ("The menus' room (7.13 decision 7): at 1100 x 680 every built-in preset is in view without scrolling; at 900 x 560 the wheel brings the last sounds in");

    const auto inView = [] (Rig& rig, const std::string& name)
    {
        const int i = indexOf (rig.roll().getMenu(), name);
        const auto* panel = rig.roll().getMenuPanel();
        if (i < 0 || panel == nullptr)
            return false;
        // the panel holds the box and the room for its shadow: 12 px above it, 24 px below, 18 px at the sides
        const auto box = juce::Rectangle<int> (panel->getWidth(), panel->getHeight()).withTrimmedTop (12).withTrimmedBottom (24).reduced (18, 0);
        const auto item = rig.roll().getMenuItemBounds ((std::size_t) i);
        return ! item.isEmpty() && box.contains (item) && rig.view().getLocalBounds().contains (box + panel->getPosition());
    };
    for (const bool sounds : { true, false })
    {
        std::vector<std::string> names;
        if (sounds)
            for (const auto& p : model::soundPresets())
                names.push_back (p.name);
        else
            for (const auto& p : model::clipPresets())
                names.push_back (p.name == "Scatter 1/8T" ? std::string ("Scatter 1/8 triplet") : p.name);
        const auto count = [&] (Rig& rig)
        {
            int n = 0;
            for (const auto& name : names)
                n += inView (rig, name) ? 1 : 0;
            return n;
        };
        const auto open = [sounds] (Rig& rig)
        {
            if (sounds)
                rig.view().getStrip().getPresetsButton().onClick();
            else
                rig.view().getClipPresetsButton().onClick();
        };
        const char* const what = sounds ? "Sound presets" : "Clip presets";
        const int all = (int) names.size();
        {
            Rig rig;
            open (rig);
            check (count (rig) == all, fmt ("%s at 680 px: %d of %d in view", what, count (rig), all));
        }
        if (! sounds)
            continue;   // 18 rows end just inside the smallest window
        Rig rig (ThemeId::dark, 900, 560);
        open (rig);
        const int before = count (rig);
        const bool firstBefore = inView (rig, names.front()), lastBefore = inView (rig, names.back());
        if (auto* panel = rig.roll().getMenuPanel())
        {
            juce::MouseWheelDetails wheel {};
            wheel.deltaY = -0.25f;
            const auto middle = panel->getLocalBounds().toFloat().getCentre();
            const juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(), middle, juce::ModifierKeys(), juce::MouseInputSource::defaultPressure,
                                      juce::MouseInputSource::defaultOrientation, juce::MouseInputSource::defaultRotation, juce::MouseInputSource::defaultTiltX,
                                      juce::MouseInputSource::defaultTiltY, panel, panel, juce::Time::getCurrentTime(), middle, juce::Time::getCurrentTime(), 1, false);
            for (int turns = 0; turns < 40 && ! inView (rig, names.back()); ++turns)
                panel->mouseWheelMove (e, wheel);
        }
        check (before < all && firstBefore && ! lastBefore && inView (rig, names.back()),
               fmt ("%s at 560 px: %d of %d in view, and the wheel brings \"%s\" in", what, before, all, names.back().c_str()));
    }
}

//==================================================================================================
SL_TEST ("ui", presetSaveBox)
{
    section ("The save box: what the preset will hold, Link only (smaller file), the 20-50 MB question, Replace");

    Rig rig;
    auto& box = rig.box();
    auto& button = rig.view().getStrip().getPresetsButton();
    const auto open = [&]
    {
        button.onClick();
        click (rig, kSaveSound);
    };
    open();
    check (box.isOpen() && ! box.getLinkOnly().isVisible() && box.getText().contains ("built-in sound") && box.getName().startsWith ("My sound "),
           fmt ("for a built-in sound there is nothing to choose: \"%s\"", box.getText().toRawUTF8()));
    box.getCancelButton().onClick();
    check (! box.isOpen(), "Cancel closes it");

    rig.proc.loadSoundFile (smallSound());
    rig.settle();
    open();
    const auto held = box.getText();
    box.getLinkOnly().onClick();
    check (box.getLinkOnly().isVisible() && box.getLinkOnly().getButtonText() == "Link only (smaller file)" && box.getLinkOnly().getToggleState()
               && held.contains ("holds \"a tone.wav\" (0.3 MB)") && box.getText().contains ("holds no copy"),
           fmt ("a file of its own: \"%s\"; with the switch on: \"%s\"", held.toRawUTF8(), box.getText().toRawUTF8()));
    const auto page = rig.view().getLocalBounds();
    const auto panel = box.getBox() + box.getPosition();
    bool inside = page.contains (panel);
    for (auto* b : { &box.getLinkOnly(), &box.getSaveButton(), &box.getCancelButton() })
        inside = inside && box.getBox().contains (b->getBounds());
    check (inside && ! box.getSaveButton().getBounds().intersects (box.getCancelButton().getBounds()), "the box is inside the page and its controls inside the box");
    box.setName ("box link");
    box.getSaveButton().onClick();
    rig.settle();
    const auto link = state::presetFile (state::PresetKind::sound, "box link");
    check (! box.isOpen() && link.existsAsFile() && link.getSize() < 4096, fmt ("Save writes it (%d bytes) and closes", (int) link.getSize()));
    open();
    box.setName ("box link");
    const bool replaces = box.getSaveButton().getButtonText() == "Replace" && ! box.getLinkOnly().getToggleState();
    box.save();
    rig.settle();
    check (replaces && link.getSize() > 200000 && rig.view().getToastText().startsWith ("Replaced \"box link\" with its sound"),
           fmt ("the same name reads Replace, the switch starts off, and now it holds the sound (%d bytes; \"%s\")", (int) link.getSize(),
                rig.view().getToastText().toRawUTF8()));
    open();
    box.setName ("  ");
    check (! box.getSaveButton().isEnabled(), "an empty name cannot be saved");
    box.close();

    // 20 to 50 MB: Save asks.
    rig.proc.loadSoundFile (bigSong());
    rig.settle();
    open();
    box.setName ("box big");
    const bool warned = box.getText().contains ("asks how much");
    box.save();
    const auto big = state::presetFile (state::PresetKind::sound, "box big");
    check (warned && box.isOpen() && box.isAsking() && ! big.existsAsFile() && box.getText().contains ("21.2 MB") && box.getWholeButton().isVisible()
               && box.getRegionButton().isVisible() && box.getLinkButton().isVisible() && ! box.getSaveButton().isVisible(),
           fmt ("Save asks: \"%s\" with Yes, Just the Region and Link only", box.getText().toRawUTF8()));
    box.getRegionButton().onClick();
    rig.settle();
    check (! box.isOpen() && big.existsAsFile() && big.getSize() > 1000 && big.getSize() < 5000000, fmt ("Just the Region saves a part of it (%d bytes)", (int) big.getSize()));
    open();
    box.setName ("box big link");
    box.getLinkOnly().onClick();
    box.save();
    rig.settle();
    check (! box.isOpen() && state::presetFile (state::PresetKind::sound, "box big link").getSize() < 4096, "with Link only on, Save asks nothing");

    // A message still on screen when the box opens (or that comes while it is open) stays readable beside it.
    for (const auto& size : { std::pair<int, int> { 900, 560 }, std::pair<int, int> { 1100, 680 } })
    {
        rig.editor->setLogicalSize (size.first, size.second);
        rig.editor->refreshNow();
        const juce::String words ("big song.wav is a song, so the Region starts on a suggested part (Steady note 0:50). Drag the box to choose your own");
        box.close();
        rig.view().showToast (words, 60000);
        const auto free = rig.view().getToastArea();
        open();
        const auto panel = box.getBox() + box.getPosition();
        const auto moved = rig.view().getToastArea();
        rig.view().showToast (words, 60000);
        check (rig.view().isToastShown() && ! moved.intersects (panel) && rig.view().getToastArea() == moved && rig.view().getLocalBounds().contains (moved)
                   && (size.first != 900 || free.intersects (panel)),
               fmt ("%d x %d: the box is at %s, the message at %s (with no box %s)", size.first, size.second, panel.toString().toRawUTF8(), moved.toString().toRawUTF8(),
                    free.toString().toRawUTF8()));
        box.close();
    }

    // A clip's box.
    rig.view().getClipPresetsButton().onClick();
    click (rig, kSaveClip);
    check (box.isOpen() && ! box.getLinkOnly().isVisible() && box.getText().contains ("26 notes") && box.getName().startsWith ("My clip "),
           fmt ("for a clip: \"%s\"", box.getText().toRawUTF8()));
    box.setName ("box clip");
    box.save();
    check (! box.isOpen() && state::presetFile (state::PresetKind::clip, "box clip").existsAsFile(), "Save writes the clip");
}

//==================================================================================================
// Pictures.

namespace
{
    enum class Subject { soundMenu, clipMenu, saveBox, linkOnly, question, paste, pasteScrolled, loadUsed };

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
        auto& view = rig.view();
        view.setFolded (true);
        const bool file = subject == Subject::saveBox || subject == Subject::linkOnly || subject == Subject::question;
        if (file)
        {
            rig.proc.loadSoundFile (subject == Subject::question ? bigSong() : smallSound());
            rig.settle();
        }
        switch (subject)
        {
            case Subject::soundMenu:
                rig.proc.loadSoundPreset ("vowel-voice");
                rig.settle();
                view.getStrip().getPresetsButton().onClick();
                out.shows = rig.roll().isMenuOpen() && itemNamed (rig.roll().getMenu(), "Vowel voice")->on;
                out.what = "the Sound presets menu, Vowel voice marked";
                break;
            case Subject::clipMenu:
                view.getClipPresetsButton().onClick();
                rig.roll().menuHover (indexOf (rig.roll().getMenu(), "Legato Lead"));
                out.shows = rig.roll().isMenuOpen() && rig.roll().getGhosts().isShown();
                out.what = "the Clip presets menu, Legato Lead's notes dashed on the roll";
                break;
            case Subject::saveBox:
            case Subject::linkOnly:
            case Subject::question:
                rig.box().open (state::PresetKind::sound, view.getStrip().getPresetsButton());
                rig.box().setName ("Morning tone");
                if (subject == Subject::linkOnly)
                    rig.box().getLinkOnly().onClick();
                if (subject == Subject::question)
                    rig.box().save();
                out.shows = rig.box().isOpen() && rig.box().isAsking() == (subject == Subject::question);
                out.what = fmt ("the save box: \"%s\"", rig.box().getText().toRawUTF8());
                break;
            case Subject::paste:
            {
                view.openTab (MainView::soundTab);
                rig.editor->refreshNow();
                auto& b = view.getSoundTab().getPastePrototypeButton();
                out.shows = b.isVisible() && b.getBottom() <= view.getPaneArea().getHeight();
                out.what = fmt ("\"%s\" in the Sound tab (to %d of %d px)", b.getButtonText().toRawUTF8(), b.getBottom(), view.getPaneArea().getHeight());
                break;
            }
            case Subject::pasteScrolled:
            {
                // The usual window: the button is under the fold, and scrolling the tab down shows it (the checklist's step 9).
                view.openTab (MainView::soundTab);
                rig.editor->refreshNow();
                auto& pane = view.getPaneViewport();
                auto& b = view.getSoundTab().getPastePrototypeButton();
                const auto inPane = [&pane, &b] { return pane.getLocalArea (&b, b.getLocalBounds()); };
                const bool under = ! pane.getLocalBounds().contains (inPane());
                pane.setViewPosition (0, 10000);
                out.shows = b.isVisible() && under && pane.getLocalBounds().contains (inPane());
                out.what = fmt ("the Sound tab scrolled down to \"%s\"", b.getButtonText().toRawUTF8());
                break;
            }
            case Subject::loadUsed:
            {
                std::string text;
                fixture::readText (fixture::dir() + "/state/prototype-v4-session.json", text);
                view.importPrototype (juce::String::fromUTF8 (text.c_str()));
                rig.settle();
                out.shows = view.getSoundBanner().isVisible() && view.getSoundBanner().isLoadUsed() && view.getSoundBanner().getBrowseButton().isVisible();
                out.what = fmt ("after an import: \"%s\"", view.getSoundBanner().getText().toRawUTF8());
                break;
            }
        }
        if (subject != Subject::clipMenu)
            rig.editor->refreshNow();
        out.image = rig.picture();
        return out;
    }
}

SL_TEST ("ui", presetPictures)
{
    section ("M8 W2's pictures, dark and light: both menus, the save box, Link only, the question, the paste control, the sound file line");

    for (const auto subject : { Subject::soundMenu, Subject::clipMenu, Subject::saveBox, Subject::linkOnly, Subject::question, Subject::paste, Subject::pasteScrolled, Subject::loadUsed })
        for (const auto theme : { ThemeId::dark, ThemeId::light })
        {
            const int height = subject == Subject::paste ? 1100 : 680;
            const auto pic = shoot (subject, theme, 1100, height);
            const bool dark = theme == ThemeId::dark;
            const double lum = pic.image.isValid() ? meanLuminance (pic.image) : -1.0;
            check (pic.shows && pic.image.getWidth() == 1100 && pic.image.getHeight() == height && (dark ? lum < 0.3 : lum > 0.7),
                   fmt ("%s: %s, mean luminance %.3f", dark ? "dark" : "light", pic.what.c_str(), lum));
        }
}

SL_SNAPSHOT (w2_sound_menu_dark)        { return shoot (Subject::soundMenu, ThemeId::dark).image; }
SL_SNAPSHOT (w2_sound_menu_light)       { return shoot (Subject::soundMenu, ThemeId::light).image; }
SL_SNAPSHOT (w2_sound_menu_narrow_dark) { return shoot (Subject::soundMenu, ThemeId::dark, 900, 560).image; }
SL_SNAPSHOT (w2_sound_menu_narrow_light) { return shoot (Subject::soundMenu, ThemeId::light, 900, 560).image; }
SL_SNAPSHOT (w2_clip_menu_dark)         { return shoot (Subject::clipMenu, ThemeId::dark).image; }
SL_SNAPSHOT (w2_clip_menu_light)        { return shoot (Subject::clipMenu, ThemeId::light).image; }
SL_SNAPSHOT (w2_clip_menu_narrow_light) { return shoot (Subject::clipMenu, ThemeId::light, 900, 560).image; }
SL_SNAPSHOT (w2_save_box_dark)          { return shoot (Subject::saveBox, ThemeId::dark).image; }
SL_SNAPSHOT (w2_save_box_light)         { return shoot (Subject::saveBox, ThemeId::light).image; }
SL_SNAPSHOT (w2_link_only_dark)         { return shoot (Subject::linkOnly, ThemeId::dark).image; }
SL_SNAPSHOT (w2_link_only_light)        { return shoot (Subject::linkOnly, ThemeId::light).image; }
SL_SNAPSHOT (w2_question_dark)          { return shoot (Subject::question, ThemeId::dark).image; }
SL_SNAPSHOT (w2_question_light)         { return shoot (Subject::question, ThemeId::light).image; }
SL_SNAPSHOT (w2_question_narrow_light)  { return shoot (Subject::question, ThemeId::light, 900, 560).image; }
SL_SNAPSHOT (w2_paste_dark)             { return shoot (Subject::paste, ThemeId::dark, 1100, 1100).image; }
SL_SNAPSHOT (w2_paste_light)            { return shoot (Subject::paste, ThemeId::light, 1100, 1100).image; }
SL_SNAPSHOT (w2_paste_scrolled_dark)    { return shoot (Subject::pasteScrolled, ThemeId::dark).image; }
SL_SNAPSHOT (w2_load_used_dark)         { return shoot (Subject::loadUsed, ThemeId::dark).image; }
SL_SNAPSHOT (w2_load_used_light)        { return shoot (Subject::loadUsed, ThemeId::light).image; }
