// Only on the branch m85-m8-baseline (M8's last commit and this test): the states the M8 build saves, and the hash of what it
// plays from each. M8.5's test_bank_state.cpp loads the same files and has to play the same samples.

#include "M8States.h"
#include "SongRig.h"

#include "model/Presets.h"
#include "support/Check.h"
#include "support/TestRegistry.h"

#include <cstring>

namespace
{
    using namespace sl;
    using namespace sl::test;

    juce::MemoryBlock stateOf (int which)
    {
        StrandLockProcessor p;
        p.waitForSounds();
        const char* const clips[] = { "strand-demo", "legato-lead", "scatter-18t", "bloom" };
        p.loadClipPreset (clips[which]);
        if (which == 1)
        {
            p.loadStarterSound (sounds::StarterId::vowel);
            p.waitForSounds();
        }
        songs::setPlain (p, params::P::engine, which == 0 ? 0.0f : which == 1 ? 1.0f : 2.0f);
        songs::setPlain (p, params::P::lock, which == 3 ? 1.0f : 0.0f);
        songs::setPlain (p, params::P::heads, which == 2 ? 3.0f : 2.0f);
        songs::setPlain (p, params::P::vibOffset, 0.2f);
        songs::setPlain (p, params::P::toneOffset, -0.1f);
        songs::setPlain (p, params::P::macro3, 0.7f);
        p.setRegionStep (0.123456789, 0.87654321, "Region");
        auto s = p.getInstState();
        s.seed = 11 + which;
        s.key = 9;
        s.scale = "Minor";
        p.setInstState (s);
        return songs::saveOf (p);
    }
}

SL_STATE_FIXTURE (m8_tape) { return stateOf (0); }
SL_STATE_FIXTURE (m8_voice) { return stateOf (1); }
SL_STATE_FIXTURE (m8_cloud) { return stateOf (2); }
SL_STATE_FIXTURE (m8_lock) { return stateOf (3); }

SL_TEST ("state", m8Baseline)
{
    section ("What the M8 build saves and plays");
    for (int i = 0; i < 4; ++i)
    {
        const auto blob = stateOf (i);
        StrandLockProcessor p;
        p.setStateInformation (blob.getData(), (int) blob.getSize());
        const auto again = songs::saveOf (p);
        const auto r = m8::render (p);
        double loud = 0.0;
        for (const float x : r.left)
            loud = juce::jmax (loud, (double) std::abs (x));
        check (loud > 0.05 && again == blob, fmt ("M8-BASELINE %s: %d bytes, hash %s, loudest %.3f", m8::kNames[i], (int) blob.getSize(), m8::hashOf (r).c_str(), loud));
    }
}
