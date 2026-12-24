// The sound fingerprints (PLUGIN-PLAN 4 M9 "fingerprints", 7.13 decision 5). Tests/FingerprintScript.h plays and measures.
//   - fingerprintsMatch: every built-in sound preset at C1, C3 and C5 against Tests/Fingerprints.h, on both platforms. While that
//     file is empty it says so and passes; the presets are still played, and each has to sound.
//   - fingerprintsHear: the comparison itself. The same preset twice is the same; a quarter of a decibel, a slightly brighter
//     sound, a missing preset, a missing table, another order and a NaN are all found.
// The writer gives the StrandLock-Fingerprints artifact its Fingerprints_h.txt: the whole Tests/Fingerprints.h, ready to commit.

#include "FingerprintScript.h"
#include "Fingerprints.h"
#include "params/ParamIds.h"
#include "params/ParameterLayout.h"
#include "support/Check.h"
#include "support/Release.h"
#include "support/TestRegistry.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    namespace fp = sl::test::fingerprints;

    /** The committed tables as entries. Empty when none are made yet, or when the file does not add up. */
    std::vector<fp::Entry> committedPrints()
    {
        std::vector<fp::Entry> all;
        if constexpr (fp::kNumPrints > 0)
        {
            if (std::size (fp::kPrints) != (std::size_t) fp::kNumPrints || std::size (fp::kTables) != (std::size_t) fp::kNumPrints * (std::size_t) fp::kNumbers)
                return all;
            for (std::size_t i = 0; i < std::size (fp::kPrints); ++i)
            {
                const float* const from = fp::kTables + i * (std::size_t) fp::kNumbers;
                all.push_back ({ fp::kPrints[i].preset, fp::kPrints[i].note, std::vector<float> (from, from + fp::kNumbers) });
            }
        }
        return all;
    }

    std::string runText()
    {
        const auto run = juce::SystemStats::getEnvironmentVariable ("GITHUB_RUN_ID", {});
        const auto sha = juce::SystemStats::getEnvironmentVariable ("GITHUB_SHA", {}).substring (0, 7);
        const auto system = juce::SystemStats::getEnvironmentVariable ("RUNNER_OS", {});
        return run.isEmpty() ? std::string ("not on CI: do not commit this")
                             : ("CI run " + run + " (" + system + ") on " + sha).toStdString();
    }
}

SL_FINGERPRINT (Fingerprints_h)
{
    return fp::headerText (fp::playAll(), runText());
}

SL_TEST ("fingerprints", fingerprintsMatch)
{
    section ("Fingerprints: every built-in sound preset at C1, C3 and C5, two numbers for every 40 ms of both channels, within 0.1 % of Tests/Fingerprints.h");

    const auto played = fp::playAll();
    const auto wanted = model::soundPresets().size() * std::size (fp::kNotes);
    std::string silent;
    int incomplete = 0;
    for (const auto& e : played)
    {
        incomplete += e.numbers.size() == (std::size_t) fp::kNumbers ? 0 : 1;
        const float most = e.numbers.empty() ? 0.0f : *std::max_element (e.numbers.begin(), e.numbers.end());
        if (! (most > 0.001f))
            silent += (silent.empty() ? "" : ", ") + e.preset + " at " + std::to_string (e.note);
    }
    check (played.size() == wanted && wanted >= 24 && incomplete == 0,
           fmt ("%d presets x %d notes: %d fingerprints of %d numbers (%d incomplete)", (int) model::soundPresets().size(), (int) std::size (fp::kNotes),
                (int) played.size(), fp::kNumbers, incomplete));
    check (silent.empty(), fmt ("each of them sounds (silent: %s)", silent.empty() ? "none" : silent.c_str()));

    const int made = fp::kNumPrints;
    if (made == 0)
    {
        note ("no fingerprints yet: Tests/Fingerprints.h is empty until the release candidate");
        check (! release::isCandidate(), "a release candidate has them (docs/parameters-v1.json is there, or a v* tag is built)");
    }
    else
    {
        const auto c = fp::compare (played, committedPrints());
        check (c.ok(), fmt ("%d numbers compared with the committed ones, %d differ%s%s%s", c.compared, c.different, c.problem.empty() ? "" : "; ", c.problem.c_str(),
                            c.where.empty() ? "" : ("; the worst: " + c.where).c_str()));
    }
}

SL_TEST ("fingerprints", fingerprintsHear)
{
    section ("Fingerprints: the comparison finds what it has to find, and nothing else");

    const std::string first = model::soundPresets().front().id;
    const auto own = fp::play (first, 60);
    const auto again = fp::compare ({ fp::play (first, 60) }, { own });
    check (again.ok() && again.compared == fp::kNumbers, fmt ("%s played twice: %d numbers, %d differ", first.c_str(), again.compared, again.different));

    const auto quieter = fp::compare ({ fp::play (first, 60, [] (StrandLockProcessor& p) { params::setPlainValue (p.getParam (params::P::outGain), params::index (params::P::outGain), -0.02f); }) }, { own });
    check (! quieter.ok() && quieter.different > fp::kNumbers / 2, fmt ("0.02 dB quieter: %d of %d numbers differ", quieter.different, quieter.compared));
    const auto darker = fp::compare ({ fp::play (first, 60, [] (StrandLockProcessor& p) { params::setPlainValue (p.getParam (params::P::toneOffset), params::index (params::P::toneOffset), -0.1f); }) }, { own });
    check (! darker.ok(), fmt ("the filter a little lower: %d numbers differ (%s)", darker.different, darker.where.c_str()));

    // The rule's two sides, on the numbers themselves.
    const auto changed = [&own] (float factor)
    {
        auto e = own;
        for (auto& x : e.numbers)
            x *= factor;
        return e;
    };
    check (fp::compare ({ changed (1.0005f) }, { own }).ok() && ! fp::compare ({ changed (1.002f) }, { own }).ok(), "0.05 % off passes, 0.2 % off fails");
    auto one = own;
    const auto loudest = (std::size_t) std::distance (one.numbers.begin(), std::max_element (one.numbers.begin(), one.numbers.end()));
    one.numbers[loudest] *= 1.01f;
    check (fp::compare ({ one }, { own }).different == 1, "one number of them off by 1 % is found");
    one.numbers[loudest] = std::numeric_limits<float>::quiet_NaN();
    check (fp::compare ({ one }, { own }).different == 1, "a NaN is found");

    // The lists.
    const auto other = fp::play (first, 36);
    auto short_ = own;
    short_.numbers.pop_back();
    check (! fp::compare ({ own, other }, { own }).ok() && ! fp::compare ({ own }, { own, other }).ok() && ! fp::compare ({ other, own }, { own, other }).ok()
               && ! fp::compare ({ short_ }, { own }).ok() && ! fp::compare ({}, {}).ok(),
           "a preset without a table, a table without its preset, another order, a short table and nothing at all fail");
    check (! fp::compare ({ other }, { [&other, &own] { auto e = other; e.numbers = own.numbers; return e; }() }).ok(), "C1 is not C3");

    // The text the writer makes.
    const auto text = fp::headerText ({ own, other }, "a test");
    check (text.find ("kNumPrints = 2;") != std::string::npos && text.find ("{ \"" + first + "\", 36 }") != std::string::npos
               && std::count (text.begin(), text.end(), 'f') > 2 * fp::kNumbers,
           fmt ("the header text holds both (%d bytes for 2)", (int) text.size()));
}
