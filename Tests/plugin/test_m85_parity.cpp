// M8.6's parity row (PLUGIN-PLAN 4 M8.6): the M8.5 build's own states play unchanged, bit for bit. The four files
// Tests/fixtures/state/m85_*.bin were saved by the M8.5 build itself, and the hashes below are what that build played
// (branch m86-m85-baseline, CI run 51434472245). Between them: a bank with divided notes, trigger notes and patterns Locked to
// the song, slide chains and one that closes on itself, live keys, the pedal, both wheels, the bend, all four engines, drawn
// Tone, Formant, Hollow and Volume lanes, and Play started inside notes (M85States.h). They stay green to the end of M8.6.
//
// Each file also loads as M8.6 with every new parameter at its default, and saves again as the same bytes: a project nobody
// touched is written back as it was read. Once a new setting moves, the new parameters' entries are in it and nothing else has
// changed. The control: one new parameter moved, or one setting of M8.5's, and the hash differs.

#include "M85States.h"
#include "StateCompare.h"
#include "params/ParamIds.h"
#include "params/ParameterLayout.h"
#include "support/Check.h"
#include "support/FixtureJson.h"
#include "support/TestRegistry.h"

#include <cstddef>
#include <string>

namespace
{
    using namespace sl;
    using namespace sl::test;

    // [state][rate]: 48000, 96000. The two platforms' maths libraries round differently in Tape and Cloud, so
    // each platform has its own.
   #if JUCE_WINDOWS
    constexpr const char* kPlayed[4][2] = { { "ae1b883a", "ce5684ef" }, { "13537604", "3845f323" }, { "1f292a16", "a1809836" }, { "555c2f3d", "b82ce8e2" } };
   #else
    constexpr const char* kPlayed[4][2] = { { "68f93897", "6ab85e34" }, { "13537604", "3845f323" }, { "66f908b4", "450bda1d" }, { "555c2f3d", "b82ce8e2" } };
   #endif

    void loadBlob (StrandLockProcessor& p, const std::string& bytes)
    {
        p.setStateInformation (bytes.data(), (int) bytes.size());
    }
}

SL_TEST ("state", m85StatesPlayTheSame)
{
    section ("M8.5's own states: they load with the new settings at their defaults and play M8.5's samples, bit for bit");

    int right = 0, checkedCases = 0;
    for (std::size_t i = 0; i < 4; ++i)
    {
        std::string bytes;
        if (! fixture::readFile (fixture::dir() + "/state/" + m85::kNames[i] + ".bin", bytes) || bytes.empty())
        {
            check (false, fmt ("state/%s.bin can be read", m85::kNames[i]));
            continue;
        }

        {
            StrandLockProcessor p;
            loadBlob (p, bytes);
            int away = 0;
            for (int k = params::index (params::P::bypass) + 1; k < params::kNumParams; ++k)
                away += juce::exactlyEqual (params::plainValueOf (p.getParam (k)), params::kParams[k].def) ? 0 : 1;
            juce::MemoryBlock saved;
            p.getStateInformation (saved);
            const auto again = states::bytesOf (saved);
            check (away == 0 && std::string (again.begin(), again.end()) == bytes,
                   fmt ("%s: %d new parameters away from their defaults; saved again untouched, %d bytes (M8.5: %d, the same ones)", m85::kNames[i], away,
                        (int) again.size(), (int) bytes.size()));

            // one new setting moved: its save holds every new entry, and without them it is M8.5's file
            params::setPlainValue (p.getParam (params::P::toneRes), params::index (params::P::toneRes), 0.25f);
            p.getStateInformation (saved);
            const auto edited = states::bytesOf (saved);
            int removed = 0;
            const auto older = states::withoutShape (edited, &removed);
            StrandLockProcessor q;
            q.setStateInformation (edited.data(), (int) edited.size());
            const auto differs = states::documentDifference (p, q);
            constexpr int newOnes = params::kNumParams - 1 - params::index (params::P::bypass);
            check (removed == newOnes && std::string (older.begin(), older.end()) == bytes && differs.empty(),
                   fmt ("%s with Resonance moved: %d new entries of %d, and without them M8.5's bytes; it loads back the same (%s)", m85::kNames[i], removed,
                        newOnes, differs.empty() ? "nothing differs" : differs.c_str()));
        }

        for (std::size_t r = 0; r < 2; ++r)
        {
            StrandLockProcessor p;
            loadBlob (p, bytes);
            const auto got = m85::hashOf (m85::render (p, m85::kRates[r]));
            ++checkedCases;
            const bool same = got == kPlayed[i][r];
            right += same ? 1 : 0;
            check (same, fmt ("%s at %.0f plays %s (M8.5: %s)", m85::kNames[i], m85::kRates[r], got.c_str(), kPlayed[i][r]));
        }

        // the control: the comparison sees one new setting, and one old one
        for (const auto moved : { params::P::toneType, params::P::pitch })
        {
            StrandLockProcessor p;
            loadBlob (p, bytes);
            params::setPlainValue (p.getParam (moved), params::index (moved), moved == params::P::toneType ? 2.0f : 1.0f);
            const auto got = m85::hashOf (m85::render (p, m85::kRates[0]));
            check (got != kPlayed[i][0], fmt ("%s with %s moved plays something else", m85::kNames[i], params::spec (moved).name));
        }
    }
    check (right == 8 && checkedCases == 8, fmt ("%d of 8 renders are M8.5's", right));
}
