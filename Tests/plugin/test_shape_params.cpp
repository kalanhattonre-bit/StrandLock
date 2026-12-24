// The Shape parameters (M8.6; PLUGIN-PLAN 4 M8.6 "host values" and "state", 7.12 decisions 16 and 18). Every check here walks the
// parameters after bypass, or all of them, so a parameter added later is tested without a new line.
//   - hostDefaultsAreExact (params): each parameter's default comes back from the host bit for bit, also with the last bit of its
//     0..1 value off by one.
//   - logRanges (params): "scale": "log" is min x (max / min)^n, with exact ends.
//   - shapeInTheProject, shapeInPresets, shapeInKits, shapeAfterAnImport, shapeUndo (state): saved and loaded; and what does not name
//     them sets their defaults.

#include "SongRig.h"
#include "StateCompare.h"

#include "core/Inst.h"
#include "model/Presets.h"
#include "params/ParameterLayout.h"
#include "params/ShapeFields.h"
#include "state/PresetFiles.h"
#include "support/Check.h"
#include "support/FixtureJson.h"
#include "support/TestRegistry.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include <type_traits>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using state::Bytes;
    using state::PresetKind;
    using Keep = StrandLockProcessor::PresetKeep;

    constexpr int kFirstShape = params::index (params::P::bypass) + 1;
    constexpr int kShapeParams = params::kNumParams - kFirstShape;

    bool sameBits (float a, float b) noexcept { return std::memcmp (&a, &b, sizeof a) == 0; }

    std::vector<float> shapeOf (StrandLockProcessor& p)
    {
        std::vector<float> v;
        for (int i = kFirstShape; i < params::kNumParams; ++i)
            v.push_back (params::plainValueOf (p.getParam (i)));
        return v;
    }

    /** Every Shape parameter away from its default (seeded), as an undo step, and what it then holds. */
    std::vector<float> moveShape (StrandLockProcessor& p, std::uint32_t seed)
    {
        songs::Noise noise (seed);
        std::vector<params::P> all;
        for (int i = kFirstShape; i < params::kNumParams; ++i)
        {
            all.push_back (static_cast<params::P> (i));
            const auto& s = params::kParams[i];
            const double u = 0.1 + 0.8 * (double) (noise.next() * 0.5f + 0.5f);
            float v = s.kind == params::Kind::real ? (float) (s.min + u * (s.max - s.min)) : s.def < s.max ? s.max : s.min;
            if (sameBits (v, s.def))
                v = s.min + 0.25f * (s.max - s.min);
            songs::setPlain (p, all.back(), v);
        }
        p.pushUndoStep ("Setup", all);
        return shapeOf (p);
    }

    int atDefault (const std::vector<float>& v)
    {
        int n = 0;
        for (std::size_t i = 0; i < v.size(); ++i)
            n += sameBits (v[i], params::kParams[(std::size_t) kFirstShape + i].def) ? 1 : 0;
        return n;
    }

    bool same (const std::vector<float>& a, const std::vector<float>& b)
    {
        return a.size() == b.size() && std::memcmp (a.data(), b.data(), a.size() * sizeof (float)) == 0;
    }

    Bytes fileBytes (const juce::File& f)
    {
        juce::MemoryBlock m;
        f.loadFileAsData (m);
        return states::bytesOf (m);
    }

    bool replaceFile (const juce::File& f, const Bytes& b) { return f.replaceWithData (b.data(), b.size()); }
}

//==================================================================================================
SL_TEST ("params", hostDefaultsAreExact)
{
    section ("Every parameter's default comes back from the host bit for bit, also with the last bit of its 0..1 value off by one (decision 16)");

    StrandLockProcessor p;
    const float inf = std::numeric_limits<float>::infinity();
    int exact = 0, above = 0, below = 0, ruleMatters = 0, reals = 0;
    for (int i = 0; i < params::kNumParams; ++i)
    {
        auto& param = p.getParam (i);
        const float def = params::kParams[i].def, n = param.getDefaultValue();
        const float up = std::min (1.0f, std::nextafter (n, inf)), down = std::max (0.0f, std::nextafter (n, -inf));
        const auto sets = [&] (float value)
        {
            params::setPlainValue (param, i, sameBits (def, params::kParams[i].max) ? params::kParams[i].min : params::kParams[i].max);
            param.setValueNotifyingHost (value);   // the host's way in: the 0..1 value alone
            return sameBits (params::plainValueOf (param), def);
        };
        exact += sets (n) ? 1 : 0;
        above += sets (up) ? 1 : 0;
        below += sets (down) ? 1 : 0;
        if (params::kParams[i].kind == params::Kind::real)
        {
            ++reals;
            const auto r = params::rangeFor (params::kParams[i]);
            ruleMatters += sameBits (r.convertFrom0to1 (up), def) && sameBits (r.convertFrom0to1 (down), def) ? 0 : 1;
        }
    }
    check (exact == params::kNumParams, fmt ("the default's own 0..1 value: %d of %d", exact, params::kNumParams));
    check (above == params::kNumParams && below == params::kNumParams, fmt ("one last bit above: %d, below: %d, of %d", above, below, params::kNumParams));
    check (ruleMatters > 0, fmt ("control: without the rule %d of %d numbers would come back beside their default", ruleMatters, reals));

    // Two last bits away is a value of its own.
    const auto cloud = params::rangeFor (params::spec (params::P::grainCloud));
    const float def = params::spec (params::P::grainCloud).def, n = cloud.convertTo0to1 (def);
    const float two = std::nextafter (std::nextafter (n, inf), inf);
    check (sameBits (params::plainFromHost (cloud, def, n, two), cloud.convertFrom0to1 (two)), "two last bits away it is what the range says");
}

SL_TEST ("params", logRanges)
{
    section ("A logarithmic range is min x (max / min)^n for the host's 0..1 value n, with exact ends and an exact default");

    struct Case { const char* name; float min, max, def; };
    const Case cases[] = { { "0.5 .. 10000 ms, 8", 0.5f, 10000.0f, 8.0f }, { "1 .. 10000 ms, 300", 1.0f, 10000.0f, 300.0f }, { "1 .. 20000 ms, 60", 1.0f, 20000.0f, 60.0f } };
    for (const auto& c : cases)
    {
        const params::ParamSpec spec { "x", "X", params::Kind::real, c.min, c.max, c.def, false, 0.0f, nullptr, 0, true };
        const auto r = params::rangeFor (spec);
        double worst = 0, worstBack = 0;
        for (int k = 0; k <= 1000; ++k)
        {
            const float n = (float) k / 1000.0f;
            const double want = (double) c.min * std::pow ((double) c.max / (double) c.min, (double) n);
            const float v = r.convertFrom0to1 (n);
            worst = std::max (worst, std::abs ((double) v / want - 1.0));
            worstBack = std::max (worstBack, std::abs ((double) r.convertTo0to1 (v) - (double) n));
        }
        check (worst <= 1e-7 && worstBack <= 1e-6, fmt ("%s: 1001 points within %.1e of the formula (1e-7), and back within %.1e (1e-6)", c.name, worst, worstBack));
        check (sameBits (r.convertFrom0to1 (0.0f), c.min) && sameBits (r.convertFrom0to1 (1.0f), c.max) && sameBits (r.convertTo0to1 (c.min), 0.0f)
                   && sameBits (r.convertTo0to1 (c.max), 1.0f) && sameBits (r.convertTo0to1 (c.min * 0.5f), 0.0f) && sameBits (r.convertTo0to1 (c.max * 2.0f), 1.0f),
               fmt ("%s: both ends exact, past them held", c.name));
        const float n = r.convertTo0to1 (c.def);
        const float inf = std::numeric_limits<float>::infinity();
        const float up = std::nextafter (n, inf), down = std::nextafter (n, -inf);
        check (sameBits (params::plainFromHost (r, c.def, n, n), c.def) && sameBits (params::plainFromHost (r, c.def, n, up), c.def)
                   && sameBits (params::plainFromHost (r, c.def, n, down), c.def),
               fmt ("%s: the default at %.9g and one last bit beside it is exactly %g (without the rule %.9g and %.9g)", c.name, (double) n, (double) c.def,
                    (double) r.convertFrom0to1 (down), (double) r.convertFrom0to1 (up)));
        check (! sameBits (r.convertFrom0to1 (up), c.def) || ! sameBits (r.convertFrom0to1 (down), c.def), "control: the rule is needed");
    }

    // where the times sit on 0..1 (docs/shaping/shape-spec.md section 3)
    struct Place { float ms; double attack, decay, release; };
    const Place places[] = { { 1.0f, 0.069990, 0.0, 0.0 }, { 8.0f, 0.279961, 0.225773, 0.209971 }, { 50.0f, 0.465005, 0.424742, 0.395015 },
                             { 300.0f, 0.645927, 0.619280, 0.575937 }, { 1000.0f, 0.767498, 0.750000, 0.697507 } };
    const auto attack = params::logRange (0.5f, 10000.0f), decay = params::logRange (1.0f, 10000.0f), release = params::logRange (1.0f, 20000.0f);
    double off = 0;
    for (const auto& p : places)
        off = std::max ({ off, std::abs ((double) attack.convertTo0to1 (p.ms) - p.attack), std::abs ((double) decay.convertTo0to1 (p.ms) - p.decay),
                          std::abs ((double) release.convertTo0to1 (p.ms) - p.release) });
    const double middles[] = { (double) attack.convertFrom0to1 (0.5f), (double) decay.convertFrom0to1 (0.5f), (double) release.convertFrom0to1 (0.5f) };
    check (off <= 1e-6 && std::abs (middles[0] - 70.711) < 1e-3 && std::abs (middles[1] - 100.0) < 1e-3 && std::abs (middles[2] - 141.421) < 1e-3,
           fmt ("the spec's 15 places of 1 to 1000 ms within %.1e (1e-6); the middles are %.3f, %.3f and %.3f ms", off, middles[0], middles[1], middles[2]));
}

SL_TEST ("params", shapeFieldList)
{
    section ("forEachShapeField names every parameter after bypass once, in order, and a patch carries each");

    core::ShapeSettings s;
    std::vector<int> named;
    params::forEachShapeField (s, [&named] (params::P p, auto&) { named.push_back (params::index (p)); });
    bool inOrder = (int) named.size() == kShapeParams;
    for (std::size_t i = 0; inOrder && i < named.size(); ++i)
        inOrder = named[i] == kFirstShape + (int) i;
    check (inOrder, fmt ("%d fields for %d parameters", (int) named.size(), kShapeParams));

    // Set through the parameters, read into the Inst, written back by a patch into another processor.
    StrandLockProcessor p, q;
    const auto moved = moveShape (p, 3);
    core::InstPatch patch;
    patch.shape = p.readInst().shape;
    const auto changes = params::applyPatch (q.getApvts(), patch);
    check (atDefault (moved) == 0 && (int) changes.size() == kShapeParams && same (shapeOf (q), moved),
           fmt ("%d of %d values reach the instrument and come back out of it", (int) changes.size(), kShapeParams));

    core::Inst bad;
    params::forEachShapeField (bad.shape, [] (params::P, auto& f)
    {
        using F = std::decay_t<decltype (f)>;
        if constexpr (std::is_same_v<F, double>)
            f = std::numeric_limits<double>::quiet_NaN();
        else if constexpr (! std::is_same_v<F, bool>)
            f = static_cast<F> (200);
    });
    for (const auto& legal : { core::clampForEngine (bad), core::normalizeInst (bad) })
    {
        auto shape = legal.shape;
        int good = 0;
        params::forEachShapeField (shape, [&good] (params::P id, auto& f)
        {
            good += std::abs ((double) f - (double) params::spec (id).def) <= 1e-6 ? 1 : 0;
        });
        check (good == kShapeParams, fmt ("a NaN or a choice outside its list becomes the default: %d of %d", good, kShapeParams));
    }
}

//==================================================================================================
SL_TEST ("state", shapeInTheProject)
{
    section ("The Shape parameters are saved with the project and load back bit for bit; a project from before them opens at their defaults");

    StrandLockProcessor p;
    p.waitForSounds();
    const auto moved = moveShape (p, 5);
    const auto saved = states::bytesOf (songs::saveOf (p));

    StrandLockProcessor q;
    q.waitForSounds();
    q.setStateInformation (saved.data(), (int) saved.size());
    check (atDefault (moved) == 0 && same (shapeOf (q), moved) && states::bytesOf (songs::saveOf (q)) == saved,
           fmt ("%d values the same bits, and saved again the same bytes", (int) moved.size()));

    int removed = 0;
    const auto older = states::withoutShape (saved, &removed);
    q.setStateInformation (older.data(), (int) older.size());
    check (removed == kShapeParams && atDefault (shapeOf (q)) == kShapeParams, fmt ("without their %d entries: every one at its default", removed));
}

SL_TEST ("state", shapeInPresets)
{
    section ("A sound preset holds the Shape parameters, and one that does not name them sets their defaults (decision 18)");

    StrandLockProcessor p;
    p.waitForSounds();
    const auto moved = moveShape (p, 7);
    const auto file = state::presetFile (PresetKind::sound, "shape sound");
    check (p.saveSoundPreset ("shape sound", Keep::automatic) && p.waitForPresetSaves (60000) && file.existsAsFile(), "a sound preset with every Shape setting moved");

    StrandLockProcessor q;
    q.waitForSounds();
    const auto before = moveShape (q, 8);
    const auto steps = q.historySize();
    q.loadSoundPresetFile (file);
    q.waitForSounds();
    check (same (shapeOf (q), moved) && q.historySize() == steps + 1, "loaded elsewhere it brings every one of them, in one undo step");
    q.undo();
    q.waitForSounds();
    check (! same (before, moved) && same (shapeOf (q), before), "Undo brings back what was there");
    q.redo();
    q.waitForSounds();
    check (same (shapeOf (q), moved), "and Redo the preset's");

    int removed = 0;
    const auto older = states::withoutShape (fileBytes (file), &removed);
    check (removed == kShapeParams && replaceFile (file, older), "the same preset as an older StrandLock would have written it");
    q.loadSoundPresetFile (file);
    q.waitForSounds();
    check (atDefault (shapeOf (q)) == kShapeParams, fmt ("sets %d of %d defaults", atDefault (shapeOf (q)), kShapeParams));

    // The prototype's eight name none of them, so they set the defaults; the twelve of M9 bring their own.
    const auto valuesOfShape = [] (const core::ShapeSettings& s)
    {
        std::vector<double> v;
        params::forEachShapeField (s, [&v] (params::P, const auto& field) { v.push_back (static_cast<double> (field)); });
        return v;
    };
    int builtIn = 0, own = 0, ownSet = 0;
    std::size_t index = 0;
    for (const auto& preset : model::soundPresets())
    {
        moveShape (q, 9);
        q.loadSoundPreset (preset.id);
        q.waitForSounds();
        const bool prototype = index++ < model::kPrototypeSoundPresets;
        const int defaults = atDefault (shapeOf (q));
        builtIn += prototype && defaults == kShapeParams ? 1 : 0;
        const auto got = valuesOfShape (q.readInst().shape), want = valuesOfShape (model::applySoundPreset (core::defaultInst(), preset.id)->inst.shape);
        bool same = got.size() == want.size() && got.size() == (std::size_t) kShapeParams;
        for (std::size_t i = 0; same && i < got.size(); ++i)
            same = std::abs (got[i] - want[i]) <= 1e-6 * std::max (1.0, std::abs (want[i]));
        own += ! prototype && same ? 1 : 0;
        ownSet += ! prototype && defaults < kShapeParams ? 1 : 0;
    }
    check (builtIn == 8, fmt ("%d of the prototype's 8 built-in presets set every default", builtIn));
    check (own == 12 && ownSet == 12, fmt ("%d of the 12 others set the Shape settings they name, and the defaults for the rest", own));
}

SL_TEST ("state", shapeInKits)
{
    section ("A kit holds the Shape parameters, and one that does not name them sets their defaults");

    StrandLockProcessor p;
    p.waitForSounds();
    const auto moved = moveShape (p, 11);
    const auto file = state::presetFile (PresetKind::kit, "shape kit");
    check (p.saveKit ("shape kit", Keep::automatic) && p.waitForPresetSaves (60000) && file.existsAsFile(), "a kit with every Shape setting moved");
    StrandLockProcessor q;
    q.waitForSounds();
    q.loadKitFile (file);
    q.waitForSounds();
    check (same (shapeOf (q), moved), "loaded elsewhere it brings every one of them");
    int removed = 0;
    const auto older = states::withoutShape (fileBytes (file), &removed);
    check (removed == kShapeParams && replaceFile (file, older), "the same kit as M8.5 would have written it");
    q.loadKitFile (file);
    q.waitForSounds();
    check (atDefault (shapeOf (q)) == kShapeParams, fmt ("sets %d of %d defaults", atDefault (shapeOf (q)), kShapeParams));
}

SL_TEST ("state", shapeAfterAnImport)
{
    section ("An imported prototype save sets the Shape parameters' defaults, because the prototype has none of them");

    std::string text;
    check (fixture::readText (fixture::dir() + "/state/prototype-v4-demo.json", text) && ! text.empty(), "prototype-v4-demo.json reads");
    StrandLockProcessor p;
    p.waitForSounds();
    const auto moved = moveShape (p, 13);
    const auto out = p.importPrototypeSave (text);
    p.waitForSounds();
    check (out.ok && atDefault (moved) == 0 && atDefault (shapeOf (p)) == kShapeParams, fmt ("%d of %d at their default after it", atDefault (shapeOf (p)), kShapeParams));
    p.undo();
    p.waitForSounds();
    check (same (shapeOf (p), moved), "Undo brings back what was there");
}

SL_TEST ("state", shapeUndo)
{
    section ("Each Shape parameter is an undo step of its own: Undo and Redo bring its bits back");

    StrandLockProcessor p;
    p.waitForSounds();
    int back = 0, again = 0;
    for (int i = kFirstShape; i < params::kNumParams; ++i)
    {
        const auto id = static_cast<params::P> (i);
        const auto& s = params::kParams[i];
        const float to = sameBits (s.def, s.max) ? s.min : s.max;
        songs::setPlain (p, id, to);
        p.pushUndoStep ("Shape", { id });
        p.undo();
        back += sameBits (songs::plainOf (p, id), s.def) ? 1 : 0;
        p.redo();
        again += sameBits (songs::plainOf (p, id), to) ? 1 : 0;
    }
    check (back == kShapeParams && again == kShapeParams, fmt ("Undo %d, Redo %d, of %d", back, again, kShapeParams));
}
