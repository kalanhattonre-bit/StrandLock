// The ruler, StrandLock's own start marker and the corner button over the piano keys (T1, PLUGIN-PLAN 7.14 decisions 9 to 12).
// Rows:
// - presses at three zooms, scrolled and not, give the grid's nearest beat; Free and Shift the beat under the mouse; before bar 1
//   and past the end nothing; a drag moves the marker and plays from it when the button comes up;
// - a right-click takes the marker away; while Cubase plays the marker moves and Cubase plays on; the messages for each;
// - the corner button and the Sample tab's Preview are one switch, and the paused notice comes once;
// - the marker stands in the ruler and in the roll, and in a pattern too short for it at bar 1.
// And the pictures of it all for review.

#include <juce_audio_processors/juce_audio_processors.h>

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "engine/DisplayFrame.h"
#include "model/Clip.h"
#include "support/Check.h"
#include "support/Harness.h"
#include "support/TestRegistry.h"
#include "ui/MainView.h"
#include "ui/PreviewWords.h"
#include "ui/Theme.h"
#include "ui/roll/RollView.h"
#include "ui/roll/Ruler.h"
#include "ui/tabs/SampleTab.h"

#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using ui::MainView;
    using ui::ThemeId;
    using ui::Tok;

    constexpr double kSr = 48000.0;
    constexpr int kBlock = 256;

    juce::MouseEvent mouse (juce::Component& c, double x, juce::ModifierKeys mods = juce::ModifierKeys::leftButtonModifier)
    {
        const auto now = juce::Time::getCurrentTime();
        const juce::Point<float> at { (float) x, 8.0f };
        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at, mods, juce::MouseInputSource::defaultPressure,
                                 juce::MouseInputSource::defaultOrientation, juce::MouseInputSource::defaultRotation,
                                 juce::MouseInputSource::defaultTiltX, juce::MouseInputSource::defaultTiltY,
                                 &c, &c, now, at, now, 1, false);
    }

    model::Clip shortClip (int bars)
    {
        model::Clip c = model::newClip (bars);
        const double pitches[] = { 60, 64, 67, 62 };
        for (int i = 0; i < 4; ++i)
            c.notes.push_back (std::make_shared<const model::Note> (model::mkNote (pitches[i], i * 1.5 + 0.5, 1.25, std::string (1, (char) ('a' + i)))));
        return c;
    }

    /** The whole window on a processor, with Cubase and a clock of our own; the roll's messages are kept. */
    struct Rig
    {
        StrandLockProcessor p;
        harness::FakePlayHead head;
        std::unique_ptr<StrandLockEditor> editor;
        std::vector<juce::String> toasts;
        juce::AudioBuffer<float> buffer { 2, kBlock };
        juce::MidiBuffer midi;
        double now = 1000.0;
        int plays = 0;   // how often the ruler asked to play

        explicit Rig (int bars)
        {
            p.setPlayHead (&head);
            p.setPlayConfigDetails (0, 2, kSr, kBlock);
            p.prepareToPlay (kSr, kBlock);
            p.waitForSounds();
            settings();
            editor = std::make_unique<StrandLockEditor> (p);
            p.editClip ("start", shortClip (bars));
            p.waitForSnapshot();
            roll().clock = [this] { return now; };
            tab().clock = [this] { return now; };
            roll().onToast = [this] (const juce::String& t) { toasts.push_back (t); };
            roll().onToastFor = [this] (const juce::String& t, int) { toasts.push_back (t); };
            auto& ruler = roll().getRuler();
            ruler.onPlay = [this, was = ruler.onPlay]
            {
                ++plays;
                was();
            };
            block (false);
            roll().edited();
            editor->refreshNow();
        }

        ~Rig()
        {
            editor.reset();
            settings();
            p.setPlayHead (nullptr);
            p.releaseResources();
        }

        Rig (const Rig&) = delete;
        Rig& operator= (const Rig&) = delete;

        void settings()
        {
            auto& s = p.getUserSettings();
            s.setTheme (state::Theme::dark);
            s.setUiScalePercent (100);
            s.setKeysDefault (false);
        }

        ui::roll::RollView& roll() { return editor->getView().getRoll(); }
        ui::SampleTab& tab() { return editor->getView().getSampleTab(); }

        void block (bool playing)
        {
            head.info.setIsPlaying (playing);
            head.info.setBpm (120.0);
            head.info.setPpqPosition (1.0);
            p.processBlock (buffer, midi);
        }

        void look()
        {
            roll().refresh();
            tab().sync();
        }

        /** Where a beat is on the ruler. */
        double xOf (double beat) { return beat * roll().getGeometry().beatWidth() - roll().getGeometry().scrollX(); }

        void press (double x, juce::ModifierKeys mods = juce::ModifierKeys::leftButtonModifier)
        {
            auto& r = roll().getRuler();
            r.mouseDown (mouse (r, x, mods));
            r.mouseUp (mouse (r, x, juce::ModifierKeys()));
        }

        bool markerIs (std::optional<double> beat, double tolerance = 1e-9)
        {
            const auto m = p.getStartMarker();
            return m.has_value() == beat.has_value() && (! beat || std::abs (*m - *beat) < tolerance);
        }

        bool said (const juce::String& text) const { return ! toasts.empty() && toasts.back() == text; }
    };

    const juce::ModifierKeys kRight { juce::ModifierKeys::rightButtonModifier };
    const juce::ModifierKeys kLeftShift { juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::shiftModifier };
}

SL_TEST ("ui", rulerPressSetsTheMarker)
{
    section ("The ruler: a press puts the start marker on the grid's nearest beat and plays, at three zooms, scrolled and not; Free and Shift exactly");

    Rig r (16);
    auto& roll = r.roll();
    int right = 0, total = 0, scrolled = 0;
    for (const double zoom : { 0.5, 2.0, 3.0 })   // each times the one before: 0.5, 1 and 3 times the first width
    {
        roll.zoomBy (zoom, 1.0);
        for (const double scroll : { 0.0, 330.0 })
        {
            roll.setScroll (scroll, roll.getGeometry().scrollY());
            scrolled += roll.getGeometry().scrollX() > 0.0 ? 1 : 0;
            for (const double grid : { 1.0, 0.25, 0.0 })
            {
                roll.setGrid (grid);
                const auto& geo = roll.getGeometry();
                for (const double px : { 60.0, 211.0, 397.0 })
                {
                    const double beat = (px + geo.scrollX()) / geo.beatWidth();   // the mouse's own beat
                    const double want = grid > 0.0 ? std::floor (beat / grid + 0.5) * grid : beat;
                    r.press (px);
                    ++total;
                    right += r.markerIs (want) && r.p.isPreviewOn() ? 1 : 0;
                    r.press (px, kLeftShift);
                    ++total;
                    right += r.markerIs (beat) ? 1 : 0;
                    r.p.setPreview (false);
                }
            }
        }
    }
    check (right == total && total == 108 && scrolled >= 2, fmt ("%d of %d presses on the right beat (%d views scrolled)", right, total, scrolled));
}

SL_TEST ("ui", rulerEndsDragsAndRightClicks)
{
    section ("The ruler: nothing past the pattern's end, a drag plays when the button comes up, a right-click takes the marker away");

    Rig r (2);   // 8 beats
    auto& roll = r.roll();
    auto& ruler = roll.getRuler();
    roll.setGrid (1.0);
    r.press (r.xOf (8.4));
    check (r.xOf (8.4) < ruler.getWidth() && r.markerIs (std::nullopt) && ! r.p.isPreviewOn() && r.plays == 0, "a press past the pattern's end does nothing");
    r.press (r.xOf (7.9));
    check (r.markerIs (7.0) && r.p.isPreviewOn(), "a press close to the end takes the last beat of the grid");

    r.plays = 0;
    ruler.mouseDown (mouse (ruler, r.xOf (2.1)));
    const bool down = r.plays == 1 && r.markerIs (2.0);
    ruler.mouseDrag (mouse (ruler, r.xOf (2.3)));
    ruler.mouseDrag (mouse (ruler, r.xOf (4.2)));
    ruler.mouseDrag (mouse (ruler, r.xOf (5.1)));
    const bool dragging = r.plays == 1 && r.markerIs (5.0);
    ruler.mouseDrag (mouse (ruler, r.xOf (9.0)));
    ruler.mouseDrag (mouse (ruler, -40.0 - ruler.getX()));
    const bool stays = r.markerIs (5.0);
    ruler.mouseUp (mouse (ruler, r.xOf (5.1), juce::ModifierKeys()));
    check (down && dragging && stays && r.plays == 2, fmt ("a drag moves it, keeps it inside the pattern, and plays from it at the end (%d plays)", r.plays));
    r.press (r.xOf (3.0));
    check (r.plays == 3, "a press without a drag plays once");

    r.look();
    check (roll.getPlayButton().getToggleState(), "the corner button shows Stop");
    r.toasts.clear();
    r.press (r.xOf (6.0), kRight);
    check (r.markerIs (std::nullopt) && r.said (ui::words::markerRemoved) && r.p.isPreviewOn() && r.plays == 3, "a right-click takes the marker away and Preview plays on");
    r.toasts.clear();
    r.press (r.xOf (6.0), kRight);
    check (r.toasts.empty(), "with no marker a right-click says nothing");
}

SL_TEST ("ui", rulerAndTheCornerButton)
{
    section ("The corner button and the Sample tab's Preview are one switch; Cubase's Play wins; the paused notice comes once");

    Rig r (4);
    auto& roll = r.roll();
    auto& corner = roll.getPlayButton();
    auto& preview = r.tab().getPreview();
    r.look();
    const bool off = ! corner.getToggleState() && ! preview.getToggleState() && corner.getTooltip() == ui::words::playHere;
    corner.onClick();
    r.block (false);
    r.look();
    check (off && corner.getToggleState() && preview.getToggleState() && r.p.isPreviewPlaying() && corner.getTooltip() == ui::words::stopHere,
           "the corner button starts it, and the Sample tab says so too");
    preview.onClick();
    r.block (false);
    r.look();
    check (! corner.getToggleState() && ! preview.getToggleState() && ! r.p.isPreviewPlaying(), "the Sample tab stops it, and the corner button shows Play");

    const auto piano = roll.getPiano().getBounds();
    check (corner.isVisible() && corner.getWidth() >= 20 && corner.getHeight() >= 12 && corner.getRight() <= piano.getRight() && corner.getBottom() <= piano.getY() && ! corner.getBounds().intersects (roll.getRuler().getBounds()),
           fmt ("it stands over the piano keys, clear of them and of the ruler (%s)", corner.getBounds().toString().toRawUTF8()));

    r.block (true);
    r.look();
    r.toasts.clear();
    corner.onClick();
    const bool told = r.said (ui::words::playWhileCubase) && ! r.p.isPreviewOn();
    roll.setGrid (1.0);
    r.press (r.xOf (3.1));
    check (told && r.said (ui::words::markerWhileCubase) && r.markerIs (3.0) && ! r.p.isPreviewOn(), "while Cubase plays the marker moves, nothing else does, and both say why");

    // Cubase was playing in the last block StrandLock got, then gave it no more: that is not playing
    r.look();
    r.now += 300.0;
    corner.onClick();
    r.look();
    r.toasts.clear();
    r.now += 249.0;
    r.look();
    const bool notYet = r.toasts.empty() && r.p.isPreviewOn();
    r.now += 1.0;
    r.look();
    const bool once = r.toasts.size() == 1 && r.said (ui::words::previewPaused);
    r.now += 5000.0;
    r.look();
    r.block (false);
    r.look();
    r.now += 5000.0;
    r.look();
    check (notYet && once && r.toasts.size() == 1, fmt ("no block for 250 ms with Preview on: the notice, once (%d)", (int) r.toasts.size()));
}

SL_TEST ("ui", rulerDrawsTheMarker)
{
    section ("The marker is drawn in the ruler and through the roll, follows the view, and stands at bar 1 in a pattern too short for it");

    Rig r (4);
    auto& roll = r.roll();
    const ui::Theme theme (ThemeId::dark);
    const auto ink = theme (Tok::playhead);
    const auto isInk = [ink] (juce::Colour c)
    {
        return std::abs (c.getRed() - ink.getRed()) <= 4 && std::abs (c.getGreen() - ink.getGreen()) <= 4 && std::abs (c.getBlue() - ink.getBlue()) <= 4;
    };
    const auto shotOf = [] (juce::Component& c) { return c.createComponentSnapshot (c.getLocalBounds(), true, 1.0f, juce::SoftwareImageType()); };
    const auto inkIn = [&] (juce::Component& c, juce::Rectangle<int> area)
    {
        const auto image = shotOf (c);
        int n = 0;
        for (int y = area.getY(); y < area.getBottom(); ++y)
            for (int x = area.getX(); x < area.getRight(); ++x)
                n += image.getBounds().contains (x, y) && isInk (image.getPixelAt (x, y)) ? 1 : 0;
        return n;
    };
    const auto inRuler = [&] (double beat) { return inkIn (roll.getRuler(), { (int) r.xOf (beat) - 9, 0, 19, roll.getRuler().getHeight() }); };
    const auto inRoll = [&] (double beat)
    {
        const auto canvas = roll.getCanvasArea();
        return inkIn (roll, { canvas.getX() + (int) r.xOf (beat) - 1, canvas.getY(), 4, canvas.getHeight() });
    };
    r.look();
    const bool before = inRuler (5.0) == 0 && inRoll (5.0) == 0;
    r.p.setStartMarker (5.0);
    r.look();
    const int tri = inRuler (5.0), line = inRoll (5.0);
    check (before && tri > 40 && line > 0, fmt ("at beat 5: %d pixels in the ruler, %d down the roll", tri, line));
    r.p.setStartMarker (2.0);
    r.look();
    check (inRuler (5.0) == 0 && inRoll (5.0) == 0 && inRuler (2.0) > 40, "moved, nothing stays behind");
    r.p.setStartMarker (9.0);
    r.p.editClip ("short", shortClip (1));
    r.look();
    check (inRuler (9.0) == 0 && inRuler (0.0) > 10 && r.markerIs (9.0), "in a pattern too short for it it stands at bar 1, where Preview starts then");
}

//==================================================================================================
namespace
{
    juce::Image shootStart (ThemeId theme, int width, int scale, bool playing, bool withPlayhead = false)
    {
        StrandLockProcessor proc;
        proc.waitForSounds();
        proc.setPlayConfigDetails (0, 2, kSr, kBlock);
        proc.prepareToPlay (kSr, kBlock);
        auto& settings = proc.getUserSettings();
        settings.setTheme (theme);
        settings.setUiScalePercent (scale);
        settings.setKeysDefault (false);
        juce::Image image;
        {
            StrandLockEditor editor (proc);
            editor.setLogicalSize (width, width < 1000 ? 560 : 680);
            auto& view = editor.getView();
            view.openTab (MainView::sampleTab);
            proc.setStartMarker (5.0);
            proc.setPreview (playing);
            view.getRoll().edited();
            editor.refreshNow();
            if (withPlayhead)
            {
                auto frame = std::make_unique<engine::DisplayFrame>();
                frame->playing = true;
                frame->beat = 5.25;
                view.getRoll().setDisplayFrame (frame.get());
            }
            image = editor.createComponentSnapshot (editor.getLocalBounds(), true, 1.0f);
        }
        proc.releaseResources();
        settings.setTheme (state::Theme::dark);
        settings.setUiScalePercent (100);
        return image;
    }
}

SL_SNAPSHOT (t1_start_off_dark_1100)      { return shootStart (ThemeId::dark, 1100, 100, false); }
SL_SNAPSHOT (t1_start_on_dark_1100)       { return shootStart (ThemeId::dark, 1100, 100, true, true); }
SL_SNAPSHOT (t1_start_off_light_1100)     { return shootStart (ThemeId::light, 1100, 100, false); }
SL_SNAPSHOT (t1_start_on_light_1100)      { return shootStart (ThemeId::light, 1100, 100, true, true); }
SL_SNAPSHOT (t1_start_on_dark_900)        { return shootStart (ThemeId::dark, 900, 100, true); }
SL_SNAPSHOT (t1_start_off_light_900)      { return shootStart (ThemeId::light, 900, 100, false); }
SL_SNAPSHOT (t1_start_off_dark_1100_200)  { return shootStart (ThemeId::dark, 1100, 200, false); }
SL_SNAPSHOT (t1_start_on_light_1100_200)  { return shootStart (ThemeId::light, 1100, 200, true, true); }
SL_SNAPSHOT (t1_start_on_dark_900_200)    { return shootStart (ThemeId::dark, 900, 200, true); }
SL_SNAPSHOT (t1_start_off_light_900_200)  { return shootStart (ThemeId::light, 900, 200, false); }
