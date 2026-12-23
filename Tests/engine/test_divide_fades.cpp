// Divide heard (PLUGIN-PLAN 4 M8.5 "divide (sound)", 7.11 decision 7): a quarter note at 120 bpm, 48 kHz, divided by 128
// on Tape and on Voice. Each piece is 187.5 samples (3.9 ms) long.
//
// - 128 piece onsets, counted in the sound: a sound that dies away in 1.5 ms is loud again at the start of each piece;
// - on a steady tone the peak is at most 0.98, and the largest sample step where one piece hands over to the next is
//   under 1.5 x the largest step inside the pieces. The control: the same pieces with fades of one sample do click;
// - the fades keep to a quarter of a piece: at most 2 voices at once where the engine's own 60 ms releases pile up 9;
// - a restarted piece of a long note keeps the engine's own 8 ms attack, and a note that is no piece plays bit for bit
//   what it plays with no short fades at all.

#include "engine/GrainRig.h"
#include "engine/VoiceRig.h"
#include "engine/EngineRender.h"
#include "support/Check.h"
#include "support/TestRegistry.h"

#include "core/Inst.h"
#include "core/Snapshot.h"
#include "engine/DisplayFrame.h"
#include "engine/Engine.h"
#include "model/Clip.h"
#include "model/Presets.h"
#include "model/SnapshotCompiler.h"
#include "model/Tools.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;

    constexpr double kSr = 48000.0;
    constexpr std::int64_t kBeat = 24000;   // samples per beat at 120 bpm
    constexpr double kKey = 84.0;           // C6, 1046.5 Hz: a few turns of the tone inside a 3.9 ms piece

    /** A sine at the key, dying away with this time constant in seconds (0: steady). */
    std::unique_ptr<engine::SampleData> sine (double seconds, double decay)
    {
        const double hz = 440.0 * std::pow (2.0, (kKey - 69.0) / 12.0);
        std::vector<float> x (static_cast<std::size_t> (seconds * kSr));
        for (std::size_t i = 0; i < x.size(); ++i)
        {
            const double t = static_cast<double> (i) / kSr;
            x[i] = static_cast<float> (0.8 * std::sin (2.0 * 3.14159265358979323846 * hz * t) * (decay > 0.0 ? std::exp (-t / decay) : 1.0));
        }
        return grains::mono (std::move (x), kSr);
    }

    core::Inst instFor (core::Engine engine)
    {
        core::Inst inst = grains::instWith (engine);
        inst.root = kKey;
        return inst;
    }

    model::Clip quarter()
    {
        model::Clip c = model::newClip (1.0);
        c.notes.push_back (std::make_shared<const model::Note> (model::mkNote (kKey, 0.0, 1.0, "q")));
        return c;
    }

    struct Heard
    {
        std::vector<float> x;
        int voices = 0;   // the most at once
    };

    /** Plays a snapshot from beat 0 at 120 bpm for 1.25 beats. */
    Heard play (std::unique_ptr<core::Snapshot> snap, const core::Inst& inst, std::unique_ptr<engine::SampleData> sample)
    {
        grains::Play p (kSr, inst, std::move (sample));
        p.snapshot (std::move (snap));
        p.play (120.0, 0.0, true);
        Heard out;
        p.render (kBeat + kBeat / 4, 32, [&] (std::int64_t) { out.voices = std::max (out.voices, static_cast<int> (p.display().numVoices)); });
        out.x = std::move (p.L);
        return out;
    }

    /** The short fades of every note set to these beats (0: the engine's own times, as M8). */
    void setFades (core::Snapshot& s, double beats)
    {
        for (core::NoteSnap& x : s.notes)
        {
            x.attackMax = x.attackMax > 0.0 ? beats : 0.0;
            x.releaseMax = x.releaseMax > 0.0 ? beats : 0.0;
        }
    }

    struct Steps
    {
        double edge = 0.0, inside = 0.0;
    };

    /** The largest sample step from each piece's start for 80 samples (a tick of 32 before the old piece lets go, then its
        fade of 47), and in the rest of the pieces. The first piece, which cuts nothing, is left out. */
    Steps stepsOf (const std::vector<float>& x, double pieceSamples)
    {
        Steps s;
        for (std::int64_t i = static_cast<std::int64_t> (pieceSamples) + 1; i < kBeat; ++i)
        {
            const double into = static_cast<double> (i) - std::floor (static_cast<double> (i) / pieceSamples) * pieceSamples;
            const double step = std::abs (static_cast<double> (x[static_cast<std::size_t> (i)]) - x[static_cast<std::size_t> (i - 1)]);
            (into < 80.0 ? s.edge : s.inside) = std::max (into < 80.0 ? s.edge : s.inside, step);
        }
        return s;
    }

    /** How many of the pieces start loud after the one before them has died away: the energy from 30 to 90 samples into
        the piece, not silent, over that of the 60 samples before its end. */
    int onsets (const std::vector<float>& x, int pieces, double pieceSamples)
    {
        const auto energy = [&x] (double from, double to)
        {
            double e = 0.0;
            for (auto i = static_cast<std::size_t> (from); i < static_cast<std::size_t> (to) && i < x.size(); ++i)
                e += static_cast<double> (x[i]) * x[i];
            return e;
        };
        int n = 0;
        for (int k = 0; k < pieces; ++k)
        {
            const double start = k * pieceSamples;
            const double loud = energy (start + 30.0, start + 90.0);
            n += loud > 0.01 && loud > 1.5 * energy (start + pieceSamples - 60.0, start + pieceSamples) ? 1 : 0;
        }
        return n;
    }

    double peakOf (const std::vector<float>& x)
    {
        double p = 0.0;
        for (const float v : x)
            p = std::max (p, std::abs (static_cast<double> (v)));
        return p;
    }
}

SL_TEST ("engine", divideBy128)
{
    section ("Divide, heard: a quarter note at 120 bpm by 128, on Tape and on Voice");

    constexpr int N = 128;
    constexpr double piece = static_cast<double> (kBeat) / N;   // 187.5 samples
    const auto divided = model::divide (quarter(), model::Ids::all(), N);
    check (! divided.refused && divided.clip.notes.size() == N, "128 pieces");

    for (const core::Engine engine : { core::Engine::tape, core::Engine::voice })
    {
        const char* const name = engine == core::Engine::tape ? "Tape" : "Voice";
        const core::Inst inst = instFor (engine);

        const Heard dying = play (model::compileSnapshot (divided.clip), inst, sine (1.0, 0.0015));
        const int heard = onsets (dying.x, N, piece);
        const Heard whole = play (model::compileSnapshot (quarter()), inst, sine (1.0, 0.0015));
        const int control = onsets (whole.x, N, piece);
        check (heard == N && control < 8, fmt ("%s: %d piece onsets (128); the note left whole has %d", name, heard, control));

        const Heard steady = play (model::compileSnapshot (divided.clip), inst, sine (1.0, 0.0));
        const Steps s = stepsOf (steady.x, piece);
        const double peak = peakOf (steady.x);
        check (peak <= 0.98 && peak > 0.3, fmt ("%s: peak %.3f (at most 0.98, and loud)", name, peak));
        check (s.inside > 0.01 && s.edge < 1.5 * s.inside,
               fmt ("%s: the largest step at the piece edges %.4f, inside the pieces %.4f: %.3f times (under 1.5)", name, s.edge, s.inside,
                    s.edge / s.inside));

        auto hard = model::compileSnapshot (divided.clip);
        setFades (*hard, 1e-9);   // one sample
        const Steps h = stepsOf (play (std::move (hard), inst, sine (1.0, 0.0)).x, piece);
        check (h.edge > 1.5 * h.inside, fmt ("%s, the control: with fades of one sample the edges step %.3f times as far", name, h.edge / h.inside));

        auto m8 = model::compileSnapshot (divided.clip);
        setFades (*m8, 0.0);
        const Heard before = play (std::move (m8), inst, sine (1.0, 0.0));
        check (steady.voices <= 2 && before.voices >= 8,
               fmt ("%s: at most %d voices at once (2); with the engine's own times %d", name, steady.voices, before.voices));
    }
}

SL_TEST ("engine", divideLeavesOtherNotesAlone)
{
    section ("Divide, heard: only pieces have short fades, and they are never longer than the engine's own");

    // long pieces: a whole bar by 4 (1 beat each): a quarter of a piece is 125 ms, so both fades are the engine's own
    model::Clip bar = model::newClip (1.0);
    bar.notes.push_back (std::make_shared<const model::Note> (model::mkNote (kKey, 0.0, 4.0, "bar")));
    const auto fours = model::divide (bar, model::Ids::all(), 4).clip;
    for (const core::Engine engine : { core::Engine::tape, core::Engine::voice })
    {
        const core::Inst inst = instFor (engine);
        auto plain = model::compileSnapshot (fours);
        const bool marked = plain->notes[1].attackMax > 0.2 && plain->notes[1].releaseMax > 0.2;
        setFades (*plain, 0.0);
        const Heard a = play (model::compileSnapshot (fours), inst, sine (2.0, 0.0)), b = play (std::move (plain), inst, sine (2.0, 0.0));
        check (marked && a.x == b.x && peakOf (a.x) > 0.1,
               fmt ("%s: pieces of a beat fade as the engine always did, bit for bit", engine == core::Engine::tape ? "Tape" : "Voice"));
    }

    // the notes beside a divided note
    model::Clip two = quarter();
    two.notes.push_back (std::make_shared<const model::Note> (model::mkNote (kKey - 5.0, 0.0, 0.5, "other")));
    two.notes.push_back (std::make_shared<const model::Note> (model::mkNote (kKey - 5.0, 0.5, 0.5, "after")));
    int marks = 0, beside = 0;
    const auto mixed = model::compileSnapshot (model::divide (two, "q", 32).clip);
    for (const core::NoteSnap& x : mixed->notes)
        if (x.p < kKey - 1.0)
        {
            ++beside;
            marks += x.attackMax > 0.0 || x.releaseMax > 0.0 ? 1 : 0;
        }
    check (beside == 2 && marks == 0, "the notes beside a divided note keep the engine's own times");

    // the clip presets are no pieces: they render the same with the short fades taken away
    if (const auto demo = model::loadClipPreset ("strand-demo"))
    {
        const core::Inst voice = instFor (core::Engine::voice);
        auto plain = model::compileSnapshot (*demo);
        setFades (*plain, 0.0);
        const Heard a = play (model::compileSnapshot (*demo), voice, sine (2.0, 0.0)), b = play (std::move (plain), voice, sine (2.0, 0.0));
        check (a.x == b.x && peakOf (a.x) > 0.01, "the demo clip plays bit for bit as before");
    }
}
