#pragma once

// The sound fingerprints of the built-in sound presets (PLUGIN-PLAN 7.13 decision 5).
//
// Empty: the tables come with the release candidate (M9 part R4), from the StrandLock-Fingerprints artifact of CI's Windows run.
// How: tools/README-release.md. Until then the test says "no fingerprints yet" and passes.
//
// Never make them again to make a test pass. When the sound changes on purpose, the commit says so.

namespace sl::test::fingerprints
{
    /** The tables below, one per preset and note in this order: 0 = none made yet. */
    inline constexpr int kNumPrints = 0;

    struct Print
    {
        const char* preset;   // model::SoundPreset::id
        int note;             // MIDI
    };

    inline constexpr Print kPrints[] = { { "", 0 } };
    inline constexpr float kTables[] = { 0.0f };
}
