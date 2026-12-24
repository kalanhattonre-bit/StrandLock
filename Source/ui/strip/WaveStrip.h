#pragma once

// The waveform strip (PLUGIN-PLAN 4 M2; sl-ui.js "strip (Sample editor)", shell.html #stripRow): on the left the
// sound column (the starter menu, Browse..., Sound presets), on the right the file line (the sound's name,
// length and root) with At the end and the zoom buttons, and under it the sound's waveform with the Region box.
//
// What the mouse does on the waveform, as in the prototype:
// - drag across it: a new Region there;
// - drag an orange edge: move that edge; drag the band along the top of the Region: move the whole Region;
// - hold the mouse down inside the Region: hear that spot (an audition at the root, from there, through the command
//   queue); outside the Region (M7 V4, sl-ui.js rawAuditionStart) the sound itself plays from there as recorded, with a
//   moving line on the waveform, and the readout says "outside the Region: the file as recorded";
// - a short click (under 300 ms) with notes selected sets their Start there (M6: model::setNoteSample, one undo step
//   "Set start", and a toast); outside the Region it says notes start inside it;
// - the wheel zooms around the pointer, Shift + wheel (or a sideways wheel) moves the view; when zoomed in, the
//   bar along the bottom shows the view and dragging it moves the view.
// A Region drag is one host gesture per edge and one undo step ("Region") when the mouse lets go; StrandLock keeps
// the exact f64 edges it set (INST, plan 2.2) while the parameters hold their floats.
//
// The heads' playheads (numbered lines with direction arrows) and the grains (dots) come from the engine's display
// frames, through the HeadsOverlay (M6), with the selected notes' Start markers under them.
//
// M7: the file line also says what listening found ("key A minor", "no clear pitch", "listening...") and which part of
// a long file is loaded; the suggestions and the part chips (ui/strip/PartChips) sit beside it (a starter's one
// "Parts" chip) or, for a file, on a row of their own under it; a hovered part chip's box is drawn dashed on the
// waveform; the part picker (ui/strip/PartPicker) covers the waveform while it is open; a Region drag asks for a root
// suggestion for the new Region (sl-ui.js stripUp: suggestRoot).

#include "HeadsOverlay.h"
#include "PartChips.h"
#include "PartPicker.h"
#include "WavePeaks.h"

#include "engine/DisplayFrame.h"
#include "ui/Controls.h"

#include <functional>
#include <memory>
#include <optional>

class StrandLockProcessor;

namespace sl::ui
{
    class WaveStrip final : public juce::Component
    {
    public:
        WaveStrip (const Theme&, StrandLockProcessor&);
        ~WaveStrip() override;

        /** The editor's timer: a new sound (its peaks), the Region, the root, the sound menu, the suggestions and the
            part picker. */
        void refresh();

        /** The project's editor settings changed under the window (T1): the strip's view as it is there now. */
        void followUiState();

        /** The strip's height for this window, the strip stripWidth wide: heightFor's, plus the rows a file's suggestions
            and part chips take when it has any (M7; more than one when they do not fit on one, fix pass UI7-1). */
        int preferredHeight (int windowHeight, int stripWidth) const noexcept;
        bool hasChipRow() const noexcept { return chipRow; }

        /** The rows a file's chips take on a strip this wide: 0 without a row of their own (fix pass UI7-1). */
        int chipRowsFor (int stripWidth) const noexcept;

        /** Called when preferredHeight changed (the chips' rows came, went or changed in number): MainView lays the page
            out again. */
        std::function<void()> onLayoutChange;

        /** The hint line while a part chip is hovered ("" = back to the mode's hint). */
        std::function<void (const juce::String&)> onHint;

        /** sl-ui-sample.js showPart: zoom so a small part fills about half the strip (the view is not an undo step). */
        void showPart (double start, double end);

        PartChips& getChips() noexcept { return chips; }
        PartPicker& getPicker() noexcept { return picker; }
        static constexpr int chipRowHeight = 26;

        /** The engine's newest display frame (copied), or null: no heads drawn. */
        void setDisplayFrame (const engine::DisplayFrame* frame);

        //==========================================================================================
        // The view: the part a .. b (fractions of the sound) shown, kept in the project (UIST strip view).

        /** sl-ui.js zoomStrip: the view's width times factor (at most the whole sound, at least 256 frames),
            around centre (the middle of the view when not given). */
        void zoom (double factor, std::optional<double> centre = std::nullopt);
        /** Show all: the whole sound (the Region stays as it is). */
        void showAll();
        /** sl-ui.js setStripView: a tiny or reversed range widens to the zoom limit. */
        void setView (double a, double b);
        double viewStart() const noexcept { return viewA; }
        double viewEnd() const noexcept { return viewB; }

        //==========================================================================================
        // Loading a sound.

        /** The starter menu picked starter i (0 .. 7, the menu's order: sawopen first). */
        void loadStarter (int index);
        /** Browse...: an async file chooser for audio files; the file picked loads. */
        void browse();
        /** A file from Browse or a drop: the toast says it is loading, and the worker loads it (rooted at C3). */
        void loadFile (const juce::File& file);

        /** Where the strip's toasts go (MainView shows them): the text and how long, in ms. */
        std::function<void (const juce::String&, int)> onToast;

        /** Called after the strip changed the clip (a click set the selected notes' Start): MainView refreshes the roll
            and the rows that show the notes. */
        std::function<void()> onEdit;

        /** Sound presets was clicked (M8 W2): MainView opens the menu at that button. */
        std::function<void (juce::Component&)> onPresets;

        //==========================================================================================
        // For the tests.

        const doc::SoundView* shownSound() const noexcept { return sound.get(); }
        const juce::String& headerText() const noexcept { return header; }
        juce::ComboBox& getSoundMenu() noexcept { return soundMenu; }
        FlatButton& getBrowseButton() noexcept { return browseButton; }
        FlatButton& getPresetsButton() noexcept { return presetsButton; }
        FlatButton& getZoomInButton() noexcept { return zoomIn; }
        FlatButton& getZoomOutButton() noexcept { return zoomOut; }
        FlatButton& getShowAllButton() noexcept { return showAllButton; }
        ChoiceBox& getAtEnd() noexcept { return *atEnd; }
        juce::Rectangle<int> getWaveArea() const noexcept { return waveArea; }
        const juce::String& getReadout() const noexcept { return readout; }
        /** The x (in this component) of a position in the sound (0..1), and back. */
        float xOf (double pos) const noexcept;
        double posOf (float x) const noexcept;
        /** How many heads and grains the last paint drew. */
        int headsDrawn() const noexcept { return overlay.headsDrawn(); }
        int grainsDrawn() const noexcept { return overlay.grainsDrawn(); }
        /** M7 V4: the last paint drew the line of the sound playing as recorded. */
        bool rawLineShown() const noexcept { return rawLineDrawn; }

        /** The live heads and the Start markers (M6). */
        HeadsOverlay& getOverlay() noexcept { return overlay; }

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

        /** The strip's height for a window this many logical pixels high (shell.html's --wave-h: 56 px at most
            720 px high, 72 at most 820, else 92; StrandLock's are a little taller, so the Region is easy to grab). */
        static int heightFor (int windowHeight) noexcept;

        static constexpr int columnWidth = 172, headerHeight = 28;
        static constexpr int band = 12;              // sl-ui.js BAND: the Region band along the top
        static constexpr float waveAlpha = 0.8f;     // renderWave's globalAlpha
        static constexpr int clickMs = 300;          // STRIP_CLICK_MS: a press held longer is listening
        static constexpr float edgeGrab = 7.0f;      // how near an edge the mouse takes it (stripDown)

    private:
        enum class Drag { none, pan, startEdge, endEdge, box, click };

        struct Region
        {
            double start = 0.0, end = 1.0;
        };

        Region regionNow() const;
        void setRegion (double start, double end);
        void beginRegionGesture (bool start, bool end);
        void endRegionGesture();
        double soundSeconds() const noexcept;
        double minRegionWidth() const noexcept;
        juce::String regionText (const Region& r) const;
        void fillSoundMenu();
        void makeHeader();
        void saveView();
        void auditionStop();
        void toast (const juce::String& text, int ms = 2600);
        void paintWave (juce::Graphics&, juce::Rectangle<float> area);
        void setStartAt (double pos, bool inside);
        bool updateStarts();
        juce::String headerExtra() const;   // M7: the loaded part and what listening found
        void layoutChips();
        int chipRowsAt (int stripWidth) const noexcept;   // the rows the chips take at this width (at least 1)

        const Theme& theme;
        StrandLockProcessor& processor;

        std::shared_ptr<const doc::SoundView> sound;
        std::shared_ptr<const WavePeaks> peaks;
        bool firstSound = true;

        // The view and the wave columns drawn for it (made again when the sound, the view or the width changes).
        double viewA = 0.0, viewB = 1.0;
        std::vector<WavePeaks::Column> columns;
        double columnsA = -1.0, columnsB = -1.0;
        int columnsWidth = -1;
        const doc::SoundView* columnsSound = nullptr;

        // What the file line and the Region show now.
        float paramStart = 0.0f, paramEnd = 1.0f;
        double exactStart = 0.0, exactEnd = 1.0;
        int root = 60;
        float cents = 0.0f;
        juce::String header, headerName, headerRest, extra;

        // The mouse.
        Drag drag = Drag::none;
        double dragPos0 = 0.0, dragMinWidth = 0.002, panWidth = 1.0;
        Region dragRegion0;
        float dragX0 = 0.0f;
        bool dragMoved = false, dragInside = false;
        double dragAt = 0.0;
        int auditionNote = -1;
        bool rawAudition = false;    // M7 V4: the sound plays as recorded (a press outside the Region)
        bool rawLineDrawn = false;
        juce::String readout;
        std::unique_ptr<ParamBinding> startBinding, endBinding;

        // The heads from the engine (a copy of the newest frame) and the selected notes' Start markers.
        HeadsOverlay overlay;

        juce::Rectangle<int> waveArea;
        juce::ComboBox soundMenu;
        FlatButton browseButton, presetsButton, zoomOut, zoomIn, showAllButton;
        std::unique_ptr<ChoiceBox> atEnd;
        std::unique_ptr<juce::FileChooser> chooser;

        // M7: the suggestions and part chips, the part picker, and whether the chips have a row of their own.
        PartChips chips;
        PartPicker picker;
        bool chipRow = false;
        int chipRowCount = 0;              // the rows the chips took at the last layout (fix pass UI7-1)
        std::uint64_t pickerOffered = 0;   // the user load the picker opened for by itself

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WaveStrip)
    };
}
