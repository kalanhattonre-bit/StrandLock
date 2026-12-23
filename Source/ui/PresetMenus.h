#pragma once

// The two preset menus (M8 W2; PLUGIN-PLAN 7.10 decision 5, sl-ui-sample.js "preset menus (U4)"): Sound presets, under the
// sound's column on the waveform strip, and Clip presets, in the selection row. They stay two menus (U4): a sound preset
// never touches the notes, a clip preset never touches the sound. M8.5 adds a third, Kits, beside Clip presets: a kit is the
// whole instrument, the sound, every setting and all 16 patterns, and the menu says so. Each lists the built-in ones, then "My presets" (the
// person's files, each with a small cross that asks before it removes one), then "Save ... as my preset", which opens the
// save box. While the mouse is on a clip preset its notes are drawn dashed on the roll.
//
// The save box asks for a name. For a sound it says what the preset will hold, with the "Link only (smaller file)" switch;
// for a file of 20 to 50 MB, Save asks what to keep (the whole file, just the Region, or a link), as the project does.
//
// The menus open in the roll's menu panel (RollView::openMenuAt), so with Keys on Space still goes to Cubase while one is
// open. Message thread only.

#include "Controls.h"
#include "PluginProcessor.h"
#include "roll/GhostPreview.h"
#include "roll/RollGestures.h"

#include "state/PresetFiles.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace sl::ui
{
    namespace roll { class RollView; }

    /** The box that names a preset and saves it: a small panel over the page. */
    class PresetSaveBox final : public juce::Component
    {
    public:
        PresetSaveBox (const Theme&, StrandLockProcessor&);
        ~PresetSaveBox() override;

        /** Opens it for a sound, a clip or a kit, over its parent, beside the control `from` (above it when there is no room
            below). */
        void open (state::PresetKind kind, const juce::Component& from);
        void close();

        /** The editor's timer: what the preset would hold follows the sound. */
        void refresh();

        /** Its name box has the keyboard: keys are typed there. */
        bool isTyping() const;

        /** Save, or Enter in the name box. For a 20-50 MB file it asks first (isAsking). */
        void save();

        bool isOpen() const { return isVisible(); }

        /** It has just opened (MainView moves a toast that is still up out from under it). */
        std::function<void()> onOpened;
        bool isAsking() const noexcept { return asking; }
        state::PresetKind getKind() const noexcept { return kind; }

        /** What the box says (what the preset will hold, or the question). */
        const juce::String& getText() const noexcept { return text; }

        juce::String getName() const;
        void setName (const juce::String& name);

        FlatButton& getLinkOnly() noexcept { return linkOnly; }
        FlatButton& getSaveButton() noexcept { return saveButton; }
        FlatButton& getCancelButton() noexcept { return cancelButton; }
        FlatButton& getWholeButton() noexcept { return wholeButton; }     // the question's answers
        FlatButton& getRegionButton() noexcept { return regionButton; }
        FlatButton& getLinkButton() noexcept { return linkButton; }

        /** The line under the switch, for what a preset (or a kit) would hold of its sound. */
        static juce::String planText (const StrandLockProcessor::PresetPlan& plan, bool link, const char* what = "preset");

        /** The panel itself, inside the room its shadow takes. */
        juce::Rectangle<int> getBox() const noexcept { return box; }

        bool hitTest (int x, int y) override { return box.contains (x, y); }
        void paint (juce::Graphics&) override;
        void resized() override;

        static constexpr int boxWidth = 360, soundHeight = 176, clipHeight = 112, kitHeight = 208;

    private:
        class NameBox;

        void finish (StrandLockProcessor::PresetKeep keep);
        void update();
        void place();
        std::string contents() const;   // what a preset saved now would hold, to compare

        const Theme& theme;
        StrandLockProcessor& processor;
        state::PresetKind kind = state::PresetKind::sound;
        bool asking = false;
        juce::String text, title;
        std::string shownFor;
        std::unique_ptr<NameBox> name;
        FlatButton linkOnly, saveButton, cancelButton, wholeButton, regionButton, linkButton;
        juce::Rectangle<int> anchor;   // the control it was opened from, in the parent's pixels
        juce::Rectangle<int> box, titleArea, textArea;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PresetSaveBox)
    };

    class PresetMenus final
    {
    public:
        PresetMenus (const Theme&, StrandLockProcessor&, roll::RollView&);

        PresetMenus (const PresetMenus&) = delete;
        PresetMenus& operator= (const PresetMenus&) = delete;

        /** Where the short messages go: the text and how long, in ms. */
        std::function<void (const juce::String&, int)> onToast;

        /** Open a menu under (or over) the button it belongs to. */
        void openSounds (juce::Component& from) { openMenu (state::PresetKind::sound, from); }
        void openClips (juce::Component& from) { openMenu (state::PresetKind::clip, from); }
        void openKits (juce::Component& from) { openMenu (state::PresetKind::kit, from); }

        /** A menu's items, what each does, and the clip each would load (its ghost). */
        struct Menu
        {
            std::vector<roll::MenuItem> items;
            std::vector<std::function<void()>> actions;
            std::vector<roll::GhostPreview::Make> hovers;
        };
        Menu makeMenu (state::PresetKind kind, juce::Component& from);

        /** Loads a clip preset file (a drop, or a click in the menu). */
        void loadClipFile (const juce::File& file);
        void loadSoundFile (const juce::File& file);
        void loadKitFile (const juce::File& file);

        PresetSaveBox& getSaveBox() noexcept { return saveBox; }

    private:
        void openMenu (state::PresetKind kind, juce::Component& from);
        void toast (const juce::String& text, int ms = 3000);
        void clipLoaded (const doc::EditOutcome& outcome, const juce::String& name);

        StrandLockProcessor& processor;
        roll::RollView& rollView;
        PresetSaveBox saveBox;
        juce::File confirming;   // the preset whose cross was clicked: its row asks before it goes
    };
}
