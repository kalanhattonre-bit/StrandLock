#pragma once

// Is this source tree a release candidate? (PLUGIN-PLAN 7.13.) Three things freeze together: docs/parameters-v1.json, the tables
// of Tests/Fingerprints.h and the state files Tests/fixtures/state/v1_0_*.bin. Until the frozen parameters are there, the other
// two may be missing. From then on, and in the build of a v* tag, a missing one is a failed check and not a quiet pass.

#include "support/FixtureJson.h"
#include "support/TestRegistry.h"

#include <juce_core/juce_core.h>

#include <string>

namespace sl::test::release
{
    inline bool isCandidate()
    {
        std::string bytes;
        return fixture::readFile (options().repoRoot + "/docs/parameters-v1.json", bytes)
            || juce::SystemStats::getEnvironmentVariable ("GITHUB_REF", {}).startsWith ("refs/tags/v");
    }
}
