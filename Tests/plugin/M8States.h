#pragma once

// M8.5 P2: what the M8 build saved and played, for the "bank state" row (PLUGIN-PLAN 4 M8.5: a state with no CLPS renders bit for bit
// with the M8 build). The M8 build itself wrote Tests/fixtures/state/m8-*.bin and printed each one's hash (branch
// m85-m8-baseline: M8's last commit and this test alone); the bank's build loads the same files and has to play the same
// samples. m8Render is the same code in both.

#include "PluginProcessor.h"
#include "support/Harness.h"
#include "support/TestSignals.h"

#include <string>
#include <vector>

namespace sl::test::m8
{
    inline constexpr const char* kNames[] = { "m8_tape", "m8_voice", "m8_cloud", "m8_lock" };

    /** Four seconds from bar 4 at 120 bpm, over the loop end of a 4-bar clip, with a live chord, a wheel and a bend over them. */
    inline harness::Rendered render (StrandLockProcessor& p)
    {
        p.waitForSounds();
        p.waitForSnapshot();
        harness::FakePlayHead head;
        head.info.setBpm (120.0);
        head.info.setIsPlaying (true);
        p.setPlayHead (&head);
        std::vector<harness::MidiEvent> events;
        for (const int note : { 48, 55, 64 })
        {
            events.push_back (harness::noteOn (4801, note, 100));
            events.push_back (harness::noteOff (72000, note));
        }
        events.push_back (harness::controller (20000, 1, 90));
        events.push_back (harness::pitchBend (30000, 12000));
        auto out = harness::render (p, 48000.0, 192000, harness::fixedBlocks (512), events, 512,
                                    [&head] (juce::int64 start, int) { head.info.setPpqPosition (12.0 + (double) start / 24000.0); });
        p.setPlayHead (nullptr);
        p.releaseResources();
        return out;
    }

    inline std::string hashOf (const harness::Rendered& r) { return signals::hex8 (signals::fnvF32 ({ r.left, r.right })); }
}
