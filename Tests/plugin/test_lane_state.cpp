// The lanes Drive and Pan through everything a project does with its notes (M8.6 part S4; PLUGIN-PLAN 7.12 decisions 18 to 20):
//
// - M8's and M8.5's own songs load with both lanes flat at their defaults; once a line is drawn on one, the song saves and loads
//   as itself, and Undo gives back the old song, which plays as it did;
// - Copy and Paste, Divide (Slice and Repeat), a Shape, a pattern and a Random on the two lanes, each one undo step;
// - Rec writes a wheel into them; My clips, a kit and the 16 patterns keep them, byte for byte.

#include "M85States.h"
#include "M8States.h"
#include "SongRig.h"
#include "StateCompare.h"

#include "core/Lanes.h"
#include "engine/Pan.h"
#include "model/Bank.h"
#include "model/ClipCodec.h"
#include "model/ClipEdit.h"
#include "model/Generators.h"
#include "model/History.h"
#include "model/Presets.h"
#include "model/Shapes.h"
#include "model/Tools.h"
#include "params/ParamIds.h"
#include "params/ParameterLayout.h"
#include "state/PresetFiles.h"
#include "support/Check.h"
#include "support/FixtureJson.h"
#include "support/Harness.h"
#include "support/TestRegistry.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using core::LaneId;

    constexpr LaneId kNew[] = { LaneId::drive, LaneId::pan };

    model::NodeList ramp (double from, double to)
    {
        model::NodeList out = model::flat (from);
        out.back().v = to;
        return out;
    }

    /** A note with a line on both lanes, a pattern on Drive and a Random on Pan. */
    model::Note drawnNote (double p, double s, double l, const char* id)
    {
        model::Note n = model::mkNote (p, s, l, id);
        n.lane (LaneId::drive) = ramp (0.1, 0.7);
        n.lane (LaneId::pan) = ramp (0.0, 1.0);
        model::GenPatch g;
        g.d0 = 0.2;
        n.genOf (LaneId::drive) = model::makeGen (model::GenKind::pattern, g);
        g.seed = 5;
        g.perNote = model::PerNote::different;
        n.genOf (LaneId::pan) = model::makeGen (model::GenKind::random, g);
        return n;
    }

    model::Clip clipOf (std::vector<model::Note> notes)
    {
        model::Clip c = model::newClip (4);
        for (auto& n : notes)
            c.notes.push_back (std::make_shared<const model::Note> (std::move (n)));
        return c;
    }

    bool isFlat (const model::Note& n, LaneId lane)
    {
        const auto& nodes = model::noteLane (n, lane);
        return ! n.genOf (lane).has_value()
            && std::all_of (nodes.begin(), nodes.end(), [lane] (const model::Node& q) { return std::abs (q.v - core::laneDef (lane)) <= 0.0; });
    }

    state::Bytes saveOf (StrandLockProcessor& p)
    {
        juce::MemoryBlock m;
        p.getStateInformation (m);
        return states::bytesOf (m);
    }

    void load (StrandLockProcessor& p, const state::Bytes& b)
    {
        p.setStateInformation (b.data(), (int) b.size());
        p.waitForSounds();
    }

    juce::File clipFile (const char* name) { return state::presetFile (state::PresetKind::clip, name); }

    state::Bytes fileBytes (const juce::File& f)
    {
        juce::MemoryBlock m;
        f.loadFileAsData (m);
        return states::bytesOf (m);
    }
}

SL_TEST ("state", lanesInOlderSongs)
{
    section ("M8's and M8.5's own songs with the lanes Drive and Pan: flat at first; a line drawn on them is saved; Undo gives the old song back");

    struct File { const char* name; bool m85; };
    const File files[] = { { m8::kNames[0], false }, { m8::kNames[1], false }, { m8::kNames[2], false }, { m8::kNames[3], false },
                           { m85::kNames[0], true }, { m85::kNames[1], true }, { m85::kNames[2], true }, { m85::kNames[3], true } };
    int flat = 0, kept = 0, others = 0, undone = 0, heard = 0;
    for (const auto& f : files)
    {
        std::string bytes;
        if (! fixture::readFile (fixture::dir() + "/state/" + f.name + ".bin", bytes) || bytes.empty())
        {
            check (false, fmt ("state/%s.bin can be read", f.name));
            continue;
        }
        const state::Bytes old (bytes.begin(), bytes.end());
        const auto playOf = [&f] (const state::Bytes& b)
        {
            StrandLockProcessor q;
            load (q, b);
            return f.m85 ? m85::hashOf (m85::render (q, m85::kRates[0])) : m8::hashOf (m8::render (q));
        };
        StrandLockProcessor p;
        load (p, old);
        const auto before = p.getDocument().current();
        bool allFlat = ! before->notes.empty();
        for (const auto& s : p.getDocument().state().bank.slots)
            if (s.used())
                for (const auto& n : s.clip->notes)
                    allFlat = allFlat && isFlat (*n, LaneId::drive) && isFlat (*n, LaneId::pan);
        flat += allFlat ? 1 : 0;

        // both lanes drawn on every note
        const auto out = p.editClip ("Draw", model::editNotes (*before, model::Ids::all(), [] (model::Note& n, const model::Note&)
        {
            n.lane (LaneId::drive) = ramp (0.3, 0.6);
            n.lane (LaneId::pan) = ramp (0.0, 1.0);
        }));
        const auto drawn = saveOf (p);
        StrandLockProcessor q;
        load (q, drawn);
        const auto again = q.getDocument().current();
        kept += out.accepted && states::documentDifference (p, q).empty() && saveOf (q) == drawn && again->notes.size() == before->notes.size() ? 1 : 0;
        bool rest = true;
        for (std::size_t i = 0; i < again->notes.size() && i < before->notes.size(); ++i)
            for (int lane = 0; lane < core::kNumPrototypeLanes; ++lane)
                rest = rest && model::sameNodes (again->notes[i]->c[static_cast<std::size_t> (lane)], before->notes[i]->c[static_cast<std::size_t> (lane)]);
        others += rest ? 1 : 0;

        const auto played = playOf (old);
        heard += playOf (drawn) != played ? 1 : 0;
        const bool back = p.undo() && model::sameClip (*p.getDocument().current(), *before);
        undone += back && playOf (saveOf (p)) == played ? 1 : 0;
    }
    check (flat == 8, fmt ("%d of 8 songs: every note's Drive and Pan are flat at 0 and at the centre", flat));
    check (kept == 8 && others == 8, fmt ("%d of 8 with both lanes drawn load back the same and save the same bytes; %d keep their other ten lanes", kept, others));
    check (heard == 8 && undone == 8, fmt ("%d of 8 sound different then; %d of 8 play their old samples after Undo", heard, undone));
}

SL_TEST ("state", lanesThroughTheTools)
{
    section ("Drive and Pan through Copy and Paste, Divide, Shapes, Pattern and Random: each one undo step, saved and loaded the same");

    StrandLockProcessor p;
    p.waitForSounds();
    p.editClip ("Start", clipOf ({ drawnNote (60, 0, 2, "a"), model::mkNote (64, 2, 1, "b"), model::mkNote (67, 3, 1, "c") }));
    const auto start = p.getDocument().current();
    const auto noteAt = [&p] (std::size_t i) -> const model::Note& { return *p.getDocument().current()->notes[i]; };
    const auto roundTrip = [&p]
    {
        StrandLockProcessor q;
        const auto saved = saveOf (p);
        load (q, saved);
        return states::documentDifference (p, q).empty() && saveOf (q) == saved;
    };
    // one step: done, saved and loaded, undone, done again, undone
    const auto oneStep = [&] (const char* what, const model::EditResult& r, const std::function<bool()>& right)
    {
        const auto steps = p.historySize();
        const bool in = p.editClip (what, r).accepted && right() && p.historySize() == steps + 1;
        const bool kept = roundTrip();
        const bool out = p.undo() && model::sameClip (*p.getDocument().current(), *start);
        const bool redone = p.redo() && right() && p.undo();
        check (in && kept && out && redone, fmt ("%s: right %d, kept in the project %d, undone %d, redone %d", what, in, kept, out, redone));
    };
    const auto result = [] (model::Clip c)
    {
        model::EditResult r;
        r.clip = std::move (c);
        return r;
    };

    std::array<bool, core::kNumLanes> mask {};
    mask[static_cast<std::size_t> (core::laneIndex (LaneId::pan))] = true;
    oneStep ("Copy Pan alone to b", result (model::pasteLanes (*start, "b", model::copyLanes (*start->notes[0], mask))), [&]
    {
        return model::sameNodes (noteAt (1).lane (LaneId::pan), noteAt (0).lane (LaneId::pan)) && noteAt (1).genOf (LaneId::pan).has_value()
            && isFlat (noteAt (1), LaneId::drive) && isFlat (noteAt (2), LaneId::pan);
    });
    mask.fill (true);
    oneStep ("Copy every lane to b and c", result (model::pasteLanes (*start, { "b", "c" }, model::copyLanes (*start->notes[0], mask))), [&]
    {
        bool same = true;
        for (std::size_t i = 1; i < 3; ++i)
            for (const auto lane : kNew)
                same = same && model::sameNodes (noteAt (i).lane (lane), noteAt (0).lane (lane)) && noteAt (i).genOf (lane).has_value();
        return same;
    });
    oneStep ("Divide by 4, Slice", model::divide (*start, "a", 4, model::DivideCurves::slice), [&]
    {
        bool right = p.getDocument().current()->notes.size() == 6;
        for (std::size_t i = 0; right && i < 4; ++i)
        {
            const auto& n = noteAt (i);
            for (const double t : { 0.0, 0.5, 1.0 })
            {
                const double whole = ((double) i + t) / 4;
                right = right && std::abs (model::evalNodes (n.lane (LaneId::pan), t) - model::evalNodes (start->notes[0]->lane (LaneId::pan), whole)) < 1e-3
                     && std::abs (model::evalNodes (n.lane (LaneId::drive), t) - model::evalNodes (start->notes[0]->lane (LaneId::drive), whole)) < 1e-3;
            }
        }
        return right;
    });
    oneStep ("Divide by 4, Repeat", model::divide (*start, "a", 4, model::DivideCurves::repeat), [&]
    {
        bool right = p.getDocument().current()->notes.size() == 6;
        for (std::size_t i = 0; right && i < 4; ++i)
            for (const auto lane : kNew)
                right = right && model::sameNodes (noteAt (i).lane (lane), start->notes[0]->lane (lane)) && noteAt (i).genOf (lane).has_value();
        return right;
    });
    for (const auto lane : kNew)
    {
        const auto shaped = model::applyShape (*start, model::Ids::all(), lane, model::ShapeKey::up, model::ShapeScope::each);
        check (shaped.has_value(), fmt ("the shape Up exists on %s", core::kLanes[core::laneIndex (lane)].code));
        if (! shaped.has_value())
            continue;
        oneStep (fmt ("Shape Up on %s", core::kLanes[core::laneIndex (lane)].code).c_str(), result (*shaped), [&, lane]
        {
            bool right = true;
            for (std::size_t i = 0; i < 3; ++i)
                right = right && model::evalNodes (noteAt (i).lane (lane), 1.0) > model::evalNodes (noteAt (i).lane (lane), 0.0) + 0.5;
            return right;
        });
        for (const auto kind : { model::GenKind::pattern, model::GenKind::random })
            oneStep (fmt ("a %s on %s", kind == model::GenKind::pattern ? "pattern" : "random", core::kLanes[core::laneIndex (lane)].code).c_str(),
                     result (model::editNotes (*start, model::Ids::all(), [lane, kind] (model::Note& n, const model::Note&) { n.genOf (lane) = model::makeGen (kind); })),
                     [&, lane, kind]
                     {
                         bool right = true;
                         for (std::size_t i = 0; i < 3; ++i)
                             right = right && noteAt (i).genOf (lane).has_value() && noteAt (i).genOf (lane)->kind == kind;
                         return right;
                     });
    }
}

SL_TEST ("state", lanesInPresetsAndTheBank)
{
    section ("Drive and Pan in My clips, in a kit and in the 16 patterns: another StrandLock loads the same, and saves the same file");

    StrandLockProcessor p;
    p.waitForSounds();
    const auto clip = clipOf ({ drawnNote (60, 0, 2, "a"), drawnNote (64, 2, 1, "b") });
    p.editClip ("Start", clip);
    const bool savedClip = p.saveClipPreset ("lanes clip");
    const auto clipSaved = fileBytes (clipFile ("lanes clip"));
    StrandLockProcessor q;
    q.waitForSounds();
    const bool loaded = q.loadClipPresetFile (clipFile ("lanes clip")).accepted && model::sameClip (*q.getDocument().current(), *p.getDocument().current());
    q.saveClipPreset ("lanes clip");
    check (savedClip && loaded && fileBytes (clipFile ("lanes clip")) == clipSaved && ! isFlat (*q.getDocument().current()->notes[1], LaneId::pan),
           fmt ("My clips: the same clip, the same file (%d bytes)", (int) clipSaved.size()));

    model::Bank bank = model::bankOf (std::make_shared<const model::Clip> (clip));
    for (int i = 1; i < model::kBankSlots; ++i)
    {
        auto n = drawnNote (48 + i, 0, 1, "n");
        n.lane (LaneId::pan) = model::flat ((double) i / 15);
        bank.slots[static_cast<std::size_t> (i)] = { fmt ("Pattern %d", i + 1), std::make_shared<const model::Clip> (clipOf ({ n })) };
    }
    p.getDocument().replaceBank (bank, 9);
    const auto whole = saveOf (p);
    StrandLockProcessor r;
    load (r, whole);
    const auto got = r.getDocument().state();
    check (model::sameBank (got.bank, bank) && got.selected == 9 && saveOf (r) == whole, fmt ("16 patterns: the same bank, the same %d bytes", (int) whole.size()));

    const auto kit = state::presetFile (state::PresetKind::kit, "lanes kit");
    const bool savedKit = p.saveKit ("lanes kit", StrandLockProcessor::PresetKeep::automatic) && p.waitForPresetSaves (60000);
    const auto kitSaved = fileBytes (kit);
    StrandLockProcessor s;
    s.waitForSounds();
    const auto steps = s.historySize();
    const bool asked = s.loadKitFile (kit) != 0;
    s.waitForSounds (60000);
    const bool same = model::sameBank (s.getDocument().state().bank, bank);
    const bool savedAgain = s.saveKit ("lanes kit", StrandLockProcessor::PresetKeep::automatic) && s.waitForPresetSaves (60000);
    check (savedKit && asked && same && s.historySize() == steps + 1 && savedAgain && fileBytes (kit) == kitSaved, fmt ("a kit: the same bank, one undo step, the same file (%d bytes)", (int) kitSaved.size()));
}

SL_TEST ("rec", lanesFromAWheelInTheMiddle)
{
    section ("E16: a take with a mod wheel on Pan at 64 writes the centre; at 0 and 127 the sides; Drive takes the wheel as it is");

    const auto take = [] (LaneId lane, int value)
    {
        StrandLockProcessor p;
        p.waitForSounds();
        p.editClip ("Start", model::newClip (4));
        auto ui = p.getUiState();
        ui.gridBeats = 0;
        p.setUiState (ui);
        p.setWheelTarget (0, core::laneIndex (lane));
        harness::FakePlayHead head;
        p.setPlayHead (&head);
        head.info.setBpm (120.0);
        p.setRecArmed (true);
        harness::render (p, 48000.0, 48000, harness::fixedBlocks (256),
                         { harness::controller (500, 1, value), harness::noteOn (2400, 60, 100), harness::noteOff (26400, 60) }, 4096,
                         [&] (juce::int64 start, int)
                         {
                             p.hearAudioThread();
                             head.info.setIsPlaying (true);
                             head.info.setPpqPosition ((double) start / 24000.0);
                         });
        p.setRecArmed (false);
        p.setPlayHead (nullptr);
        p.releaseResources();
        const auto notes = p.getDocument().current()->notes;
        return notes.size() == 1 ? model::evalNodes (model::noteLane (*notes[0], lane), 0.5) : -1.0;
    };
    const double middle = take (LaneId::pan, 64), low = take (LaneId::pan, 0), high = take (LaneId::pan, 127), quarter = take (LaneId::pan, 32);
    check (std::abs (middle - 0.5) < 1e-7 && std::abs (low) < 1e-7 && std::abs (high - 1) < 1e-7 && std::abs (quarter - 0.25) < 1e-7,
           fmt ("Pan: 0, 32, 64 and 127 write %.7f, %.7f, %.7f and %.7f", low, quarter, middle, high));
    const auto centred = engine::panGains (middle);
    check (std::abs (centred.l - 1) <= 0 && std::abs (centred.r - 1) <= 0, "the note the wheel wrote at 64 plays exactly centred");
    const double drive = take (LaneId::drive, 64);
    check (std::abs (drive - 64.0 / 127.0) < 1e-6, fmt ("Drive: 64 writes %.6f", drive));
}
