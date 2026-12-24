#pragma once

// The editor's whole layout in logical pixels (PLUGIN-PLAN 4 M0): the v4 prototype's page (shell.html) with
// what is built behind it. From the top: the top bar (logo, wordmark, Undo and Redo, theme toggle, Keys, the
// host's tempo, the Grid, UI Scale), the state banner when there is one, the mode bar (1 Build .. 8 Sample with
// the four Sample chips and the Nodes switch), the selection row (what is selected, Select all, Duplicate, Delete,
// Clear all, and the roll's Freehand, Slide into and Multi switches) with the selection bar under it (M5: the Lane,
// the drawer buttons, Connect and Tools, and an open drawer) and the inspector under that, the tool tabs and their
// pane, the pattern strip (ui/bank/PatternStrip, M8.5), the piano roll (ui/roll/RollView, M4), the waveform strip with the loaded sound (ui/strip/WaveStrip), and the
// hint bar (ui/HintBar). The Diagnostics tab takes the pane and the roll's room.
//
// The roll's room (plan 7.7 decision 6, M5 S3): a new instance opens with the tabs folded; an open tab shows whole rows
// of its controls above the roll's floor, or the tabs fold while the window is too short for that; on such a window an
// open drawer takes the inspector's line. The roll's zoom buttons sit at the right end of the tab row, so the ruler's bar
// numbers run the whole width.
//
// The pattern strip (M8.5) keeps its room above the roll, but it gives way first: when an open tab would otherwise fold, an open
// drawer would leave the roll less than its floor, or a question and a song's chips leave it hardly any room, the strip is
// hidden until there is room again.
//
// The editor scales this component as one piece (the UI Scale) and owns the theme, the Keys switch and the
// drops; this view only shows them and reports clicks through its callbacks. With Keys on, the editor hands
// every key to handleKey: the KeyRouter's shortcuts (M4, 7.6 decision 3) act on the roll.

#include "diag/DiagModel.h"
#include "doc/SampleManager.h"
#include "sounds/StarterSounds.h"
#include "ui/Controls.h"
#include "ui/DiagnosticsPage.h"
#include "ui/HintBar.h"
#include "ui/PulseRing.h"
#include "ui/KeyRouter.h"
#include "ui/SoundBanner.h"
#include "ui/Toast.h"
#include "ui/LiveKeys.h"
#include "ui/MessagePanel.h"
#include "ui/roll/Inspector.h"
#include "ui/roll/RollView.h"
#include "ui/strip/WaveStrip.h"

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class StrandLockProcessor;

namespace sl::ui
{
    class TabPanel;
    class CopyPasteTab;
    class ModWheelsTab;
    class SlidesTab;
    class SampleTab;
    class MacrosTab;
    class ShapeTab;
    class NoteSettingsTab;
    class SoundTab;
    class PresetMenus;

    namespace bank { class PatternStrip; }

    /** The top bar's Undo and Redo buttons: a curved arrow (shell.html's undo and redo signs), drawn as a path. */
    class HistoryButton final : public FlatButton
    {
    public:
        HistoryButton (const Theme&, bool isRedo);
        void paintButton (juce::Graphics&, bool isMouseOver, bool isButtonDown) override;

    private:
        bool redo;
    };

    class MainView final : public juce::Component
    {
    public:
        MainView (const Theme&, StrandLockProcessor&);
        ~MainView() override;

        // What the editor does when these are clicked.
        std::function<void()> onThemeToggle;
        std::function<void()> onKeysToggle;
        std::function<void (int)> onUiScale;

        /** An import set the project's own theme (M8 W2): the editor shows the theme that counts now. */
        std::function<void()> onThemeFollow;

        /** A dropped file that is a preset (.slsound, .slclip, .slkit) or may hold a prototype save (.json, .txt) is taken here (M8
            W2); false for any other file (a sound). */
        bool takeDroppedFile (const juce::File& file);

        /** "Paste prototype save" (M8 W2): text as an import, with a toast when it is not a save. True when it was one. */
        bool importPrototype (const juce::String& text);

        /** The theme changed: icons, texts and colours follow. */
        void themeChanged();
        void setKeysOn (bool on);
        void setUiScalePercent (int percent);

        /** A key the editor received: the KeyRouter runs its shortcut on the roll (with Keys off only Backspace and Delete). True
            when StrandLock keeps the key; false sends it on to Cubase (Space and the number pad's 0 always). While a
            text box is typed in (isTyping), every key is the box's and nothing runs; while the Diagnostics tab hides
            the roll, no shortcut runs; with the right-click menu open, Escape closes it. */
        bool handleKey (const juce::KeyPress& key, bool keysOn);

        /** A text box in the view is being typed in: an inspector box, a Sample tab knob's value, or a box a later
            tab adds (each is a juce::Label showing its editor). */
        bool isTyping() const;

        /** A key went up (the editor's keyStateChanged). */
        void keyReleased();

        /** The mouse was pressed somewhere in the window (T1): Ctrl+Z after a Backspace with Keys off is Cubase's again. */
        void mousePressed() { keyRouter.mousePressed(); }

        /** Ctrl+Z and Ctrl+Y are StrandLock's now: with Keys on, or right after a Backspace that took something away (T1). */
        bool keepsUndo() const noexcept { return keyRouter.keepsUndo (keysOn); }

        /** The question before Reset everything (T1, plan 7.14 decision 25). */
        void askReset();

        /** What to do with a sound out of Cubase's own library (T1, decision 29). */
        void showLockedSoundHelp();

        /** The computer keys that play (M8.5). letGoKeys: the window lost the keyboard, or Keys went off. */
        LiveKeys& getLiveKeys() noexcept { return liveKeys; }
        void letGoKeys() { liveKeys.letGo(); }

        /** The editor's timer: the host's tempo, the roll (what the document holds now), the Diagnostics page, the
            loaded sound, the Region and the banner. */
        void tick (const diag::DiagModel::Snapshot&, bool keysOn);

        /** Shows what the roll holds now: the selection row's text and buttons, the switches, the inspector, the
            hint and the Undo and Redo buttons (after every roll event, and on the editor's timer). */
        void syncRollControls();

        void showDropOverlay (bool show, const juce::String& what = {});
        juce::String getDropText() const { return dropShown ? dropText : juce::String(); }

        /** A short message over the top of the roll for ms milliseconds (sl-ui.js toast: 2.4 s unless it says). */
        void showToast (const juce::String& text, int ms = 2600);
        const juce::String& getToastText() const noexcept;
        bool isToastShown() const noexcept;
        juce::Rectangle<int> getToastArea() const noexcept;

        /** The editor's 30 Hz timer (PLUGIN-PLAN 7.4 decision 1): moves every control to its parameter's value
            where that changed (never one the user is changing). Returns how many moved. */
        int syncControls();
        const std::vector<ParamSynced*>& getSyncedControls() const noexcept { return synced; }

        // The tool tabs (UIST "tab" names: sample shape macros note glide copy mods sound diag).
        enum Tab { sampleTab, shapeTab, macrosTab, noteTab, slidesTab, copyTab, modsTab, soundTab, diagTab, numTabs };
        void openTab (int tab);
        int getOpenTab() const noexcept { return openTabIndex; }

        /** The person's fold (Hide / Show, a click on the open tab), kept in UIST. A new instance starts folded (plan 7.7
            decision 6: the prototype's first open on a laptop window), so the roll has the room. */
        void setFolded (bool shouldFold);
        bool isFolded() const noexcept { return folded; }

        /** True while the window is too short for a whole row of the open tab's controls above the roll's floor: the
            tabs show folded rather than cut a row (decision 6, M4 review UI4-7), the person's fold stays as it is, and
            the tab opens again by itself when the window is taller. A click on a tab or Show then says so. */
        bool isAutoFolded() const noexcept { return autoFolded; }

        /** True while an open drawer has taken the inspector's line, on a window too short for the roll's floor with
            the tabs folded (decision 6, the 900 x 560 window with a drawer open). */
        bool isInspectorFolded() const noexcept { return inspectorFolded; }

        /** The least the roll keeps (its ruler and scroll bar with it) under an open tab, or before a drawer takes the
            inspector's line. */
        static constexpr int rollFloor = 110;
        static constexpr int rollLeast = 80;   // M8.5: with less than this the pattern strip gives its room to the roll

        /** Mode 1 .. 8; for mode 8 also the Sample sub-lane (0 Travel .. 3 Refresh). */
        void setMode (int mode, int subLane = -1);
        int getMode() const noexcept { return mode; }
        int getSubLane() const noexcept { return subLane; }

        // For the tests.
        FlatButton& getThemeButton() noexcept { return themeButton; }
        FlatButton& getKeysButton() noexcept { return keysButton; }
        FlatButton& getUndoButton() noexcept { return undoButton; }
        FlatButton& getRedoButton() noexcept { return redoButton; }
        FlatButton& getRecButton() noexcept { return recButton; }   // M8 W3
        FlatButton& getSelectAllButton() noexcept { return selectAll; }
        FlatButton& getDuplicateButton() noexcept { return duplicate; }
        FlatButton& getDeleteButton() noexcept { return deleteNotes; }
        FlatButton& getClearAllButton() noexcept { return clearAll; }
        FlatButton& getResetButton() noexcept { return resetAll; }            // T1
        MessagePanel& getMessagePanel() noexcept { return *messagePanel; }    // T1
        FlatButton& getClipPresetsButton() noexcept { return clipPresets; }   // M8 W2
        FlatButton& getKitsButton() noexcept { return kits; }                 // M8.5
        PresetMenus& getPresetMenus() noexcept { return *presets; }           // M8 W2
        FlatButton& getFreehandButton() noexcept { return freehandButton; }
        FlatButton& getSlideIntoButton() noexcept { return linkButton; }
        FlatButton& getMultiButton() noexcept { return multiButton; }
        bank::PatternStrip& getPatternStrip() noexcept { return *patterns; }   // M8.5
        juce::ComboBox& getGridBox() noexcept { return gridBox; }
        juce::ComboBox& getUiScaleBox() noexcept { return uiScaleBox; }
        TabStrip& getTabStrip() noexcept { return tabStrip; }
        juce::Button& getFoldButton() noexcept;
        CopyPasteTab& getCopyPasteTab() noexcept { return *copyPaste; }
        SlidesTab& getSlidesTab() noexcept { return *slides; }
        SampleTab& getSampleTab() noexcept { return *samplePanel; }
        ShapeTab& getShapeTab() noexcept { return *shapePanel; }   // M8.6
        MacrosTab& getMacrosTab() noexcept { return *macrosPanel; }
        NoteSettingsTab& getNoteSettingsTab() noexcept { return *noteSettings; }
        SoundTab& getSoundTab() noexcept { return *soundPanel; }
        ModWheelsTab& getModWheelsTab() noexcept { return *modWheels; }   // M8 W3
        DiagnosticsPage& getDiagnosticsPage() noexcept { return *diagPage; }
        WaveStrip& getStrip() noexcept { return strip; }
        SoundBanner& getSoundBanner() noexcept { return *soundBanner; }   // M7 V3: the question, Locate, a part kept
        roll::RollView& getRoll() noexcept { return roll; }
        roll::SelectionBar& getSelectionBar() noexcept { return selectionBar; }
        FlatButton& getNodesButton() noexcept { return nodesButton; }
        roll::Inspector& getInspector() noexcept { return inspector; }
        HintBar& getHintBar() noexcept { return hintBar; }
        bool isBuildPulsing() const noexcept { return buildPulse.isPulsing(); }   // T1
        FlatButton& getModeButton (int modeNumber) noexcept;
        FlatButton& getLaneArrow (int modeNumber) noexcept;   // the menu arrow beside lane mode 2 .. 10's button
        FlatButton& getSubChip (int index) noexcept { return *subChips[(std::size_t) juce::jlimit (0, 3, index)]; }
        const std::vector<FlowItem>& getModeItems() const noexcept { return modeItems; }   // the mode row's parts, for the tests
        TabPanel* getTabPanel (int tab) const noexcept;
        const juce::String& getTempoText() const noexcept { return tempoText; }
        const juce::String& getHintText() const noexcept { return hintBar.getHint(); }
        const juce::String& getSelectionText() const noexcept { return selInfo.getText(); }
        const juce::String& getBannerText() const noexcept { return bannerText; }
        juce::Rectangle<int> getTopBarArea() const noexcept { return topBarArea; }
        juce::Rectangle<int> getSelectionRowArea() const noexcept { return selRowArea; }
        juce::Rectangle<int> getRollArea() const noexcept { return roll.getBounds(); }
        juce::Rectangle<int> getStripArea() const noexcept { return strip.getBounds(); }
        juce::Rectangle<int> getPaneArea() const noexcept { return paneArea; }
        juce::Rectangle<int> getTabsArea() const noexcept { return tabsArea; }
        juce::Viewport& getPaneViewport() noexcept { return paneViewport; }
        juce::Rectangle<int> getLogoArea() const noexcept { return logoArea; }
        juce::Rectangle<int> getWordmarkArea() const noexcept { return wordmarkArea; }

        void paint (juce::Graphics&) override;
        void paintOverChildren (juce::Graphics&) override;
        void resized() override;

        /** The grid steps the Grid menu offers, in beats (1/4, 1/8, 1/16, 1/32, Free). */
        static constexpr std::array<double, 5> gridSteps { 1.0, 0.5, 0.25, 0.125, 0.0 };

    private:
        class LaneWrap;
        class SampleGroup;
        class FoldButton;

        void buildModeBar();
        void paintModes();
        void updateHint();
        void saveUiState();
        void followUiState();   // an import changed the project's editor settings (M8 W2)
        void layoutPane();
        void layoutSelectionRow();
        int paneHeightFor (int width, int room) const;   // decision 6: whole rows above the roll's floor, or 0 (fold)
        void tooShortToast();
        void showLane (core::LaneId lane); // the selection bar's Lane picks a mode

        /** The selection bar's room follows what it wants (its line while notes are selected or a drawer is open, the
            drawer under it), as the prototype's bar shows and hides. While the mouse is on the roll (or a gesture is
            held) it may grow but not shrink, and when it grows the roll scrolls by as much, so the notes stay where
            they are under the mouse (sl-ui.js holdStart and keepRollStill); it settles when the mouse leaves the roll
            (the editor's timer). */
        void updateBarHeight();
        bool rollHeld();

        void disarmClear();
        int toastTop() const noexcept;   // where the toast sits
        void placeToast();               // there, or beside the open save box when that would cover it

        const Theme& theme;
        StrandLockProcessor& processor;

        // Top bar.
        FlatButton recButton;   // M8 W3
        HistoryButton undoButton, redoButton;
        FlatButton themeButton, keysButton;
        Caption tempoLabel, gridLabel, scaleLabel, status;
        juce::ComboBox gridBox, uiScaleBox;
        juce::String tempoText { "-" };

        // Mode bar and selection row.
        FlatButton buildButton, nodesButton;
        PulseRing buildPulse;   // T1: shows Build when a note is dragged where notes stay put
        std::vector<std::unique_ptr<LaneWrap>> laneWraps;   // modes 2 .. 10
        std::vector<std::unique_ptr<FlatButton>> subChips;  // Travel, Heads, Grain, Refresh
        std::unique_ptr<SampleGroup> sampleGroup;           // mode 8's wrap with the four chips
        Caption selInfo;
        FlatButton selectAll, duplicate, deleteNotes, clearAll, resetAll, clipPresets, kits;
        FlatButton freehandButton, linkButton, multiButton;

        // Tabs.
        TabStrip tabStrip;
        std::unique_ptr<FoldButton> foldButton;
        std::array<std::unique_ptr<juce::Component>, numTabs> panels;   // none for diagTab (the page has its own viewport)
        CopyPasteTab* copyPaste = nullptr;   // panels[copyTab] (M5 S3)
        SlidesTab* slides = nullptr;         // panels[slidesTab] (M5 S3)
        SampleTab* samplePanel = nullptr;    // panels[sampleTab] (M6 T1)
        ShapeTab* shapePanel = nullptr;      // panels[shapeTab] (M8.6)
        MacrosTab* macrosPanel = nullptr;    // panels[macrosTab] (M6 T1)
        NoteSettingsTab* noteSettings = nullptr;   // panels[noteTab] (M6 T2)
        SoundTab* soundPanel = nullptr;            // panels[soundTab] (M7: Detect, Key, Scale)
        ModWheelsTab* modWheels = nullptr;         // panels[modsTab] (M8 W3)
        juce::Component paneContent;   // every panel, so a theme switch and the focus rules reach the hidden ones too
        juce::Viewport paneViewport, diagViewport;
        std::unique_ptr<DiagnosticsPage> diagPage;

        roll::RollView roll;
        roll::SelectionBar selectionBar;   // M5: the tools for the selected notes, under the selection row
        roll::Inspector inspector;
        WaveStrip strip;
        HintBar hintBar;
        std::vector<ParamSynced*> synced;   // every control bound to a parameter (the panels and the strip)
        std::unique_ptr<bank::PatternStrip> patterns;   // M8.5: the bank's 16 slots above the roll
        std::unique_ptr<PresetMenus> presets;       // M8 W2: the two preset menus and the save box
        std::uint32_t uiStateSeen = 0;              // the imports the page has followed
        std::unique_ptr<SoundBanner> soundBanner;   // M7 V3
        std::unique_ptr<Toast> toast;
        std::unique_ptr<MessagePanel> messagePanel;   // T1: over everything, under the toast
        KeyRouter keyRouter;
        LiveKeys liveKeys;   // M8.5

        int openTabIndex = sampleTab;
        bool folded = false;
        bool autoFolded = false;        // the window is too short for the open tab (resized)
        bool inspectorFolded = false;   // an open drawer took the inspector's line (resized)
        int mode = 1, subLane = 0;
        bool keysOn = false;
        juce::String bannerText;
        bool dropShown = false;
        juce::String dropText;
        int ticks = 0;
        double clearArmedAt = -1.0;   // when Clear all was clicked once (milliseconds), or -1
        int barHeight = 0;            // the room the selection bar has now (updateBarHeight)

        // Areas from resized(), for paint().
        juce::Rectangle<int> card, topBarArea, bannerArea, modeBarArea, selRowArea, tabsArea, paneArea, hintArea;
        juce::Rectangle<int> logoArea, wordmarkArea;
        std::vector<int> topBarSeparators;
        int selRowSeparator = -1;   // the line between the selection's buttons and the roll's switches
        std::vector<FlowItem> modeItems;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainView)
    };
}
