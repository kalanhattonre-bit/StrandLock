#pragma once

// What StrandLock says about Preview: the Sample tab's button, the button in the corner over the piano keys and the ruler are the
// same switch, so they use the same words (PLUGIN-PLAN 7.8 decision 3, 7.14 decisions 9 to 11).

#include <juce_core/juce_core.h>

namespace sl::ui::words
{
    /** No block arrives while Preview is on: Cubase has paused StrandLock. */
    inline const juce::String previewPaused = "Cubase has paused StrandLock while it is stopped, so Preview cannot play. To use Preview, turn off this option in Cubase: "
                                              "Edit > Preferences > VST > Plug-ins > \"Suspend VST 3 plug-in processing when no audio signals are received\".";

    // the corner button
    inline const juce::String playHere = "Play this pattern while Cubase is stopped: from your start marker (click the ruler to set one), or from Cubase's cursor.";
    inline const juce::String stopHere = "Stop: this pattern is playing while Cubase is stopped.";
    inline const juce::String playWhileCubase = "Cubase is playing. This button plays the pattern while Cubase is stopped.";

    // the ruler
    inline const juce::String ruler = "Click to play this pattern from here while Cubase is stopped. Drag moves your start marker, a right-click takes it away.";
    inline const juce::String markerWhileCubase = "Cubase is playing. Your start marker counts when Cubase is stopped.";
    inline const juce::String markerRemoved = "Start marker removed. Preview starts at Cubase's cursor again.";
}
