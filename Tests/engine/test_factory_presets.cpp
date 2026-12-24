// The factory presets (PLUGIN-PLAN 7.13 decision 7): the 20 built-in sound presets and the 18 clip presets, by every number the
// decision names. The first 8 and 12 are the prototype's; model/test_presets.cpp holds them to the prototype's bytes.
//
// A sound preset is played as a held key at C1, C3 and C5 (velocity 0.8, 48 kHz, blocks of 256, the octave levels built as in the
// plugin): 6 s held, the whole length of the longest starter, then let go until its Release is over. Measured:
//
// - the peak before the limiter;
// - loudness: the loudest tenth of a second, K-weighted (ITU-R BS.1770's two filters). A tenth, because plucks and drum hits are
//   loud for no longer; a pad's tenth and its whole are nearly the same;
// - clicks: the largest sample step of each millisecond against the largest within 40 ms on both sides (one turn of a C1 is 31 ms).
//   A step that stands alone at more than 2.5 times all of its neighbours is a click. A preset's own edges and hits come in
//   company: the prototype's eight reach 2.0. A waveform turned over in one sample (a loop point with no crossfade) is the control;
// - the third-octave spectrum of the held part, each band against the whole, so a louder copy is not another sound;
// - the pitch of the 12 new ones, from that spectrum: the band of the played note is within 12 dB of the strongest, and nothing within
//   12 dB of the strongest stands more than an octave under it (decision 12 (a): an organ that played two octaves too low got past every
//   other check, and past the first half of this one, because the overtones of its low heads fell on the played note).

#include "engine/EngineRender.h"
#include "engine/VoiceRig.h"
#include "support/Check.h"
#include "support/Measure.h"
#include "support/TestRegistry.h"

#include "core/Inst.h"
#include "core/Lanes.h"
#include "engine/Engine.h"
#include "engine/OctaveLevels.h"
#include "engine/SampleData.h"
#include "model/Clip.h"
#include "model/ClipCodec.h"
#include "model/Generators.h"
#include "model/Node.h"
#include "model/Presets.h"
#include "model/SnapshotCompiler.h"
#include "sounds/StarterSounds.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using core::DriveCharacter;
    using core::Engine;
    using core::LaneId;
    using core::Motion;
    using core::ToneType;

    constexpr double kSr = 48000.0;
    constexpr std::size_t kOld = 8, kOldClips = 12;   // the prototype's
    constexpr int kNotes[3] = { 36, 60, 84 };
    constexpr const char* kNoteNames[3] = { "C1", "C3", "C5" };
    constexpr std::int64_t kHeld = 6 * 48000;

    std::size_t at (std::int64_t i) { return static_cast<std::size_t> (i); }

    double toDb (double x) { return 20 * std::log10 (std::max (x, 1e-9)); }

    const engine::SampleData& soundOf (const std::string& code)
    {
        static std::map<std::string, std::unique_ptr<engine::SampleData>> made;
        auto& slot = made[code];
        if (slot == nullptr)
        {
            const auto s = sounds::makeStarterSound (sounds::parseStarter (code).value_or (sounds::kDefaultStarter), 1);
            slot = engine::makeSampleData (s.left, s.right, s.sampleRate, code);
            engine::addOctaveLevels (*slot);
        }
        return *slot;
    }

    core::Inst instOf (const model::SoundPreset& p) { return model::applySoundPreset (core::defaultInst(), p.id)->inst; }

    struct Take
    {
        std::vector<float> L, R;
        std::int64_t released = 0;   // the sample of the note-off
        double peak = 0;             // before the limiter
        std::int64_t broken = 0;     // samples the guard replaced, filters and stages started again
        int voicesLeft = 0;
    };

    /** A held key, let go after `held` samples, then the Release and 100 ms more. */
    Take playKey (const core::Inst& inst, const std::string& sound, int note, std::int64_t held)
    {
        auto e = std::make_unique<engine::Engine>();
        e->prepare (kSr);
        e->setInst (inst);
        e->snapRamps();
        e->setSample (&soundOf (sound), 1);
        render::Script script;
        script.at (0, [note] (engine::Engine& x) { x.noteOn (note, 0.8); });
        script.at (held, [note] (engine::Engine& x) { x.noteOff (note); });
        Take t;
        t.released = held;
        const auto n = held + static_cast<std::int64_t> (inst.shape.ampRelease * kSr / 1000) + 4800;
        script.run (*e, n, render::fixedBlocks (256), t.L, t.R);
        const auto st = e->stats();
        t.peak = st.preLimiterPeak;
        t.broken = st.nonFinite + st.filterResets;
        t.voicesLeft = st.voices;
        return t;
    }

    //==============================================================================================
    /** ITU-R BS.1770's two filters at 48 kHz: the shelf of the head, then the high-pass. */
    std::vector<double> weighted (const std::vector<float>& x, std::int64_t n)
    {
        constexpr double shelf[5] = { 1.53512485958697, -2.69169618940638, 1.19839281085285, -1.69065929318241, 0.73248077421585 };
        constexpr double high[5] = { 1.0, -2.0, 1.0, -1.99004745483398, 0.99007225036621 };
        std::vector<double> y (x.begin(), x.begin() + static_cast<std::ptrdiff_t> (n));
        for (const double* c : { shelf, high })
        {
            double s1 = 0, s2 = 0;
            for (double& v : y)
            {
                const double in = v, out = c[0] * in + s1;
                s1 = c[1] * in - c[3] * out + s2;
                s2 = c[2] * in - c[4] * out;
                v = out;
            }
        }
        return y;
    }

    /** The loudest tenth of a second of the first n samples, in dB (both channels). */
    double loudness (const Take& t, std::int64_t n)
    {
        const auto l = weighted (t.L, n), r = weighted (t.R, n);
        const std::int64_t w = 4800;
        double sum = 0, best = 0;
        for (std::int64_t i = 0; i < n; ++i)
        {
            sum += l[at (i)] * l[at (i)] + r[at (i)] * r[at (i)];
            if (i >= w)
                sum -= l[at (i - w)] * l[at (i - w)] + r[at (i - w)] * r[at (i - w)];
            if (i >= w - 1)
                best = std::max (best, sum);
        }
        return toDb (std::sqrt (best / (2.0 * static_cast<double> (w))));
    }

    struct Lone
    {
        double ratio = 0, seconds = 0;
    };

    /** The step that stands out most from the steps around it. Steps under 2 % of the take's largest are not looked at. */
    Lone loneStep (const Take& t)
    {
        constexpr std::int64_t kBlock = 48, kAround = 40;
        Lone out;
        for (const auto* x : { &t.L, &t.R })
        {
            const auto blocks = static_cast<std::int64_t> (x->size()) / kBlock;
            std::vector<double> step (at (blocks), 0.0);
            double top = 0;
            for (std::int64_t k = 0; k < blocks; ++k)
            {
                for (std::int64_t i = std::max<std::int64_t> (1, k * kBlock); i < (k + 1) * kBlock; ++i)
                    step[at (k)] = std::max (step[at (k)], std::abs (static_cast<double> ((*x)[at (i)]) - static_cast<double> ((*x)[at (i - 1)])));
                top = std::max (top, step[at (k)]);
            }
            for (std::int64_t k = 0; k < blocks; ++k)
            {
                if (step[at (k)] < 0.02 * top || step[at (k)] < 1e-7)
                    continue;
                double around = 1e-9;
                for (std::int64_t q = std::max<std::int64_t> (0, k - kAround); q <= std::min (blocks - 1, k + kAround); ++q)
                    if (std::abs (q - k) > 1)
                        around = std::max (around, step[at (q)]);
                const double ratio = step[at (k)] / around;
                if (ratio > out.ratio)
                    out = { ratio, static_cast<double> (k * kBlock) / kSr };
            }
        }
        return out;
    }

    /** The take with its waveform turned over at the loudest sample of the middle second: the click a bad loop point makes. */
    Take withClick (Take t)
    {
        std::int64_t where = kHeld / 2;
        for (std::int64_t i = kHeld / 2; i < kHeld / 2 + 48000; ++i)
            if (std::abs (t.L[at (i)]) > std::abs (t.L[at (where)]))
                where = i;
        for (std::size_t i = at (where); i < t.L.size(); ++i)
        {
            t.L[i] = -t.L[i];
            t.R[i] = -t.R[i];
        }
        return t;
    }

    //==============================================================================================
    constexpr int kBands = 30;   // 25 Hz to 20 kHz, a third of an octave each

    double bandHz (int b) { return 1000 * std::pow (2.0, (b - 16) / 3.0); }

    using Spectrum = std::array<double, kBands>;

    /** Each band's share of the power of the first n samples, in dB. */
    Spectrum thirds (const Take& t, std::int64_t n)
    {
        constexpr std::int64_t kSize = 16384;
        Spectrum power {};
        std::vector<std::complex<double>> a (at (kSize));
        for (const auto* x : { &t.L, &t.R })
            for (std::int64_t from = 0; from + kSize <= n; from += kSize / 2)
            {
                for (std::int64_t i = 0; i < kSize; ++i)
                    a[at (i)] = (*x)[at (from + i)] * (0.5 - 0.5 * std::cos (2 * 3.14159265358979323846 * static_cast<double> (i) / static_cast<double> (kSize)));
                measure::fft (a);
                for (std::int64_t i = 1; i < kSize / 2; ++i)
                {
                    const double hz = static_cast<double> (i) * kSr / static_cast<double> (kSize);
                    const int b = static_cast<int> (std::floor (3 * std::log2 (hz / 1000) + 0.5)) + 16;
                    if (b >= 0 && b < kBands)
                        power[static_cast<std::size_t> (b)] += std::norm (a[at (i)]);
                }
            }
        double sum = 1e-30;
        for (const double p : power)
            sum += p;
        for (double& p : power)
            p = 10 * std::log10 (p / sum + 1e-12);
        return power;
    }

    /** The band a note's own pitch is in. */
    std::size_t bandOf (int note)
    {
        const double hz = 440 * std::pow (2.0, (note - 69) / 12.0);
        return static_cast<std::size_t> (static_cast<int> (std::floor (3 * std::log2 (hz / 1000) + 0.5)) + 16);
    }

    struct Pitch
    {
        double own = 0;    // the played note's band against the strongest, in dB
        double deep = 0;   // the strongest band more than an octave under it, against the strongest
        bool ok() const { return own >= -12 && deep < -12; }
    };

    Pitch pitchOf (const Spectrum& s, int note)
    {
        const std::size_t k = bandOf (note);
        const double top = *std::max_element (s.begin(), s.end());
        Pitch p { s[k] - top, -120 };
        for (std::size_t b = 0; b + 4 < k; ++b)   // an octave is 3 bands, and one more for what spills over
            p.deep = std::max (p.deep, s[b] - top);
        return p;
    }

    /** Where a new preset may miss the pitch check, and why. Everywhere else it holds. */
    const char* whyNoPitch (const std::string& id, std::size_t n)
    {
        if (id == "loop-chop")
            return "drums have no pitch";
        if (n != 0)
            return nullptr;   // the others only at C1
        if (id == "glass-pluck")
            return "the High-pass thins the low keys";
        if (id == "small-radio")
            return "a small speaker has no bass";
        if (id == "reed-lead")
            return "Voice keeps the vowel's place, two octaves up";
        if (id == "metal-drone")
            return "Lock keeps the square's place: overtones of the note, without the note itself";
        return nullptr;
    }

    std::size_t presetAt (const std::string& id)
    {
        const auto& list = model::soundPresets();
        for (std::size_t i = 0; i < list.size(); ++i)
            if (id == list[i].id)
                return i;
        return 0;
    }

    /** The furthest two spectra are apart in a band that counts: one that holds a thousandth of the power of either. */
    double apart (const Spectrum& a, const Spectrum& b)
    {
        double most = 0;
        for (std::size_t k = 0; k < a.size(); ++k)
            if (std::max (a[k], b[k]) > -30)
                most = std::max (most, std::abs (a[k] - b[k]));
        return most;
    }

    std::string spectrumText (const Spectrum& s)
    {
        std::string out;
        for (int b = 1; b < kBands; b += 1)
            if (s[static_cast<std::size_t> (b)] > -30)
                out += fmt (" %.0f:%.0f", bandHz (b), s[static_cast<std::size_t> (b)]);
        return out;
    }

    /** Milliseconds until the level (in 10 ms steps) first reaches half of the held part's highest. */
    double riseMs (const Take& t)
    {
        std::vector<double> level;
        for (std::int64_t from = 0; from + 480 <= t.released; from += 480)
            level.push_back (std::max (rig::rms (t.L, from, from + 480), rig::rms (t.R, from, from + 480)));
        const double top = *std::max_element (level.begin(), level.end());
        for (std::size_t i = 0; i < level.size(); ++i)
            if (level[i] >= 0.5 * top)
                return 10.0 * static_cast<double> (i);
        return -1;
    }

    /** Milliseconds from the note-off to the last sample that is not 0. */
    double tailMs (const Take& t)
    {
        auto last = static_cast<std::int64_t> (t.L.size()) - 1;
        while (last > t.released && ! (std::abs (t.L[at (last)]) > 0.0f) && ! (std::abs (t.R[at (last)]) > 0.0f))
            --last;
        return static_cast<double> (last - t.released) * 1000 / kSr;
    }

    bool finite (const Take& t)
    {
        for (const auto* x : { &t.L, &t.R })
            for (const float v : *x)
                if (! std::isfinite (v))
                    return false;
        return true;
    }
}

SL_TEST ("engine", factorySoundPresetList)
{
    section ("The 20 built-in sound presets: the prototype's 8 first, then 12 that show what StrandLock can do");

    const auto& list = model::soundPresets();
    const char* const first[] = { "init", "saw-tape", "square-cloud", "pad-drift", "vowel-voice", "pluck-tape", "beat-scatter", "noise-lock" };
    bool same = list.size() == 20;
    for (std::size_t i = 0; same && i < kOld; ++i)
        same = std::string (first[i]) == list[i].id;
    check (same, fmt ("%d sound presets, the first 8 the prototype's in its order", static_cast<int> (list.size())));
    if (list.size() <= kOld)
        return;

    std::set<std::string> ids, names;
    int plain = 0, calm = 0;
    std::set<Engine> engines;
    std::set<DriveCharacter> characters;
    std::set<ToneType> types;
    bool locked = false, longRelease = false, slowAttack = false, plucked = false, turned = false, beat = false;
    std::string four;
    int onTape = 0, inTune = 0;
    for (std::size_t i = 0; i < list.size(); ++i)
    {
        const auto& p = list[i];
        ids.insert (p.id);
        names.insert (p.name);
        const std::string name = p.name;
        bool letters = ! name.empty() && name.size() <= 24 && sounds::parseStarter (p.sound).has_value();
        for (const char c : name)
            letters = letters && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == ' ' || c == ',');
        plain += letters ? 1 : 0;
        if (i < kOld)
            continue;
        const core::Inst I = instOf (p);
        engines.insert (I.engine);
        if (I.engine == Engine::tape)
        {
            ++onTape;
            inTune += std::abs (I.speed - 1) < 1e-9 && I.drift <= 0.08 ? 1 : 0;
        }
        locked = locked || (I.engine == Engine::cloud && I.lock);
        if (I.shape.driveAmount > 0)
            characters.insert (I.shape.driveChar);
        types.insert (I.shape.toneType);
        longRelease = longRelease || I.shape.ampRelease >= 5000;
        slowAttack = slowAttack || I.shape.ampAttack >= 500;
        plucked = plucked || (I.shape.ampSustain <= 0 && I.shape.ampAttack <= 5);
        turned = turned || I.motion == Motion::freeze || I.motion == Motion::backward;
        beat = beat || (std::string (p.sound) == "beat" && I.motion == Motion::forward && I.engine == Engine::tape && I.region.end - I.region.start >= 1);
        bool middle = true;
        for (std::size_t m = 0; m < I.macros.size(); ++m)
            middle = middle && (m == 6 || std::abs (I.macros[m] - 0.5) < 1e-12);
        const bool x4 = I.shape.driveQuality == core::DriveQuality::x4;
        if (x4)
            four += std::string (four.empty() ? "" : ", ") + p.name;
        // Auto Gain on, 2x (4x for Fold alone), a Resonance only where the Tone macro holds the filter in reach
        calm += middle && I.shape.driveAutoGain && (I.shape.driveQuality == core::DriveQuality::x2 || (x4 && I.shape.driveChar == DriveCharacter::fold))
                     && (I.shape.toneRes <= 0 || I.macros[6] < 0.4) && I.shape.toneRes <= 0.5
                 ? 1 : 0;
    }
    check (ids.size() == list.size() && names.size() == list.size() && plain == 20, fmt ("%d have a plain name of at most 24 letters, no two alike", plain));
    check (calm == 12, fmt ("%d of the 12 new ones keep the macros in the middle (but Tone), Auto Gain on, Resonance within reach, and 2x (4x: %s)", calm, four.c_str()));
    check (engines.size() == 3 && locked, "the new ones use Tape, Voice, Cloud and Lock");
    check (onTape >= 5 && inTune == onTape, fmt ("%d of the %d on Tape keep Speed 1 and a Drift of at most 0.08: there both are pitch", inTune, onTape));
    check (characters.size() == 5, fmt ("%d Drive Characters of 5", static_cast<int> (characters.size())));
    check (types.size() == 3, fmt ("%d filter types of 3", static_cast<int> (types.size())));
    check (longRelease && slowAttack && plucked, "a Release of 5 s or more, an Attack of half a second or more, a plucked envelope");
    check (turned && beat, "Freeze or Backward, and the drum loop straight and whole, for Chop");
}

SL_TEST ("engine", factorySoundPresetsPlay)
{
    section ("Every sound preset at C1, C3 and C5: finite, no click, peak, loudness, silence after the Release, and a sound of its own (7.13 decision 7)");

    const auto& list = model::soundPresets();
    const auto startOf = instOf (list.front());
    const double reference = loudness (playKey (startOf, list.front().sound, 60, kHeld), kHeld);
    note (fmt ("reference: \"%s\" at C3, loudest tenth of a second %.1f dB", list.front().name, reference));

    std::array<std::vector<Spectrum>, 3> spectra;
    int cases = 0, clean = 0, quiet = 0, heard = 0, alikeLoud = 0, clicksFound = 0, early = 0, whole = 0, over = 0;
    double worstPeak = 0, worstLone = 0, worstTail = 0, worstEarly = 0, furthest = 0;
    std::string missed;
    for (const auto& p : list)
    {
        const core::Inst inst = instOf (p);
        for (std::size_t n = 0; n < 3; ++n)
        {
            const Take t = playKey (inst, p.sound, kNotes[n], kHeld);
            ++cases;
            clean += finite (t) && t.broken == 0 ? 1 : 0;
            const Lone lone = loneStep (t);
            const double loud = loudness (t, kHeld) - reference, tail = tailMs (t);
            worstPeak = std::max (worstPeak, t.peak);
            worstLone = std::max (worstLone, lone.ratio);
            // a preset with no Sustain is over before the key is up: it has its tail when it is let go early, below
            const double off = tail - (inst.shape.ampSustain > 0 ? static_cast<double> (inst.shape.ampRelease) : 0.0);
            over += inst.shape.ampSustain > 0 ? 0 : 1;
            worstTail = std::max (worstTail, std::abs (off));
            quiet += std::abs (off) <= 2 && t.voicesLeft == 0 ? 1 : 0;
            heard += loud > -20 && loud < 6 ? 1 : 0;
            spectra[n].push_back (thirds (t, kHeld));
            if (n == 1)
            {
                alikeLoud += std::abs (loud) <= 6 ? 1 : 0;
                furthest = std::max (furthest, std::abs (loud));
                const double found = loneStep (withClick (t)).ratio;
                if (found > 2.5)
                    ++clicksFound;
                else
                    missed += std::string (missed.empty() ? "" : ", ") + p.name + fmt (" (%.2f)", found);

                const Take shortOne = playKey (inst, p.sound, kNotes[n], 9600);   // 200 ms: a key that is only struck
                const double tailEarly = tailMs (shortOne), offEarly = tailEarly - inst.shape.ampRelease;
                // Out of an unfinished attack the fall starts lower down on its curve, so it is over sooner: never sooner than the level's share.
                const double level = std::min (1.0, 200.0 / inst.shape.ampAttack);
                const bool rings = level < 1 ? offEarly <= 2 && tailEarly >= level * inst.shape.ampRelease : std::abs (offEarly) <= 2;
                whole += level < 1 ? 0 : 1;
                worstEarly = level < 1 ? worstEarly : std::max (worstEarly, std::abs (offEarly));
                early += rings && shortOne.voicesLeft == 0 && finite (shortOne) && shortOne.broken == 0 && loneStep (shortOne).ratio <= 2.5 ? 1 : 0;
                note (fmt ("%-24s %s let go after 200 ms: tail %.0f ms", p.name, kNoteNames[n], tailEarly));
            }
            note (fmt ("%-24s %s peak %.2f, loudness %+.1f dB, half level after %.0f ms, tail %.0f ms, lone step %.2f at %.2f s", p.name, kNoteNames[n],
                       t.peak, loud, riseMs (t), tail, lone.ratio, lone.seconds));
        }
        note (fmt ("    C3 third octaves (Hz:dB)%s", spectrumText (spectra[1].back()).c_str()));
    }
    check (cases == 60 && clean == 60, fmt ("%d of %d takes are finite, with no filter or stage started again", clean, cases));
    check (worstLone <= 2.5, fmt ("no click: the step that stands out most is %.2f times its neighbours (at most 2.5)", worstLone));
    check (clicksFound >= 16, fmt ("control: a waveform turned over in one sample is found in %d of 20 presets (at least 16); not in: %s", clicksFound,
                                    missed.empty() ? "none" : missed.c_str()));
    check (worstPeak <= 1.5, fmt ("the highest peak before the limiter is %.2f (at most 1.5)", worstPeak));
    check (alikeLoud == 20, fmt ("%d of 20 are within 6 dB of the first preset's loudness at C3 (the furthest %.1f dB)", alikeLoud, furthest));
    check (heard == 60, fmt ("%d of 60 are heard at every note: no more than 20 dB under it, nor 6 dB over", heard));
    check (quiet == 60, fmt ("%d of 60 are silent, with no voice left, when the Release is over and not before (at most %.2f ms off; %d are over before the key is up: no Sustain)", quiet, worstTail, over));
    check (early == 20 && whole == 16 && over == 3,
           fmt ("%d of 20 let go after 200 ms ring on, with no click: the %d whose attack is over for their whole Release (at most %.2f ms off), the slow ones for at least their level's share of it",
                early, whole, worstEarly));

    // the pitch of the new ones, and an organ at Speed 0.25 on Tape, which is two octaves too low, as the control
    int pitched = 0, exceptions = 0, needed = 0;
    for (std::size_t i = kOld; i < list.size(); ++i)
        for (std::size_t n = 0; n < 3; ++n)
        {
            const Pitch p = pitchOf (spectra[n][i], kNotes[n]);
            const char* why = whyNoPitch (list[i].id, n);
            pitched += why == nullptr && p.ok() ? 1 : 0;
            exceptions += why != nullptr ? 1 : 0;
            needed += why != nullptr && ! p.ok() ? 1 : 0;
            note (fmt ("%-24s %s the played note's band is %.1f dB from the strongest, the deepest one %.1f%s%s", list[i].name, kNoteNames[n], p.own, p.deep,
                       why != nullptr ? ", not asked: " : "", why != nullptr ? why : ""));
        }
    check (exceptions == 7 && pitched == 36 - exceptions,
           fmt ("%d of %d takes of the new ones sound at the key that is played: its band is within 12 dB of the strongest, and none that strong is more than an octave under it",
                pitched, 36 - exceptions));
    check (needed == exceptions, fmt ("the %d exceptions are all needed (%d)", exceptions, needed));
    const std::size_t organ = presetAt ("old-organ");
    core::Inst low = instOf (list[organ]);
    low.speed = 0.25;
    const Pitch lowC3 = pitchOf (thirds (playKey (low, list[organ].sound, 60, kHeld), kHeld), 60), lowC5 = pitchOf (thirds (playKey (low, list[organ].sound, 84, kHeld), kHeld), 84);
    check (organ >= kOld && ! lowC3.ok() && ! lowC5.ok(),
           fmt ("control: %s at Speed 0.25, two octaves too low, is found at C3 (%.1f dB) and C5 (%.1f dB)", list[organ].name, lowC3.deep, lowC5.deep));

    for (std::size_t n = 0; n < 3; ++n)
    {
        double least = 1e9, leastNew = 1e9;
        std::string who, whoNew;
        int pairs = 0, withNew = 0, alike = 0;
        for (std::size_t i = 0; i < list.size(); ++i)
            for (std::size_t j = i + 1; j < list.size(); ++j)
            {
                const double d = apart (spectra[n][i], spectra[n][j]);
                ++pairs;
                if (d < least)
                {
                    least = d;
                    who = std::string (list[i].name) + " and " + list[j].name;
                }
                if (j < kOld)
                    continue;   // two of the prototype's: they are fixed
                ++withNew;
                alike += d < 3 ? 1 : 0;
                if (d < leastNew)
                {
                    leastNew = d;
                    whoNew = std::string (list[i].name) + " and " + list[j].name;
                }
            }
        note (fmt ("%s: the two closest of all %d pairs are %.1f dB apart in a third octave (%s)", kNoteNames[n], pairs, least, who.c_str()));
        check (pairs == 190 && withNew == 162 && alike == 0,
               fmt ("%s: of the %d pairs with a new preset the two closest are %.1f dB apart in a third octave, at least 3 (%s)", kNoteNames[n], withNew, leastNew, whoNew.c_str()));
    }
}

SL_TEST ("engine", factorySoundPresetsUseTheirSettings)
{
    section ("The new sound presets' Drive and filter are heard: without them the spectrum moves");

    const auto& list = model::soundPresets();
    int drives = 0, driven = 0, filters = 0, filtered = 0;
    double body = 0;   // what Glass pluck's High-pass does to C3's own pitch
    for (std::size_t i = kOld; i < list.size(); ++i)
    {
        const core::Inst inst = instOf (list[i]);
        const std::int64_t held = 3 * 48000;
        const Spectrum whole = thirds (playKey (inst, list[i].sound, 60, held), held);
        std::string line = fmt ("%-24s", list[i].name);
        if (inst.shape.driveAmount > 0)
        {
            core::Inst without = inst;
            without.shape.driveAmount = 0;
            const double d = apart (whole, thirds (playKey (without, list[i].sound, 60, held), held));
            ++drives;
            driven += d >= 1 ? 1 : 0;
            line += fmt (" Drive %.1f dB", d);
        }
        if (inst.shape.toneRes > 0 || inst.shape.toneType != ToneType::low)
        {
            core::Inst without = inst;
            without.shape.toneRes = 0;
            without.shape.toneType = ToneType::low;
            without.macros[6] = 0.5;
            const Spectrum open = thirds (playKey (without, list[i].sound, 60, held), held);
            const double d = apart (whole, open);
            if (std::string (list[i].id) == "glass-pluck")
                body = whole[bandOf (60)] - open[bandOf (60)];
            ++filters;
            filtered += d >= 1 ? 1 : 0;
            line += fmt (" filter %.1f dB", d);
        }
        note (line);
    }
    check (drives == 11 && driven == drives, fmt ("Drive moves a third octave by 1 dB or more in %d of the %d that have it", driven, drives));
    check (filters >= 5 && filtered == filters, fmt ("the filter does in %d of %d", filtered, filters));
    check (body <= -3, fmt ("Glass pluck: the High-pass takes %.1f dB off the body at C3 (at least 3)", -body));
}

//==================================================================================================
namespace
{
    Take playClip (const model::Clip& clip, double seconds, std::size_t preset = 0, double outGain = -12)   // -12 dB: the limiter rests
    {
        const auto snap = model::compileSnapshot (clip, 256);
        auto e = std::make_unique<engine::Engine>();
        e->prepare (kSr);
        core::Inst inst = instOf (model::soundPresets()[preset]);
        inst.outGain = outGain;
        e->setInst (inst);
        e->snapRamps();
        e->setSample (&soundOf (model::soundPresets()[preset].sound), 1);
        e->setSnapshot (snap.get(), 1);
        engine::Transport t;
        t.playing = true;
        t.bpm = 120;
        t.beat = 0;
        t.loop = true;
        e->setTransport (t);
        Take out;
        render::Script().run (*e, static_cast<std::int64_t> (seconds * kSr), render::fixedBlocks (256), out.L, out.R);
        out.broken = e->stats().nonFinite + e->stats().filterResets;
        out.peak = e->stats().preLimiterPeak;
        return out;
    }

    /** The largest difference between two takes. */
    double difference (const Take& a, const Take& b)
    {
        double most = 0;
        for (std::size_t i = 0; i < std::min (a.L.size(), b.L.size()); ++i)
            most = std::max (most, std::max (std::abs (static_cast<double> (a.L[i]) - b.L[i]), std::abs (static_cast<double> (a.R[i]) - b.R[i])));
        return most;
    }

    model::Clip withoutLane (const model::Clip& clip, LaneId lane)
    {
        model::Clip out = clip;
        for (auto& n : out.notes)
        {
            auto copy = std::make_shared<model::Note> (*n);
            copy->lane (lane) = model::flat (core::laneDef (lane));
            copy->genOf (lane).reset();
            n = std::move (copy);
        }
        return out;
    }

    bool moves (const model::Note& n, LaneId lane)
    {
        if (n.genOf (lane).has_value())
            return true;
        for (const auto& node : n.lane (lane))
            if (std::abs (node.v - core::laneDef (lane)) > 1e-9)
                return true;
        return false;
    }
}

SL_TEST ("engine", factoryClipsOnFactorySounds)
{
    section ("The 6 new clip presets on the 12 new sounds, at the volume they come with: finite, at most 0.98, no filter or stage started again (7.13 decision 12 (e))");

    const auto& presets = model::soundPresets();
    const auto& clips = model::clipPresets();
    int cases = 0, good = 0;
    double most = 0;
    for (std::size_t c = kOldClips; c < clips.size(); ++c)
    {
        const auto clip = model::loadClipPreset (clips[c].id);
        if (! clip.has_value())
            continue;
       #if defined (STRANDLOCK_SANITIZE)
        const double seconds = 2;                  // the sanitizers are slow: the first bar
       #else
        const double seconds = clip->bars * 2.0;   // the whole clip at 120 bpm
       #endif
        double loudest = 0, before = 0;
        for (std::size_t s = kOld; s < presets.size(); ++s)
        {
            const Take t = playClip (*clip, seconds, s, 0);
            double peak = 0;
            for (const auto* x : { &t.L, &t.R })
                for (const float v : *x)
                    peak = std::max (peak, std::abs (static_cast<double> (v)));
            const bool ok = finite (t) && t.broken == 0 && peak <= 0.98 + 1e-6 && peak > 0.01;
            ++cases;
            good += ok ? 1 : 0;
            if (! ok)
                note (fmt ("%s on %s: peak %.3f, %d started again", clips[c].name.c_str(), presets[s].name, peak, static_cast<int> (t.broken)));
            loudest = std::max (loudest, peak);
            before = std::max (before, t.peak);
        }
        most = std::max (most, loudest);
        note (fmt ("%-18s on 12 sounds: the highest peak %.3f, before the limiter %.2f", clips[c].name.c_str(), loudest, before));
    }
    check (cases == 72 && good == 72, fmt ("%d of %d are heard, finite, and at most 0.98 (the highest %.3f)", good, cases, most));
}

SL_TEST ("engine", factoryClipPresets)
{
    section ("The 18 clip presets: inside their bars, saved and loaded byte for byte, heard; the 6 new ones show what they are for (7.13 decision 7)");

    const auto& list = model::clipPresets();
    const char* const first[] = { "strand-demo", "pad-swell", "pluck-decay", "vowel-morph", "legato-lead", "hollow-drone",
                                  "saw-mirror-pad", "backward-vowel", "scatter-18t", "tape-stop-lead", "bloom", "walk-through" };
    bool order = list.size() == 18;
    for (std::size_t i = 0; order && i < kOldClips; ++i)
        order = list[i].id == first[i];
    check (order, fmt ("%d clip presets, the first 12 the prototype's in its order", static_cast<int> (list.size())));

    std::set<std::string> ids, names;
    int inside = 0, stored = 0, sounding = 0;
    for (const auto& p : list)
    {
        ids.insert (p.id);
        names.insert (p.name);
        const auto clip = model::loadClipPreset (p.id);
        if (! clip.has_value())
            continue;
        const double end = clip->bars * 4.0;
        bool in = (clip->bars == 2 || clip->bars == 4) && ! clip->notes.empty();
        for (const auto& n : clip->notes)
            in = in && n->s >= 0 && n->l > 0 && n->s + n->l <= end + 1e-9 && n->p >= 0 && n->p <= 127;
        inside += in ? 1 : 0;
        const auto bytes = model::encodeClip (*clip);
        const auto back = model::decodeClip (bytes);
        stored += back.clip.has_value() && model::encodeClip (*back.clip) == bytes ? 1 : 0;
        const Take t = playClip (*clip, end / 2 + 1);   // once through at 120 bpm, and a second of the next pass
        const double level = toDb (std::max (rig::rms (t.L, 0, static_cast<std::int64_t> (t.L.size())), rig::rms (t.R, 0, static_cast<std::int64_t> (t.R.size()))));
        sounding += finite (t) && t.broken == 0 && level > -50 ? 1 : 0;
        note (fmt ("%-18s %d bars, %2d notes, %.1f dB on the first sound", p.name.c_str(), clip->bars, static_cast<int> (clip->notes.size()), level));
    }
    check (ids.size() == 18 && names.size() == 18, "no two share an id or a name");
    check (inside == 18, fmt ("%d of 18 have 2 or 4 bars and every note inside them", inside));
    check (stored == 18, fmt ("%d of 18 are the same bytes after saving and loading", stored));
    check (sounding == 18, fmt ("%d of 18 are heard and finite", sounding));

    const auto load = [] (const char* id) { return model::loadClipPreset (id).value_or (model::Clip {}); };
    const auto drive = load ("drive-builds"), side = load ("side-to-side"), pieces = load ("scattered-pieces"), slides = load ("driven-slides"),
               squelch = load ("squelch-line"), riff = load ("trigger-riff");

    double last = 0;
    bool climbs = ! drive.notes.empty();
    for (const auto& n : drive.notes)
    {
        climbs = climbs && std::abs (n->lane (LaneId::drive).front().v - last) < 1e-9 && n->lane (LaneId::drive).back().v > last;
        last = n->lane (LaneId::drive).back().v;
    }
    const double driveHeard = difference (playClip (drive, 8), playClip (withoutLane (drive, LaneId::drive), 8));
    check (climbs && last > 0.8 && driveHeard > 0.01, fmt ("Drive Builds: the Drive line climbs from note to note to %.2f and is heard (%.3f)", last, driveHeard));

    const Take panned = playClip (side, 8);
    double left = 0, right = 0;
    for (std::int64_t from = 0; from + 9600 <= 8 * 48000; from += 9600)
    {
        const double d = toDb (rig::rms (panned.L, from, from + 9600)) - toDb (rig::rms (panned.R, from, from + 9600));
        left = std::max (left, d);
        right = std::max (right, -d);
    }
    check (left > 3 && right > 3, fmt ("Side to Side: up to %.1f dB louder on the left, %.1f dB on the right", left, right));

    int cut = 0, placed = 0;
    std::set<int> places;
    for (const auto& n : pieces.notes)
    {
        cut += n->sample.restart ? 1 : 0;
        if (const auto& g = n->genOf (LaneId::pan); g.has_value() && g->kind == model::GenKind::random)
        {
            ++placed;
            places.insert (static_cast<int> (std::floor (100 * static_cast<double> (model::laneTable (*n, LaneId::pan, 256).front()))));
        }
    }
    check (cut == 32 && placed == 32 && places.size() >= 20, fmt ("Scattered Pieces: 2 notes divided into %d pieces (%d restart the sound), in %d places", placed, cut, static_cast<int> (places.size())));

    int links = 0;
    for (const auto& n : slides.notes)
        links += ! n->glideTo.empty() && moves (*n, LaneId::drive) ? 1 : 0;
    const double slideHeard = difference (playClip (slides, 8), playClip (withoutLane (slides, LaneId::drive), 8));
    check (links == 4 && slideHeard > 0.01, fmt ("Driven Slides: %d linked slides with a Drive line, heard (%.3f)", links, slideHeard));

    int closing = 0;
    for (const auto& n : squelch.notes)
        closing += n->lane (LaneId::tone).front().v > n->lane (LaneId::tone).back().v + 0.1 ? 1 : 0;
    const std::size_t bass = presetAt ("tape-bass");   // it has the Resonance this line is for
    const double toneHeard = difference (playClip (squelch, 4, bass), playClip (withoutLane (squelch, LaneId::tone), 4, bass));
    check (closing == static_cast<int> (squelch.notes.size()) && closing == 28 && instOf (model::soundPresets()[bass]).shape.toneRes >= 0.3 && toneHeard > 0.01,
           fmt ("Squelch Line: %d of %d notes close as they play, heard on %s (%.3f)", closing, static_cast<int> (squelch.notes.size()), model::soundPresets()[bass].name, toneHeard));

    double start = 1e9, end = 0;
    for (const auto& n : riff.notes)
    {
        start = std::min (start, n->s);
        end = std::max (end, n->s + n->l);
    }
    const Take once = playClip (riff, 1);
    check (riff.bars == 2 && start <= 0 && end > 7.5 && end < 8 && toDb (rig::rms (once.L, 0, 4800)) > -40,
           fmt ("Trigger Riff: sounds from beat 0 at once (%.1f dB in the first 100 ms) to beat %.1f of 8, and holds nothing over", toDb (rig::rms (once.L, 0, 4800)), end));
}
