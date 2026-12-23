#pragma once

// The MIDI clip a pattern's drag handle drags onto a Cubase track (M8.5; PLUGIN-PLAN 4 "M8.5" deliverable 2, 7.11 decision 12):
// one note, the pattern's trigger note, as long as the pattern. The file holds no tempo and no time signature, so Cubase keeps
// the project's own. Its track is named after the pattern.
//
// A drag to another program needs a real file. It is written into a folder of its own among the temporary files, one per slot,
// and stays there, because Cubase may read it only after the drop. Message thread only.

#include <juce_audio_basics/juce_audio_basics.h>

namespace sl::ui::bank
{
    /** The MIDI file's bytes: one note from 0 for beats quarter notes, on channel 1. */
    juce::MemoryBlock triggerMidi (int note, double beats, const juce::String& name);

    /** The folder the drags' files go into. */
    juce::File triggerFolder();

    /** Writes the clip of a slot (0 .. 15). An empty File when it could not be written. */
    juce::File writeTriggerFile (int slot, int note, double beats, const juce::String& name);

    /** These files are a drag that StrandLock started itself: its own window does not take them. */
    bool isTriggerDrag (const juce::StringArray& files);
}
