// Long tails (M8.6; docs/shaping/shape-spec.md section 2): what a Release over 60 ms asks of the engine around the voice. Every
// rule is off at 60 ms and below, where the engine keeps M8.5's own ways (the fixtures and the state baseline hold those bit for
// bit; here each scene also runs once at 60 ms, and there it must still do what M8.5 did). E1 to E8 and E11 to E15 of section 7:
//
// - a jump, a stop, Play again, a trigger's end and an edit leave a tail as it is, with every line at the value it had;
// - with no room left the quietest tail goes first; a tail whose heads were thinned does not get them back;
// - a tail with nothing left to hear ends, also one stopped in a silent stretch of its Volume line;
// - a divided note's pieces rise alike and stop like pieces, and the last one rings for the whole Release;
// - many 20 s tails stay inside the budget and go in 5 ms on "all notes off";
// - old snapshots are freed by the set of versions in use, so dragging a note under a 20 s tail piles nothing up.

#include "engine/EngineRender.h"
#include "engine/GrainRig.h"
#include "engine/VoiceRig.h"
#include "support/Check.h"
#include "support/TestRegistry.h"
#include "support/TestSignals.h"

#include "core/Inst.h"
#include "core/Lanes.h"
#include "core/Snapshot.h"
#include "engine/DisplayFrame.h"
#include "engine/Engine.h"
#include "engine/EngineConfig.h"
#include "model/Clip.h"
#include "model/SnapshotCompiler.h"
#include "model/Tools.h"
#include "rt/VersionExchange.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using core::LaneId;
    using rig::RawNote;

    constexpr double kSr = 48000.0;
    constexpr std::int64_t kBeat = 24000;   // samples per beat at 120 bpm
    constexpr std::int64_t kNever = 1000000000;

    core::Inst instOf (double release, core::Engine engine = core::Engine::tape)
    {
        core::Inst I = grains::instWith (engine);
        I.outGain = -12;   // the limiter rests
        I.shape.ampRelease = release;
        return I;
    }

    std::unique_ptr<engine::SampleData> toneSample() { return grains::mono (signals::tone (signals::midiHz (60), 8.0, kSr), kSr); }

    /** Middle C as a plain sine: one rising zero crossing a period (pitchOf). */
    std::unique_ptr<engine::SampleData> sineSample()
    {
        std::vector<float> x (384000);
        for (std::size_t i = 0; i < x.size(); ++i)
            x[i] = static_cast<float> (0.5 * std::sin (6.283185307179586 * signals::midiHz (60) * static_cast<double> (i) / kSr));
        return grains::mono (std::move (x), kSr);
    }

    rig::LaneSpec laneOf (std::function<double (double)> fn)
    {
        rig::LaneSpec s;
        s.set = true;
        s.fn = std::move (fn);
        return s;
    }

    void setLane (RawNote& n, LaneId lane, std::function<double (double)> fn) { n.lanes[static_cast<std::size_t> (core::laneIndex (lane))] = laneOf (std::move (fn)); }

    /** A Tape note whose Pitch, Volume and Tone lines are ramps: anywhere else in the note it sounds different. */
    RawNote ramped (const char* id, double s, double l)
    {
        RawNote n = grains::rawNote (id, 60, s, l, core::Engine::tape);
        setLane (n, LaneId::pitch, [] (double u) { return 0.45 + 0.1 * u; });
        setLane (n, LaneId::amp, [] (double u) { return 0.9 - 0.4 * u; });
        setLane (n, LaneId::tone, [] (double u) { return 0.9 - 0.4 * u; });
        return n;
    }

    std::unique_ptr<core::Snapshot> clipOf (const std::vector<RawNote>& notes, int bars = 2)
    {
        auto s = rig::rawSnapshot (notes, bars, false);
        s->loop = false;
        return s;
    }

    engine::Transport playAt (double beat, bool playing = true)
    {
        engine::Transport t;
        t.playing = playing;
        t.bpm = 120;
        t.beat = beat;
        t.loop = false;
        return t;
    }

    /** One engine and what happens to it, at exact samples. */
    struct Scene
    {
        explicit Scene (const core::Inst& inst, std::unique_ptr<engine::SampleData> s = toneSample()) : sample (std::move (s))
        {
            e->prepare (kSr);
            e->setRampMs (0);
            e->setInst (inst);
            e->setSample (sample.get(), 1);
        }

        const core::Snapshot* keep (std::unique_ptr<core::Snapshot> s)
        {
            kept.push_back (std::move (s));
            return kept.back().get();
        }

        void at (std::int64_t k, render::Script::Action fn) { script.at (k, std::move (fn)); }

        void clip (std::unique_ptr<core::Snapshot> s, std::int64_t k = 0)
        {
            const auto* p = keep (std::move (s));
            const auto epoch = static_cast<std::uint64_t> (kept.size());
            at (k, [p, epoch] (engine::Engine& eng) { eng.setSnapshot (p, epoch); });
        }

        void play (std::int64_t k, double beat) { at (k, [beat] (engine::Engine& eng) { eng.setTransport (playAt (beat)); }); }
        void stop (std::int64_t k) { at (k, [] (engine::Engine& eng) { eng.setTransport (playAt (0, false)); }); }

        /** Renders n samples; look (sample, frame) after every `block` samples when given. */
        void run (std::int64_t n, int block = 128, std::function<void (std::int64_t, const engine::DisplayFrame&)> look = {})
        {
            script.run (*e, n, render::fixedBlocks (block), L, R, [&] (engine::Engine& eng, std::int64_t k) {
                if (look)
                {
                    eng.fillDisplay (*frame);
                    look (k, *frame);
                }
            });
        }

        std::unique_ptr<engine::Engine> e = std::make_unique<engine::Engine>();
        std::unique_ptr<engine::SampleData> sample;
        std::unique_ptr<engine::DisplayFrame> frame = std::make_unique<engine::DisplayFrame>();
        std::vector<std::unique_ptr<core::Snapshot>> kept;
        render::Script script;
        std::vector<float> L, R;
    };

    /** Samples of [from, to) that differ in either channel. */
    std::int64_t differing (const Scene& a, const Scene& b, std::int64_t from, std::int64_t to)
    {
        std::int64_t n = 0;
        for (auto i = static_cast<std::size_t> (from); i < static_cast<std::size_t> (to); ++i)
            n += std::abs (static_cast<double> (a.L[i]) - b.L[i]) > 0 || std::abs (static_cast<double> (a.R[i]) - b.R[i]) > 0 ? 1 : 0;
        return n;
    }

    /** The sample after the last one that is not 0. */
    std::int64_t endOf (const Scene& s)
    {
        auto i = s.L.size();
        while (i > 0 && ! (std::abs (s.L[i - 1]) > 0) && ! (std::abs (s.R[i - 1]) > 0))
            --i;
        return static_cast<std::int64_t> (i);
    }

    double loudness (const Scene& s, std::int64_t from, std::int64_t to) { return rig::rms (s.L, from, to); }

    /** The pitch of a steady tone in Hz, from its rising zero crossings over [from, to). */
    double pitchOf (const std::vector<float>& x, std::int64_t from, std::int64_t to)
    {
        double firstAt = -1, lastAt = -1;
        int crossings = 0;
        for (auto i = static_cast<std::size_t> (from) + 1; i < static_cast<std::size_t> (to); ++i)
        {
            const double a = static_cast<double> (x[i - 1]), b = static_cast<double> (x[i]);
            if (! (a < 0 && b >= 0))
                continue;
            lastAt = static_cast<double> (i - 1) + a / (a - b);
            if (firstAt < 0)
                firstAt = lastAt;
            else
                ++crossings;
        }
        return crossings > 0 ? crossings * kSr / (lastAt - firstAt) : 0.0;
    }

    /** One voice let go at sample `end`, whose clock then moves 4 beats on at sample `moved`: with or without a clock of its own. */
    std::vector<float> rigTail (const RawNote& note, std::int64_t end, std::int64_t moved, bool ownClock, bool moves)
    {
        rig::VoiceRig r;
        r.setInst (instOf (2000));
        r.setSample (toneSample());
        r.setSnapshot (clipOf ({ note }));
        r.play (120, 0, false);
        auto& v = r.clip (0);
        std::vector<float> L (static_cast<std::size_t> (moved + 24000)), R (L.size());
        r.render (v, L, R, 0, end, 128);
        v.release();
        r.render (v, L, R, end, moved, 128);
        if (ownClock)
            v.letGo();
        if (moves)
            r.clock.anchorBeat += 4;
        r.render (v, L, R, moved, moved + 24000, 128);
        return L;
    }

    int soundingHeads (const engine::DisplayVoice& v)
    {
        int n = 0;
        for (int h = 0; h < v.numHeads; ++h)
            n += v.heads[h].level > 1e-3f && ! v.heads[h].thinned ? 1 : 0;
        return n;
    }
}

SL_TEST ("engine", tailsJump)
{
    section ("E1, E2, E3, E11: a jump, a stop and Play again leave a long tail as it is");

    // E1: at beat 1 the host jumps to beat 5, or stops
    const auto e1 = [] (double release, bool jump)
    {
        auto s = std::make_unique<Scene> (instOf (release));
        s->clip (clipOf ({ ramped ("a", 0, 4) }));
        s->play (0, 0);
        if (jump)
            s->play (kBeat, 5);
        else
            s->stop (kBeat);
        s->run (kBeat + 110000);
        return s;
    };
    const auto a = e1 (2000, true), b = e1 (2000, false);
    const auto bad = differing (*a, *b, 0, kBeat + 105600);
    const auto length = endOf (*b) - kBeat;
    check (bad == 0 && loudness (*b, kBeat + 24000, kBeat + 26000) > 1e-3, fmt ("E1: a jump to an empty place and a stop leave the same tail (%lld samples differ)", (long long) bad));
    check (std::abs (static_cast<double> (length) - 96000) <= 64 && length >= 95520 && length <= 96096,
           fmt ("E1, E11: Release 2 s after a stop: the sound ends after %.4f s", static_cast<double> (length) / kSr));
    const auto a60 = e1 (60, true), b60 = e1 (60, false);
    check (differing (*a60, *b60, kBeat, kBeat + 2880) > 1000 && std::abs (static_cast<double> (endOf (*b60) - kBeat) - 2880) <= 64,
           "at 60 ms the tail still reads the place the host jumped to, as M8.5 did, and lasts 60 ms");

    // E2: stopped at beat 1, and Play from beat 5 half a second later
    const auto e2 = [] (bool again)
    {
        auto s = std::make_unique<Scene> (instOf (2000));
        s->clip (clipOf ({ ramped ("a", 0, 4) }));
        s->play (0, 0);
        s->stop (kBeat);
        if (again)
            s->play (2 * kBeat, 5);
        s->run (kBeat + 110000);
        return s;
    };
    const auto again = e2 (true), stopped = e2 (false);
    const auto bad2 = differing (*again, *stopped, 0, kBeat + 105600);
    check (bad2 == 0, fmt ("E2: Play again under a tail leaves it as it is (%lld samples differ)", (long long) bad2));

    // E3: released at its own end, and 0.3 s later the host jumps
    const auto e3 = [] (double release, bool jump, std::int64_t at)
    {
        auto s = std::make_unique<Scene> (instOf (release));
        RawNote n = ramped ("a", 0, 1);
        n.motion = core::Motion::scatter;
        n.jump = 0.5;
        s->clip (clipOf ({ n }));
        s->play (0, 0);
        if (jump)
            s->play (at, 5.1);
        s->run (kBeat + 110000);
        return s;
    };
    const auto j3 = e3 (2000, true, 38400), n3 = e3 (2000, false, 0);
    const auto bad3 = differing (*j3, *n3, 0, kBeat + 105600);
    check (bad3 == 0 && loudness (*n3, 38400, 48000) > 1e-3, fmt ("E3: a jump 0.3 s into a tail with Scatter: %lld samples differ", (long long) bad3));

    // the control: the voice alone, its clock moved under it, with and without a clock of its own. Its lines stand still either way,
    // so it is Scatter, which goes by the beat, that tells the two apart.
    RawNote held = ramped ("a", 0, 4);
    held.motion = core::Motion::scatter;
    held.jump = 0.5;
    const auto still = rigTail (held, kBeat, 38400, false, false), own = rigTail (held, kBeat, 38400, true, true), shared = rigTail (held, kBeat, 38400, false, true);
    check (grains::largestDifference (still, own) <= 0 && grains::largestDifference (still, shared) > 0.01,
           fmt ("the control: a tail that kept the song's clock would be up to %.3f away (with its own clock %.3g)", grains::largestDifference (still, shared),
                grains::largestDifference (still, own)));
}

SL_TEST ("engine", tailsHoldTheirLines)
{
    section ("A long tail holds every line at the value it had: after a stop, after a jump, after key-up and halfway in a slide");

    // a Pitch line that falls an octave over 4 beats: 3 semitones down at beat 1, and 9 down at beat 3
    const auto falling = []
    {
        RawNote n = grains::rawNote ("a", 60, 0, 4, core::Engine::tape);
        setLane (n, LaneId::pitch, [] (double u) { return 0.5 - 0.5 * u; });
        return n;
    };
    const double c4 = signals::midiHz (60), want = c4 * std::pow (2.0, -3 / 12.0);
    enum class End { stop, jump, key, slide };
    const auto hz = [&] (End end, double release)
    {
        Scene s (instOf (release), sineSample());
        std::int64_t at = kBeat;
        if (end == End::slide)
        {   // a slide down an octave over the note's second beat, stopped in its middle
            RawNote a = grains::rawNote ("a", 60, 0, 2, core::Engine::tape);
            a.hasGlide = true;
            a.glideD = -12;
            a.glideLen = 1;
            a.glideCurve = 0;
            a.glideTo = "b";
            auto snap = rig::rawSnapshot ({ a, grains::rawNote ("b", 48, 2, 2, core::Engine::tape) }, 2, true);
            snap->loop = false;
            s.clip (std::move (snap));
            at = 36000;
        }
        else
        {
            auto snap = clipOf ({ falling() });
            if (end == End::key)
                snap->liveTemplate = 0;
            s.clip (std::move (snap));
        }
        if (end == End::key)
        {
            s.at (0, [] (engine::Engine& e) { e.noteOn (60, 1); });
            s.at (at, [] (engine::Engine& e) { e.noteOff (60); });
        }
        else
        {
            s.play (0, 0);
            if (end == End::jump)
                s.play (at, 5);
            else
                s.stop (at);
        }
        s.run (at + 76800);
        // from the third tick after the end on, 1.5 s: with the lines moving on the octave would be nearly over
        return std::pair { pitchOf (s.L, at + 64, at + 72000), pitchOf (s.L, at + 64, at + 36000) };
    };
    for (const auto& [end, name, wanted] : { std::tuple { End::stop, "a stop", want }, std::tuple { End::jump, "a jump", want }, std::tuple { End::key, "key-up under a template", want },
                                             std::tuple { End::slide, "a stop halfway in a slide", c4 * std::pow (2.0, -6 / 12.0) } })
    {
        const auto [all, half] = hz (end, 4000);
        check (std::abs (all - wanted) < 0.2 && std::abs (half - wanted) < 0.2, fmt ("Release 4 s, %s: the tail stays at %.2f Hz (%.2f)", name, all, wanted));
    }

    // the voice alone, tick by tick: let go at beat 1 with a long and with a short Release, against the note still held
    const auto rigged = [&falling] (double release, bool ends, std::vector<double>* semis, std::vector<float>& L)
    {
        rig::VoiceRig r;
        r.setInst (instOf (release));
        r.setSample (toneSample());
        r.setSnapshot (clipOf ({ falling() }));
        r.play (120, 0, false);
        auto& v = r.clip (0);
        std::vector<float> R (L.size());
        r.render (v, L, R, 0, kBeat, 128);
        if (ends)
            v.letGo();
        for (std::int64_t k = kBeat; k < static_cast<std::int64_t> (L.size()); k += engine::kCtrl)
        {
            r.render (v, L, R, k, k + engine::kCtrl, engine::kCtrl);
            if (semis != nullptr)
                semis->push_back (v.semis);
        }
    };
    constexpr std::size_t kLength = static_cast<std::size_t> (kBeat) + 9600;
    std::vector<double> longSemis, shortSemis, heldSemis;
    std::vector<float> longL (kLength), shortL (kLength), heldL (kLength);
    rigged (4000, true, &longSemis, longL);
    rigged (60, true, &shortSemis, shortL);
    rigged (60, false, &heldSemis, heldL);
    double moved = 0;
    for (const double x : longSemis)
        moved = std::max (moved, std::abs (x - longSemis[0]));
    check (longSemis.size() == 300 && moved <= 0 && std::abs (longSemis[0] + 3) < 0.01 && heldSemis[299] < longSemis[299] - 1,
           fmt ("tick by tick the tail stays at %.4f semitones (moves by %.2g); the held note goes on to %.4f", longSemis[0], moved, heldSemis[299]));

    // 60 ms: M8.5's tail. Its lines go on, and it is the held note under a straight fall of 2880 samples.
    double lines = 0, off = 0, longOff = 0, after = 0;
    for (std::size_t i = 0; i < 90; ++i)
        lines = std::max (lines, std::abs (shortSemis[i] - heldSemis[i]));
    for (std::size_t i = 0; i < 9600; ++i)
    {
        const std::size_t p = static_cast<std::size_t> (kBeat) + i;
        const double fall = i < 2880 ? 1 - static_cast<double> (i + 1) / 2880 : 0.0, held = static_cast<double> (heldL[p]);
        if (i < 2880)
            off = std::max (off, std::abs (static_cast<double> (shortL[p]) - held * fall));
        else
            after = std::max (after, std::abs (static_cast<double> (shortL[p])));
        longOff = std::max (longOff, std::abs (static_cast<double> (longL[p]) - held));
    }
    check (lines <= 0 && off < 1e-6 && after < 1e-6,
           fmt ("Release 60 ms: the lines go on as in the held note (%.2g apart), and the tail is that note under the old straight fall (%.2g away)", lines, off));
    check (longOff > 0.01, fmt ("the control: the long tail is not the held note (%.3f away)", longOff));
}

SL_TEST ("engine", tailsTriggers)
{
    section ("E4: a trigger's end, a newer trigger, and the same pattern again leave a long tail as it is");

    enum class What { noteOff, other, otherThenOff, again, againAlone };
    const auto run = [] (What what)
    {
        auto s = std::make_unique<Scene> (instOf (2000));
        const auto* one = s->keep (clipOf ({ ramped ("a", 0, 4) }));
        const auto* two = s->keep (clipOf ({}));
        s->at (0, [one, two] (engine::Engine& e) {
            e.setPattern (0, one, 1);
            e.setPattern (1, two, 2);
            e.setBankPlay (true, 0);
            e.setTransport (playAt (0));
        });
        if (what != What::againAlone)
            s->at (0, [] (engine::Engine& e) { e.triggerPattern (0); });
        if (what == What::noteOff)
            s->at (kBeat, [] (engine::Engine& e) { e.releasePattern (0); });
        else
            s->at (kBeat, [] (engine::Engine& e) { e.triggerPattern (1); });
        if (what == What::otherThenOff)
            s->at (kBeat + 100, [] (engine::Engine& e) { e.releasePattern (0); });
        if (what == What::again || what == What::againAlone)
            s->at (2 * kBeat, [] (engine::Engine& e) { e.triggerPattern (0); });
        s->run (kBeat + 110000);
        return s;
    };
    const auto off = run (What::noteOff), other = run (What::other), late = run (What::otherThenOff), again = run (What::again), alone = run (What::againAlone);
    const std::int64_t to = kBeat + 105600;
    const auto d1 = differing (*off, *other, 0, to), d2 = differing (*off, *late, 0, to);
    check (d1 == 0 && d2 == 0 && loudness (*off, 2 * kBeat, 2 * kBeat + 2000) > 1e-3 && std::abs (static_cast<double> (endOf (*off) - kBeat) - 96000) <= 64,
           fmt ("the note-off, another pattern, and the note-off after it: the same tail (%lld and %lld samples differ)", (long long) d1, (long long) d2));
    double apart = 0, least = 0;
    for (auto i = static_cast<std::size_t> (2 * kBeat); i < static_cast<std::size_t> (to); ++i)
    {
        apart = std::max (apart, std::abs (static_cast<double> (again->L[i]) - alone->L[i] - off->L[i]));
        least = std::max (least, std::abs (static_cast<double> (again->L[i]) - alone->L[i]));
    }
    check (apart <= 1e-6 && least > 0.01, fmt ("the pattern again 0.5 s later: the old tail rings on under it (%.2g away; it is up to %.3f loud)", apart, least));
}

SL_TEST ("engine", tailsEdits)
{
    section ("E5: an edit under a long tail leaves the tail as it is; a held note follows its edit");

    enum class Edit { none, moved, longer, redrawn, deleted, bar, held };
    const auto run = [] (double release, std::int64_t at, Edit edit)
    {
        auto s = std::make_unique<Scene> (instOf (release));
        std::vector<RawNote> notes { ramped ("a", 0, 1), ramped ("h", 1.5, 5) };
        notes[1].p = 67;
        s->clip (clipOf (notes));
        s->play (0, 0);
        if (edit == Edit::moved)
            notes[0].s = 4;
        if (edit == Edit::longer)
            notes[0].l = 4;
        if (edit == Edit::redrawn)
            setLane (notes[0], LaneId::pitch, [] (double) { return 0.8; });
        if (edit == Edit::deleted)
            notes.erase (notes.begin());
        if (edit == Edit::held)
            setLane (notes[1], LaneId::pitch, [] (double) { return 0.8; });
        s->clip (clipOf (notes, edit == Edit::bar ? 3 : 2), at);
        s->run (at + 48000);
        return s;
    };
    const auto plain = run (4000, 48000, Edit::none);
    std::string figures;
    int good = 0;
    for (const auto& [edit, name] : { std::pair { Edit::moved, "moved 4 beats" }, std::pair { Edit::longer, "3 beats longer" }, std::pair { Edit::redrawn, "its Pitch redrawn" },
                                      std::pair { Edit::deleted, "deleted" }, std::pair { Edit::bar, "the clip a bar longer" } })
    {
        const auto n = differing (*plain, *run (4000, 48000, edit), 0, 96000);
        good += n == 0 ? 1 : 0;
        figures += fmt ("%s%s: %lld", figures.empty() ? "" : ", ", name, (long long) n);
    }
    check (good == 5 && loudness (*plain, 48000, 96000) > 1e-3, fmt ("%d of 5 edits leave it bit for bit (samples that differ: %s)", good, figures.c_str()));
    check (differing (*plain, *run (4000, 48000, Edit::held), 48000, 96000) > 40000, "a note that is still held does follow its edit");
    const auto short60 = run (60, 24960, Edit::none);
    check (differing (*short60, *run (60, 24960, Edit::moved), 24960, 26900) > 500, "at 60 ms a tail still follows its note, as in M8.5");
}

SL_TEST ("engine", tailsStealing)
{
    section ("E6: with no room left the quietest long tail goes first");

    struct Seen { bool low = false, high = false; double env = 0; std::int64_t steals = 0; };
    const auto run = [] (double release, std::int64_t up64, std::int64_t up60, std::int64_t down67)
    {
        core::Inst I = instOf (release);
        I.polyphony = 2;
        Scene s (I);
        const auto key = [&s] (std::int64_t k, double p, bool down) {
            s.at (k, [p, down] (engine::Engine& e) {
                if (down)
                    e.noteOn (p, 1);
                else
                    e.noteOff (p);
            });
        };
        key (0, 60, true);
        key (4800, 64, true);
        key (up64, 64, false);
        key (up60, 60, false);
        key (down67, 67, true);
        Seen out;
        s.run (down67 + 512, 32, [&] (std::int64_t k, const engine::DisplayFrame& f) {
            if (k != down67 + 480)
                return;
            for (int v = 0; v < f.numVoices; ++v)
            {
                out.high = out.high || f.voices[v].p == 64;
                if (f.voices[v].p == 60)
                {
                    out.low = true;
                    out.env = static_cast<double> (f.voices[v].env);
                }
            }
            out.steals = f.stats.steals;
        });
        return out;
    };
    const Seen a = run (4000, 9600, 144000, 146400);
    check (a.steals == 1 && a.low && ! a.high && a.env > 0.8, fmt ("Release 4 s: the older key, let go last, rings on at %.3f; the quiet one is gone (%lld stolen)", a.env, (long long) a.steals));
    const Seen b = run (60, 144000, 144960, 145440);
    check (b.steals == 1 && ! b.low && b.high, "at 60 ms the one that started first goes, as in M8.5");
}

SL_TEST ("engine", tailsBudget)
{
    section ("E7, E8: thinned heads stay away; a tail with nothing left to hear ends");

    // two Lock notes: 8 heads of 12 waves each use the whole budget
    struct Heads { int before = 0, after = 0, most = 0, endAt = 0; bool gone = false; };
    const auto run = [] (bool letGo, double headsLane, double secondRelease)
    {
        core::Inst I = instOf (20000, core::Engine::cloud);
        I.lock = true;
        I.grainLock = 12;
        I.heads = 8;
        RawNote a = grains::rawNote ("a", 60, 0, letGo ? 2 : 8, core::Engine::cloud), b = grains::rawNote ("b", 67, 3, 1, core::Engine::cloud);
        a.lock = b.lock = true;
        for (auto* n : { &a, &b })
            setLane (*n, LaneId::heads, [] (double) { return 0.5; });
        setLane (b, LaneId::heads, [headsLane] (double) { return headsLane; });
        Scene s (I);
        s.clip (clipOf ({ a, b }));
        s.play (0, 0);
        core::Inst quick = I;
        quick.shape.ampRelease = secondRelease;
        s.at (84000, [quick] (engine::Engine& e) { e.setInst (quick); });
        Heads out;
        s.run (8 * kBeat, 32, [&] (std::int64_t k, const engine::DisplayFrame& f) {
            const engine::DisplayVoice* v = nullptr;
            for (int i = 0; i < f.numVoices; ++i)
                if (f.voices[i].p == 60)
                    v = &f.voices[i];
            const int on = v != nullptr ? soundingHeads (*v) : 0;
            if (k == 71936)
                out.before = on;
            if (k == 74400)   // 50 ms after the second note starts
                out.after = on;
            if (k > 74400)
                out.most = std::max (out.most, on);
            if (v == nullptr && k > 72000 && ! out.gone)
            {
                out.gone = true;
                out.endAt = static_cast<int> (k - 72000);
            }
        });
        return out;
    };
    const Heads tail = run (true, 3.0 / 14, 60), held = run (false, 3.0 / 14, 60), pushed = run (true, 0.5, 60);
    note (fmt ("the first note's heads: %d, then %d, at most %d later (held: %d, %d, %d; pushed out: %d, %d after %d samples)", tail.before, tail.after, tail.most, held.before,
               held.after, held.most, pushed.before, pushed.after, pushed.endAt));
    check (tail.before == 8 && tail.after == 2 && tail.most == 2, fmt ("E7: a tail gives up heads to a new note and never takes them back (%d, then %d)", tail.before, tail.most));
    check (held.most > held.after, fmt ("the control: a held note does get heads back (%d, then %d)", held.after, held.most));
    check (pushed.gone && pushed.endAt <= 1440, fmt ("E8: a tail whose heads all had to go is over after %.1f ms (30)", pushed.endAt / 48.0));

    // a note that has faded to nothing
    const auto silent = [] (std::function<double (double)> volume, std::int64_t stopAt, double release, std::int64_t n)
    {
        auto s = std::make_unique<Scene> (instOf (release));
        RawNote x = grains::rawNote ("a", 60, 0, 4, core::Engine::tape);
        setLane (x, LaneId::amp, std::move (volume));
        s->clip (clipOf ({ x }));
        s->play (0, 0);
        if (stopAt < kNever)
            s->stop (stopAt);
        std::int64_t gone = -1;
        s->run (n, 32, [&gone] (std::int64_t k, const engine::DisplayFrame& f) {
            if (f.numVoices > 0)
                gone = -1;
            else if (gone < 0 && k > 0)
                gone = k;
        });
        return std::pair { std::move (s), gone };
    };
    const auto faded = silent ([] (double u) { return u < 0.5 ? 0.8 : 0.0; }, kNever, 20000, 5 * kBeat);
    check (faded.second >= 4 * kBeat && faded.second <= 4 * kBeat + 64, fmt ("E8: a note that ended in silence: no voice %lld samples after its end", (long long) (faded.second - 4 * kBeat)));
    const auto loud = silent ([] (double) { return 0.8; }, kNever, 20000, 5 * kBeat);
    check (loud.second < 0, "the control: one that ended at full Volume rings on");
    const auto gap = [] (double u) { return u < 0.2 || u > 0.7 ? 0.8 : 0.0; };
    const auto inGap = silent (gap, 28800, 4000, 4 * kBeat);
    check (inGap.second >= 28800 && inGap.second <= 28800 + 64, fmt ("E8: stopped in a silent stretch that rises again: no voice %lld samples later", (long long) (inGap.second - 28800)));
    // stopped before the silent stretch: the Volume line stands still too, so it rings as a note at that Volume all the way does
    const auto beforeGap = silent (gap, 14400, 4000, 10 * kBeat), level = silent ([] (double) { return 0.8; }, 14400, 4000, 10 * kBeat);
    const auto apart = differing (*beforeGap.first, *level.first, 0, 10 * kBeat);
    check (std::abs (static_cast<double> (endOf (*beforeGap.first) - 14400) - 192000) <= 64 && apart == 0 && loudness (*beforeGap.first, 96000, 108000) > 1e-3,
           fmt ("E8: stopped before the silent stretch it rings for %.4f s at the level it had (%lld samples differ from a flat line)",
                static_cast<double> (endOf (*beforeGap.first) - 14400) / kSr, (long long) apart));
}

SL_TEST ("engine", tailsOfDividedNotes)
{
    section ("E12: a divided note with a long envelope: its pieces rise alike and stop like pieces; the last one rings");

    model::Clip whole = model::newClip (1);
    whole.notes.push_back (std::make_shared<const model::Note> (model::mkNote (60, 0, 1, "q")));
    const auto cut = model::divide (whole, model::Ids::all(), 8);
    check (! cut.refused && cut.clip.notes.size() == 8, fmt ("1 beat in 8 pieces (%d)", (int) cut.clip.notes.size()));

    struct Heard { std::array<std::vector<double>, 8> env; int most = 0; std::int64_t gone = -1; };
    const auto run = [&cut] (std::int64_t stopAt)
    {
        core::Inst I = instOf (2000);
        I.shape.ampAttack = 500;
        Scene s (I);
        auto snap = model::compileSnapshot (cut.clip, 256);
        snap->loop = false;
        std::array<std::uint32_t, 8> ids {};
        for (const auto& n : snap->notes)
            ids[static_cast<std::size_t> (std::clamp (static_cast<int> (std::lround (n.s * 8)), 0, 7))] = n.idHash;
        s.clip (std::move (snap));
        s.play (0, 0);
        if (stopAt < kNever)
            s.stop (stopAt);
        Heard out;
        s.run (kBeat + 100000, 8, [&] (std::int64_t k, const engine::DisplayFrame& f) {
            out.most = std::max (out.most, static_cast<int> (f.numVoices));
            if (f.numVoices > 0)
                out.gone = -1;
            else if (out.gone < 0 && k > 0)
                out.gone = k;
            const auto piece = static_cast<std::size_t> ((k - 1) / 3000);
            if (k > 0 && piece < 8)
                for (int v = 0; v < f.numVoices; ++v)
                    if (f.voices[v].noteIdHash == ids[piece])
                        out.env[piece].push_back (static_cast<double> (f.voices[v].env));
        });
        return out;
    };
    const Heard all = run (kNever);
    double apart = 0;
    bool counted = true;
    for (std::size_t p = 0; p < 7; ++p)
    {
        counted = counted && all.env[p].size() == 375;
        for (std::size_t j = 0; j < std::min (all.env[p].size(), all.env[0].size()); ++j)
            apart = std::max (apart, std::abs (all.env[p][j] - all.env[0][j]));
    }
    const double at740 = all.env[0].size() > 94 ? all.env[0][91] : 0.0, at752 = all.env[0].size() > 94 ? all.env[0][93] : 0.0;
    check (counted && apart <= 1e-6 && at740 < 0.99 && at752 >= 1, fmt ("the 7 first pieces rise alike (%.2g apart) and are full after 750 samples (%.4f, then %.4f)", apart, at740, at752));
    check (all.most <= 2, fmt ("at most %d voices at once", all.most));
    check (std::abs (static_cast<double> (all.gone - kBeat) - 96000) <= 64, fmt ("the last piece rings for %.4f s", static_cast<double> (all.gone - kBeat) / kSr));
    const Heard stopped = run (10500);
    check (std::abs (static_cast<double> (stopped.gone - 10500) - 96000) <= 64, fmt ("piece 4 stopped by the host rings for %.4f s", static_cast<double> (stopped.gone - 10500) / kSr));
}

SL_TEST ("engine", tailsMany)
{
    section ("E13: 8 notes a second for 30 s under a Release of 20 s");

    // Voice, Cloud with 2 heads (the tails of 16 notes fit into the budget), and Lock with 8, where one note fills it
    struct Kind { const char* name; core::Engine plays; bool lock; double heads; };
    for (const Kind& kind : { Kind { "Voice, 1 head", core::Engine::voice, false, 1 }, Kind { "Cloud, 2 heads", core::Engine::cloud, false, 2 }, Kind { "Lock, 8 heads", core::Engine::cloud, true, 8 } })
    {
        core::Inst I = instOf (20000, kind.plays);
        I.polyphony = 16;
        I.lock = kind.lock;
        I.grainLock = 12;
        I.heads = kind.heads;
        Scene s (I);
        for (int i = 0; i < 240; ++i)
        {
            const double p = 48 + (i * 7) % 24;
            s.at (i * 6000, [p] (engine::Engine& e) { e.noteOn (p, 0.9); });
            s.at (i * 6000 + 4800, [p] (engine::Engine& e) { e.noteOff (p); });
        }
        const std::int64_t end = 240 * 6000;
        int most = 0;
        s.run (end, 128, [&most] (std::int64_t k, const engine::DisplayFrame& f) {
            if (k % 6000 >= 2000)
                most = std::max (most, static_cast<int> (f.numVoices));   // a stolen voice is gone long before
        });
        const auto st = s.e->stats();
        // one Lock note uses the whole budget, so a tail gives up all its heads to the next note and is soon over
        check ((kind.lock ? most >= 1 && most <= 16 : most == 16 && st.cuts == 0 && st.steals > 0) && st.voices > 0 && st.nonFinite == 0 && st.maxGrains <= st.budget,
               fmt ("%s: %d voices at most, load %d of %d, %lld cuts, %lld stolen, %lld broken samples", kind.name, most, st.maxGrains, st.budget,
                    (long long) st.cuts, (long long) st.steals, (long long) st.nonFinite));
        s.e->allNotesOff();
        std::vector<float> L (272), R (272);
        s.e->process (L.data(), R.data(), 272);
        check (s.e->stats().voices == 0, fmt ("all notes off: %d voices 5 ms and a tick later", s.e->stats().voices));
    }
}

//==================================================================================================
// Old snapshots

namespace
{
    using Snapshots = rt::VersionExchange<core::Snapshot>;

    bool alive (const void* p, std::uint64_t epoch)
    {
        const auto* s = static_cast<const core::Snapshot*> (p);
        return ! rt::looksPoisoned (s) && s->epoch == epoch;
    }

    /** processBlock's work: the newest versions in, the block, and what is still read. */
    struct Versions
    {
        engine::Engine::SnapshotReads reads {};

        template <std::size_t N>
        void tell (const engine::Engine& e, std::array<std::unique_ptr<Snapshots>, N>& ex)
        {
            e.snapshotReads (reads);
            for (std::size_t s = 0; s < N; ++s)
                ex[s]->setReads (reads.epochs[s].data(), reads.count[s]);
        }
    };
}

SL_TEST ("engine", tailsKeepNoSnapshots)
{
    section ("E14: a new version of the clip in every block for 2 s under a 20 s tail");

    for (const bool byList : { true, false })
    {
        std::array<std::unique_ptr<Snapshots>, 1> ex { std::make_unique<Snapshots> (true) };
        ex[0]->setPrepared (true);
        auto e = std::make_unique<engine::Engine>();
        auto sample = toneSample();
        e->prepare (kSr);
        e->setRampMs (0);
        e->setInst (instOf (20000));
        e->setSample (sample.get(), 1);
        e->setTransport (playAt (0));
        Versions versions;
        std::vector<float> L (256), R (256);
        std::size_t most = 0;
        std::int64_t bad = 0, reads = 0;
        double sounded = 0;
        const auto block = [&] (bool publish)
        {
            if (publish)
                ex[0]->publish (clipOf ({ ramped ("a", 0, 1), ramped ("b", 6, 1) }));
            if (ex[0]->acquire())
                e->setSnapshot (ex[0]->current(), ex[0]->currentEpoch());
            e->process (L.data(), R.data(), 256);
            e->forEachVersionRead ([&] (engine::VersionKind kind, const void* p, std::uint64_t epoch) {
                if (kind == engine::VersionKind::snapshot)
                {
                    ++reads;
                    bad += alive (p, epoch) ? 0 : 1;
                }
            });
            if (byList)
                versions.tell (*e, ex);
            else
                ex[0]->setInUse (e->minEpochInUse (engine::VersionKind::snapshot));   // the control: M8.5's rule
            ex[0]->collect();
        };
        for (int b = 0; b < 100; ++b)   // to 25,600 samples: past the note's end
            block (b == 0);
        for (int b = 0; b < 375; ++b)
        {
            block (true);
            most = std::max (most, ex[0]->poolSize());
        }
        for (const float x : L)
            sounded = std::max (sounded, std::abs (static_cast<double> (x)));
        if (byList)
        {
            check (most <= 3 && bad == 0 && reads > 1000 && sounded > 1e-3, fmt ("at most %d versions kept (3), %lld reads, %lld of a freed one", (int) most, (long long) reads, (long long) bad));
            e->allNotesOff();
            block (false);
            block (false);
            check (ex[0]->poolSize() == 1, fmt ("%d left once the tail is over", (int) ex[0]->poolSize()));
        }
        else
        {
            check (most > 300, fmt ("the control: freeing below the lowest version in use keeps %d", (int) most));
        }
    }
}

SL_TEST ("engine", tailsTwoThreads)
{
    section ("E15: Release from 1 to 3000 ms, triggers over 4 patterns, edits all the time, and a collector on another thread");

    std::array<std::unique_ptr<Snapshots>, 4> ex;
    for (auto& x : ex)
    {
        x = std::make_unique<Snapshots> (true);
        x->setPrepared (true);
        x->publish (clipOf ({ ramped ("a", 0, 1), ramped ("b", 1, 1) }));
    }
    constexpr int kBlocks = 2250;   // 6 s
    std::atomic<int> at { 0 }, edits { 0 };
    std::atomic<bool> stop { false };
    std::int64_t bad = 0, reads = 0, old = 0;
    int voices = 0;

    std::thread audio ([&] {
        auto e = std::make_unique<engine::Engine>();
        const auto sample = toneSample();
        core::Inst I = instOf (1000);
        e->prepare (kSr);
        e->setInst (I);
        e->setSample (sample.get(), 1);
        e->setBankPlay (true, 0);
        e->setTransport (playAt (0));
        Versions versions;
        signals::Lcg lcg (31);
        std::vector<float> L (128), R (128);
        int holding = -1;
        for (int b = 0; b < kBlocks; ++b)
        {
            while (edits.load (std::memory_order_acquire) < b / 2 - 8)   // an edit every other block at least
                std::this_thread::yield();
            for (std::size_t s = 0; s < ex.size(); ++s)
                if (ex[s]->acquire())
                    e->setPattern (static_cast<int> (s), ex[s]->current(), ex[s]->currentEpoch());
            if (b % 20 == 0)
            {
                I.shape.ampRelease = std::pow (3000.0, lcg());
                e->setInst (I);
            }
            if (b % 30 == 0)
            {
                if (holding >= 0 && lcg() < 0.5)
                    e->releasePattern (holding);
                holding = std::min (3, static_cast<int> (lcg() * 4));
                e->triggerPattern (holding);
            }
            e->process (L.data(), R.data(), 128);
            voices = std::max (voices, static_cast<int> (e->stats().voices));
            e->forEachSnapshotRead ([&] (int s, const core::Snapshot* p, std::uint64_t epoch) {
                ++reads;
                bad += alive (p, epoch) ? 0 : 1;
                old += epoch < ex[static_cast<std::size_t> (s)]->currentEpoch() ? 1 : 0;
            });
            versions.tell (*e, ex);
            at.store (b + 1, std::memory_order_release);
            if (b % 8 == 0)
                std::this_thread::yield();
        }
        stop.store (true, std::memory_order_release);
    });

    // this thread edits and collects
    std::int64_t published = 0;
    std::size_t most = 0;
    int seen = 0;
    while (! stop.load (std::memory_order_acquire))
    {
        const int b = at.load (std::memory_order_acquire);
        if (b == seen && edits.load (std::memory_order_relaxed) >= b / 2)
        {
            std::this_thread::yield();
            continue;
        }
        seen = b;
        const auto s = static_cast<std::size_t> (published % 4);
        ex[s]->publish (clipOf ({ ramped ("a", 0.25 * static_cast<double> (published % 3), 1), ramped ("b", 1, 1) }));
        ++published;
        edits.fetch_add (1, std::memory_order_acq_rel);
        for (auto& x : ex)
        {
            x->collect();
            most = std::max (most, x->poolSize());
        }
    }
    audio.join();
    check (bad == 0 && reads > 10000 && old > 100 && published > 100 && voices >= 2,   // a tail under a note; how many more depends on when the edits arrive
           fmt ("%lld reads, %lld of a freed version; %lld of an older one than the newest; %lld edits, at most %d versions of one pattern, %d voices", (long long) reads, (long long) bad,
                (long long) old, (long long) published, (int) most, voices));
}
