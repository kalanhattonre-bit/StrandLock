#include "TriggerClip.h"

namespace sl::ui::bank
{
    namespace
    {
        constexpr int kTicksPerBeat = 960;
        constexpr int kTrackName = 3;   // the meta event that names a track
        constexpr juce::uint8 kVelocity = 100;
    }

    juce::MemoryBlock triggerMidi (int note, double beats, const juce::String& name)
    {
        const int key = juce::jlimit (0, 127, note);
        juce::MidiMessageSequence track;
        if (name.isNotEmpty())
            track.addEvent (juce::MidiMessage::textMetaEvent (kTrackName, name), 0.0);
        track.addEvent (juce::MidiMessage::noteOn (1, key, kVelocity), 0.0);
        track.addEvent (juce::MidiMessage::noteOff (1, key), juce::jmax (1.0, beats * (double) kTicksPerBeat));

        juce::MidiFile file;
        file.setTicksPerQuarterNote (kTicksPerBeat);
        file.addTrack (track);
        juce::MemoryBlock bytes;
        {
            juce::MemoryOutputStream out (bytes, false);
            file.writeTo (out, 1);
        }
        return bytes;
    }

    juce::File triggerFolder()
    {
        return juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("StrandLock patterns");
    }

    juce::File writeTriggerFile (int slot, int note, double beats, const juce::String& name)
    {
        // Cubase may name the part after the file, so the pattern's name is in it
        const auto number = juce::String (slot + 1);
        const auto wanted = name.isEmpty() ? "Pattern " + number : "Pattern " + number + " " + name;
        const auto legal = juce::File::createLegalFileName (wanted).trim();
        const auto file = triggerFolder().getChildFile ((legal.isEmpty() ? "Pattern " + number : legal) + ".mid");
        const auto bytes = triggerMidi (note, beats, name.isEmpty() ? "Pattern " + number : name);
        if (! triggerFolder().createDirectory().wasOk() || ! file.replaceWithData (bytes.getData(), bytes.getSize()))
            return {};
        return file;
    }

    bool isTriggerDrag (const juce::StringArray& files)
    {
        const auto folder = triggerFolder();
        for (const auto& path : files)
            if (juce::File::isAbsolutePath (path) && juce::File (path).isAChildOf (folder))
                return true;
        return false;
    }
}
