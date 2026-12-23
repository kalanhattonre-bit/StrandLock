#pragma once

// M8.6 S1: what the M8.5 build saved and played, for M8.6's "parity" row (PLUGIN-PLAN 4 M8.6: with every new parameter and lane at
// its default, M8.5's own states play unchanged, bit for bit). The M8.5 build itself wrote Tests/fixtures/state/m85_*.bin and
// printed the hash of what each plays (branch m86-m85-baseline: M8.5's last commit with this file and one test alone). M8.6's
// builds load the same files and have to play the same samples. render is the same code in both.

#include "PluginProcessor.h"
#include "support/Harness.h"
#include "support/TestSignals.h"

#include <string>
#include <vector>

namespace sl::test::m85
{
    inline constexpr const char* kNames[] = { "m85_tape", "m85_voice", "m85_cloud", "m85_lock" };
    inline constexpr double kRates[] = { 48000.0, 96000.0 };

    /** Six seconds at 126 bpm: Play inside the notes at beat 5.3, a jump back to beat 1.7 after two seconds, Stop after three (the
        live keys sound on alone), Play again at beat 9.1 after three and a half. With them: trigger notes in the zone's first
        notes (C-2 up; a pattern that follows the song hears them as keys), a live chord held by the pedal, both wheels, the bend. */
    inline harness::Rendered render (StrandLockProcessor& p, double sampleRate)
    {
        p.waitForSounds();
        p.waitForSnapshot();
        harness::FakePlayHead head;
        head.info.setBpm (126.0);
        p.setPlayHead (&head);
        const auto at = [sampleRate] (double seconds) { return (juce::int64) (seconds * sampleRate); };
        std::vector<harness::MidiEvent> events;
        events.push_back (harness::noteOn (at (0.0), 0, 100));
        for (const int note : { 48, 55, 64 })
            events.push_back (harness::noteOn (at (0.3) + note, note, 60 + note / 2));
        events.push_back (harness::controller (at (0.5), 1, 90));
        events.push_back (harness::noteOn (at (0.9) + 11, 1, 90));
        events.push_back (harness::noteOff (at (0.95), 0));
        events.push_back (harness::controller (at (1.0), 64, 127));
        events.push_back (harness::pitchBend (at (1.2), 12000));
        for (const int note : { 48, 55, 64 })
            events.push_back (harness::noteOff (at (1.4), note));
        events.push_back (harness::controller (at (1.6), 2, 40));
        events.push_back (harness::controller (at (2.2), 64, 0));
        events.push_back (harness::noteOn (at (2.3), 67, 112));
        events.push_back (harness::noteOff (at (3.2), 67));
        events.push_back (harness::noteOff (at (3.6), 1));
        events.push_back (harness::noteOn (at (3.7) + 5, 2, 100));
        events.push_back (harness::noteOff (at (5.2), 2));
        auto out = harness::render (p, sampleRate, at (6.0), harness::cycledBlocks ({ 512, 256, 480, 33, 512 }), events, 512,
                                    [&] (juce::int64 start, int)
                                    {
                                        const double t = (double) start / sampleRate, beats = 126.0 / 60.0;
                                        const bool stopped = t >= 3.0 && t < 3.5;
                                        head.info.setIsPlaying (! stopped);
                                        head.info.setPpqPosition (t < 2.0 ? 5.3 + t * beats
                                                                  : t < 3.0 ? 1.7 + (t - 2.0) * beats
                                                                  : stopped ? 1.7 + beats
                                                                            : 9.1 + (t - 3.5) * beats);
                                    });
        p.setPlayHead (nullptr);
        p.releaseResources();
        return out;
    }

    inline std::string hashOf (const harness::Rendered& r) { return signals::hex8 (signals::fnvF32 ({ r.left, r.right })); }
}
