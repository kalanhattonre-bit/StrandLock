// The live template in the project (PLUGIN-PLAN 4 M8, 7.10 decision 4, A4):
// - picking and clearing it are one undo step each; deleting its note clears it in the same step; Undo and Redo bring both
//   back; an edit of the note keeps it; what a live key plays follows each of these (measured on the audio, group rec);
// - Rec: a played note takes the template's lanes as the key played them (cut, held on, carried over the loop end), with
//   the wheels and the bend over them, within the Rec tolerance (group rec);
// - INST keeps its id through a save and a load, and a project whose note is gone loads with none (group state).

#include <juce_audio_processors/juce_audio_processors.h>

#include "PluginProcessor.h"
#include "core/Lanes.h"
#include "doc/Recorder.h"
#include "model/Clip.h"
#include "model/ClipEdit.h"
#include "model/Generators.h"
#include "model/Node.h"
#include "params/ParamIds.h"
#include "params/ParameterLayout.h"
#include "state/StateChunks.h"
#include "support/Check.h"
#include "support/Harness.h"
#include "support/TestRegistry.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using core::LaneId;
    using model::mkNode;
    using model::NodeShape;

    constexpr double kSr = 48000.0;
    constexpr juce::int64 kBeat = 24000;   // samples at 120 bpm

    /** Two beats at beat 12: a smooth Pitch curve, a straight Volume rise, a Path through the sound, a Tone pattern. */
    model::Note templateNote()
    {
        auto n = model::mkNote (48, 12, 2, "t");
        n.lane (LaneId::pitch) = { mkNode (0, 0.5), mkNode (0.5, 0.65), mkNode (1, 0.55) };
        n.lane (LaneId::amp) = { mkNode (0, 0.2, NodeShape::linear), mkNode (1, 0.8, NodeShape::linear) };
        n.lane (LaneId::travel) = { mkNode (0, 0.1, NodeShape::linear), mkNode (1, 0.7) };
        n.sample.travel = model::TravelKind::path;
        model::GenPatch g;
        g.shape = model::GenShape::triangle;
        g.rate = core::RateId::r1_8;
        g.d0 = 0.2;
        n.genOf (LaneId::tone) = model::makeGen (model::GenKind::pattern, g);
        return n;
    }

    model::Clip clipWith (std::vector<model::Note> notes)
    {
        model::Clip c = model::newClip (4);
        for (auto& n : notes)
            c.notes.push_back (std::make_shared<const model::Note> (std::move (n)));
        return c;
    }

    /** What a lane of the note plays `beats` after its start, computed from the model. */
    double drawn (const model::Note& n, LaneId lane, double beats)
    {
        const double t = std::clamp (beats / n.l, 0.0, 1.0);
        double v = model::evalNodes (model::noteLane (n, lane), t);
        if (const auto& g = n.genOf (lane))
            v += model::genOffset (*g, n, lane, t);
        return std::clamp (v, 0.0, 1.0);
    }

    struct Rig
    {
        StrandLockProcessor p;
        harness::FakePlayHead head;
        bool playing = false;

        explicit Rig (model::Clip clip)
        {
            p.waitForSounds();
            p.editClip ("Start", std::move (clip));
            head.info.setBpm (120.0);
            p.setPlayHead (&head);
            auto ui = p.getUiState();
            ui.gridBeats = 0.0f;   // Free: a recorded note starts where it was played
            p.setUiState (ui);
        }

        ~Rig()
        {
            p.setPlayHead (nullptr);
            p.releaseResources();
        }

        Rig (const Rig&) = delete;
        Rig& operator= (const Rig&) = delete;

        std::vector<float> play (const std::vector<harness::MidiEvent>& events, juce::int64 total)
        {
            int block = 0;
            return harness::render (p, kSr, total, harness::fixedBlocks (256), events, 4096, [&] (juce::int64 start, int)
            {
                if (++block % 8 == 0)
                    p.hearAudioThread();
                head.info.setIsPlaying (playing);
                head.info.setPpqPosition (playing ? (double) start / (double) kBeat : 0.0);
            }).left;
        }

        /** One second of a key held with Cubase stopped. */
        std::vector<float> key() { return play ({ harness::noteOn (0, 60, 40) }, 48000); }

        std::string templateId() const { return p.getInstState().liveTemplate; }
        std::string label() const { return p.undoLabel().value_or ("none"); }
    };

    /** The furthest the loudness of a against b, in windows of 10 ms, is from (Volume / 0.8) squared, as a fraction. */
    double offVolume (const std::vector<float>& a, const std::vector<float>& b, const model::Note& shape)
    {
        double worst = 0.0;
        for (std::size_t w = 0; w + 480 <= a.size(); w += 480)
        {
            double x = 0.0, y = 0.0;
            for (std::size_t i = w; i < w + 480; ++i)
            {
                x += (double) a[i] * (double) a[i];
                y += (double) b[i] * (double) b[i];
            }
            const double volume = drawn (shape, LaneId::amp, ((double) w + 240.0) / (double) kBeat) / 0.8;
            worst = y > 0.0 ? std::max (worst, std::abs (std::sqrt (x / y) / (volume * volume) - 1.0)) : 1.0;
        }
        return worst;
    }

    constexpr LaneId kDrawn[] = { LaneId::pitch, LaneId::amp, LaneId::travel, LaneId::tone };

    /** The furthest the recorded note's lanes are from what the key played: the template from `into` beats after key-down. */
    double strays (const model::Note& rec, const model::Note& shape, double into)
    {
        double far = 0.0;
        for (const auto lane : kDrawn)
            for (int i = 0; i <= 400; ++i)
            {
                const double t = i / 400.0;
                far = std::max (far, std::abs (model::evalNodes (model::noteLane (rec, lane), t) - drawn (shape, lane, into + t * rec.l)));
            }
        return far;
    }
}

//==================================================================================================
SL_TEST ("rec", liveTemplateUndo)
{
    section ("the live template: one undo step to pick, one to clear; deleting its note clears it in the same step; Undo and Redo bring both back; a live key follows each");

    auto a = model::mkNote (48, 12, 1.5, "a");
    a.lane (LaneId::amp) = { mkNode (0, 0.2, NodeShape::linear), mkNode (1, 0.8, NodeShape::linear) };
    Rig r (clipWith ({ a, model::mkNote (50, 14, 1, "b") }));
    const auto steps = r.p.historySize();
    const auto plain = r.key();

    const bool picked = r.p.setLiveTemplate ("a"), again = r.p.setLiveTemplate ("a"), nobody = r.p.setLiveTemplate ("nobody");
    check (picked && ! again && ! nobody && r.templateId() == "a" && r.p.getLiveTemplate() != nullptr && r.p.historySize() == steps + 1 && r.label() == "Live template",
           "picking it is one undo step \"Live template\"; the same note again, or a note that is not there, is none");
    const auto shaped = r.key();
    const double follows = offVolume (shaped, plain, a), control = offVolume (plain, plain, a);
    check (follows < 0.04 && control > 0.5, fmt ("a key's loudness follows the note's Volume within %.4f and then holds it (control: without it %.2f off)", follows, control));

    r.p.editClip ("Delete", model::removeNotes (*r.p.getDocument().current(), "a"));
    check (r.templateId().empty() && r.p.historySize() == steps + 2 && r.label() == "Delete" && r.key() == plain,
           "deleting the note clears it in the same undo step, and a key plays as before, bit for bit");
    r.p.undo();
    check (r.templateId() == "a" && r.p.getLiveTemplate() != nullptr && r.key() == shaped, "Undo: the note and the template are back, bit for bit");
    r.p.redo();
    const bool redone = r.templateId().empty() && r.p.getDocument().current()->notes.size() == 1;
    r.p.undo();
    r.p.undo();
    check (redone && r.templateId().empty() && r.p.getDocument().current()->notes.size() == 2 && r.key() == plain, "Redo clears it again; two Undos: the note is there, not picked");
    r.p.redo();
    check (r.templateId() == "a" && r.key() == shaped, "Redo picks it again");

    // an edit of the note keeps it, and a key plays the edit
    model::NotePatch longer;
    longer.l = 0.5;
    r.p.editClip ("Resize", model::updateNotes (*r.p.getDocument().current(), "a", longer));
    auto shorter = a;
    shorter.l = 0.5;
    const double edited = offVolume (r.key(), plain, shorter);
    check (r.templateId() == "a" && edited < 0.12, fmt ("the note made shorter stays the template, and a key follows it within %.4f", edited));

    const auto before = r.p.historySize();
    const bool cleared = r.p.setLiveTemplate ({});
    check (cleared && r.templateId().empty() && r.p.historySize() == before + 1 && r.label() == "Clear live template" && r.key() == plain, "clearing it is one undo step");

    // a clip that replaces everything (a clip preset): the note is gone, so is the template
    r.p.setLiveTemplate ("a");
    r.p.loadClipPreset ("strand-demo");
    const bool gone = r.templateId().empty();
    r.p.undo();
    check (gone && r.templateId() == "a", "a clip preset takes the note away and the template with it; Undo brings both back");
}

SL_TEST ("rec", recTakesTheLiveTemplate)
{
    section ("Rec with a live template: the note takes the lanes the key played: cut, held on after the end, carried over the loop end, under a wheel and the bend");

    const auto shape = templateNote();
    {
        Rig r (clipWith ({ shape }));
        r.p.setLiveTemplate ("t");
        const auto steps = r.p.historySize();
        r.playing = true;
        r.p.setRecArmed (true);
        r.play ({ harness::noteOn (1000, 60, 100), harness::noteOff (25000, 60), harness::noteOn (30000, 62, 100), harness::noteOff (102000, 62),
                  harness::noteOn (372000, 64, 100), harness::noteOff (420000, 64) }, 430080);
        r.p.setRecArmed (false);
        int found = 0, path = 0;
        double worst[4] = {}, late = 0.0;
        for (const auto& n : r.p.getDocument().current()->notes)
        {
            if (n->id == "t")
                continue;
            const int which = n->p < 61 ? 0 : n->p < 63 ? 1 : n->s > 1 ? 2 : 3;   // 1 beat; 3 beats; to the loop end; after it
            worst[which] = strays (*n, shape, which == 3 ? 0.5 : 0.0);
            if (which == 3)
                late = strays (*n, shape, 0.0);
            ++found;
            path += n->sample.travel == model::TravelKind::path && ! n->genOf (LaneId::tone).has_value() ? 1 : 0;
        }
        check (found == 4 && path == 4 && r.p.historySize() == steps + 2 && r.templateId() == "t", fmt ("%d notes in 2 passes, each with Travel along a Path; the template stays", found));
        check (std::max ({ worst[0], worst[1], worst[2], worst[3] }) <= doc::kRecCurveTol,
               fmt ("their lanes are within %.4f (1 beat of 2), %.4f (3 beats), %.4f (to the loop end) and %.4f (after it) of what the key played (0.012)", worst[0], worst[1],
                    worst[2], worst[3]));
        check (late > 0.05, fmt ("control: the piece after the loop end, read from the template's start, would be %.3f off", late));
    }

    {
        Rig r (clipWith ({ shape }));
        r.p.setLiveTemplate ("t");
        r.p.setWheelTarget (0, core::laneIndex (LaneId::amp));
        params::setPlainValue (r.p.getParam (params::P::bendRange), params::index (params::P::bendRange), 7.0f);
        r.playing = true;
        r.p.setRecArmed (true);
        // the key for 3 beats; Mod 1 moves half a beat in, the bend goes up after a beat
        r.play ({ harness::noteOn (2400, 60, 100), harness::controller (14400, 1, 100), harness::pitchBend (26400, 16383), harness::noteOff (74400, 60) }, 96000);
        r.p.setRecArmed (false);
        const model::Note* n = nullptr;
        for (const auto& q : r.p.getDocument().current()->notes)
            if (q->id != "t")
                n = q.get();
        double volume = 1.0, pitch = 1.0, bent = 0.0;
        if (n != nullptr)
        {
            volume = pitch = 0.0;
            for (int i = 0; i <= 600; ++i)
            {
                const double t = i / 600.0, beats = t * n->l;
                const double v = model::evalNodes (model::noteLane (*n, LaneId::amp), t), q = model::evalNodes (model::noteLane (*n, LaneId::pitch), t);
                if (beats < 0.42)   // the curve leaves the old value 30 ms (0.06 beat) before the wheel's move
                    volume = std::max (volume, std::abs (v - drawn (shape, LaneId::amp, beats)));
                else if (beats > 0.51)
                    volume = std::max (volume, std::abs (v - 100.0 / 127.0));
                if (beats < 0.92 || beats > 1.01)
                    pitch = std::max (pitch, std::abs (q - drawn (shape, LaneId::pitch, beats) - (beats > 1.0 ? 7.0 / 24.0 : 0.0)));
                bent = std::max (bent, std::abs (q - drawn (shape, LaneId::pitch, beats)));
            }
        }
        check (volume <= doc::kRecCurveTol, fmt ("Volume is the template's until Mod 1 moves, then the wheel's: within %.4f", volume));
        check (pitch <= doc::kRecCurveTol && bent > 0.28, fmt ("Pitch is the template's curve with the bend added (+7 semitones): within %.4f", pitch));
    }
}

//==================================================================================================
SL_TEST ("state", instKeepsTheLiveTemplate)
{
    section ("INST keeps the live template through a save and a load, and a live key plays the same; a template whose note is gone loads as none");

    int same = 0;
    const std::vector<std::string> ids = { "", "t", "n1k3x", std::string (255, 'x') };
    for (const auto& id : ids)
    {
        state::InstState s, back;
        s.liveTemplate = id;
        const auto bytes = state::encodeInst (s);
        same += state::decodeInst (bytes.data(), bytes.size(), back) && back.liveTemplate == id && state::encodeInst (back) == bytes ? 1 : 0;
    }
    check (same == 4, fmt ("%d of 4 ids come back from an INST record, the bytes the same", same));

    Rig a (clipWith ({ templateNote() })), b (model::newClip (4)), c (model::newClip (4));
    a.p.setLiveTemplate ("t");
    juce::MemoryBlock saved, again;
    a.p.getStateInformation (saved);
    b.p.setStateInformation (saved.getData(), (int) saved.getSize());
    b.p.getStateInformation (again);
    const auto want = a.key(), got = b.key(), bare = c.key();
    check (b.templateId() == "t" && b.p.getLiveTemplate() != nullptr && saved == again, "the project keeps it, and saves the same bytes again");
    check (want == got && want != bare, "a live key in the loaded project plays the same, bit for bit (and not what it plays without a template)");

    auto s = a.p.getInstState();
    s.liveTemplate = "gone";
    a.p.setInstState (s);
    a.p.getStateInformation (saved);
    b.p.setStateInformation (saved.getData(), (int) saved.getSize());
    check (b.templateId().empty() && b.p.getDocument().current()->notes.size() == 1, "a project that names a note it does not hold loads with no template");
}
