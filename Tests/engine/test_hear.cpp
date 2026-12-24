// Hearing notes while they are edited, in the engine (T1, PLUGIN-PLAN 7.14 decisions 1 to 8). Rows:
//
// - hearing is the song: 24 notes over Tape, Voice, Cloud and Lock with all 12 lanes drawn, generators, slides and the envelope
//   sound bit for bit as the song that starts at the note's start, up to the note's end;
// - beside the song: song and hearing together are the song alone plus the hearing alone (before the limiter), while the song is
//   edited, jumps and stops;
// - how long: a long note ends 4 s after its start once let go, plays on while held, and is gone within 30 ms of a new one or a stop
//   with the Release at 20 s; 50 hearings in a second leave the last;
// - the chord: at 30 places of random clips with slides, exactly what the song plays that starts there;
// - the tone: any pitch within 3 cents (Tape, Voice, Lock), following without a new attack, no wheel; a short sound starts again
//   at the next semitone.
//
// Group "engine" (the sanitizer job runs it).

#include "engine/EngineRender.h"
#include "engine/GrainRig.h"
#include "support/Check.h"
#include "support/TestRegistry.h"
#include "support/TestSignals.h"

#include "core/Inst.h"
#include "core/Lanes.h"
#include "core/Seeds.h"
#include "engine/Engine.h"
#include "model/Clip.h"
#include "model/Node.h"
#include "model/Presets.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <random>
#include <string>
#include <string_view>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;

    constexpr double kSr = 48000;

    std::uint32_t hashOf (const std::string& id) { return core::idHash (std::string_view (id)); }

    double between (std::mt19937& r, double lo, double hi) { return lo + (hi - lo) * (static_cast<double> (r()) / 4294967295.0); }

    const std::vector<float>& toneSource()
    {
        static const std::vector<float> made = signals::tone (signals::midiHz (60), 6, kSr);
        return made;
    }

    std::unique_ptr<engine::SampleData> toneSample() { return grains::mono (toneSource(), kSr); }

    void addNote (model::Clip& c, model::Note n) { c.notes.push_back (std::make_shared<const model::Note> (std::move (n))); }

    double rmsOf (const std::vector<float>& x, std::size_t from, std::size_t to)
    {
        double sum = 0;
        for (std::size_t i = from; i < to && i < x.size(); ++i)
            sum += static_cast<double> (x[i]) * static_cast<double> (x[i]);
        return to > from ? std::sqrt (sum / static_cast<double> (to - from)) : 0;
    }

    double peakOf (const std::vector<float>& x, std::size_t from, std::size_t to)
    {
        double p = 0;
        for (std::size_t i = from; i < to && i < x.size(); ++i)
            p = std::max (p, std::abs (static_cast<double> (x[i])));
        return p;
    }

    /** Every lane drawn, three with a generator; the Volume line never lower than 0.4. */
    model::Note fullNote (std::mt19937& r, double p, double s, double l, const std::string& id)
    {
        model::Note n = model::mkNote (p, s, l, id);
        n.vel = between (r, 0.4, 1);
        for (int li = 0; li < core::kNumLanes; ++li)
        {
            const auto lane = static_cast<core::LaneId> (li);
            const double lo = lane == core::LaneId::amp ? 0.4 : lane == core::LaneId::pitch ? 0.4 : 0.1;
            const double hi = lane == core::LaneId::pitch ? 0.6 : 0.9;
            n.lane (lane) = { model::mkNode (0, between (r, lo, hi)), model::mkNode (between (r, 0.2, 0.7), between (r, lo, hi)), model::mkNode (1, between (r, lo, hi)) };
        }
        for (const auto lane : { core::LaneId::vib, core::LaneId::tone, core::LaneId::pan })
        {
            model::Gen g;
            g.kind = lane == core::LaneId::tone ? model::GenKind::random : model::GenKind::pattern;
            g.d0 = 0.2;
            g.d1 = 0.4;
            n.genOf (lane) = g;
        }
        return n;
    }

    core::Inst shapedInst (double releaseMs)
    {
        core::Inst inst = core::defaultInst();
        inst.shape.ampAttack = 40;
        inst.shape.ampDecay = 200;
        inst.shape.ampSustain = 0.6;
        inst.shape.ampRelease = releaseMs;
        inst.shape.driveAmount = 6;
        return inst;
    }

    /** A clip with one note of 16 beats ("long", from its start), one of a quarter ("short") and one more ("other"). */
    model::Clip longClip()
    {
        model::Clip c = model::newClip (4);
        addNote (c, model::mkNote (60, 0, 16, "long"));
        addNote (c, model::mkNote (64, 1, 0.25, "short"));
        addNote (c, model::mkNote (67, 4, 8, "other"));
        return c;
    }
}

SL_TEST ("engine", hearingIsTheSong)
{
    section ("A heard note is the song's: 24 notes (Tape, Voice, Cloud, Lock; all 12 lanes, generators, slides, the envelope) bit for bit to their ends");

    std::mt19937 r (714);
    model::Clip clip = model::newClip (8);
    std::vector<double> starts, lengths;
    const double bpm = 133;
    for (int i = 0; i < 24; ++i)
    {
        // groups of three notes that touch, so they slide into each other, then a gap
        const double s = i * 1.25, l = i % 3 == 2 ? 1.0 : 1.25;
        model::Note n = fullNote (r, 50 + (i * 7) % 19, s, l, "h" + std::to_string (i));
        n.sample.engine = i % 4 == 0 ? core::Engine::tape : i % 4 == 1 ? core::Engine::voice : core::Engine::cloud;
        n.sample.lock = i % 4 == 3;
        if (i % 5 == 2)
            n.sample.motion = core::Motion::scatter;
        if (i % 6 == 4)
            n.sample.travel = model::TravelKind::path;
        starts.push_back (s);
        lengths.push_back (l);
        addNote (clip, std::move (n));
    }

    int same = 0, loud = 0, ended = 0, slides = 0;
    for (int i = 0; i < 24; ++i)
    {
        const auto at = static_cast<std::size_t> (i);
        const auto len = static_cast<std::int64_t> (std::ceil (lengths[at] / (bpm / 60 / kSr) - 1e-7));
        const core::Inst inst = shapedInst (120);

        grains::Play song (kSr, inst, toneSample());
        song.snapshot (render::compile (clip));
        song.play (bpm, starts[at], true);
        song.render (len);

        // the hearing starts later on the engine's own count, with the transport stopped somewhere else
        constexpr std::int64_t before = 4800;
        grains::Play heard (kSr, inst, toneSample());
        heard.snapshot (render::compile (clip));
        heard.render (before);
        const bool found = heard.e->hearNote (0, hashOf ("h" + std::to_string (i)), bpm, false);
        heard.render (len);
        bool equal = found && peakOf (heard.L, 0, before) <= 0;
        for (std::size_t k = 0; k < static_cast<std::size_t> (len) && equal; ++k)
            equal = std::equal_to<float>() (song.L[k], heard.L[k + before]) && std::equal_to<float>() (song.R[k], heard.R[k + before]);
        if (! equal)
            note (fmt ("note %d differs (found %d)", i, found ? 1 : 0));
        same += equal ? 1 : 0;
        loud += rmsOf (heard.L, before, heard.L.size()) > 0.003 ? 1 : 0;
        slides += clip.notes[at]->s + clip.notes[at]->l >= 1.25 * (i + 1) ? 1 : 0;
        // it takes over nothing and hands over to nothing: its Release, and it is gone
        heard.render (static_cast<std::int64_t> (0.15 * kSr));
        ended += heard.e->stats().voices == 0 && ! heard.e->isHearing() ? 1 : 0;
    }
    check (same == 24, fmt ("%d of 24 notes are the song's, sample for sample", same));
    check (loud == 24 && slides == 16, fmt ("they all sound (%d), and %d of them slide into the next", loud, slides));
    check (ended == 24, fmt ("each ends at its end with its Release (%d of 24)", ended));
}

SL_TEST ("engine", hearingBesideTheSong)
{
    section ("Song and hearing together are the song alone plus the hearing alone, while the song is edited, jumps, stops and starts");

    const auto demo = model::loadClipPreset ("strand-demo");
    check (demo.has_value(), "Strand Demo loads");
    if (! demo.has_value())
        return;
    core::Inst inst = shapedInst (300);
    inst.outGain = -14;   // nothing reaches the limiter, which knows no single voices
    inst.polyphony = 32;
    model::Clip edited = *demo;
    {
        model::Note moved = model::cloneNote (*edited.notes.front());
        moved.p += 2;
        edited.notes.front() = std::make_shared<const model::Note> (std::move (moved));
    }

    struct Result
    {
        std::vector<float> L, R;
        engine::Stats stats;
        int playing = 0;
        double beat = 0;
    };
    auto run = [&] (bool song, bool hears) {
        auto e = std::make_unique<engine::Engine>();
        e->prepare (kSr);
        e->setRampMs (0);
        e->setInst (inst);
        const auto sample = toneSample();
        e->setSample (sample.get(), 1);
        const auto a = render::compile (*demo), b = render::compile (edited), other = render::compile (longClip());
        e->setPattern (0, a.get(), 1);
        e->setPattern (1, other.get(), 1);
        e->setBankPlay (false, 0);
        Result out;
        const std::int64_t n = static_cast<std::int64_t> (4 * kSr);
        out.L.assign (static_cast<std::size_t> (n), 0.0f);
        out.R.assign (static_cast<std::size_t> (n), 0.0f);
        auto transport = [&] (bool playing, double beat) {
            engine::Transport t;
            t.playing = playing;
            t.beat = beat;
            t.bpm = 120;
            e->setTransport (t);
        };
        constexpr int block = 256;
        int blockNow = 0;
        for (std::int64_t k = 0; k < n; k += block, ++blockNow)
        {
            if (song && blockNow == 0)
                transport (true, 0);
            if (blockNow == 200)
            {
                e->setPattern (0, b.get(), 2);   // an edit
                e->setBankPlay (false, 0);
            }
            if (song && blockNow == 300)
                transport (true, 9.3);   // a jump
            if (song && blockNow == 500)
                transport (false, 1);
            if (song && blockNow == 560)
                transport (true, 2.5);
            if (hears && blockNow == 100)
                e->hearNote (1, hashOf ("long"), 120, false);
            if (hears && blockNow == 450)
                e->hearNote (1, hashOf ("other"), 120, true);
            if (hears && blockNow == 650)
                e->hearStop();
            e->process (out.L.data() + k, out.R.data() + k, static_cast<int> (std::min<std::int64_t> (block, n - k)));
        }
        out.stats = e->stats();
        out.playing = e->playingPattern();
        out.beat = e->clipBeat();
        return out;
    };
    const Result alone = run (true, false), both = run (true, true), only = run (false, true);
    double worst = 0;
    for (std::size_t i = 0; i < both.L.size(); ++i)
        worst = std::max ({ worst, std::abs (static_cast<double> (both.L[i]) - static_cast<double> (alone.L[i]) - static_cast<double> (only.L[i])),
                            std::abs (static_cast<double> (both.R[i]) - static_cast<double> (alone.R[i]) - static_cast<double> (only.R[i])) });
    check (worst < 2e-6, fmt ("the furthest sample is %.2e off", worst));
    check (rmsOf (alone.L, 0, alone.L.size()) > 0.005 && rmsOf (only.L, 100 * 256, 650 * 256) > 0.005, "both sound");
    check (both.stats.preLimiterPeak < 0.9 && both.stats.steals == 0 && both.stats.thinnedHeads == 0, "nothing met the limiter, the polyphony or the head budget");
    check (peakOf (only.L, 660 * 256, only.L.size()) <= 0 && peakOf (only.L, 0, 100 * 256) <= 0, "the hearing alone sounds from its start to its stop");
    check (both.playing == 0 && alone.playing == 0 && only.playing == -1 && std::abs (both.beat - alone.beat) < 1e-12, "the song's pattern and beat know nothing of it");
}

SL_TEST ("engine", hearingLasts)
{
    section ("How long a note is heard: 4 s after its start once let go, to its end while held, 20 ms once replaced or stopped");

    const auto at = [] (double secs) { return static_cast<std::size_t> (secs * kSr); };
    core::Inst inst = grains::instWith (core::Engine::tape);
    {
        grains::Play p (kSr, inst, toneSample());
        p.snapshot (render::compile (longClip()));
        check (p.e->hearNote (0, hashOf ("long"), 60, false), "the note is there");
        p.render (4800);
        p.e->hearLetGo();
        p.render (static_cast<std::int64_t> (4.4 * kSr) - 4800);
        check (rmsOf (p.L, at (3.8), at (3.98)) > 0.01 && peakOf (p.L, at (4.07), at (4.4)) <= 0 && ! p.e->isHearing(), "let go: it sounds up to 4 s and is silent after its Release of 60 ms");
    }
    {
        grains::Play p (kSr, inst, toneSample());
        p.snapshot (render::compile (longClip()));
        p.e->hearNote (0, hashOf ("long"), 60, false);
        p.render (static_cast<std::int64_t> (6 * kSr));
        const bool held = rmsOf (p.L, at (5.8), at (6)) > 0.01;
        p.e->hearLetGo();
        p.render (static_cast<std::int64_t> (0.2 * kSr));
        check (held && peakOf (p.L, at (6.07), at (6.2)) <= 0, "held: it sounds at 6 s, and ends when it is let go then");
    }
    inst.shape.ampRelease = 20000;
    {
        grains::Play p (kSr, inst, toneSample());
        p.snapshot (render::compile (longClip()));
        p.e->hearNote (0, hashOf ("short"), 60, false);
        p.render (static_cast<std::int64_t> (kSr));
        const bool rings = p.e->stats().voices == 1 && rmsOf (p.L, at (0.8), at (1)) > 0.001;
        p.e->hearNote (0, hashOf ("long"), 60, false);
        p.render (static_cast<std::int64_t> (0.03 * kSr));
        const auto& shown = p.display();
        check (rings && shown.numVoices == 1 && shown.voices[0].noteIdHash == hashOf ("long"), "with a Release of 20 s a note rings on after its end; 30 ms after the next one it is gone");
        p.e->hearStop();
        p.render (static_cast<std::int64_t> (0.03 * kSr));
        const std::size_t quiet = p.L.size();
        p.render (4800);
        check (p.e->stats().voices == 0 && peakOf (p.L, quiet, p.L.size()) <= 0, "stopped: silent within 30 ms");
        int most = 0;
        for (int i = 0; i < 50; ++i)
        {
            p.e->hearNote (0, hashOf (i % 2 == 0 ? "long" : "other"), 60, false);
            p.render (960);
            most = std::max (most, p.e->stats().voices);
        }
        p.render (static_cast<std::int64_t> (0.03 * kSr));
        check (most <= 2 && p.e->stats().voices == 1 && p.display().voices[0].noteIdHash == hashOf ("other"), fmt ("50 hearings in a second leave the last (at most %d voices at once)", most));
        p.e->allNotesOff();
        p.render (960);
        check (p.e->stats().voices == 0 && ! p.e->isHearing(), "all notes off ends it");
    }
    {
        grains::Play p (kSr, inst, toneSample());
        p.snapshot (render::compile (longClip()));
        check (! p.e->hearNote (0, hashOf ("nobody"), 60, false) && ! p.e->hearNote (3, hashOf ("long"), 60, false), "no such note, no such pattern: nothing");
        p.e->hearNote (0, hashOf ("long"), 60, false);
        p.render (4800);
        p.e->hearOnly (0);
        p.render (4800);
        const bool stays = p.e->isHearing();
        p.e->hearOnly (2);
        p.render (4800);
        check (stays && p.e->stats().voices == 0, "another pattern ends it, its own does not");
    }
}

SL_TEST ("engine", hearingTheChord)
{
    section ("The chord at 30 places in random clips with slides, with and without the tie over the loop end: what the song plays that starts there");

    std::mt19937 r (30);
    const double bpm = 120, db = bpm / 60 / kSr, lb = 8;
    int places = 0, same = 0, several = 0, tied = 0, tries = 0, part = 0;
    double worst = 0;
    while (places < 30 && tries++ < 400)
    {
        const bool tie = tries % 2 == 0;
        model::Clip clip = model::newClip (2);
        for (int i = 0; i < 14; ++i)
        {
            const double s = static_cast<double> (r() % 32) * 0.25, l = static_cast<double> (1 + r() % 12) * 0.25;
            model::Note n = fullNote (r, 48 + static_cast<double> (r() % 24), s, l, "c" + std::to_string (i));
            n.sample.engine = i % 2 == 0 ? core::Engine::tape : core::Engine::voice;
            n.lane (core::LaneId::heads) = { model::mkNode (0, 0.5), model::mkNode (1, 0.5) };   // room in the head budget for them all
            addNote (clip, std::move (n));
        }
        const auto& X = *clip.notes[r() % 14];
        // up to the next start or end of any note, in this pass or the next, nothing changes
        double next = X.s + 0.25;
        for (const auto& n : clip.notes)
            for (int pass = -1; pass <= 1; ++pass)
                for (const double edge : { n->s + pass * lb, n->s + std::min (n->l, tie ? lb : lb - n->s) + pass * lb })
                    if (edge > X.s + 1e-9)
                        next = std::min (next, edge);
        const auto len = static_cast<std::int64_t> ((next - X.s) / db) - 2;

        core::Inst inst = shapedInst (60);
        inst.outGain = -14;
        inst.polyphony = 32;
        grains::Play song (kSr, inst, toneSample());
        song.snapshot (render::compileTied (clip, tie));
        song.play (bpm, X.s + (tie ? lb : 0), true);
        song.render (len);
        grains::Play heard (kSr, inst, toneSample());
        heard.snapshot (render::compileTied (clip, tie));
        heard.render (960);
        const bool found = heard.e->hearNote (0, hashOf (X.id), bpm, true);
        heard.render (len);

        ++places;
        const int voices = song.e->stats().voices;
        double off = 0;
        for (std::size_t k = 0; k < static_cast<std::size_t> (len); ++k)
            off = std::max ({ off, std::abs (static_cast<double> (song.L[k]) - static_cast<double> (heard.L[k + 960])),
                              std::abs (static_cast<double> (song.R[k]) - static_cast<double> (heard.R[k + 960])) });
        const bool ok = found && voices == heard.e->stats().voices && off < 2e-6 && rmsOf (heard.L, 960, heard.L.size()) > 1e-4;
        if (! ok)
            note (fmt ("place %d (tie %d): %d voices in the song, %d heard, %.2e off", places, tie ? 1 : 0, voices, heard.e->stats().voices, off));
        same += ok ? 1 : 0;
        worst = std::max (worst, off);
        several += voices >= 2 ? 1 : 0;
        tied += tie ? 1 : 0;
        // with the grabbed note alone it is another sound
        grains::Play one (kSr, inst, toneSample());
        one.snapshot (render::compileTied (clip, tie));
        one.e->hearNote (0, hashOf (X.id), bpm, false);
        one.render (960);
        part += voices < 2 || one.e->stats().voices == 1 ? 1 : 0;
    }
    check (places == 30 && same == 30, fmt ("%d of %d places are the song's (the furthest sample %.2e off)", same, places, worst));
    check (several >= 8 && tied == 15 && part == 30, fmt ("%d places have two notes or more, %d are in a tied loop; without the chord one note sounds", several, tied));
}

SL_TEST ("engine", hearingATone)
{
    section ("The plain tone: parts of a semitone within 3 cents (Tape, Voice, Lock); it follows without a new attack; no lane and no wheel");

    struct Kind
    {
        const char* name;
        core::Engine engine;
        bool lock;
    };
    const Kind kinds[] = { { "Tape", core::Engine::tape, false }, { "Voice", core::Engine::voice, false }, { "Lock", core::Engine::cloud, true } };
    const auto centsOff = [] (const std::vector<float>& x, bool lock, double pitch) {
        const double f = signals::midiHz (pitch);
        return grains::cents (lock ? grains::periodF0 (x, kSr, f) : grains::harmonicF0 (x, kSr, f).f0, f);
    };
    int ok = 0, total = 0;
    double worst = 0;
    for (const Kind& kind : kinds)
        for (const double pitch : { 57.4, 60.37, 66.81 })
        {
            core::Inst inst = grains::instWith (kind.engine);
            inst.lock = kind.lock;
            // Lock from noise, as its own tuning rows measure it: from a tone of another pitch each new capture has another phase, and the
            // period measured is off by 10 cents and more for the song's notes too
            grains::Play p (kSr, inst, kind.lock ? grains::mono (signals::noise (6, kSr, 5), kSr) : toneSample());
            p.e->hearTone (pitch, 0.8, true);
            p.render (static_cast<std::int64_t> (2.2 * kSr));
            const double c = centsOff (p.L, kind.lock, pitch);
            note (fmt ("%s at %.2f: %+.3f cents", kind.name, pitch, c));
            ++total;
            ok += std::abs (c) <= 3 && rmsOf (p.L, p.L.size() - 4800, p.L.size()) > 0.01 ? 1 : 0;
            worst = std::max (worst, std::abs (c));
        }
    check (ok == 9 && total == 9, fmt ("%d of %d within 3 cents (the worst %.3f)", ok, total, worst));
    {
        // what that comment says: on the tone source a heard tone in Lock is where the song's own note at that pitch is
        double furthest = 0;
        for (const double pitch : { 57.4, 60.37, 66.81 })
        {
            core::Inst inst = grains::instWith (core::Engine::cloud);
            inst.lock = true;
            model::Clip clip = model::newClip (4);
            model::Note n = model::mkNote (pitch, 0, 16, "n");
            n.sample.engine = core::Engine::cloud;
            n.sample.lock = true;
            addNote (clip, std::move (n));
            grains::Play song (kSr, inst, toneSample()), tone (kSr, inst, toneSample());
            song.snapshot (render::compile (clip));
            song.play (120, 0, true);
            song.render (static_cast<std::int64_t> (2.2 * kSr));
            tone.e->hearTone (pitch, 0.8, true);
            tone.render (static_cast<std::int64_t> (2.2 * kSr));
            const double a = centsOff (song.L, true, pitch), b = centsOff (tone.L, true, pitch);
            note (fmt ("Lock from a tone at %.2f: the song's note %+.3f cents, the heard tone %+.3f", pitch, a, b));
            furthest = std::max (furthest, std::abs (a - b));
        }
        check (furthest < 1, fmt ("Lock from a tone: the heard tone is within %.3f cents of the song's note at the same pitch", furthest));
    }

    {
        core::Inst inst = grains::instWith (core::Engine::tape);
        inst.shape.ampAttack = 3000;   // a slow sound: the pitch is heard at once all the same
        inst.shape.ampRelease = 20000;
        inst.mod1.target = static_cast<std::int8_t> (core::LaneId::amp);
        grains::Play p (kSr, inst, toneSample());
        p.e->setController (engine::Ctrl::mod1, 0);   // a wheel that holds the Volume line of the live keys at 0
        p.e->setController (engine::Ctrl::bend, 1);
        p.e->hearTone (60, 0.8, true);
        p.render (4800);
        const double before = rmsOf (p.L, 2400, 4800);
        p.e->hearTone (60.6, 0.8, false);
        p.render (4800);
        const bool one = p.e->stats().voices == 1;
        double least = 1;
        for (std::size_t w = 4800; w + 480 <= 9600; w += 480)
            least = std::min (least, rmsOf (p.L, w, w + 480));
        p.render (static_cast<std::int64_t> (2 * kSr));
        const double c = centsOff (p.L, false, 60.6);
        check (before > 0.01 && one && least > 0.6 * before && std::abs (c) <= 3, fmt ("it follows on the same voice with no dip (%.0f %% of its level at least), %+.3f cents, and knows no wheel", 100 * least / before, c));
        p.e->hearTone (62, 0.8, true);
        const int two = p.e->stats().voices;
        p.render (static_cast<std::int64_t> (0.03 * kSr));
        check (two == 2 && p.e->stats().voices == 1, "again: a new start, and the one before fades out");
        p.e->noteOn (72, 0.8);
        p.render (960);
        p.e->noteOff (72);
        p.e->hearLetGo();
        p.render (static_cast<std::int64_t> (0.03 * kSr));
        const auto& shown = p.display();
        check (shown.numVoices == 1 && shown.voices[0].p == 72, "let go it ends in 20 ms whatever the Release says, and a key played beside it is untouched");
    }
    {
        core::Inst inst = grains::instWith (core::Engine::tape);
        inst.region.atEnd = core::AtEnd::stop;
        std::vector<float> shortSound (toneSource().begin(), toneSource().begin() + 9600);
        grains::Play p (kSr, inst, grains::mono (std::move (shortSound), kSr));
        p.e->hearTone (60, 0.8, true);
        p.render (24000);
        const bool ended = peakOf (p.L, 14400, 24000) < 1e-6 && rmsOf (p.L, 1000, 8000) > 0.01;
        p.e->hearTone (60.4, 0.8, false);
        p.render (4800);
        const bool still = peakOf (p.L, 24000, 28800) < 1e-6;
        p.e->hearTone (61.2, 0.8, false);
        p.render (4800);
        check (ended && still && rmsOf (p.L, 28800, 33600) > 0.01, "a short sound that has ended starts again at the next semitone, not before");
    }
}
