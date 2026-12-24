// RollView: StrandLock's own start marker (PLUGIN-PLAN 7.14 decisions 9 to 12). The ruler's mouse sets it, the corner button over
// the piano keys plays from it, and a dashed line shows it in the roll.

#include "RollView.h"

#include "PluginProcessor.h"
#include "model/Glides.h"
#include "ui/PreviewWords.h"

#include <cmath>

namespace sl::ui::roll
{
    void RollView::setupStart()
    {
        ruler.setTooltip (words::ruler);
        ruler.onPress = [this]
        {
            if (onPress)
                onPress();
            closeMenu();
        };
        ruler.grid = [this] { return getGrid(); };
        ruler.onMarker = [this] (double beat)
        {
            processor.setStartMarker (beat);
            syncStart();
        };
        ruler.onPlay = [this]
        {
            if (cubasePlays())
                toast (words::markerWhileCubase);
            else
                processor.playFromStart();
            syncStart();
        };
        ruler.onRemove = [this]
        {
            if (! processor.getStartMarker())
                return;
            processor.clearStartMarker();
            syncStart();
            toast (words::markerRemoved);
        };

        playButton = std::make_unique<FlatButton> (theme, juce::String(), FlatButton::Icon::play);
        playButton->setTooltip (words::playHere);
        playButton->onClick = [this]
        {
            if (processor.isPreviewOn())
                processor.setPreview (false);
            else if (cubasePlays())
                toast (words::playWhileCubase);
            else
                processor.setPreview (true);   // from the marker, or from Cubase's cursor
            syncStart();
        };
        addAndMakeVisible (*playButton);
    }

    /** No block for 250 ms: Cubase does not ask StrandLock for sound now, whatever its last block said. */
    bool RollView::blocksRest()
    {
        const double now = clock ? clock() : juce::Time::getMillisecondCounterHiRes();
        const auto blocks = processor.getBlocksProcessed();
        if (blocks != blocksSeen || blocksSince < 0.0)
        {
            blocksSeen = blocks;
            blocksSince = now;
        }
        return now - blocksSince >= 250.0;
    }

    bool RollView::cubasePlays()
    {
        return ! blocksRest() && processor.isHostPlaying();
    }

    std::optional<double> RollView::startBeat() const
    {
        const auto marker = processor.getStartMarker();
        const auto clip = processor.getDocument().current();
        if (! marker || clip == nullptr)
            return std::nullopt;
        return *marker < model::loopBeats (*clip) ? *marker : 0.0;   // a pattern too short for it starts at bar 1
    }

    void RollView::syncStart()
    {
        const bool rest = blocksRest(), on = processor.isPreviewOn();
        if (on != playShown)
        {
            playShown = on;
            blocksSince = clock ? clock() : juce::Time::getMillisecondCounterHiRes();   // the 250 ms count from here
            pausedSaid = false;
            playButton->setToggleState (on, juce::dontSendNotification);
            playButton->setIcon (on ? FlatButton::Icon::stop : FlatButton::Icon::play);
            playButton->setTooltip (on ? words::stopHere : words::playHere);
        }
        else if (on && rest && ! pausedSaid)
        {
            pausedSaid = true;   // once for each time it goes on
            if (onToastFor)
                onToastFor (words::previewPaused, 9000);
            else
                toast (words::previewPaused);
        }

        const auto now = startBeat();
        if (now.has_value() == marker.has_value() && (! now || juce::exactlyEqual (*now, *marker)))
            return;
        repaintBeat (marker);
        marker = now;
        repaintBeat (marker);
        ruler.setMarker (marker);
    }

    void RollView::repaintBeat (std::optional<double> beat)
    {
        if (! beat)
            return;
        const auto& geo = getGeometry();
        const double x = *beat * geo.beatWidth() - geo.scrollX();
        if (std::isfinite (x) && x > -8.0 && x < (double) getCanvasArea().getWidth() + 8.0)
            repaintCanvasArea ({ (int) std::floor (x) - 2, 0, 5, getCanvasArea().getHeight() });
    }

    void RollView::paintStart (juce::Graphics& g, double scrollX) const
    {
        if (! marker)
            return;
        const double x = std::floor (*marker * getGeometry().beatWidth() - scrollX) + 0.5;   // on whole pixels, so it is one sharp line
        if (! std::isfinite (x) || x < -2.0 || x > (double) getCanvasArea().getWidth() + 2.0)
            return;
        // thin and dashed, apart from the solid playhead
        const float dashes[] = { 5.0f, 4.0f };
        g.setColour (theme (Tok::playhead));
        g.drawDashedLine ({ (float) x, 0.0f, (float) x, (float) getCanvasArea().getHeight() }, dashes, 2, 1.0f);
    }
}
