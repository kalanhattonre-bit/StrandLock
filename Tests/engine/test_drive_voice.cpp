// Drive in the voice (M8.6 part S3; docs/shaping/drive-spec.md sections 1, 2, 8 and 9; PLUGIN-PLAN 7.12 decisions 11 to 13). The
// stage by itself is in test_drive.cpp and test_drive_figures.cpp; here it sits in a voice and in the engine, by its knobs:
//
// - at Drive 0 it is never called: every other Drive setting changes no bit, in any engine;
// - every maker of a sound builds the level tables, float and 16-bit alike, and the tick reads the Region that plays;
// - with Auto Gain on, a held key keeps its loudness on the starter sounds, one hit in a long Region and a drum loop;
// - Play inside a driven note, a slide chain's hand-over, the lane's "armed" flags, and the limiter behind it all;
// - no setting, no Region and no other sound makes a step under a held note.
//
// Group "drive" is the long measurements (not in the sanitizer job); the rest is in "engine".

#include "engine/DriveRig.h"
#include "engine/EngineRender.h"
#include "engine/GrainRig.h"
#include "engine/VoiceRig.h"
#include "support/Check.h"
#include "support/TestRegistry.h"
#include "support/TestSignals.h"

#include "core/Inst.h"
#include "core/Lanes.h"
#include "core/Snapshot.h"
#include "engine/Drive.h"
#include "engine/Engine.h"
#include "engine/EngineConfig.h"
#include "engine/ToneFilter.h"
#include "sounds/StarterSounds.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using core::DriveCharacter;
    using core::DriveQuality;
    using engine::kCtrl;

    constexpr double kSr = 48000.0;
    constexpr const char* kStarterNames[] = { "sawopen", "saw", "square", "pad", "vowel", "pluck", "beat", "noise" };

    core::Inst instOf (double db, DriveCharacter character = DriveCharacter::soft, DriveQuality quality = DriveQuality::x2)
    {
        core::Inst I = grains::instWith (core::Engine::tape);
        I.outGain = -12;   // the limiter rests
        I.shape.driveAmount = db;
        I.shape.driveChar = character;
        I.shape.driveQuality = quality;
        return I;
    }

    using Actions = std::vector<std::pair<std::int64_t, render::Script::Action>>;

    struct Take
    {
        std::vector<float> L, R;
        std::int64_t broken = 0;   // samples the output guard replaced, and filters or stages started again
    };

    /** An engine with inst and the sound, then the actions at their samples: n samples in blocks of 128. */
    Take play (const core::Inst& inst, const engine::SampleData& sound, double sr, std::int64_t n, const Actions& actions)
    {
        auto e = std::make_unique<engine::Engine>();
        e->prepare (sr);
        e->setInst (inst);
        e->snapRamps();   // Output Gain from the first sample, so the limiter rests from the start
        e->setSample (&sound, 1);
        render::Script script;
        for (const auto& [k, fn] : actions)
            script.at (k, fn);
        Take t;
        script.run (*e, n, render::fixedBlocks (128), t.L, t.R);
        t.broken = e->stats().nonFinite + e->stats().filterResets;
        return t;
    }

    render::Script::Action key (int p) { return [p] (engine::Engine& e) { e.noteOn (p, 1.0); }; }
    render::Script::Action settings (const core::Inst& I) { return [I] (engine::Engine& e) { e.setInst (I); }; }

    /** One key held from the start. */
    Take held (const core::Inst& inst, const engine::SampleData& sound, double sr, std::int64_t n, int p = 60)
    {
        return play (inst, sound, sr, n, { { 0, key (p) } });
    }

    double peakOf (const std::vector<float>& x)
    {
        double m = 0;
        for (const float v : x)
            m = std::max (m, std::abs (static_cast<double> (v)));
        return m;
    }

    double rmsOf (const std::vector<float>& x) { return rig::rms (x, 0, static_cast<std::int64_t> (x.size())); }

    /** The largest difference of two takes over [from, to), the second one read `ahead` samples later. */
    double furthest (const Take& a, const Take& b, std::int64_t from, std::int64_t to, std::int64_t ahead = 0)
    {
        double worst = 0;
        for (std::int64_t i = from; i < to; ++i)
        {
            const auto p = static_cast<std::size_t> (i), q = static_cast<std::size_t> (i + ahead);
            worst = std::max ({ worst, std::abs (static_cast<double> (a.L[p]) - b.L[q]), std::abs (static_cast<double> (a.R[p]) - b.R[q]) });
        }
        return worst;
    }

    engine::Transport playingAt (double beat)
    {
        engine::Transport t;
        t.playing = true;
        t.bpm = 120;
        t.beat = beat;
        t.loop = false;
        return t;
    }

    /** The clip from this beat on, at 120 bpm. */
    Take clipFrom (const core::Inst& inst, const engine::SampleData& sound, const core::Snapshot& snap, double beat, std::int64_t n)
    {
        return play (inst, sound, kSr, n,
                     { { 0, [&snap] (engine::Engine& e) { e.setSnapshot (&snap, 1); } }, { 0, [beat] (engine::Engine& e) { e.setTransport (playingAt (beat)); } } });
    }

    /** The loudest millisecond (its RMS) of a take's left channel. One sample of a noisy hit is no steady measure: it moves by up to
        1.4 dB with where between the samples the sound is read. */
    double loudestMs (const std::vector<float>& x, double sr)
    {
        const auto w = static_cast<std::size_t> (std::lround (sr / 1000));
        double sum = 0, most = 0;
        for (std::size_t i = 0; i < x.size(); ++i)
        {
            sum += static_cast<double> (x[i]) * x[i];
            if (i >= w)
                sum -= static_cast<double> (x[i - w]) * x[i - w];
            most = std::max (most, sum);
        }
        return std::sqrt (most / static_cast<double> (w));
    }

    /** The largest |x| and where it is. */
    std::pair<double, std::int64_t> peakAt (const std::vector<float>& x)
    {
        std::pair<double, std::int64_t> m { 0.0, 0 };
        for (std::size_t i = 0; i < x.size(); ++i)
            if (const double v = std::abs (static_cast<double> (x[i])); v > m.first)
                m = { v, static_cast<std::int64_t> (i) };
        return m;
    }

    /** What the heads of an undriven key play, before anything else touches it, and envelope x gain, sample by sample. */
    struct Bare
    {
        drive::Signal L, R, gain;
        double ref = 0;    // the level the stage goes by
        double tone = 0;   // the Tone lane, which stands still
    };

    /** The key C3 at Drive 0 on Tape, for n samples: a voice of its own, rendered here in place of Voice::renderRun, a tick at a time. */
    Bare bareOf (const core::Inst& inst, std::unique_ptr<engine::SampleData> sound, double sr, std::int64_t n)
    {
        rig::VoiceRig r (sr);
        r.setInst (inst);
        r.setSample (std::move (sound));
        r.play (120, 0, true);
        auto& v = r.live (60, 1);   // its first tick is done
        Bare b;
        b.ref = r.sample->driveLevels.ref (0, static_cast<double> (r.sample->n));
        b.tone = v.lanes[core::laneIndex (core::LaneId::tone)];
        for (std::int64_t k = 0; k < n; k += kCtrl)
        {
            if (k > 0)
                v.tick (k, false);
            std::fill (std::begin (v.bufL), std::end (v.bufL), 0.0);
            std::fill (std::begin (v.bufR), std::end (v.bufR), 0.0);
            for (auto& h : v.heads)
                if (h.on)
                {
                    h.rendered = true;
                    v.runTape (h, kCtrl);
                }
            double env[kCtrl];
            v.ampEnv.run (env, kCtrl, v.sus0, v.dSus, 0);
            for (int j = 0; j < kCtrl; ++j)
            {
                b.L.push_back (v.bufL[j]);
                b.R.push_back (v.bufR[j]);
                b.gain.push_back ((v.g0 + v.dg * (j + 1)) * env[j]);
            }
            v.vt += kCtrl;
        }
        return b;
    }

    std::vector<float> floats (const drive::Signal& x)
    {
        std::vector<float> v;
        v.reserve (x.size());
        for (const double s : x)
            v.push_back (static_cast<float> (s));
        return v;
    }

    /** The spec's test sounds (section 11.3): a hit every `every` samples (0: one hit). */
    drive::Signal hits (int n, int every)
    {
        drive::Lcg noise { 5 };
        drive::Signal x (drive::at (n));
        for (int i = 0; i < n; ++i)
        {
            const double nz = 2 * noise() - 1, t = (every > 0 ? i % every : i) / kSr;
            x[drive::at (i)] = 0.9 * std::exp (-t / 0.03) * (0.6 * std::sin (2 * engine::kPi * 90 * t) + 0.4 * nz);
        }
        return x;
    }

    std::unique_ptr<engine::SampleData> starter (int i)
    {
        const auto s = sounds::makeStarterSound (static_cast<sounds::StarterId> (i), 1);
        return engine::makeSampleData (s.left, s.right, s.sampleRate, kStarterNames[i]);
    }

    std::unique_ptr<engine::SampleData> toneSound (double secs = 4.0) { return grains::mono (signals::tone (signals::midiHz (60), secs, kSr), kSr); }

    void armChains (core::Snapshot& s)
    {
        for (auto& n : s.notes)
            for (auto& c : n.chains)
                c.driveArmed = true;
    }
}

SL_TEST ("engine", driveVoiceBypass)
{
    section ("Drive 0 in the voice: the stage is never called, whatever its other settings, in every engine");

    auto sound = toneSound();
    struct Row { const char* name; core::Engine engine; bool lock; };
    const Row rows[] = { { "Tape", core::Engine::tape, false }, { "Voice", core::Engine::voice, false }, { "Cloud", core::Engine::cloud, false }, { "Lock", core::Engine::cloud, true } };
    int same = 0, heard = 0;
    for (const auto& row : rows)
    {
        core::Inst plain = instOf (0);
        plain.engine = row.engine;
        plain.lock = row.lock;
        plain.heads = 3;
        core::Inst set = plain;
        set.shape.driveChar = DriveCharacter::fold;
        set.shape.driveHarm = 0.1;
        set.shape.driveMix = 0.4;
        set.shape.driveAutoGain = false;
        set.shape.driveQuality = DriveQuality::x4;
        core::Inst on = plain;
        on.shape.driveAmount = 1;
        const Take a = held (plain, *sound, kSr, 48000, 64), b = held (set, *sound, kSr, 48000, 64), c = held (on, *sound, kSr, 48000, 64);
        same += rig::hashOf (a.L, a.R) == rig::hashOf (b.L, b.R) && a.L == b.L && a.R == b.R && peakOf (a.L) > 0.01 ? 1 : 0;
        heard += furthest (a, c, 0, 48000) > 1e-4 ? 1 : 0;
    }
    check (same == 4, fmt ("the other five settings change no bit at Drive 0 in %d of 4 engines", same));
    check (heard == 4, fmt ("control: Drive 1 dB is heard in %d of 4", heard));

    // the stage itself: off in every tick at 0; on with the knob, off again after it
    rig::VoiceRig r;
    r.setInst (instOf (0, DriveCharacter::fold));
    r.setSample (toneSound());
    r.play (120, 0, true);
    auto& v = r.live (60, 1);
    std::vector<float> L (24000), R (24000);
    int onTicks = 0;
    const auto count = [&] (std::int64_t) { onTicks += v.drive.on() ? 1 : 0; };
    r.render (v, L, R, 0, 4800, kCtrl, {}, count);
    const int atZero = onTicks + (v.drive.on() ? 1 : 0);
    r.setInst (instOf (12, DriveCharacter::fold));
    r.render (v, L, R, 4800, 9600, kCtrl);
    const bool cameOn = v.drive.on();
    r.setInst (instOf (0, DriveCharacter::fold));
    r.render (v, L, R, 9600, 9600 + 960, kCtrl);
    const bool after20ms = v.drive.on();
    r.render (v, L, R, 10560, 10560 + 960, kCtrl);
    check (atZero == 0, fmt ("off in all of 150 ticks at Drive 0 (%d on)", atZero));
    check (cameOn && after20ms && ! v.drive.on(), "on with the knob up, still on 20 ms after it went back to 0, off within 40 ms");
}

SL_TEST ("engine", driveSoundLevels)
{
    section ("Every maker of a sound builds the level tables; the tick reads the Region that plays");

    // stereo and mono, float and 16-bit, owned and borrowed: against the sums taken straight from the frames
    constexpr int n = 25613;
    drive::Lcg noise { 9 };
    std::vector<float> l, r;
    std::vector<std::int16_t> l16, r16;
    for (int i = 0; i < n; ++i)
    {
        l16.push_back (static_cast<std::int16_t> (std::lround (20000.0 * (noise() - 0.5) * std::exp (-i / 9000.0))));
        r16.push_back (static_cast<std::int16_t> (std::lround (9000.0 * (noise() - 0.5))));
        l.push_back (static_cast<float> (l16.back() / 32768.0));
        r.push_back (static_cast<float> (r16.back() / 32768.0));
    }
    const std::shared_ptr<const void> alive = std::make_shared<int> (0);
    int good = 0, cases = 0;
    double worst = 0;
    for (const bool stereo : { true, false })
    {
        const std::vector<float> right = stereo ? r : std::vector<float>();
        const std::vector<std::int16_t> right16 = stereo ? r16 : std::vector<std::int16_t>();
        const std::unique_ptr<engine::SampleData> made[] = {
            engine::makeSampleData (l, right, kSr, "owned"),
            engine::makeSampleData (alive, l.data(), stereo ? r.data() : nullptr, n, stereo ? n : 0, kSr, "borrowed"),
            engine::makeSampleData16 (l16, right16, kSr, "owned 16"),
            engine::makeSampleData16 (alive, l16.data(), stereo ? r16.data() : nullptr, n, stereo ? n : 0, kSr, "borrowed 16"),
        };
        for (const auto& s : made)
        {
            ++cases;
            const auto& levels = s->driveLevels;
            bool ok = levels.frames() == n && levels.entries() == static_cast<std::size_t> ((n + 255) / 256 + 1);
            const std::pair<int, int> spans[] = { { 0, n }, { 0, 256 * 20 }, { 256 * 30, 256 * 9 } };   // on the tables' own frames
            for (const auto& [from, length] : spans)
            {
                double sq = 0, ab = 0;
                for (int i = from; i < from + length; ++i)
                {
                    const double a = l[drive::at (i)], b = stereo ? static_cast<double> (r[drive::at (i)]) : a;
                    sq += 0.5 * (a * a + b * b);
                    ab += 0.5 * (std::abs (a) + std::abs (b));
                }
                const double off = std::abs (levels.ref (from, length) / (sq / (1.2533141373155003 * ab)) - 1);
                worst = std::max (worst, off);
                ok = ok && off < 1e-9;
            }
            good += ok ? 1 : 0;
        }
    }
    check (cases == 8 && good == 8, fmt ("%d of %d sounds have the tables of their own frames (%.1e off)", good, cases, worst));

    // a sound whose second half is 28 dB louder: the drive follows the Region, 2 dB a tick
    std::vector<float> two = signals::tone (signals::midiHz (60), 102400 / kSr, kSr);
    two.resize (102400);
    for (std::size_t i = 0; i < 51200; ++i)
        two[i] *= 0.04f;
    rig::VoiceRig rg;
    core::Inst I = instOf (24, DriveCharacter::hard);
    I.region.end = 0.5;
    rg.setInst (I);
    rg.setSample (grains::mono (two, kSr));
    rg.play (120, 0, true);
    auto& v = rg.live (60, 1);
    std::vector<float> L (48000), R (48000);
    const auto wanted = [&rg] (double from) {
        engine::DriveTracked t;
        t.d = 24;
        t.ref = rg.sample->driveLevels.ref (from, 51200);
        return engine::driveCoefs (engine::kDriveHard, t).gi;
    };
    rg.render (v, L, R, 0, 4800, 128);
    const double quiet = v.drive.tickEnd().gi;
    I.region = core::RegionSettings();
    I.region.start = 0.5;
    rg.setInst (I);
    double largest = 0, last = quiet;
    rg.render (v, L, R, 4800, 14400, kCtrl, {}, [&] (std::int64_t) {
        const double now = v.drive.tickEnd().gi;
        largest = std::max (largest, std::abs (drive::dB (now / last)));
        last = now;
    });
    const double loud = v.drive.tickEnd().gi;
    check (std::abs (quiet / wanted (0) - 1) < 1e-12 && std::abs (loud / wanted (51200) - 1) < 1e-12 && drive::dB (quiet / loud) > 25,
           fmt ("a Region moved to a stretch %.1f dB louder is driven by its own level", drive::dB (quiet / loud)));
    check (largest > 1.5 && largest < 2.0 + 1e-9, fmt ("and gets there by at most %.2f dB a tick (2)", largest));
}

SL_TEST ("engine", driveIsTheStageAlone)
{
    section ("The voice's Drive is the stage alone on what the heads play: one hit in 2 s, the shortest Attack, 2x");

    // The heads' own sound, through a DriveStage of the test's, then what comes after Drive in a voice: the Tone filter (Tone 1 is
    // still a low-pass at 18.9 kHz, as in M8.5), the envelope and the gain, and Output Gain. The driven engine must play just that:
    // then the stage's place, its ticks and its reference are right, and what happens to a hit's peak is the sound's own doing.
    const auto sound = [] { return grains::mono (floats (hits (96000, 0)), kSr); };
    const auto data = sound();
    const auto with = [] (double db, int c) {
        core::Inst I = instOf (db, static_cast<DriveCharacter> (c));
        I.shape.ampAttack = 0;   // clamped to the shortest there is
        return I;
    };
    const std::int64_t n = 48000;
    const Bare bare = bareOf (with (0, 0), sound(), kSr, n);
    const double out = std::pow (10.0, -12 / 20.0);
    const auto after = [out] (const Bare& b, drive::Signal L, drive::Signal R, bool filtered) {
        engine::ToneFilter filter;
        filter.init (kSr);
        for (std::size_t k = 0; filtered && k < L.size(); k += static_cast<std::size_t> (kCtrl))
        {
            filter.tick (core::ToneType::low, b.tone, 0);
            filter.run (L.data() + k, R.data() + k, kCtrl, 0);
        }
        Take t;
        for (std::size_t i = 0; i < L.size(); ++i)
        {
            t.L.push_back (static_cast<float> (L[i] * b.gain[i] * out));
            t.R.push_back (static_cast<float> (R[i] * b.gain[i] * out));
        }
        return t;
    };
    const Take plain = held (with (0, 0), *data, kSr, n);
    const double p0 = peakOf (plain.L), plainOff = furthest (plain, after (bare, bare.L, bare.R, true), 0, n);
    check (plainOff < 1e-6 && p0 > 0.02, fmt ("the plain key put together by hand is the engine's (%.1e away, its peak %.4f)", plainOff, p0));

    int same = 0, cases = 0, heard = 0;
    double worst = 0;
    for (int c = 0; c < 5; ++c)
        for (const double db : { 24.0, 36.0 })
        {
            drive::Signal L = bare.L, R = bare.R;
            engine::DriveStage stage;
            stage.prepare (kSr);
            drive::play (stage, L, R, drive::tickOf (c, 1, db, bare.ref));
            const Take t = held (with (db, c), *data, kSr, n);
            const double off = furthest (t, after (bare, L, R, true), 0, n);
            ++cases;
            same += off < 1e-6 && t.broken == 0 ? 1 : 0;
            heard += furthest (t, plain, 0, n) > 0.005 ? 1 : 0;
            worst = std::max (worst, off);
            if (c == 1)
            {
                const auto line = [db] (const char* what, const std::vector<float>& a, const std::vector<float>& b) {
                    const auto from = peakAt (a), to = peakAt (b);
                    note (fmt ("Tape %.0f, %s: the peak %.4f at sample %lld, driven %.4f at %lld: %.2f dB lower", db, what, from.first,
                               static_cast<long long> (from.second), to.first, static_cast<long long> (to.second), drive::dB (from.first / to.first)));
                };
                line ("the stage without the Tone filter", after (bare, bare.L, bare.R, false).L, after (bare, L, R, false).L);
                line ("the engine", plain.L, t.L);
            }
        }
    check (same == cases && cases == 10, fmt ("%d of %d: every character at 24 and 36 dB is the stage alone (%.1e away at most)", same, cases, worst));
    check (heard == cases, fmt ("control: %d of %d are far from the plain key", heard, cases));

    // Hollow and Formant come after the stage: the same chain with the test's own two filters behind it, and in front of it
    {
        core::Inst I = with (24, 3), clean = with (0, 0);
        for (core::Inst* x : { &I, &clean })
        {
            x->offsets.hollow = 1;      // a Hollow lane at 1
            x->offsets.formant = 0.3;   // a Formant lane at 0.8
        }
        const Bare b = bareOf (clean, sound(), kSr, n);
        const auto eq = [] (drive::Signal& x) {
            engine::Biquad hollow, formant;
            hollow.init();
            formant.init();
            hollow.setPeak (kSr, 950, 0.8, -28);
            formant.setPeak (kSr, 250 * std::pow (2.0, 0.8 * 3.8), 4, 18 * 0.3);
            return hollow.run (x.data(), static_cast<int> (x.size())) || formant.run (x.data(), static_cast<int> (x.size()));
        };
        const auto chain = [&] (bool eqFirst) {
            drive::Signal L = b.L, R = b.R;
            engine::DriveStage stage;
            stage.prepare (kSr);
            bool broken = false;
            if (eqFirst)
                broken = eq (L) || eq (R);
            drive::play (stage, L, R, drive::tickOf (3, 1, 24, b.ref));
            if (! eqFirst)
                broken = eq (L) || eq (R);
            return std::pair { after (b, L, R, true), broken };
        };
        const Take t = held (I, *data, kSr, n);
        const auto behind = chain (false), before = chain (true);
        const double off = furthest (t, behind.first, 0, n), wrong = furthest (t, before.first, 0, n);
        check (off < 1e-6 && ! behind.second && t.broken == 0 && wrong > 1e-3,
               fmt ("Hollow at 1 and a Formant offset: they come after the stage (%.1e away; in front of it %.3f)", off, wrong));
    }

    // the knob turned during the note: the stage hears of it at the very tick
    {
        const auto tone = toneSound();
        const Bare b = bareOf (with (0, 0), toneSound(), kSr, n);
        const int turn = 400;   // the tick of the change
        const core::Inst from = with (24, 1), to = with (12, 1);
        const Take t = play (from, *tone, kSr, n, { { 0, [from] (engine::Engine& e) {
                                                       e.setRampMs (0);
                                                       e.setInst (from);
                                                       e.snapRamps();
                                                   } },
                                                    { 0, key (60) }, { turn * kCtrl, settings (to) } });
        const auto chain = [&] (int at) {
            drive::Signal L = b.L, R = b.R;
            engine::DriveStage stage;
            stage.prepare (kSr);
            drive::play (stage, L, R, drive::tickOf (1, 1, 24, b.ref), [at] (int tick, engine::DriveTick& values) {
                if (tick >= at)
                    values.db = 12;
            });
            return after (b, L, R, true);
        };
        const double off = furthest (t, chain (turn), 0, n), late = furthest (t, chain (turn + 1), 0, n), never = furthest (t, chain (1000000), 0, n);
        check (off < 1e-6 && t.broken == 0 && late > 1e-5 && never > 1e-3,
               fmt ("the knob from 24 to 12 dB during the note: at the same tick (%.1e away; a tick later %.1e, never %.3f)", off, late, never));
    }
}

SL_TEST ("drive", driveKeepsLoudness)
{
    section ("Auto Gain in the engine: a held key on the starter sounds, one hit in a 2 s Region and a drum loop, 3 to 36 dB, 2x");

    struct Sound { std::string name; std::unique_ptr<engine::SampleData> data; double sr, limit, snap, attack; };
    std::vector<Sound> all;
    for (int i = 0; i < sounds::kNumStarters; ++i)
    {
        auto s = starter (i);
        const double sr = s->sr;
        all.push_back ({ kStarterNames[i], std::move (s), sr, i == 2 ? 3.5 : i == 5 ? 3.0 : 4.0, 100.0, 8.0 });
    }
    // the spec's figures for a hit are without an envelope, so its two sounds play with the shortest Attack; at the default 8 ms the
    // Attack takes the front off the plain hit and off the driven one alike, and what is left of the driven one is a little louder
    all.push_back ({ "one hit in 2 s", grains::mono (floats (hits (96000, 0)), kSr), kSr, 2.0, 8.0, 0.0 });
    all.push_back ({ "drum loop", grains::mono (floats (hits (96000, 12000)), kSr), kSr, 2.0, 8.0, 0.0 });
    all.push_back ({ "one hit, 8 ms", grains::mono (floats (hits (96000, 0)), kSr), kSr, 3.0, 9.0, 8.0 });
    all.push_back ({ "loop, 8 ms", grains::mono (floats (hits (96000, 12000)), kSr), kSr, 3.0, 9.0, 8.0 });
    int cases = 0, good = 0;
    double loudest = 0;
    for (const auto& s : all)
    {
        const auto n = static_cast<std::int64_t> (std::min (2 * s.sr, static_cast<double> (s.data->n)));
        const auto with = [&s] (core::Inst I) {
            I.shape.ampAttack = s.attack;   // clamped to the shortest there is
            return I;
        };
        const Take plain = held (with (instOf (0)), *s.data, s.sr, n);
        double most = 0, down = 0, sample = 0;
        std::string where;
        for (int c = 0; c < 5; ++c)
            for (const double db : { 3.0, 12.0, 24.0, 36.0 })
            {
                const Take t = held (with (instOf (db, static_cast<DriveCharacter> (c))), *s.data, s.sr, n);
                // the snap: over the loudest millisecond (drive-spec section 9); the loudest single sample is only printed
                const double by = drive::dB (rmsOf (t.L) / rmsOf (plain.L)), snap = drive::dB (loudestMs (plain.L, s.sr) / loudestMs (t.L, s.sr));
                ++cases;
                good += std::abs (by) <= s.limit && snap <= s.snap && t.broken == 0 ? 1 : 0;
                if (std::abs (by) > std::abs (most))
                {
                    most = by;
                    where = fmt ("%s %.0f", drive::kNames[c], db);
                }
                down = std::max (down, snap);
                sample = std::max (sample, drive::dB (peakOf (plain.L) / peakOf (t.L)));
            }
        note (fmt ("%-15s loudness %+.2f dB at most (%s; limit %.1f), the loudest millisecond at most %.1f dB lower (one sample: %.1f)", s.name.c_str(), most,
                   where.c_str(), s.limit, down, sample));
        loudest = std::max (loudest, std::abs (most));
    }
    check (cases == 240 && good == cases, fmt ("%d of %d cases inside their limits (%.2f dB the most)", good, cases, loudest));

    core::Inst raw = instOf (24);
    raw.outGain = -24;
    core::Inst rawPlain = instOf (0);
    rawPlain.outGain = -24;
    raw.shape.driveAutoGain = false;
    const double up = drive::dB (rmsOf (held (raw, *all[8].data, kSr, 96000).L) / rmsOf (held (rawPlain, *all[8].data, kSr, 96000).L));
    check (up > 3, fmt ("control: without Auto Gain the hit is %.1f dB louder at 24 dB", up));
}

SL_TEST ("engine", driveChaseAndChains)
{
    section ("Play inside a driven note, a slide chain's hand-over, and the lane's armed flags");

    auto sound = toneSound();
    const auto one = rig::rawSnapshot ({ grains::rawNote ("a", 64, 0, 7, core::Engine::tape) }, 2, false);
    double worst = 0, early = 0;
    int cases = 0;
    for (int c = 0; c < 5; ++c)
        for (const auto q : { DriveQuality::off, DriveQuality::x2, DriveQuality::x4 })
        {
            const core::Inst I = instOf (24, static_cast<DriveCharacter> (c), q);
            const Take whole = clipFrom (I, *sound, *one, 0, 96000), late = clipFrom (I, *sound, *one, 2, 48000);
            ++cases;
            worst = std::max (worst, furthest (late, whole, 14400, 48000, 48000));
            early = std::max (early, furthest (late, whole, 0, 480, 48000));
        }
    const Take whole = clipFrom (instOf (24), *sound, *one, 0, 96000), other = clipFrom (instOf (23.5), *sound, *one, 2, 48000);
    const double control = furthest (other, whole, 14400, 48000, 48000);
    check (cases == 15 && worst < 1e-6 && early > 1e-3 && control > 1e-4,
           fmt ("Play at beat 2 of a driven note: %.1e away from 0.3 s on, in %d kinds (half a dB of drive is %.1e away)", worst, cases, control));

    // two joined notes are one voice: the same sound as one long note, driven too
    const auto two = rig::rawSnapshot ({ grains::rawNote ("a", 64, 0, 2, core::Engine::tape), grains::rawNote ("b", 64, 2, 5, core::Engine::tape) }, 2, true);
    const auto apart = rig::rawSnapshot ({ grains::rawNote ("a", 64, 0, 2, core::Engine::tape), grains::rawNote ("b", 64, 2, 5, core::Engine::tape) }, 2, false);
    const core::Inst fold = instOf (24, DriveCharacter::fold);
    const Take joined = clipFrom (fold, *sound, *two, 0, 96000), longOne = clipFrom (fold, *sound, *one, 0, 96000), split = clipFrom (fold, *sound, *apart, 0, 96000);
    check (furthest (joined, longOne, 0, 96000) < 1e-6 && furthest (split, longOne, 48000, 96000) > 1e-2,
           fmt ("a hand-over in a chain does nothing to the drive (%.1e away; two single notes %.1e)", furthest (joined, longOne, 0, 96000),
                furthest (split, longOne, 48000, 96000)));

    // armed (S4 sets the flags from the Drive lanes): on from the first tick at total 0, and as loud as without it
    rig::VoiceRig r;
    r.setInst (instOf (0));
    r.setSample (toneSound());
    auto armed = rig::rawSnapshot ({ grains::rawNote ("a", 64, 0, 7, core::Engine::tape) }, 2, false);
    armChains (*armed);
    const Take flat = clipFrom (instOf (0), *sound, *armed, 0, 48000), plain = clipFrom (instOf (0), *sound, *one, 0, 48000);
    const double level = drive::dB (rmsOf (flat.L) / rmsOf (plain.L));
    r.setSnapshot (std::move (armed));
    r.play (120, 0, false);
    const bool clipOn = r.clip (0).drive.on();
    auto shape = rig::rawSnapshot ({ grains::rawNote ("t", 60, 0, 4, core::Engine::tape) }, 2, false);
    r.ctx.liveTemplate = &shape->notes[0];
    const bool keyOff = r.live (60, 1).drive.on();
    shape->notes[0].driveArmed = true;
    const bool keyOn = r.live (60, 1).drive.on();
    r.ctx.liveTemplate = nullptr;
    check (clipOn && ! keyOff && keyOn && std::abs (level) < 0.05 && furthest (flat, plain, 0, 48000) > 1e-4,
           fmt ("an armed chain, and a key under an armed template, have the stage on at Drive 0, %.3f dB from the plain level", level));
}

SL_TEST ("engine", driveNoSteps)
{
    section ("Under a held key: knob moves, every change of Character and Quality, on and off, and another sound: no step");

    struct Change { std::string name; core::Inst from, to; };
    std::vector<Change> changes;
    const auto add = [&changes] (std::string name, const core::Inst& a, const core::Inst& b) { changes.push_back ({ std::move (name), a, b }); };
    for (int a = 0; a < 5; ++a)
    {
        const auto ca = static_cast<DriveCharacter> (a);
        for (int b = 0; b < 5; ++b)
            if (a != b)
                add (fmt ("%s to %s", drive::kNames[a], drive::kNames[b]), instOf (24, ca), instOf (24, static_cast<DriveCharacter> (b)));
        add (fmt ("%s on", drive::kNames[a]), instOf (0, ca), instOf (24, ca));
        add (fmt ("%s off", drive::kNames[a]), instOf (24, ca), instOf (0, ca));
        core::Inst mix = instOf (24, ca), gain = instOf (24, ca);
        mix.shape.driveMix = 0;
        gain.shape.driveAutoGain = false;
        gain.outGain = -24;
        core::Inst gainOn = gain;
        gainOn.shape.driveAutoGain = true;
        add (fmt ("%s, Mix 100 to 0", drive::kNames[a]), instOf (24, ca), mix);
        add (fmt ("%s, Auto Gain off", drive::kNames[a]), gainOn, gain);
        for (int q = 0; q < 3; ++q)
            for (int p = 0; p < 3; ++p)
                if (p != q && (a == 1 || a == 3))
                    add (fmt ("%s, %s to %s", drive::kNames[a], drive::kQualities[q], drive::kQualities[p]), instOf (24, ca, static_cast<DriveQuality> (q)),
                         instOf (24, ca, static_cast<DriveQuality> (p)));
    }
    core::Inst even = instOf (24, DriveCharacter::harmonic), odd = even;
    even.shape.driveHarm = 0;
    odd.shape.driveHarm = 1;
    add ("Harmonics even to odd", even, odd);

    auto sound = grains::mono (signals::tone (signals::midiHz (48), 4.0, kSr), kSr);
    constexpr std::int64_t kAt = 12800, kEnd = 28800;
    double worst = 0, hardest = 0;
    int good = 0, moved = 0, clicks = 0;
    std::string where;
    for (const auto& c : changes)
    {
        const Take t = play (c.from, *sound, kSr, kEnd, { { 0, key (60) }, { kAt, settings (c.to) } });
        const Take still = held (c.from, *sound, kSr, kEnd);
        const double around = std::max (rig::maxStep (t.L, 4800, kAt), rig::maxStep (t.L, kEnd - 9600, kEnd));
        const double by = rig::maxStep (t.L, kAt, kEnd - 9600) / around;
        good += by < 1.5 && t.broken == 0 ? 1 : 0;
        moved += furthest (t, still, kAt, kEnd) > 1e-4 ? 1 : 0;
        double cut = 0;   // the step of the same change made from one sample to the next, at its worst place in the wave
        for (std::int64_t i = kEnd - 2400; i < kEnd; ++i)
            cut = std::max (cut, std::abs (static_cast<double> (t.L[drive::at (i)]) - still.L[drive::at (i - 1)]) / around);
        clicks += cut > 1.5 ? 1 : 0;
        hardest = std::max (hardest, cut);
        if (by > worst)
        {
            worst = by;
            where = c.name;
        }
    }
    const int count = static_cast<int> (changes.size());
    check (count == 53 && good == count && moved == count,
           fmt ("%d of %d changes: the largest step is %.2f x the largest around it (%s; limit 1.5); %d change the sound", good, count, worst, where.c_str(), moved));
    check (clicks >= 3, fmt ("control: made at once, %d of them would step by more than that (%.1f x at most)", clicks, hardest));

    // another sound: the key fades on its own sound, and the next key is driven by the new one's level
    std::vector<float> soft = signals::tone (signals::midiHz (60), 4.0, kSr);
    for (float& x : soft)
        x *= 0.03f;
    auto quiet = grains::mono (std::move (soft), kSr);
    const core::Inst I = instOf (30, DriveCharacter::tape);
    const engine::SampleData* next = quiet.get();
    const Take t = play (I, *sound, kSr, 48000,
                         { { 0, key (60) }, { kAt, [next] (engine::Engine& e) { e.setSample (next, 2); } }, { 19200, key (60) } });
    const Take fresh = held (I, *quiet, kSr, 28800);
    const double by = drive::dB (rig::rms (t.L, 24000, 48000) / rig::rms (fresh.L, 4800, 28800));
    const double step = rig::maxStep (t.L, kAt, 19200) / rig::maxStep (t.L, 4800, kAt);
    check (t.broken == 0 && std::abs (by) < 0.05 && step < 1.5 && peakOf (fresh.L) > 0,
           fmt ("a sound 30 dB quieter loaded under a driven key: no step (%.2f x), and the next key is %.3f dB from a fresh engine's", step, by));
}

SL_TEST ("drive", driveAndLimiter)
{
    section ("The limiter behind Drive (spec, section 9): one note at the level of a hard left one, on the starter sounds");

    constexpr double kLeft = 3.0102999566398121;   // a note hard left is this much louder on its side
    double highest = 0, cutPlain = 0, cutArmed = 0;
    int cases = 0;
    std::int64_t broken = 0;
    for (int i = 0; i < sounds::kNumStarters; ++i)
    {
        auto s = starter (i);
        auto snap = rig::rawSnapshot ({ grains::rawNote ("a", 60, 0, 7, core::Engine::tape) }, 2, false);
        for (int mode = 0; mode < 7; ++mode)   // plain, armed at 0, then each character at 36 dB with Auto Gain off and Resonance 1
        {
            core::Inst I = mode < 2 ? instOf (0) : instOf (36, static_cast<DriveCharacter> (mode - 2));
            I.outGain = kLeft;
            if (mode == 1)
                armChains (*snap);
            if (mode >= 2)
            {
                I.shape.driveAutoGain = false;
                I.shape.toneRes = 1;
                I.offsets.tone = -0.3;
            }
            const Take t = clipFrom (I, *s, *snap, 0, 96000);
            highest = std::max ({ highest, peakOf (t.L), peakOf (t.R) });
            broken += t.broken;
            ++cases;
            if (mode < 2 && i == 1)
            {
                I.outGain = kLeft - 20;
                (mode == 0 ? cutPlain : cutArmed) = drive::dB (10 * peakOf (clipFrom (I, *s, *snap, 0, 96000).L) / engine::kLimiterCeiling);
            }
        }
    }
    check (cases == 56 && broken == 0 && highest <= engine::kOutputClamp && highest > 0.85, fmt ("%d cases: the output reaches %.3f (never over 0.98)", cases, highest));
    check (cutArmed > 0 && cutArmed < 1.5 && cutArmed > cutPlain + 0.2 && cutPlain < 0.6,
           fmt ("Saw goes over the ceiling by %.2f dB with the stage on at total 0 (the spec: about 0.9), and by %.2f dB without it (0.4)", cutArmed, cutPlain));
}
