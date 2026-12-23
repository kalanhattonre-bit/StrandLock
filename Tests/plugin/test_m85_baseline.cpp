// Only on the branch m86-m85-baseline (M8.5's last commit, this test and M85States.h): the states the M8.5 build saves, and the
// hash of what it plays from each. M8.6's Tests/plugin/test_m85_parity.cpp loads the same files and has to play the same samples.

#include "M85States.h"
#include "SongRig.h"

#include "core/Lanes.h"
#include "model/Bank.h"
#include "model/Node.h"
#include "model/Tools.h"
#include "support/Check.h"
#include "support/TestRegistry.h"

#include <cmath>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using core::LaneId;
    using model::NodeShape;

    /** Every lane the shaping stages stand beside, drawn: Tone fully open in places, and closed; Volume, Formant, Hollow, Vibrato. */
    model::Note drawn (double p, double s, double l, const std::string& id, int k)
    {
        auto n = model::mkNote (p, s, l, id);
        const double x = 0.1 * (k % 4);
        n.lane (LaneId::tone) = { model::mkNode (0.0, 1.0, NodeShape::linear), model::mkNode (0.2, 1.0), model::mkNode (0.6, 0.25 + x), model::mkNode (1.0, 0.9) };
        n.lane (LaneId::amp) = { model::mkNode (0.0, 0.5 + x), model::mkNode (0.4, 0.95, NodeShape::linear), model::mkNode (1.0, 0.3) };
        n.lane (LaneId::formant) = { model::mkNode (0.0, 0.5, NodeShape::linear), model::mkNode (0.5, 0.5, NodeShape::linear), model::mkNode (1.0, 0.75 - x) };
        n.lane (LaneId::hollow) = { model::mkNode (0.0, 0.0, NodeShape::linear), model::mkNode (0.7, 0.4 + x) , model::mkNode (1.0, 0.0) };
        n.lane (LaneId::vib) = { model::mkNode (0.0, 0.0), model::mkNode (1.0, 0.3) };
        n.vel = 0.55 + x;
        return n;
    }

    void add (model::Clip& c, model::Note n) { c.notes.push_back (std::make_shared<const model::Note> (std::move (n))); }

    /** Four bars: a slide chain, a long note divided by 12 (Slice), one divided by 7 (Repeat), a pad over the loop point. */
    model::Clip busyClip()
    {
        auto c = model::newClip (4);
        add (c, drawn (60, 0.0, 2.0, "a", 0));
        add (c, drawn (64, 2.0, 1.5, "b", 1));
        add (c, drawn (59, 3.5, 2.5, "c", 2));
        add (c, drawn (55, 5.0, 3.0, "d", 3));
        add (c, drawn (48, 1.0, 9.0, "pad", 1));
        add (c, drawn (67, 8.0, 4.0, "e", 2));
        add (c, drawn (72, 13.0, 4.5, "over", 0));
        c = model::divide (c, "d", 12, model::DivideCurves::slice).clip;
        return model::divide (c, "e", 7, model::DivideCurves::repeat).clip;
    }

    /** Two notes that slide into each other for ever, round a clip of two bars. */
    model::Clip closedChain()
    {
        auto c = model::newClip (2);
        add (c, drawn (52, 0.0, 4.0, "r1", 1));
        add (c, drawn (59, 4.0, 4.0, "r2", 2));
        return c;
    }

    juce::MemoryBlock stateOf (int which)
    {
        StrandLockProcessor p;
        p.waitForSounds();
        const sounds::StarterId sound[] = { sounds::StarterId::sawopen, sounds::StarterId::vowel, sounds::StarterId::pad, sounds::StarterId::beat };
        p.loadStarterSound (sound[which]);
        p.waitForSounds();

        auto ui = p.getUiState();
        ui.gridBeats = 0.0f;
        p.setUiState (ui);
        model::Bank bank = model::bankOf (std::make_shared<const model::Clip> (busyClip()));
        bank.slots[0].name = "Busy";
        bank.slots[1] = { "Round", std::make_shared<const model::Clip> (closedChain()) };
        bank.slots[2] = { "Pieces", std::make_shared<const model::Clip> (model::divide (closedChain(), model::Ids::all(), 16).clip) };
        const bool triggered = which == 0 || which == 2;
        bank.play = triggered ? 1 : 0;
        bank.start = which == 0 ? 1 : 0;
        p.getDocument().replaceBank (bank, which == 3 ? 1 : 0);

        songs::setPlain (p, params::P::engine, which == 0 ? 0.0f : which == 2 ? 2.0f : 1.0f);
        songs::setPlain (p, params::P::lock, which == 3 ? 1.0f : 0.0f);
        songs::setPlain (p, params::P::heads, which == 2 ? 4.0f : 2.0f);
        songs::setPlain (p, params::P::polyphony, which == 1 ? 5.0f : 16.0f);
        songs::setPlain (p, params::P::toneOffset, which == 1 ? -0.15f : 0.0f);
        songs::setPlain (p, params::P::macro7, which == 2 ? 0.4f : 0.5f);
        songs::setPlain (p, params::P::liveLegato, which == 3 ? 1.0f : 0.0f);
        auto s = p.getInstState();
        s.seed = 41 + which;
        p.setInstState (s);
        if (which == 2)
            p.setLiveTemplate ("a");
        return songs::saveOf (p);
    }

    double loudest (const harness::Rendered& r)
    {
        double loud = 0.0;
        for (const float x : r.left)
            loud = juce::jmax (loud, (double) std::abs (x));
        return loud;
    }
}

SL_STATE_FIXTURE (m85_tape) { return stateOf (0); }
SL_STATE_FIXTURE (m85_voice) { return stateOf (1); }
SL_STATE_FIXTURE (m85_cloud) { return stateOf (2); }
SL_STATE_FIXTURE (m85_lock) { return stateOf (3); }

SL_TEST ("state", m85Baseline)
{
    section ("What the M8.5 build saves and plays");
    for (int i = 0; i < 4; ++i)
    {
        const auto blob = stateOf (i);
        for (const double rate : m85::kRates)
        {
            StrandLockProcessor p;
            p.setStateInformation (blob.getData(), (int) blob.getSize());
            const auto again = songs::saveOf (p);
            const auto r = m85::render (p, rate);
            StrandLockProcessor q;
            q.setStateInformation (blob.getData(), (int) blob.getSize());
            const bool twice = m85::hashOf (m85::render (q, rate)) == m85::hashOf (r);
            check (loudest (r) > 0.05 && again == blob && twice,
                   fmt ("M85-BASELINE %s at %.0f: %d bytes, hash %s, loudest %.3f, twice the same %d", m85::kNames[i], rate, (int) blob.getSize(),
                        m85::hashOf (r).c_str(), loudest (r), twice ? 1 : 0));
        }
    }
}
