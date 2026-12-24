#pragma once

// Is this source tree a release candidate? (PLUGIN-PLAN 7.13.) Three things freeze together: docs/parameters-v1.json, the tables
// of Tests/Fingerprints.h and the state files Tests/fixtures/state/v1_0_*.bin. Until the frozen parameters are there, the other
// two may be missing. From then on, in the build of a v* tag, and in a rehearsal of one (the workflow sets STRANDLOCK_REHEARSAL,
// 7.13 decision 12 (f)), a missing one is a failed check and not a quiet pass.

#include "support/FixtureJson.h"
#include "support/TestRegistry.h"

#include <juce_core/juce_core.h>

#include <string>

namespace sl::test::release
{
    /** The rule: the frozen parameters are there, or a tag is built (gitRef: GITHUB_REF), or one is rehearsed. */
    inline bool isCandidate (bool frozen, const juce::String& gitRef, const juce::String& rehearsal)
    {
        return frozen || gitRef.startsWith ("refs/tags/v") || rehearsal == "1";
    }

    inline bool isCandidate()
    {
        std::string bytes;
        return isCandidate (fixture::readFile (options().repoRoot + "/docs/parameters-v1.json", bytes),
                            juce::SystemStats::getEnvironmentVariable ("GITHUB_REF", {}),
                            juce::SystemStats::getEnvironmentVariable ("STRANDLOCK_REHEARSAL", {}));
    }
}
