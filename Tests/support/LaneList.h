#pragma once

// The lane list against the prototype's (M8.6, PLUGIN-PLAN 7.12 decision 20): the first ten lanes of core/Lanes.h must be
// the prototype's LANE_IDS with its defaults, in its order; 10 is Drive (default 0) and 11 is Pan (default 0.5). The one place
// that says so, for the three tests that read engine/defs.json.

#include "core/JsonLite.h"
#include "core/Lanes.h"

#include <cmath>
#include <cstddef>
#include <string>

namespace sl::test
{
    /** What is wrong with the lane list, or "" when it is right. */
    inline std::string laneListProblem (const core::JsonValue& ids, const core::JsonValue& defaults)
    {
        const auto isAt = [] (int i, const std::string& code, double def)
        {
            return core::kLanes[i].code == code && std::abs (core::kLanes[i].def - def) <= 0.0 && core::laneIndex (code) == i
                && core::laneIndex (core::kLanes[i].id) == i;
        };
        if (ids.size() != static_cast<std::size_t> (core::kNumPrototypeLanes) || defaults.size() != ids.size())
            return "the prototype has " + std::to_string (ids.size()) + " lanes, not " + std::to_string (core::kNumPrototypeLanes);
        for (int i = 0; i < core::kNumPrototypeLanes; ++i)
            if (! isAt (i, ids[static_cast<std::size_t> (i)].asString(), defaults[static_cast<std::size_t> (i)].asNumber()))
                return "lane " + std::to_string (i) + " is not the prototype's " + ids[static_cast<std::size_t> (i)].asString();
        if (core::kNumLanes != core::kNumPrototypeLanes + 2 || ! isAt (10, "drive", 0.0) || ! isAt (11, "pan", 0.5))
            return "lanes 10 and 11 are not Drive (0) and Pan (0.5)";
        return {};
    }
}
