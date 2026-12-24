#pragma once

// The fingerprint script (PLUGIN-PLAN 7.13 decision 5): what is played, what is measured, and how two measurements are compared.
// The writer (--write-fingerprint) and the test (Tests/plugin/test_fingerprints.cpp) both use it, so they cannot differ.
//
// Every built-in sound preset of model::soundPresets() by itself, each note in a StrandLock of its own: C1, C3 and C5 at velocity
// 0.8 (MIDI 102), 1.5 s held and 0.5 s let go, 48 kHz, blocks of 256, both channels, the host stopped at 120 bpm.
// Two numbers for every 40 ms: the RMS level, and the RMS of the sample-to-sample difference (which hears the treble).
//
// A change here makes every committed table useless. It is frozen with the first release.

#include "PluginProcessor.h"
#include "model/Presets.h"
#include "support/Check.h"
#include "support/Harness.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

namespace sl::test::fingerprints
{
    inline constexpr double kRate = 48000.0;
    inline constexpr int kBlock = 256;
    inline constexpr int kNotes[] = { 36, 60, 84 };             // C1, C3, C5
    inline constexpr int kVelocity = 102;                       // 0.8 x 127, the nearest MIDI value
    inline constexpr int kHeldFrames = 72000;                   // 1.5 s
    inline constexpr int kFrames = 96000;                       // 2 s
    inline constexpr int kWindow = 1920;                        // 40 ms
    inline constexpr int kWindows = kFrames / kWindow;          // 50
    inline constexpr int kNumbers = kWindows * 2 * 2;           // per print: the left channel's pairs, then the right one's

    struct Entry
    {
        std::string preset;
        int note = 0;
        std::vector<float> numbers;   // kNumbers of them
    };

    /** Two numbers for every window of one channel. */
    inline void measure (const std::vector<float>& x, std::vector<float>& out)
    {
        for (int w = 0; w < kWindows; ++w)
        {
            double level = 0.0, difference = 0.0;
            for (int i = w * kWindow; i < (w + 1) * kWindow; ++i)
            {
                const double now = (double) x[(std::size_t) i], before = i > 0 ? (double) x[(std::size_t) (i - 1)] : 0.0;
                level += now * now;
                difference += (now - before) * (now - before);
            }
            out.push_back ((float) std::sqrt (level / kWindow));
            out.push_back ((float) std::sqrt (difference / kWindow));
        }
    }

    /** One preset and note. change (when given) runs once the preset is loaded: the tests' controls use it. */
    template <class Change>
    Entry play (const std::string& preset, int note, Change&& change)
    {
        Entry e;
        e.preset = preset;
        e.note = note;
        StrandLockProcessor p;
        p.waitForSounds();
        if (p.loadSoundPreset (preset) == 0 || ! p.waitForSounds())
            return e;
        change (p);
        p.waitForSnapshot();
        harness::FakePlayHead head;
        head.info.setBpm (120.0);
        head.info.setIsPlaying (false);
        p.setPlayHead (&head);
        const auto r = harness::render (p, kRate, kFrames, harness::fixedBlocks (kBlock),
                                        { harness::noteOn (0, note, kVelocity), harness::noteOff (kHeldFrames, note) }, kBlock);
        p.setPlayHead (nullptr);
        p.releaseResources();
        measure (r.left, e.numbers);
        measure (r.right, e.numbers);
        return e;
    }

    inline Entry play (const std::string& preset, int note)
    {
        return play (preset, note, [] (StrandLockProcessor&) {});
    }

    /** Every built-in preset at every note, in menu order. */
    inline std::vector<Entry> playAll()
    {
        std::vector<Entry> all;
        for (const auto& preset : model::soundPresets())
            for (const int note : kNotes)
                all.push_back (play (preset.id, note));
        return all;
    }

    /** GrainLock's rule: off by more than 0.1 % of the larger one plus 1e-6 is a failure. */
    inline bool differs (float a, float b) noexcept
    {
        const double x = (double) a, y = (double) b;
        return ! (std::abs (x - y) <= 0.001 * std::max (std::abs (x), std::abs (y)) + 1.0e-6);   // written so that NaN differs
    }

    struct Comparison
    {
        int compared = 0, different = 0;
        double worst = 0.0;      // relative
        std::string where;       // the worst one
        std::string problem;     // the lists do not fit each other
        bool ok() const { return compared > 0 && different == 0 && problem.empty(); }
    };

    /** played against the committed tables, preset by preset. A preset without a table, a table without its preset, another
        order or another count is a problem. */
    inline Comparison compare (const std::vector<Entry>& played, const std::vector<Entry>& committed)
    {
        Comparison c;
        if (played.size() != committed.size())
            c.problem = fmt ("%d were played and %d are committed", (int) played.size(), (int) committed.size());
        for (std::size_t i = 0; i < std::min (played.size(), committed.size()); ++i)
        {
            const auto &a = played[i], &b = committed[i];
            if (a.preset != b.preset || a.note != b.note || a.numbers.size() != (std::size_t) kNumbers || b.numbers.size() != (std::size_t) kNumbers)
            {
                if (c.problem.empty())
                    c.problem = fmt ("number %d is %s at %d (%d numbers) and the table has %s at %d (%d numbers)", (int) i, a.preset.c_str(), a.note,
                                     (int) a.numbers.size(), b.preset.c_str(), b.note, (int) b.numbers.size());
                continue;
            }
            for (std::size_t k = 0; k < a.numbers.size(); ++k)
            {
                ++c.compared;
                if (! differs (a.numbers[k], b.numbers[k]))
                    continue;
                ++c.different;
                const double x = (double) a.numbers[k], y = (double) b.numbers[k];
                const double off = std::abs (x - y) / std::max ({ std::abs (x), std::abs (y), 1.0e-9 });
                if (c.where.empty() || off > c.worst)
                {
                    c.worst = off;
                    const int inChannel = (int) k % (kNumbers / 2);
                    c.where = fmt ("%s at %d, %s, %d ms, %s: %.9g instead of %.9g", a.preset.c_str(), a.note, (int) k < kNumbers / 2 ? "left" : "right",
                                   inChannel / 2 * 40, inChannel % 2 == 0 ? "level" : "difference", x, y);
                }
            }
        }
        return c;
    }

    /** The whole Tests/Fingerprints.h, ready to commit. run says where it was made. */
    inline std::string headerText (const std::vector<Entry>& all, const std::string& run)
    {
        std::string s;
        s += "#pragma once\n\n"
             "// The sound fingerprints of the built-in sound presets (PLUGIN-PLAN 7.13 decision 5): what Tests/FingerprintScript.h plays and measures.\n"
             "// Made by StrandLockTests --write-fingerprint, " + run + ".\n"
             "//\n"
             "// Never make them again to make a test pass. When the sound changes on purpose, the commit says so. How: tools/README-release.md.\n\n"
             "namespace sl::test::fingerprints\n{\n"
             "    /** The tables below, one per preset and note in this order: 0 = none made yet. */\n";
        s += fmt ("    inline constexpr int kNumPrints = %d;\n\n", (int) all.size());
        s += "    struct Print\n    {\n"
             "        const char* preset;   // model::SoundPreset::id\n"
             "        int note;             // MIDI\n"
             "    };\n\n"
             "    inline constexpr Print kPrints[] = {\n";
        for (const auto& e : all)
            s += fmt ("        { \"%s\", %d },\n", e.preset.c_str(), e.note);
        s += "    };\n\n    inline constexpr float kTables[] = {\n";
        for (const auto& e : all)
        {
            s += fmt ("        // %s at %d\n", e.preset.c_str(), e.note);
            for (std::size_t i = 0; i < e.numbers.size(); ++i)
            {
                s += i % 10 == 0 ? "        " : " ";
                s += fmt ("%.8ef,", (double) e.numbers[i]);
                s += i % 10 == 9 || i + 1 == e.numbers.size() ? "\n" : "";
            }
        }
        s += "    };\n}\n";
        return s;
    }
}
