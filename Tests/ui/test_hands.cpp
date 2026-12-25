// Kalan's first test round, the mouse in the roll (T1, docs/PLUGIN-PLAN.md 7.14, decisions 2 to 5 and 13 to 21; the "B" rows of its test
// table):
//
// - what is shown is what happens: over a net of points, in every mode, a press and a drag do what spotAt said, and the hint line
//   and the pointer's shape name the same thing;
// - a press on a note's line takes that note, whatever is selected; ends work in every mode, selected or not;
// - a pull on a lane's curve makes one node in one undo step;
// - a double-click: above a note a new note in Build and a node at the pointer in a lane mode; on the note itself nothing that is heard;
// - exactly which notes, chords and tones are asked for, and when;
// - what Backspace takes away; the words; the two buttons; the pictures.

#include <juce_audio_processors/juce_audio_processors.h>

#include "RollRig.h"

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "core/JsCompat.h"
#include "core/Lanes.h"
#include "model/Clip.h"
#include "model/ClipEdit.h"
#include "model/History.h"
#include "model/ModelFixture.h"
#include "model/Node.h"
#include "model/NoteSettings.h"
#include "support/Check.h"
#include "support/FixtureJson.h"
#include "support/TestRegistry.h"
#include "ui/HintBar.h"
#include "ui/MainView.h"
#include "ui/roll/Inspector.h"
#include "ui/roll/RollGeometry.h"
#include "ui/roll/RollGestures.h"
#include "ui/roll/RollSpot.h"
#include "ui/roll/RollView.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using core::LaneId;
    using ui::ThemeId;
    using ui::roll::Mods;
    using ui::roll::PointerShape;
    using ui::roll::RollGestures;
    using ui::roll::Spot;
    using ui::roll::SpotKind;

    /** Every mode, with the four lanes of mode 8. */
    struct ModeCase
    {
        int mode;
        std::optional<LaneId> lane;
        const char* name;
    };

    const ModeCase kModes[] = { { 1, std::nullopt, "Build" },       { 2, LaneId::pitch, "Pitch" },     { 3, LaneId::amp, "Volume" },
                                { 4, LaneId::vib, "Vibrato" },      { 5, LaneId::tone, "Tone" },       { 6, LaneId::formant, "Formant" },
                                { 7, LaneId::hollow, "Hollow" },    { 8, LaneId::travel, "Travel" },   { 8, LaneId::heads, "Heads" },
                                { 8, LaneId::grain, "Grain" },      { 8, LaneId::refresh, "Refresh" }, { 9, LaneId::drive, "Drive" },
                                { 10, LaneId::pan, "Pan" } };

    void setMode (RollGestures& g, const ModeCase& m)
    {
        g.setMode (m.mode);
        if (m.mode == 8)
            g.setSubLane (*m.lane);
    }

    std::shared_ptr<const model::Note> made (const char* id, double p, double s, double l)
    {
        return std::make_shared<const model::Note> (model::mkNote (p, s, l, id));
    }

    /** The same note with three nodes on every lane: a smooth piece, then a bent one. */
    std::shared_ptr<const model::Note> withNodes (const char* id, double p, double s, double l)
    {
        auto n = model::mkNote (p, s, l, id);
        for (auto& lane : n.c)
            lane = { model::mkNode (0.0, 0.3), model::mkNode (0.45, 0.8, model::NodeShape::bend, 0.4), model::mkNode (1.0, 0.45) };
        return std::make_shared<const model::Note> (std::move (n));
    }

    /** Notes that crowd each other: a and b touch, d and e overlap on one row, f and g (a sixteenth) lie on the rows between, and
        h lies under a and b. The slides are the instrument's own (legato). */
    model::Clip crowded()
    {
        model::Clip c = model::newClip (4.0);
        c.notes = { made ("a", 60.0, 1.0, 1.0),      made ("b", 60.0, 2.0, 1.0),  withNodes ("d", 63.0, 1.0, 2.0), made ("e", 63.0, 2.0, 2.0),
                    made ("f", 61.0, 3.5, 1.0),      made ("g", 62.0, 3.25, 0.25), withNodes ("h", 58.0, 1.5, 1.5) };
        return c;
    }

    bool sameNodeAt (const model::Node& a, const model::Node& b) { return fixture::same (a.t, b.t) && fixture::same (a.v, b.v); }

    /** What a drag changed on the pressed note, read from the clip: "" when nothing. */
    std::string changeOf (const model::Clip& before, const model::Clip& after, const std::string& id, bool onNode, int activeK)
    {
        const auto* a = modelfx::findNote (before, id);
        const auto* b = modelfx::findNote (after, id);
        if (a == nullptr || b == nullptr)
            return {};
        const bool s = ! fixture::same (a->s, b->s), l = ! fixture::same (a->l, b->l), p = ! fixture::same (a->p, b->p);
        for (int i = 0; i < core::kNumLanes; ++i)
        {
            const auto &na = a->c[(std::size_t) i], &nb = b->c[(std::size_t) i];
            if (nb.size() == na.size() + 1)
                return "curve " + id;
            if (nb.size() != na.size())
                return "another number of nodes";
            for (std::size_t k = 0; k < na.size(); ++k)
            {
                if (! sameNodeAt (na[k], nb[k]))
                {
                    if (onNode)
                        return "node " + id + " " + std::to_string (k);
                    return (k == 0 ? "start " : k + 1 == na.size() ? "end " : "another node ") + id;
                }
                if (na[k].shape != nb[k].shape || ! fixture::same (na[k].bend, nb[k].bend))
                    return "segment " + id + " " + std::to_string (k);
            }
        }
        if (onNode && (s || l))
            return "node " + id + " " + std::to_string (activeK);
        if (s && l && std::abs (a->s + a->l - b->s - b->l) < 1e-9)
            return "start " + id;
        if (l && ! s)
            return "end " + id;
        if (a->glide != b->glide)
            return "slide " + id;
        if (! fixture::same (a->gc, b->gc))
            return "slide curve " + id;
        if (s || p)
            return "move " + id;
        return {};
    }

    /** A press at (x, y) and a drag, up, down, right and left until something happens; what happened. */
    std::string deedAt (RollRig& rig, double x, double y, double clock)
    {
        auto& g = rig.gestures();
        const auto before = rig.doc.current();
        const int builds = rig.builds;
        g.pointerDown (x, y, {}, clock);
        std::string deed;
        constexpr double ways[][2] = { { 3.0, -12.0 }, { 3.0, 12.0 }, { 70.0, 0.0 }, { -70.0, 0.0 } };
        for (const auto& to : ways)
        {
            g.pointerMove (x + to[0], y + to[1], {});
            const auto st = rig.doc.rollState();
            deed = changeOf (*before, *rig.doc.current(), st.primary, st.activeNode.has_value(), st.activeNode ? st.activeNode->k : -1);
            if (! deed.empty())
                break;
        }
        if (deed.empty())
            deed = g.box() ? "empty" : rig.builds > builds ? "stay " + rig.doc.rollState().primary : "nothing";
        g.pointerUp();
        return deed;
    }

    /** What spotAt promises, in deedAt's words. */
    std::string promiseOf (const Spot& s, int mode)
    {
        switch (s.kind)
        {
            case SpotKind::empty:       return "empty";
            case SpotKind::node:        return "node " + s.id + " " + std::to_string (s.k);
            case SpotKind::slideLength: return "slide " + s.id;
            case SpotKind::slideCurve:  return "slide curve " + s.id;
            case SpotKind::segment:     return "segment " + s.id + " " + std::to_string (s.k);
            case SpotKind::start:       return "start " + s.id;
            case SpotKind::end:         return "end " + s.id;
            case SpotKind::curve:       return "curve " + s.id;
            case SpotKind::line:
            case SpotKind::area:        return (mode == 1 ? "move " : "stay ") + s.id;
            case SpotKind::paint:       return "paint " + s.id;
        }
        return {};
    }

    /** The first word of the hint line and the pointer's shape that belong to a deed. */
    bool wordsFit (const std::string& deed, const std::string& hint, PointerShape shape)
    {
        const auto starts = [] (const std::string& s, const char* w) { return s.rfind (w, 0) == 0; };
        if (deed == "empty")
            return hint.empty() && shape == PointerShape::arrow;
        if (starts (deed, "node "))
            return (starts (hint, "NODE: ") || starts (hint, "FIRST NODE: ") || starts (hint, "LAST NODE: ")) && shape == PointerShape::fourWays;
        if (starts (deed, "slide curve "))
            return starts (hint, "SLIDE: drag up or down") && shape == PointerShape::upDown;
        if (starts (deed, "slide "))
            return starts (hint, "SLIDE: drag sideways") && shape == PointerShape::leftRight;
        if (starts (deed, "segment "))
            return starts (hint, "DIAMOND: ") && shape == PointerShape::upDown;
        if (starts (deed, "start "))
            return starts (hint, "START: ") && shape == PointerShape::leftRight;
        if (starts (deed, "end "))
            return starts (hint, "END: ") && shape == PointerShape::leftRight;
        if (starts (deed, "curve "))
            return starts (hint, "CURVE: ") && shape == PointerShape::cross;
        if (starts (deed, "move "))
            return starts (hint, "NOTE: drag to move it") && shape == PointerShape::hand;
        if (starts (deed, "stay "))
            return starts (hint, "NOTE: click to hear it. ") && shape == PointerShape::arrow;
        return false;
    }

    const model::Note& noteOf (const RollRig& rig, const char* id)
    {
        return *modelfx::findNote (*rig.doc.current(), id);
    }

    /** One note (and one far below it, so that nothing is alone in the clip), no slides. */
    model::Clip oneNote (double s, double l)
    {
        model::Clip c = model::newClip (4.0);
        c.notes = { made ("n", 60.0, s, l), made ("far", 40.0, 0.0, 1.0) };
        return c;
    }

    void noSlides (RollRig& rig)
    {
        rig.gestures().settings().inst.glideMode = core::GlideMode::off;
        rig.gestures().sync();
    }

    std::size_t nodeCount (const RollRig& rig, const char* id, LaneId lane) { return model::noteLane (noteOf (rig, id), lane).size(); }
}

//==================================================================================================
SL_TEST ("ui", handsShownIsDone)
{
    section ("Hands: over a net of points 3 px apart, in every mode, the press and the drag do what spotAt says, and the words and the pointer name it");

    const auto clip = std::make_shared<const model::Clip> (crowded());
    int points = 0, wrong = 0, wrongWords = 0;
    std::map<std::string, int> kinds;   // the first word of every deed, over all modes
    std::string first, firstWords;
    double clock = 1e6;
    for (const auto& m : kModes)
    {
        RollRig rig (*clip);
        auto& g = rig.gestures();
        setMode (g, m);
        g.sync();
        const auto& geo = g.geometry();
        const double x0 = 0.6 * geo.beatWidth(), x1 = 5.0 * geo.beatWidth(), y0 = geo.cy (63.0) - 62.0, y1 = geo.cy (58.0) + 24.0;
        int inMode = 0, bad = 0;
        int turn = 0;
        for (double y = y0; y <= y1; y += 3.0)
        {
            ++turn;
            for (double x = x0; x <= x1; x += 3.0)
            {
                // by turns nothing, one note and three notes are selected
                rig.doc.replace (clip);
                switch (++turn % 3)
                {
                    case 0:  rig.doc.setSelection ({}, std::string()); break;
                    case 1:  rig.doc.setSelection ({ "d" }, std::string ("d")); break;
                    default: rig.doc.setSelection ({ "a", "g", "h" }, std::string ("h")); break;
                }
                rig.doc.setActiveNode (std::nullopt);
                g.sync();
                const Spot spot = g.spotAt (x, y, {});
                const auto want = promiseOf (spot, m.mode);
                const auto hint = g.hintOf (spot);
                const auto shape = g.pointerOf (spot);
                clock += 1000.0;
                const auto got = deedAt (rig, x, y, clock);
                ++points;
                ++inMode;
                ++kinds[got.substr (0, got.find (' '))];
                if (got != want)
                {
                    ++wrong;
                    ++bad;
                    if (first.empty())
                        first = fmt ("%s at (%g, %g): shown \"%s\", done \"%s\"", m.name, x, y, want.c_str(), got.c_str());
                }
                if (! wordsFit (got, hint, shape))
                {
                    ++wrongWords;
                    if (firstWords.empty())
                        firstWords = fmt ("%s at (%g, %g): \"%s\" with the hint \"%s\"", m.name, x, y, got.c_str(), hint.c_str());
                }
            }
        }
        if (bad > 0)
            note (fmt ("%s: %d of %d points do something else than shown", m.name, bad, inMode));
    }
    std::string list;
    for (const auto& [word, n] : kinds)
        list += (list.empty() ? "" : ", ") + word + " " + std::to_string (n);
    note (fmt ("%d points in 13 modes and lanes: %s", points, list.c_str()));
    check (points > 40000, fmt ("the net is whole (%d points, more than 40000)", points));
    check (wrong == 0, fmt ("what is shown is what happens: %d points do something else%s%s", wrong, first.empty() ? "" : "; first: ", first.c_str()));
    check (wrongWords == 0, fmt ("the hint line and the pointer's shape name what happens: %d points do not%s%s", wrongWords,
                                 firstWords.empty() ? "" : "; first: ", firstWords.c_str()));
    bool all = true;
    for (const char* word : { "empty", "node", "slide", "segment", "start", "end", "curve", "move", "stay" })
        all = all && kinds.count (word) > 0 && kinds[word] >= 100;
    check (all, "each of them comes up at least 100 times: empty space, nodes, slides, diamonds, starts, ends, curves, notes that move and that stay");
}

//==================================================================================================
SL_TEST ("ui", handsTheLineWins)
{
    section ("Hands: a press on a note's line takes that note (point 6), 1, 2 and 3 rows from the selected one, touching and overlapping, in every mode");

    struct Case
    {
        const char* name;
        double p, s, l;   // the note pressed; the selected one is C3 from beat 2 to beat 5
    };
    const Case cases[] = { { "1 row above", 61.0, 2.5, 2.0 },  { "2 rows above", 62.0, 2.5, 2.0 }, { "3 rows above", 63.0, 2.5, 2.0 },
                           { "1 row below", 59.0, 2.5, 2.0 },  { "2 rows below", 58.0, 2.5, 2.0 }, { "3 rows below", 57.0, 2.5, 2.0 },
                           { "touching", 60.0, 5.0, 2.0 },     { "inside it on its row", 60.0, 3.0, 1.0 } };
    int presses = 0, right = 0, onDots = 0, oldRuleWrong = 0, heardRight = 0, crossings = 0;
    std::string first;
    double clock = 1e6;
    for (const auto& c : cases)
        for (const auto& m : kModes)
            for (const bool withNodesOnA : { false, true })
            {
                model::Clip clip = model::newClip (4.0);
                clip.notes = { withNodesOnA ? withNodes ("a", 60.0, 2.0, 3.0) : made ("a", 60.0, 2.0, 3.0), made ("b", c.p, c.s, c.l) };
                RollRig rig (clip);
                auto& g = rig.gestures();
                noSlides (rig);
                setMode (g, m);
                const auto& geo = g.geometry();
                const auto& b = noteOf (rig, "b");
                const double left = b.s * geo.beatWidth(), width = b.l * geo.beatWidth();
                for (double x = left + 1.5; x < left + width; x += 7.0)
                    for (const double off : { -0.45, 0.0, 0.45 })
                    {
                        const double y = geo.baseYAt (b, (x - left) / width) + off * geo.rowHeight();
                        rig.doc.setSelection ({ "a" }, std::string ("a"));
                        rig.doc.setActiveNode (std::nullopt);
                        rig.heard.clear();
                        const auto spot = g.spotAt (x, y, {});
                        if (spot.isHandle() && spot.id == "a" && ui::roll::jsHypot (x - spot.at.x, y - spot.at.y) < 7.0)
                        {
                            ++onDots;   // right on a dot of the selected note: that is the dot's
                            continue;
                        }
                        const auto& a = noteOf (rig, "a");
                        const double ta = (x / geo.beatWidth() - a.s) / a.l;
                        if (ta >= 0.0 && ta <= 1.0 && std::abs (geo.baseYAt (a, ta) - y) < std::abs (off) * geo.rowHeight() - 1e-6)
                        {
                            ++crossings;   // the other note's bent line runs through here, and it is nearer
                            continue;
                        }
                        const auto old = geo.hitNote (*rig.doc.current(), rig.doc.rollState(), x, y);
                        oldRuleWrong += old == nullptr || old->id != "b" ? 1 : 0;
                        clock += 1000.0;
                        g.pointerDown (x, y, {}, clock);
                        g.pointerUp();
                        ++presses;
                        const auto st = rig.doc.rollState();
                        const bool ok = st.primary == "b" && st.selected == std::vector<std::string> { "b" };
                        right += ok ? 1 : 0;
                        heardRight += rig.hearing() == "note b, let go" ? 1 : 0;
                        if (! ok && first.empty())
                            first = fmt ("%s in %s at (%g, %g): %s", c.name, m.name, x, y, st.primary.c_str());
                    }
            }
    note (fmt ("%d presses (%d more right on a dot of the selected note); the rule before took another note at %d of them", presses, onDots, oldRuleWrong));
    check (right == presses && presses > 8000, fmt ("%d of %d presses on the line took that note and let go of the other%s%s", right, presses,
                                                    first.empty() ? "" : "; first other: ", first.c_str()));
    check (heardRight == presses, fmt ("each of them was heard once, that note (%d)", heardRight));
    check (oldRuleWrong > 500, fmt ("the same presses under the rule before T1 went wrong at %d of them, so this test can fail", oldRuleWrong));
    check (crossings < 100, fmt ("where the other note's bent line crosses this one and is nearer, that one is taken (%d presses left out)", crossings));
    check (onDots * 10 < presses, fmt ("dots of the selected note take less than a tenth of the line's presses (%d)", onDots));

    // the longer note keeps its own places on the row they share
    model::Clip clip = model::newClip (4.0);
    clip.notes = { made ("long", 60.0, 1.0, 4.0), made ("short", 60.0, 2.0, 1.0) };
    RollRig rig (clip);
    noSlides (rig);
    const auto& geo = rig.gestures().geometry();
    const auto who = [&] (double beat) { return rig.gestures().spotAt (beat * geo.beatWidth(), geo.cy (60.0), {}).id; };
    check (who (1.5) == "long" && who (2.5) == "short" && who (4.0) == "long",
           "a short note over a long one on the same row can be taken, and the long one beside it");
}

//==================================================================================================
SL_TEST ("ui", handsEndsInEveryMode)
{
    section ("Hands: the ends drag in every mode (point 7), selected or not, short notes too; a pull up that is a little askew keeps the length");

    int runs = 0, lengths = 0, starts = 0, askew = 0, labels = 0, bends = 0, bendRuns = 0, drifts = 0;
    std::string first;
    double clock = 1e6;
    for (const auto& m : kModes)
        for (const double l : { 0.25, 0.5, 1.0, 3.0 })
            for (const bool selected : { false, true })
                for (const bool start : { false, true })
                {
                    ++runs;
                    const auto run = [&] (double dx, double dy, RollRig& rig)
                    {
                        auto& g = rig.gestures();
                        noSlides (rig);
                        setMode (g, m);
                        if (selected)
                            rig.doc.setSelection ({ "n" }, std::string ("n"));
                        const auto& geo = g.geometry();
                        const auto n = noteOf (rig, "n");
                        const double x = start ? n.s * geo.beatWidth() + 1.0 : (n.s + n.l) * geo.beatWidth() - 2.0;
                        const double y = start ? geo.startDot (n).y : geo.endDot (n).y;
                        clock += 1000.0;
                        g.pointerDown (x, y, {}, clock);
                        g.pointerMove (x + dx * 0.5, y + dy * 0.5, {});
                        g.pointerMove (x + dx, y + dy, {});
                        g.pointerUp();
                    };
                    const double s = 4.0;
                    RollRig side (oneNote (s, l));
                    run (start ? -64.0 : 64.0, 0.0, side);
                    const auto& a = noteOf (side, "n");
                    const bool okSide = start ? fixture::withinAbs (a.s, s - 1.0, 1e-9) && fixture::withinAbs (a.l, l + 1.0, 1e-9)
                                              : fixture::withinAbs (a.s, s, 1e-9) && fixture::withinAbs (a.l, l + 1.0, 1e-9);
                    (start ? starts : lengths) += okSide ? 1 : 0;
                    labels += side.steps == 1 && (side.labels.back() == (start ? "Move note start" : "Change length") || side.labels.back() == "Move node") ? 1 : 0;
                    if (! okSide && first.empty())
                        first = fmt ("%s, %g beats, %s%s: start %g, length %g", m.name, l, start ? "start" : "end", selected ? ", selected" : "", a.s, a.l);

                    // a hand drifts 3 px on the way: the length changes and no value of any lane does
                    int kept3 = 0;
                    for (const double drift : { -3.0, 3.0 })
                    {
                        RollRig askance (oneNote (s, l));
                        run (start ? -64.0 : 64.0, drift, askance);
                        const auto now = noteOf (askance, "n"), was = noteOf (side, "n");
                        bool same = fixture::same (now.l, was.l);
                        for (std::size_t i = 0; i < now.c.size(); ++i)
                            for (std::size_t k = 0; same && k < now.c[i].size(); ++k)
                                same = now.c[i].size() == 2 && fixture::same (now.c[i][k].v, model::mkNote (60.0, s, l, "n").c[i][k].v);
                        kept3 += same ? 1 : 0;
                        if (! same && first.empty())
                            first = fmt ("%s, %g beats, %s dragged sideways with %g px of drift changes a value", m.name, l, start ? "start" : "end", drift);
                    }
                    drifts += kept3 == 2 ? 1 : 0;

                    RollRig up (oneNote (s, l));
                    run (start ? -7.0 : 7.0, -40.0, up);
                    const auto& b = noteOf (up, "n");
                    const bool kept = fixture::same (b.s, s) && fixture::same (b.l, l);
                    askew += kept ? 1 : 0;
                    if (! kept && first.empty())
                        first = fmt ("%s, %g beats, %s, pulled up: start %g, length %g", m.name, l, start ? "start" : "end", b.s, b.l);
                    if (m.mode <= 2)
                    {
                        ++bendRuns;
                        const auto& nd = model::noteLane (b, LaneId::pitch);
                        bends += fixture::withinAbs ((start ? nd.front() : nd.back()).v, 0.5 + 3.0 / 24.0, 1e-9) ? 1 : 0;
                    }
                }
    check (lengths * 2 == runs, fmt ("%d of %d ends dragged a beat to the right made the note a beat longer%s%s", lengths, runs / 2,
                                     first.empty() ? "" : "; first other: ", first.c_str()));
    check (starts * 2 == runs, fmt ("%d of %d starts dragged a beat to the left started a beat earlier, the end where it was", starts, runs / 2));
    check (labels == runs, fmt ("each of them is one undo step (%d of %d)", labels, runs));
    check (askew == runs, fmt ("pulled up 40 px and 7 px sideways, %d of %d keep their start and length", askew, runs));
    check (drifts == runs, fmt ("dragged 64 px sideways with 3 px up or down, %d of %d change the length and no value%s%s", drifts, runs, first.empty() ? "" : "; first other: ", first.c_str()));
    check (bends == bendRuns && bendRuns == 32, fmt ("in Build and in Pitch the same pull bends that end by 3 semitones (%d of %d)", bends, bendRuns));
}

//==================================================================================================
SL_TEST ("ui", handsPullMakesANode)
{
    section ("Hands: a pull on a lane's curve makes one node in one undo step (point 4); less than 4 px makes none");

    int lanes = 0, still = 0, one = 0, follows = 0, undone = 0, stays = 0, notes = 0;
    std::string first;
    double clock = 1e6;
    for (const auto& m : kModes)
    {
        if (! m.lane)
            continue;
        for (const bool selected : { false, true })
        {
            ++lanes;
            RollRig rig (oneNote (2.0, 4.0));
            auto& g = rig.gestures();
            noSlides (rig);
            setMode (g, m);
            if (selected)
                rig.doc.setSelection ({ "n" }, std::string ("n"));
            const auto& geo = g.geometry();
            const auto n = noteOf (rig, "n");
            const auto clip0 = rig.doc.current();
            const double x = (n.s + n.l * 0.4) * geo.beatWidth();
            const double v0 = model::evalNodes (model::noteLane (n, *m.lane), 0.4);
            const double y = geo.valueY (n, *m.lane, 0.4, v0), dir = v0 > 0.5 ? 1.0 : -1.0;
            const std::size_t count = nodeCount (rig, "n", *m.lane);

            clock += 1000.0;
            g.pointerDown (x, y, {}, clock);
            g.pointerMove (x + 2.0, y + 3.0 * dir, {});
            const bool none = rig.doc.current() == clip0;
            g.pointerUp();
            still += none && rig.steps == 0 && rig.hearing() == "note n, let go" && rig.doc.rollState().primary == "n" ? 1 : 0;

            clock += 1000.0;
            g.pointerDown (x, y, {}, clock);
            g.pointerMove (x, y + 4.5 * dir, {});
            const bool there = nodeCount (rig, "n", *m.lane) == count + 1 && rig.steps == 0;
            g.pointerMove (x + 26.0, y + 20.0 * dir, {});
            const auto& nd = model::noteLane (noteOf (rig, "n"), *m.lane);
            const auto st = rig.doc.rollState();
            const double wantT = 0.4 + 26.0 / (n.l * geo.beatWidth());
            const double wantV = std::clamp (geo.laneValue (n, *m.lane, wantT, y + 20.0 * dir), 0.0, 1.0);
            const bool follow = there && nd.size() == count + 1 && st.activeNode && st.activeNode->k == 1 && fixture::withinAbs (nd[1].t, wantT, 1e-6)
                             && fixture::withinAbs (nd[1].v, wantV, *m.lane == LaneId::pitch ? 0.5 / 24.0 + 1e-9 : 0.05);
            follows += follow ? 1 : 0;
            if (! follow && first.empty())
                first = fmt ("%s: %zu nodes, node 1 at %g, %g; wanted %g, %g", m.name, nd.size(), nd.size() > 1 ? nd[1].t : -1.0, nd.size() > 1 ? nd[1].v : -1.0, wantT, wantV);
            g.pointerUp();
            one += rig.steps == 1 && rig.labels.back() == "Add node" ? 1 : 0;
            (void) rig.undo();
            undone += model::sameClip (*rig.doc.current(), *clip0) ? 1 : 0;

            // not in Freehand, under the Nodes switch, or with Shift or Ctrl
            for (int how = 0; how < 4; ++how)
            {
                ++notes;
                g.settings().free = how == 0;
                g.settings().nodes = how == 1;
                const Mods mods { how == 2, how == 3 };
                rig.doc.replace (clip0);
                rig.doc.setSelection ({ "n" }, std::string ("n"));
                g.sync();
                const bool shown = g.spotAt (x, y, mods).kind == SpotKind::curve;
                const std::size_t steps = rig.labels.size();
                clock += 1000.0;
                g.pointerDown (x, y, mods, clock);
                g.pointerMove (x, y + 20.0 * dir, mods);
                g.pointerUp();
                bool added = false;
                for (std::size_t i = steps; i < rig.labels.size(); ++i)
                    added = added || rig.labels[i] == "Add node";
                stays += ! added && ! shown ? 1 : 0;
            }
            g.settings().free = g.settings().nodes = false;
        }
    }
    check (lanes == 24 && still == lanes, fmt ("in %d of %d lanes a press that moves less than 4 px changes nothing, selects the note and is heard", still, lanes));
    check (follows == lanes, fmt ("in %d of %d a move of 4 px makes a node where the press was, and it follows the pointer%s%s", follows, lanes,
                                  first.empty() ? "" : "; first other: ", first.c_str()));
    check (one == lanes && undone == lanes, fmt ("one undo step \"Add node\" (%d), and Undo takes it back (%d)", one, undone));
    check (stays == notes && notes == 96, fmt ("in Freehand, under Nodes, with Shift and with Ctrl it makes none, and none is shown (%d of %d)", stays, notes));

    // a full lane says so and stays as it is
    model::NodeList full;
    for (int i = 0; i < model::kMaxNodes; ++i)
        full.push_back (model::mkNode ((double) i / (double) (model::kMaxNodes - 1), 0.5, model::NodeShape::linear, 0.0));
    RollRig rig (model::setLaneNodes (oneNote (0.0, 8.0), "n", LaneId::amp, full));
    auto& g = rig.gestures();
    g.geometry().setZoom (400.0, 14.0);
    noSlides (rig);
    g.setMode (3);
    const auto before = rig.doc.current();
    const bool isFull = nodeCount (rig, "n", LaneId::amp) == (std::size_t) model::kMaxNodes;
    const double x = 8.0 * 400.0 * 60.5 / 127.0, y = g.geometry().valueY (noteOf (rig, "n"), LaneId::amp, 60.5 / 127.0, 0.5);
    g.pointerDown (x, y, {}, 1e6);
    for (int i = 1; i <= 5; ++i)
        g.pointerMove (x, y - 5.0 * i, {});
    g.pointerUp();
    check (isFull && rig.doc.current() == before && rig.steps == 0 && rig.toasts.size() == 1 && rig.toasts.back().rfind ("A lane holds at most 128 nodes", 0) == 0,
           fmt ("a lane with 128 nodes says once that it is full and stays as it is (%d toasts, %d undo steps)", (int) rig.toasts.size(), rig.steps));
}

//==================================================================================================
SL_TEST ("ui", handsEndNodesSideways)
{
    section ("Hands: the first and last node dragged sideways keep their value until the hand is 8 px up or down, in every lane mode; under the Nodes "
             "switch the ends work as well");

    int runs = 0, holds = 0, follows = 0, boxed = 0, ends = 0, elsewhere = 0;
    std::string first;
    double clock = 1e6;
    for (const auto& m : kModes)
    {
        if (! m.lane)
            continue;
        for (const bool start : { false, true })
            for (const bool nodesOn : { false, true })
                for (const double drift : { -3.0, 3.0 })
                {
                    ++runs;
                    model::Clip clip = model::newClip (4.0);
                    clip.notes = { withNodes ("n", 60.0, 4.0, 2.0), made ("far", 40.0, 0.0, 1.0) };
                    RollRig rig (clip);
                    auto& g = rig.gestures();
                    noSlides (rig);
                    setMode (g, m);
                    g.settings().nodes = nodesOn;
                    rig.doc.setSelection ({ "n" }, std::string ("n"));
                    g.sync();
                    const auto n = noteOf (rig, "n");
                    const int k = start ? 0 : 2;
                    const auto dot = g.geometry().nodeXY (n, *m.lane, k);
                    const double dir = start ? -1.0 : 1.0, v0 = model::noteLane (n, *m.lane)[(std::size_t) k].v;
                    clock += 1000.0;
                    g.pointerDown (dot.x, dot.y, {}, clock);
                    g.pointerMove (dot.x + 32.0 * dir, dot.y + drift * 0.5, {});
                    g.pointerMove (dot.x + 64.0 * dir, dot.y + drift, {});
                    const auto a = noteOf (rig, "n");
                    const double va = model::noteLane (a, *m.lane)[(std::size_t) k].v;
                    const bool hold = fixture::same (va, v0) && fixture::withinAbs (a.l, 3.0, 1e-9);
                    holds += hold ? 1 : 0;
                    if (! hold && first.empty())
                        first = fmt ("%s, %s: value %g became %g, length %g", m.name, start ? "first" : "last", v0, va, a.l);
                    // now clearly up: the value follows
                    g.pointerMove (dot.x + 64.0 * dir, dot.y - 9.0, {});
                    follows += model::noteLane (noteOf (rig, "n"), *m.lane)[(std::size_t) k].v > v0 + 0.005 ? 1 : 0;
                    g.pointerUp();
                }

        // the ends of a note under the Nodes switch, selected or not; anywhere else on a selected note the node box starts
        for (const bool selected : { false, true })
            for (const bool start : { false, true })
            {
                RollRig rig (oneNote (4.0, 2.0));
                auto& g = rig.gestures();
                noSlides (rig);
                setMode (g, m);
                g.settings().nodes = true;
                rig.doc.setSelection ({ selected ? "n" : "far" }, std::string (selected ? "n" : "far"));
                g.sync();
                const auto& geo = g.geometry();
                const auto n = noteOf (rig, "n");
                const auto dot = start ? geo.startDot (n) : geo.endDot (n);
                const double x = dot.x + (start ? 1.0 : -2.0), dir = start ? -1.0 : 1.0;
                const auto spot = g.spotAt (x, dot.y, {});
                clock += 1000.0;
                g.pointerDown (x, dot.y, {}, clock);
                g.pointerMove (x + 32.0 * dir, dot.y, {});
                g.pointerMove (x + 64.0 * dir, dot.y, {});
                g.pointerUp();
                ++boxed;
                ends += ! spot.box && fixture::withinAbs (noteOf (rig, "n").l, 3.0, 1e-9) && rig.steps == 1 ? 1 : 0;
                const auto middle = g.spotAt ((n.s + n.l * 0.4) * geo.beatWidth(), geo.cy (n.p), {});
                elsewhere += middle.id == "n" && middle.kind == SpotKind::line && middle.box ? 1 : 0;   // (the press has selected it)
            }
    }
    check (runs == 96 && holds == runs, fmt ("64 px sideways with 3 px of drift: %d of %d change the length and keep the value%s%s", holds, runs, first.empty() ? "" : "; first other: ", first.c_str()));
    check (follows == runs, fmt ("9 px up in the same drag: the value follows (%d of %d)", follows, runs));
    check (boxed == 48 && ends == boxed && elsewhere == boxed, fmt ("under the Nodes switch %d of %d ends are dragged, and %d times the node box starts in the note's middle", ends, boxed, elsewhere));
}

//==================================================================================================
SL_TEST ("ui", handsNewNoteAboveANote)
{
    section ("Hands: in Build a double-click one or two rows above a note's line makes a new note on that row, whether the note is selected or not");

    int right = 0, total = 0;
    std::string first;
    for (const int rows : { 1, 2 })
        for (const bool selected : { false, true })
        {
            RollRig rig (oneNote (2.0, 4.0));
            auto& g = rig.gestures();
            noSlides (rig);
            if (selected)
                rig.doc.setSelection ({ "n" }, std::string ("n"));
            g.sync();
            const auto& geo = g.geometry();
            const auto old = rig.doc.current()->notes.front();
            const double x = 3.6 * geo.beatWidth(), y = geo.cy (60.0 + rows);
            const auto spot = g.spotAt (x, y, {});
            const bool said = spot.kind == SpotKind::area && spot.id == "n" && g.hintOf (spot) == "NOTE: drag to move it. Double-click: a new note here";
            g.pointerDown (x, y, {}, 1e6);
            g.pointerUp();
            const bool one = rig.steps == 0 && rig.doc.rollState().primary == "n" && rig.hearing() == "note n, let go";
            g.pointerDown (x, y, {}, 1e6 + 120.0);
            g.pointerUp();
            const auto now = rig.doc.current();
            const auto id = rig.doc.rollState().primary;
            const auto* n = modelfx::findNote (*now, id);
            const bool there = now->notes.size() == 3 && n != nullptr && id != "n" && fixture::same (n->p, 60.0 + rows) && fixture::same (n->s, 3.5) && fixture::same (n->l, 1.0)
                           && rig.steps == 1 && rig.labels.back() == "Add note" && modelfx::findNote (*now, "n") == old.get();
            ++total;
            right += said && one && there ? 1 : 0;
            if (! (said && one && there) && first.empty())
                first = fmt ("%d rows above, selected %d: said %d, first click %d, note made %d (%d notes)", rows, (int) selected, (int) said, (int) one, (int) there, (int) now->notes.size());
        }
    check (right == total && total == 4, fmt ("%d of %d: the first click plays the note below, the second makes a note of 1 beat on the row under the pointer, in one undo step, and the note below stays%s%s",
                                              right, total, first.empty() ? "" : "; first other: ", first.c_str()));

    // Scale lock, in C major: the scale's nearest pitch may be the note below, and a new note never lands on one that sounds there
    struct Locked
    {
        std::vector<double> rows;   // the notes that are there
        double start;               // all of them from here on
        double row;                 // the double-click's
        double want;                // the new note's row (0: none)
    };
    const std::vector<Locked> lockedOnes { { { 60.0 }, 2.0, 61.0, 62.0 },       { { 60.0 }, 2.0, 62.0, 62.0 }, { { 60.0, 62.0 }, 2.0, 61.0, 0.0 },
                                           { { 64.0 }, 2.0, 65.0, 65.0 },       { { 60.0 }, 3.55, 61.0, 62.0 } };   // the last one starts after the grid line where the new one goes
    int placed = 0;
    std::string other;
    for (const auto& one : lockedOnes)
    {
        model::Clip clip = model::newClip (4.0);
        for (std::size_t i = 0; i < one.rows.size(); ++i)
            clip.notes.push_back (made (i == 0 ? "n" : "m", one.rows[i], one.start, 4.0));
        RollRig rig (clip);
        auto& g = rig.gestures();
        g.settings().inst.scaleLock = true;
        g.settings().inst.key = 0;
        g.settings().inst.scale = 1;   // major
        noSlides (rig);
        const double x = 3.7 * g.geometry().beatWidth(), y = g.geometry().cy (one.row);
        const bool band = g.spotAt (x, y, {}).kind == SpotKind::area;
        for (const double t : { 0.0, 120.0 })
        {
            g.pointerDown (x, y, {}, 1e6 + t);
            g.pointerUp();
        }
        const auto now = rig.doc.current();
        const auto* n = modelfx::findNote (*now, rig.doc.rollState().primary);
        const bool none = now->notes.size() == one.rows.size() && rig.steps == 0 && rig.toasts == std::vector<std::string> { "No free note of the scale there" };
        const bool there = now->notes.size() == one.rows.size() + 1 && n != nullptr && fixture::same (n->p, one.want) && fixture::same (n->s, 3.5) && rig.steps == 1 && rig.toasts.empty();
        const bool ok = band && (one.want > 0.0 ? there : none);
        placed += ok ? 1 : 0;
        if (! ok && other.empty())
            other = fmt ("; first other: %d notes from %g up, row %g: in the band %d, now %d notes, the chosen one on %g", (int) one.rows.size(), one.rows.front(), one.row, (int) band,
                         (int) now->notes.size(), n != nullptr ? n->p : 0.0);
    }
    check (placed == 5, fmt ("with Scale lock the new note takes a note of the scale that is free there, and when none is, StrandLock makes none and says so (%d of 5)%s", placed, other.c_str()));

    // on the note's own line a double-click is two clicks: it plays, and nothing is made
    RollRig rig (oneNote (2.0, 4.0));
    auto& g = rig.gestures();
    noSlides (rig);
    for (const double t : { 0.0, 100.0 })
    {
        g.pointerDown (3.6 * g.geometry().beatWidth(), g.geometry().cy (60.0), {}, 1e6 + t);
        g.pointerUp();
    }
    check (rig.steps == 0 && rig.doc.current()->notes.size() == 2 && rig.hearing() == "note n, let go, note n, let go", "on its line two clicks play it twice and make nothing");
}

//==================================================================================================
SL_TEST ("ui", handsTwiceChangesNoSound)
{
    section ("Hands: a note clicked twice on its line or on its curve sounds as before, in every lane mode; the new node lies on the curve, and a drag moves it by the hand's way");

    int total = 0, still = 0, moves = 0, one = 0, heard = 0;
    double worst = 0.0;
    std::string first;
    double clock = 1e6;
    for (const auto& m : kModes)
    {
        if (! m.lane)
            continue;
        for (const bool bent : { false, true })
            for (const bool onCurve : { false, true })
                for (const double t : { 0.2, 0.33, 0.6, 0.85 })
                {
                    model::Clip clip = model::newClip (4.0);
                    clip.notes = { bent ? withNodes ("n", 60.0, 2.0, 8.0) : made ("n", 60.0, 2.0, 8.0), made ("far", 40.0, 0.0, 1.0) };
                    RollRig rig (clip);
                    auto& g = rig.gestures();
                    noSlides (rig);
                    setMode (g, m);
                    const auto& geo = g.geometry();
                    const auto n = noteOf (rig, "n");
                    const auto& lane = model::noteLane (n, *m.lane);
                    const double x = (n.s + n.l * t) * geo.beatWidth();
                    const double y = onCurve ? geo.valueY (n, *m.lane, t, model::evalNodes (lane, t)) + 5.0 : geo.baseYAt (n, t) + 3.0;
                    if (g.spotAt (x, y, {}).isHandle())
                        continue;   // right on a dot: that is the dot's
                    ++total;
                    const auto was = model::sampleNodes (lane, 1001);
                    clock += 1000.0;
                    g.pointerDown (x, y, {}, clock);
                    g.pointerUp();
                    rig.heard.clear();
                    g.pointerDown (x, y, {}, clock + 100.0);
                    const auto st = rig.doc.rollState();
                    const auto after = noteOf (rig, "n");
                    const auto now = model::sampleNodes (model::noteLane (after, *m.lane), 1001);
                    double d = 0.0;
                    for (std::size_t i = 0; i < now.size() && i < was.size(); ++i)
                        d = std::max (d, std::abs ((double) now[i] - (double) was[i]));
                    worst = std::max (worst, d);
                    const bool same = d < 0.003 && st.activeNode && model::noteLane (after, *m.lane).size() > lane.size()
                                   && fixture::withinAbs (model::noteLane (after, *m.lane)[(std::size_t) st.activeNode->k].t, t, 1e-9);
                    still += same ? 1 : 0;
                    if (! same && first.empty())
                        first = fmt ("%s at %g, %s: the curve moved by %.4f", m.name, t, onCurve ? "on the curve" : "on the line", d);
                    if (! st.activeNode)
                    {
                        g.pointerUp();
                        continue;
                    }
                    // the drag that goes on from here (Shift: free of the grid of semitones and of Pan's centre)
                    const int k = st.activeNode->k;
                    const auto from = geo.nodeXY (after, *m.lane, k);
                    const double up = model::noteLane (after, *m.lane)[(std::size_t) k].v < 0.6 ? -8.0 : 8.0;
                    g.pointerMove (x + 6.0, y + up * 0.5, { true, false });
                    g.pointerMove (x + 12.0, y + up, { true, false });
                    const auto to = geo.nodeXY (noteOf (rig, "n"), *m.lane, k);
                    const bool byTheHand = std::abs (to.x - from.x - 12.0) < 0.01 && std::abs (to.y - from.y - up) < 0.6;
                    moves += byTheHand ? 1 : 0;
                    if (! byTheHand && first.empty())
                        first = fmt ("%s at %g: 12, %g moved the node by %g, %g", m.name, t, up, to.x - from.x, to.y - from.y);
                    g.pointerUp();
                    one += rig.steps == 1 && rig.labels.back() == "Add node" ? 1 : 0;
                    heard += rig.hearing().find ("note n") != std::string::npos ? 1 : 0;
                }
    }
    check (total >= 150 && still == total, fmt ("%d of %d double-clicks leave the curve as it was (at most %.4f of the lane away) and put the node there%s%s", still, total, worst,
                                               first.empty() ? "" : "; first other: ", first.c_str()));
    check (moves == total && one == total && heard == total, fmt ("a drag that goes on moves the node by as much as the hand (%d), all of it one undo step (%d), and the note is heard (%d)", moves, one, heard));

    // the small hollow diamond of a smooth stretch that rises lies on the curve too (in Pitch on the note's own line)
    int diamonds = 0;
    double off = 0.0;
    for (const auto lane : { LaneId::pitch, LaneId::amp })
    {
        RollRig up (model::setLaneNodes (oneNote (2.0, 8.0), "n", lane, { model::mkNode (0.0, 0.3), model::mkNode (1.0, 0.8) }));
        auto& on = up.gestures();
        noSlides (up);
        on.setMode (lane == LaneId::pitch ? 2 : 3);
        up.doc.setSelection ({ "n" }, std::string ("n"));
        on.sync();
        const auto at = on.geometry().segXY (noteOf (up, "n"), lane, 0);
        if (! at)
            continue;
        const bool diamond = on.spotAt (at->x, at->y, {}).kind == SpotKind::segment;
        const auto was = model::sampleNodes (model::noteLane (noteOf (up, "n"), lane), 1001);
        for (const double t : { 0.0, 100.0 })
        {
            on.pointerDown (at->x, at->y, {}, 1e6 + t);
            on.pointerUp();
        }
        const auto now = model::sampleNodes (model::noteLane (noteOf (up, "n"), lane), 1001);
        for (std::size_t i = 0; i < now.size() && i < was.size(); ++i)
            off = std::max (off, std::abs ((double) now[i] - (double) was[i]));
        const auto st = up.doc.rollState();
        const auto& nodes = model::noteLane (noteOf (up, "n"), lane);
        diamonds += diamond && nodes.size() > 2 && st.activeNode && fixture::withinAbs (nodes[(std::size_t) st.activeNode->k].t, 0.5, 1e-9) && up.steps == 1
                         && up.labels.back() == "Add node" ? 1 : 0;
    }
    check (diamonds == 2 && off < 0.003, fmt ("a double-click on the hollow diamond of a rising stretch, in Pitch and in Volume, adds a node there (%d of 2) and leaves the curve as it was (at most %.4f of the lane away)", diamonds, off));

    // in the band above the line the node goes where the pointer is, and the hint says so
    RollRig rig (oneNote (2.0, 4.0));
    auto& g = rig.gestures();
    noSlides (rig);
    g.setMode (3);
    const auto& geo = g.geometry();
    const auto n = noteOf (rig, "n");
    double y = 0.0;
    for (double up = 10.0; up < 30.0 && ! (y < 0.0); up += 1.0)
        if (const auto s = g.spotAt (4.0 * geo.beatWidth(), geo.cy (60.0) - up, {}); s.kind == SpotKind::area)
        {
            y = -up;
            check (g.hintOf (s) == "NOTE: click to hear it. Double-click: a node at the pointer", "above the line the hint says where a double-click puts the node");
        }
    const double at = geo.cy (60.0) + y;
    for (const double t : { 0.0, 100.0 })
    {
        g.pointerDown (4.0 * geo.beatWidth(), at, {}, 1e6 + t);
        g.pointerUp();
    }
    const auto& nd = model::noteLane (noteOf (rig, "n"), LaneId::amp);
    check (y < 0.0 && nd.size() == 3 && fixture::withinAbs (nd[1].v, std::clamp (geo.laneValue (n, LaneId::amp, 0.5, at), 0.0, 1.0), 1e-6), "and that is where it goes");

    // a full lane keeps its nodes, says so, and the note is heard
    model::NodeList full;
    for (int i = 0; i < model::kMaxNodes; ++i)
        full.push_back (model::mkNode ((double) i / (double) (model::kMaxNodes - 1), 0.9, model::NodeShape::linear, 0.0));
    RollRig packed (model::setLaneNodes (oneNote (0.0, 8.0), "n", LaneId::amp, full));
    packed.gestures().geometry().setZoom (400.0, 14.0);
    noSlides (packed);
    packed.gestures().setMode (3);
    const auto before = packed.doc.current();
    for (const double t : { 0.0, 100.0 })
    {
        packed.heard.clear();
        packed.gestures().pointerDown (8.0 * 400.0 * 60.5 / 127.0, packed.gestures().geometry().cy (60.0) + 3.0, {}, 1e6 + t);
        packed.gestures().pointerUp();
    }
    const auto again = packed.hearing();
    check (packed.doc.current() == before && packed.steps == 0 && packed.toasts.size() == 1 && again == "note n, let go",
           fmt ("a full lane stays as it is, says so once (%d), and the note is heard again (\"%s\")", (int) packed.toasts.size(), again.c_str()));
}

//==================================================================================================
SL_TEST ("ui", handsAddAndDeleteButtons)
{
    section ("Hands: + Node puts a node on the curve in the widest gap without changing the sound; Delete node takes it away");

    struct Shape
    {
        const char* name;
        model::NodeShape shape;
        double bend;
    };
    double worst = 0.0;
    int right = 0, total = 0;
    for (const auto& s : { Shape { "linear", model::NodeShape::linear, 0.0 }, Shape { "step", model::NodeShape::step, 0.0 },
                           Shape { "bend", model::NodeShape::bend, 0.7 }, Shape { "bend the other way", model::NodeShape::bend, -0.9 },
                           Shape { "smooth", model::NodeShape::smooth, 0.0 } })
        for (const double end : { 0.1, 0.55, 0.95 })
        {
            const model::NodeList nodes { model::mkNode (0.0, 0.4, s.shape, s.bend), model::mkNode (0.7, 0.9, s.shape, s.bend), model::mkNode (1.0, end) };
            RollRig rig (model::setLaneNodes (oneNote (0.0, 4.0), "n", LaneId::amp, nodes));
            auto& g = rig.gestures();
            noSlides (rig);
            g.setMode (3);
            rig.doc.setSelection ({ "n" }, std::string ("n"));
            const auto was = model::sampleNodes (model::noteLane (noteOf (rig, "n"), LaneId::amp), 1001);
            const bool off = g.canDeleteNode();
            g.addNodeInWidestGap();
            const auto& nd = model::noteLane (noteOf (rig, "n"), LaneId::amp);
            const auto now = model::sampleNodes (nd, 1001);
            double d = 0.0;
            for (std::size_t i = 0; i < now.size(); ++i)
                d = std::max (d, std::abs ((double) now[i] - (double) was[i]));
            worst = std::max (worst, d);
            const auto st = rig.doc.rollState();
            const bool placed = st.activeNode && nd.size() >= 4 && fixture::withinAbs (nd[(std::size_t) st.activeNode->k].t, 0.35, 1e-9)
                             && rig.steps == 1 && rig.labels.back() == "Add node" && rig.hearing() == "note n, let go";
            const std::size_t with = nd.size();
            const bool can = g.canDeleteNode();
            g.deleteNode();
            const bool gone = nodeCount (rig, "n", LaneId::amp) == with - 1 && rig.steps == 2 && rig.labels.back() == "Delete node" && ! g.canDeleteNode();
            ++total;
            right += ! off && placed && can && gone ? 1 : 0;
            if (d > 0.003)
                note (fmt ("%s to %g: %zu nodes, the curve moves by %.4f of the lane", s.name, end, with, d));
        }
    check (right == total && total == 15, fmt ("%d of %d: the node is in the middle of the widest gap and selected, one undo step, heard once; Delete node takes it away", right, total));
    check (worst < 0.004, fmt ("the curve stays as it was: at most %.4f of the lane's height away (under 0.004)", worst));

    // in Build it adds a Pitch node and goes to Pitch; with no note selected it says so
    RollRig rig (oneNote (0.0, 4.0));
    auto& g = rig.gestures();
    noSlides (rig);
    g.addNodeInWidestGap();
    const bool says = rig.lastToast() == std::string ("Select a note first") && rig.steps == 0;
    rig.doc.setSelection ({ "n" }, std::string ("n"));
    g.addNodeInWidestGap();
    check (says && rig.doc.rollState().mode == 2 && nodeCount (rig, "n", LaneId::pitch) == 3 && rig.steps == 1,
           "in Build + Node goes to Pitch and adds a Pitch node; with nothing selected it asks for a note");
}

//==================================================================================================
SL_TEST ("ui", handsWhenItSounds)
{
    section ("Hands: exactly which notes, chords and tones are asked for, and when (points 1, 2 and 3)");

    model::Clip clip = model::newClip (4.0);
    clip.notes = { made ("a", 60.0, 0.0, 1.0), made ("b", 64.0, 0.0, 1.0), made ("c", 67.0, 4.0, 2.0) };
    int bad = 0, cases = 0;
    double presses = 1e6;
    const auto run = [&] (const std::string& what, const std::string& want, auto&& deed)
    {
        RollRig rig (clip);
        noSlides (rig);
        presses += 1000.0;
        const auto held = rig.doc.current();   // the note handed on is this version's
        deed (rig, rig.gestures(), *modelfx::findNote (*held, "c"));
        const auto got = rig.hearing();
        ++cases;
        bad += got == want ? 0 : 1;
        check (got == want, what + ": " + (got.empty() ? "nothing" : got) + (got == want ? "" : " (wanted: " + (want.empty() ? std::string ("nothing") : want) + ")"));
    };
    const auto lineX = [] (const RollGestures& g, const model::Note& n) { return (n.s + n.l * 0.5) * g.geometry().beatWidth(); };
    const auto lineY = [] (const RollGestures& g, const model::Note& n) { return g.geometry().cy (n.p); };
    constexpr double row = 14.0, step = 16.0;   // a row and a sixteenth, in pixels

    run ("a click on a note plays it", "note c, let go", [&] (RollRig&, RollGestures& g, const model::Note& c)
    {
        g.pointerDown (lineX (g, c), lineY (g, c), {}, presses);
        g.pointerUp();
    });
    run ("also while the song runs", "note c, let go", [&] (RollRig& r, RollGestures& g, const model::Note& c)
    {
        r.playing = true;
        g.pointerDown (lineX (g, c), lineY (g, c), {}, presses);
        g.pointerUp();
    });
    run ("a drag over three rows plays every row at once", "note c, note c, note c, note c, let go", [&] (RollRig&, RollGestures& g, const model::Note& c)
    {
        const double x = lineX (g, c), y = lineY (g, c);
        g.pointerDown (x, y, {}, presses);
        for (int k = 1; k <= 3; ++k)
            g.pointerMove (x, y - row * k, {});
        g.pointerUp();
    });
    run ("a drag sideways: the first new place waits until 120 ms have passed", "note c", [&] (RollRig& r, RollGestures& g, const model::Note& c)
    {
        const double x = lineX (g, c), y = lineY (g, c);
        g.pointerDown (x, y, {}, presses);
        r.clock = 50.0;
        g.pointerMove (x + step, y, {});
        r.clock = 119.0;
        g.tick();
    });
    run ("then it plays, also when the mouse rests; the next place waits again and is heard at the release",
         "note c, note c, note c, let go", [&] (RollRig& r, RollGestures& g, const model::Note& c)
    {
        const double x = lineX (g, c), y = lineY (g, c);
        g.pointerDown (x, y, {}, presses);
        r.clock = 50.0;
        g.pointerMove (x + step, y, {});
        r.clock = 120.0;
        g.tick();
        g.tick();
        r.clock = 200.0;
        g.pointerMove (x + 2.0 * step, y, {});
        g.pointerMove (x + 3.0 * step, y, {});
        g.pointerUp();
    });
    run ("a slow drag sideways plays every sixteenth", "note c, note c, note c, let go", [&] (RollRig& r, RollGestures& g, const model::Note& c)
    {
        const double x = lineX (g, c), y = lineY (g, c);
        g.pointerDown (x, y, {}, presses);
        for (int k = 1; k <= 2; ++k)
        {
            r.clock = 150.0 * k;
            g.pointerMove (x + step * k, y, {});
        }
        g.pointerUp();
    });
    run ("Ctrl pressed after the drag began plays the chord at once, without a move of the mouse, and once",
         "note c, note c, chord c, let go", [&] (RollRig& r, RollGestures& g, const model::Note& c)
    {
        const double x = lineX (g, c), y = lineY (g, c);
        g.pointerDown (x, y, {}, presses);
        g.pointerMove (x, y - row, {});
        r.keys.ctrl = true;
        g.tick();
        g.tick();
        g.pointerMove (x, y - row, { false, true });
        g.pointerUp();
    });
    run ("while Ctrl stays down every new place plays the chord there; let go, single notes again",
         "note c, note c, chord c, chord c, chord c, note c, let go", [&] (RollRig& r, RollGestures& g, const model::Note& c)
    {
        const double x = lineX (g, c), y = lineY (g, c);
        g.pointerDown (x, y, {}, presses);
        g.pointerMove (x, y - row, {});
        r.keys.ctrl = true;
        g.pointerMove (x, y - row, { false, true });
        g.pointerMove (x, y - 2.0 * row, { false, true });
        r.clock = 500.0;
        g.pointerMove (x + step, y - 2.0 * row, { false, true });
        r.keys.ctrl = false;
        g.tick();
        g.pointerMove (x + step, y - 3.0 * row, {});
        g.pointerUp();
    });
    run ("Ctrl held at the press adds to the selection as before, and plays single notes until it was let go once",
         "note c, note c, chord c, let go", [&] (RollRig& r, RollGestures& g, const model::Note& c)
    {
        const double x = lineX (g, c), y = lineY (g, c);
        r.keys.ctrl = true;
        g.pointerDown (x, y, { false, true }, presses);
        g.tick();
        g.pointerMove (x, y - row, { false, true });
        r.keys.ctrl = false;
        g.tick();
        r.keys.ctrl = true;
        g.tick();
        g.pointerUp();
    });
    run ("an end pulled up plays the pitch it is going to, new at every semitone, and the whole note at the release",
         "note c, tone 68 new, tone 69 new, note c, let go", [&] (RollRig& r, RollGestures& g, const model::Note& c)
    {
        const auto dot = g.geometry().endDot (c);
        g.pointerDown (dot.x, dot.y, {}, presses);
        g.pointerMove (dot.x, dot.y - row, {});
        g.pointerMove (dot.x, dot.y - row - 2.0, {});
        g.pointerMove (dot.x, dot.y - 2.0 * row, {});
        check (fixture::same (r.toneVelocity, c.vel), fmt ("the tone has the note's velocity (%g)", r.toneVelocity));
        g.pointerUp();
    });
    run ("with Shift the tone follows without a new start", "note c, tone 68 new, tone 68.5, tone 69.5, note c, let go", [&] (RollRig&, RollGestures& g, const model::Note& c)
    {
        const auto dot = g.geometry().endDot (c);
        g.pointerDown (dot.x, dot.y, {}, presses);
        g.pointerMove (dot.x, dot.y - row, { true, false });
        g.pointerMove (dot.x, dot.y - 1.5 * row, { true, false });
        g.pointerMove (dot.x, dot.y - 2.5 * row, { true, false });
        g.pointerUp();
    });
    run ("an end dragged sideways only: no tone, the new length at the release", "note c, note c, let go", [&] (RollRig&, RollGestures& g, const model::Note& c)
    {
        const auto dot = g.geometry().endDot (c);
        g.pointerDown (dot.x, dot.y, {}, presses);
        g.pointerMove (dot.x + 64.0, dot.y, {});
        g.pointerUp();
    });
    run ("while the song runs an edit is heard in the song, not once more at the release", "note c, let go", [&] (RollRig& r, RollGestures& g, const model::Note& c)
    {
        r.playing = true;
        const auto dot = g.geometry().endDot (c);
        g.pointerDown (dot.x, dot.y, {}, presses);
        g.pointerMove (dot.x + 64.0, dot.y, {});
        g.pointerUp();
    });
    run ("a node in Volume: the note at the release", "note c, let go", [&] (RollRig&, RollGestures& g, const model::Note& c)
    {
        g.setMode (3);
        const auto at = g.geometry().nodeXY (c, LaneId::amp, 0);
        g.pointerDown (at.x, at.y, {}, presses);
        g.pointerMove (at.x, at.y + 9.0, {});
        g.pointerUp();
    });
    run ("a node in Pitch plays its pitch while it moves", "tone 65 new, tone 64 new, note c, let go", [&] (RollRig&, RollGestures& g, const model::Note& c)
    {
        g.setMode (2);
        const auto at = g.geometry().nodeXY (c, LaneId::pitch, 0);
        g.pointerDown (at.x, at.y, {}, presses);
        g.pointerMove (at.x, at.y + 2.0 * row, {});
        g.pointerMove (at.x, at.y + 3.0 * row, {});
        g.pointerUp();
    });
    run ("a pull in Volume: the note at the press and with its new curve at the release", "note c, note c, let go", [&] (RollRig&, RollGestures& g, const model::Note& c)
    {
        g.setMode (3);
        const double y = g.geometry().valueY (c, LaneId::amp, 0.3, model::evalNodes (model::noteLane (c, LaneId::amp), 0.3));
        g.pointerDown ((c.s + c.l * 0.3) * g.geometry().beatWidth(), y, {}, presses);
        g.pointerMove ((c.s + c.l * 0.3) * g.geometry().beatWidth(), y + 12.0, {});
        g.pointerUp();
    });
    run ("a new note is heard as it is made", "stop, note ", [&] (RollRig& r, RollGestures& g, const model::Note&)
    {
        g.pointerDown (600.0, 300.0, {}, presses);
        g.pointerUp();
        g.pointerDown (600.0, 300.0, {}, presses + 100.0);
        g.pointerUp();
        // its name is the document's: only the shape of the list is checked
        const std::string id = r.doc.rollState().primary;
        const bool whole = r.heard.size() == 3 && r.heard[1] == "note " + id && r.heard[2] == "let go";
        check (whole, "the double-click plays the new note and lets it go");
        r.heard = { "stop", "note " };
    });
    run ("a click on empty space stops what plays on, and so does Escape", "stop, stop", [&] (RollRig&, RollGestures& g, const model::Note&)
    {
        g.pointerDown (600.0, 300.0, {}, presses);
        g.pointerUp();
        g.clearSelection();
    });
    run ("a box and a right-click are silent", "stop", [&] (RollRig&, RollGestures& g, const model::Note& c)
    {
        g.pointerDown (600.0, 300.0, {}, presses);
        g.pointerMove (700.0, 400.0, {});
        g.pointerUp();
        (void) g.contextMenu (lineX (g, c), lineY (g, c), presses + 500.0);
    });
    run ("a deleted node: the note as it is now", "note c, let go", [&] (RollRig& r, RollGestures& g, const model::Note&)
    {
        g.setMode (3);
        r.doc.setSelection ({ "c" }, std::string ("c"));
        g.addNodeInWidestGap();
        r.heard.clear();
        (void) g.deleteChosen();
    });
    run ("a deleted note: silence", "stop", [&] (RollRig& r, RollGestures& g, const model::Note&)
    {
        r.doc.setSelection ({ "c" }, std::string ("c"));
        (void) g.deleteChosen();
    });
    run ("a note in Volume that is dragged stays, says so once, and shows Build once", "note c, let go", [&] (RollRig& r, RollGestures& g, const model::Note& c)
    {
        g.setMode (3);
        const auto before = r.doc.current();
        const double x = lineX (g, c), y = lineY (g, c);
        g.pointerDown (x, y, {}, presses);
        for (int k = 1; k <= 6; ++k)
            g.pointerMove (x + 10.0 * k, y - 10.0 * k, {});
        g.pointerUp();
        check (r.toasts == std::vector<std::string> { "Notes stay put in Volume. Press 1 for Build to move them." } && r.builds == 1 && r.steps == 0
                   && r.doc.current() == before,
               fmt ("one toast (%s), Build pulses once (%d), nothing moved", r.toasts.empty() ? "none" : r.toasts.front().c_str(), r.builds));
    });
    check (bad == 0 && cases == 22, fmt ("%d cases, %d with another list", cases, bad));
}

//==================================================================================================
SL_TEST ("ui", handsWhatBackspaceTakes)
{
    section ("Hands: Backspace takes the picked nodes, else the selected node, else the notes; a note's first and last node stay (point 5)");

    model::Clip clip = model::newClip (4.0);
    clip.notes = { withNodes ("d", 60.0, 1.0, 2.0), withNodes ("h", 66.0, 4.0, 2.0) };
    RollRig rig (clip);
    auto& g = rig.gestures();
    noSlides (rig);
    g.setMode (3);
    const auto pick = [] (const char* id, std::vector<int> ks)
    {
        doc::NodePick p;
        p.id = id;
        for (const int k : ks)
            p.ks.push_back (k);
        return p;
    };

    rig.doc.setSelection ({ "d", "h" }, std::string ("d"));
    rig.doc.setActiveNode (doc::ActiveNode { "d", LaneId::amp, 1, 0 });
    rig.doc.setNodePicks ({ pick ("h", { 0, 1 }) });
    const auto first = g.deleteChosen();
    const bool nodesFirst = first.nodes == 1 && first.notes == 0 && ! first.refused && nodeCount (rig, "h", LaneId::amp) == 2
                         && nodeCount (rig, "d", LaneId::amp) == 3 && rig.steps == 1 && rig.labels.back() == "Delete node";
    check (nodesFirst, "picked nodes go first; of the first node and a middle one only the middle one, in one undo step");

    rig.doc.setActiveNode (doc::ActiveNode { "d", LaneId::amp, 1, 0 });
    const auto second = g.deleteChosen();
    check (second.nodes == 1 && second.notes == 0 && nodeCount (rig, "d", LaneId::amp) == 2 && rig.doc.current()->notes.size() == 2 && rig.steps == 2,
           "then the selected node, and the note stays");

    int refused = 0;
    for (const int k : { 0, 1 })
    {
        rig.doc.setActiveNode (doc::ActiveNode { "d", LaneId::amp, k, 0 });
        rig.toasts.clear();
        const auto r = g.deleteChosen();
        refused += r.refused && ! r.any() && rig.steps == 2 && rig.doc.current()->notes.size() == 2
                           && rig.toasts == std::vector<std::string> { "The first and last nodes stay. To delete the note, click its line first." } ? 1 : 0;
    }
    check (refused == 2, fmt ("the first and the last node stay, nothing else goes, and a toast says why (%d of 2)", refused));

    // a press on the line lets go of the node: the next Backspace takes the note
    const auto& geo = g.geometry();
    const auto d = noteOf (rig, "d");
    g.pointerDown ((d.s + d.l * 0.3) * geo.beatWidth(), geo.baseYAt (d, 0.3), {}, 1e6);
    g.pointerUp();
    const bool letGo = ! rig.doc.rollState().activeNode.has_value() && rig.doc.rollState().primary == "d";
    rig.doc.setSelection ({ "d" }, std::string ("d"));
    const auto third = g.deleteChosen();
    check (letGo && third.notes == 1 && third.nodes == 0 && rig.doc.current()->notes.size() == 1 && rig.steps == 3 && rig.labels.back() == "Delete note",
           "after a press on the note's line it takes the note");
    const auto fourth = g.deleteChosen();
    check (! fourth.any() && ! fourth.refused && rig.steps == 3 && rig.doc.current()->notes.size() == 1, "with nothing selected it takes nothing");

    // notes chosen after a node: Backspace takes what was chosen last
    {
        int lets = 0, ways = 0;
        std::string which;
        for (const char* way : { "Select all", "a box", "Duplicate", "Paste", "a click on the line" })
            for (const bool picked : { false, true })
            {
                RollRig r (clip);
                auto& on = r.gestures();
                noSlides (r);
                on.setMode (3);
                r.doc.setSelection ({ "d" }, std::string ("d"));
                r.doc.setActiveNode (doc::ActiveNode { "d", LaneId::amp, 1, 0 });
                if (picked)
                    r.doc.setNodePicks ({ pick ("d", { 1 }) });
                const std::string w = way;
                const auto& rg = on.geometry();
                if (w == "Select all")
                    on.selectAll();
                else if (w == "a box")
                {
                    on.pointerDown (0.2 * rg.beatWidth(), rg.cy (75.0), {}, 5e6);
                    on.pointerMove (3.0 * rg.beatWidth(), rg.cy (68.0), {});
                    on.pointerMove (7.0 * rg.beatWidth(), rg.cy (55.0), {});
                    on.pointerUp();
                }
                else if (w == "Duplicate")
                    on.duplicateSelection();
                else if (w == "Paste")
                {
                    on.copyNotes();
                    on.pasteNotesAt (8.0);
                }
                else
                {
                    const auto under = noteOf (r, "d");
                    on.pointerDown ((under.s + under.l * 0.3) * rg.beatWidth(), rg.baseYAt (under, 0.3), {}, 5e6);
                    on.pointerUp();
                }
                const auto st = r.doc.rollState();
                const std::size_t chosen = st.selected.size(), had = r.doc.current()->notes.size();
                const bool let = ! st.activeNode && st.pickCount() == 0;
                const auto took = on.deleteChosen();
                const bool ok = let && chosen >= 1 && took.nodes == 0 && took.notes == (int) chosen && r.doc.current()->notes.size() == had - chosen;
                ++ways;
                lets += ok ? 1 : 0;
                if (! ok && which.empty())
                    which = fmt ("%s, %s: %d notes chosen, %d notes and %d nodes gone", way, picked ? "a picked node" : "a selected node", (int) chosen, took.notes, took.nodes);
            }
        check (lets == ways && ways == 10, fmt ("Select all, a box, Duplicate, Paste and a click on the line let go of a node chosen before (%d of %d)%s%s", lets, ways, which.empty() ? "" : "; first other: ", which.c_str()));
    }

    // picked nodes, and then a press on another node: Backspace takes that one; with Shift, or on a picked one, the picks stay
    {
        struct Press
        {
            const char* id;
            int k;
            bool shift;
            int nodesOfD, nodesOfH;   // what Backspace leaves of three nodes each
        };
        const std::vector<Press> presses { { "h", 1, false, 3, 2 }, { "h", 1, true, 2, 3 }, { "d", 1, false, 2, 3 } };
        int as = 0;
        std::string which;
        for (const bool nodes : { false, true })
            for (const auto& one : presses)
            {
                RollRig r (clip);
                auto& on = r.gestures();
                noSlides (r);
                on.setMode (3);
                on.settings().nodes = nodes;
                r.doc.setSelection ({ "d", "h" }, std::string ("d"));
                r.doc.setNodePicks ({ pick ("d", { 0, 1 }) });
                on.sync();
                const auto xy = on.geometry().nodeXY (noteOf (r, one.id), LaneId::amp, one.k);
                on.pointerDown (xy.x, xy.y, { one.shift, false }, 5e6);
                on.pointerUp();
                const auto took = on.deleteChosen();
                const bool ok = took.nodes == 1 && took.notes == 0 && (int) nodeCount (r, "d", LaneId::amp) == one.nodesOfD && (int) nodeCount (r, "h", LaneId::amp) == one.nodesOfH;
                as += ok ? 1 : 0;
                if (! ok && which.empty())
                    which = fmt ("; first other: node %d of %s, Shift %d, Nodes %d: %d nodes gone, d keeps %d, h keeps %d", one.k, one.id, (int) one.shift, (int) nodes, took.nodes,
                                 (int) nodeCount (r, "d", LaneId::amp), (int) nodeCount (r, "h", LaneId::amp));
            }
        check (as == 6, fmt ("a node clicked after others were picked is the one that goes; one of the picked ones, or a click with Shift, leaves the picks (%d of 6)%s", as, which.c_str()));
    }

    // while the button is down nothing is deleted under the mouse
    const auto h = noteOf (rig, "h");
    g.pointerDown ((h.s + h.l * 0.3) * geo.beatWidth(), geo.baseYAt (h, 0.3), {}, 2e6);
    const auto during = g.deleteChosen();
    g.pointerUp();
    check (! during.any() && rig.doc.current()->notes.size() == 1, "a key pressed while the mouse holds a note deletes nothing");

    // in Build a node selected in another mode before is none of its business
    RollRig build (clip);
    noSlides (build);
    build.doc.setSelection ({ "d" }, std::string ("d"));
    build.gestures().setMode (3);
    build.doc.setActiveNode (doc::ActiveNode { "d", LaneId::amp, 1, 0 });
    build.gestures().setMode (1);
    const auto inBuild = build.gestures().deleteChosen();
    check (inBuild.notes == 1 && inBuild.nodes == 0 && build.doc.current()->notes.size() == 1, "in Build, where no nodes show, it takes the note");
}

//==================================================================================================
namespace
{
    void resetUserSettings (StrandLockProcessor& p)
    {
        auto& s = p.getUserSettings();
        s.setTheme (state::Theme::dark);
        s.setUiScalePercent (100);
        s.setKeysDefault (false);
    }

    /** Three notes with room around them: "a" has a middle node on every lane. */
    model::Clip roomy()
    {
        model::Clip c = model::newClip (4.0);
        c.notes = { withNodes ("a", 62.0, 1.0, 4.0), made ("b", 57.0, 5.5, 3.0), made ("c", 66.0, 6.0, 4.0) };
        return c;
    }

    struct EditorRig
    {
        StrandLockProcessor proc;
        std::unique_ptr<StrandLockEditor> editor;

        EditorRig (int width, int height, ThemeId theme = ThemeId::dark, int scale = 100)
        {
            proc.waitForSounds();
            resetUserSettings (proc);
            proc.getUserSettings().setTheme (theme);
            proc.getUserSettings().setUiScalePercent (scale);
            editor = std::make_unique<StrandLockEditor> (proc);
            editor->setLogicalSize (width, height);
            proc.editClip ("Start", roomy());
            view().setFolded (true);
            roll().setMenusShown (false);
            editor->refreshNow();
            roll().setScroll (0.0, geo().cy (62.0) - geo().viewHeight() / 2.0);
            editor->refreshNow();
        }

        ~EditorRig()
        {
            editor.reset();
            resetUserSettings (proc);
        }

        ui::MainView& view() { return editor->getView(); }
        ui::roll::RollView& roll() { return view().getRoll(); }
        const ui::roll::RollGeometry& geo() { return roll().getGeometry(); }
        model::Note noteNow (const char* id) { return *modelfx::findNote (*proc.getDocument().current(), id); }

        juce::Point<float> at (double x, double y)
        {
            const auto v = geo().toView (x, y);
            return { (float) v.x, (float) v.y };
        }

        /** A place on the note's line, t of the way along it. */
        juce::Point<float> onLine (const char* id, double t)
        {
            const auto n = noteNow (id);
            return at ((n.s + n.l * t) * geo().beatWidth(), geo().baseYAt (n, t));
        }

        juce::Point<float> onCurve (const char* id, LaneId lane, double t)
        {
            const auto n = noteNow (id);
            return at ((n.s + n.l * t) * geo().beatWidth(), geo().valueY (n, lane, t, model::evalNodes (model::noteLane (n, lane), t)));
        }

        juce::Point<float> onNode (const char* id, LaneId lane, int k)
        {
            const auto p = geo().nodeXY (noteNow (id), lane, k);
            return at (p.x, p.y);
        }
    };

    double msNow() { return juce::Time::getMillisecondCounterHiRes(); }
}

SL_TEST ("ui", handsAreHeardInTheWindow)
{
    section ("Hands: from the window to the sound: a press, a move, an end, a press beside the notes, and closing the window");

    EditorRig rig (1100, 680);
    auto& p = rig.proc;
    constexpr double sr = 48000.0;
    constexpr int block = 256;
    p.setPlayConfigDetails (0, 2, sr, block);
    p.prepareToPlay (sr, block);
    p.waitForSnapshot();
    juce::AudioBuffer<float> buffer (2, block);
    juce::MidiBuffer midi;
    // renders secs seconds and gives the loudest sample
    const auto level = [&] (double secs)
    {
        float top = 0.0f;
        for (int b = 0; b < (int) std::ceil (secs * sr / block); ++b)
        {
            p.processBlock (buffer, midi);
            midi.clear();
            top = juce::jmax (top, buffer.getMagnitude (0, block));
        }
        return (double) top;
    };
    auto& roll = rig.roll();
    const double row = rig.geo().rowHeight();

    const double before = level (0.2);
    roll.press (rig.onLine ("b", 0.5), {}, 1e6);
    const double pressed = level (0.3);
    roll.release();
    // 3 beats at 120 bpm have ended after 1.5 s, and its release after that
    level (4.0);
    const double over = level (0.2);
    check (before < 1e-5 && pressed > 0.01 && over < 1e-4, fmt ("a click on a note: %.6f before, %.3f while it plays, %.6f once it is over", before, pressed, over));

    // a drag up: heard again at the new pitch
    rig.editor->refreshNow();
    const auto from = rig.onLine ("b", 0.5);
    roll.press (from, {}, 2e6);
    level (3.0);
    level (1.5);
    roll.dragTo (from.translated (0.0f, (float) (-2.0 * row)), {});
    p.waitForSnapshot();
    const double moved = level (0.3);
    check (std::abs (rig.noteNow ("b").p - 59.0) < 1e-9 && moved > 0.01, fmt ("moved to %g: heard there (%.3f)", rig.noteNow ("b").p, moved));

    // a press on empty space stops it within the 20 ms fade
    roll.release();
    roll.press (rig.at (12.0 * rig.geo().beatWidth(), rig.geo().cy (64.0)), {}, 3e6);
    level (0.05);
    const double stopped = level (0.2);
    roll.release();
    check (stopped < 1e-4, fmt ("a press beside the notes: silent 50 ms later (%.6f)", stopped));

    // an end bends: a tone while the mouse is down
    rig.editor->refreshNow();
    const auto b = rig.noteNow ("b");
    const double endX = (b.s + b.l) * rig.geo().beatWidth() - 3.0, endY = rig.geo().baseYAt (b, 1.0);
    roll.press (rig.at (endX, endY), {}, 4e6);
    level (4.5);   // the note that the press played is over
    // the press selected the note, and its row opened above the roll: the place in the window is another one now
    roll.dragTo (rig.at (endX, endY - 3.0 * row), {});
    p.waitForSnapshot();
    level (0.2);
    const double tone = level (2.0);
    const double bent = model::noteLane (rig.noteNow ("b"), LaneId::pitch).back().v;
    check (std::abs (bent - 0.625) < 1e-9 && tone > 0.01, fmt ("the end bent by %.1f semitones: its pitch sounds (%.3f)", (bent - 0.5) * 24.0, tone));

    // closing the window in the middle of the drag: nothing keeps sounding
    rig.editor.reset();
    level (0.05);
    const double closed = level (0.2);
    check (closed < 1e-4, fmt ("the window closed in the middle of the drag: silent 50 ms later (%.6f)", closed));
    p.releaseResources();
}

SL_TEST ("ui", handsWordsFitAt900)
{
    section ("Hands: every hint under the pointer fits the hint line of a window 900 px wide, at 100 % and 200 %");

    for (const int scale : { 100, 200 })
    {
        EditorRig rig (900, 560, ThemeId::dark, scale);
        auto& bar = rig.view().getHintBar();
        int hints = 0, whole = 0, emptyOnes = 0;
        std::string first;
        for (const auto& m : kModes)
        {
            rig.view().setMode (m.mode, 0);
            if (m.mode == 8)
                rig.roll().getGestures().setSubLane (*m.lane);
            rig.editor->refreshNow();
            for (const auto kind : { SpotKind::node, SpotKind::slideLength, SpotKind::slideCurve, SpotKind::segment, SpotKind::start, SpotKind::end,
                                     SpotKind::curve, SpotKind::line, SpotKind::area })
                for (int k = 0; k < 3; ++k)
                    for (const bool link : { false, true })
                    {
                        Spot s;
                        s.kind = kind;
                        s.id = "a";
                        s.k = k;
                        s.link = link;
                        const auto words = juce::String::fromUTF8 (ui::roll::spotHint (s, m.mode, m.lane, 3).c_str());
                        emptyOnes += words.isEmpty() ? 1 : 0;
                        bar.setSpot (words);
                        ++hints;
                        const bool fits = bar.isSpotWhole();
                        whole += fits ? 1 : 0;
                        if (! fits && first.empty())
                            first = words.toStdString();
                    }
        }
        check (hints == 702 && emptyOnes == 0 && whole == hints,
               fmt ("%d %%: %d of %d hints are shown whole beside Try this%s%s", scale, whole, hints, first.empty() ? "" : "; first other: ", first.c_str()));
        bar.setSpot (juce::String::repeatedString ("wide ", 60));
        check (! bar.isSpotWhole(), "a hint that is too long is noticed (the check can fail)");

        // the mode's own line is longer than the window is wide: its start says what is needed
        int starts = 0, lanes = 0;
        for (const auto& m : kModes)
            if (m.lane)
            {
                const auto line = ui::modeHint (m.mode, m.lane, false, false);
                bar.setSpot (line.upToFirstOccurrenceOf ("notes stay put (1 mo", true, false));
                ++lanes;
                starts += line.contains ("pull curve = node") && line.contains ("drag nodes, ends") && line.contains ("notes stay put (1 moves them)") && bar.isSpotWhole() ? 1 : 0;
            }
        check (lanes == 12 && starts == lanes, fmt ("%d %%: in %d of %d lanes the line's start is seen up to: notes stay put (1 moves them)", scale, starts, lanes));
        bar.setSpot ({});
    }
}

SL_TEST ("ui", handsButtonsVisibleAt900)
{
    section ("Hands: + Node and Delete node stand whole in the inspector's row at 900 px, in every mode, with nothing over them");

    int places = 0, right = 0, moved = 0;
    std::string first;
    for (const int scale : { 100, 200 })
        for (const int width : { 900, 1100 })
        {
            EditorRig rig (width, width == 900 ? 560 : 680, ThemeId::dark, scale);
            auto& inspector = rig.view().getInspector();
            auto &add = inspector.getAddNode(), &del = inspector.getDeleteNode();
            rig.editor->refreshNow();
            check (! add.isVisible() && ! del.isVisible(), fmt ("%d px, %d %%: with no note selected they are not there", width, scale));
            juce::Rectangle<int> firstPlace;
            for (const auto& m : kModes)
                for (const int k : { -1, 0, 1 })   // no node, the first, a middle one
                {
                    rig.view().setMode (m.mode, 0);
                    if (m.mode == 8)
                        rig.roll().getGestures().setSubLane (*m.lane);
                    rig.proc.getDocument().setSelection ({ "a" }, std::string ("a"));
                    rig.proc.getDocument().setActiveNode (k >= 0 && m.lane ? std::optional<doc::ActiveNode> (doc::ActiveNode { "a", *m.lane, k, 0 }) : std::nullopt);
                    rig.roll().refresh();
                    rig.editor->refreshNow();
                    ++places;
                    bool ok = inspector.isVisible() && add.isVisible() && del.isVisible() && add.getWidth() >= add.preferredWidth()
                           && del.getWidth() >= del.preferredWidth() && inspector.getLocalBounds().contains (add.getBounds())
                           && inspector.getLocalBounds().contains (del.getBounds()) && ! add.getBounds().intersects (del.getBounds());
                    for (auto* child : inspector.getChildren())
                        if (child->isVisible() && child != &add && child != &del)
                            ok = ok && ! child->getBounds().intersects (add.getBounds()) && ! child->getBounds().intersects (del.getBounds());
                    ok = ok && del.isEnabled() == (k == 1 && m.lane.has_value());
                    right += ok ? 1 : 0;
                    if (firstPlace.isEmpty())
                        firstPlace = add.getBounds();
                    moved += add.getBounds() == firstPlace ? 0 : 1;
                    if (! ok && first.empty())
                        first = fmt ("%d px, %s, node %d: %s and %s in a row of %d px", width, m.name, k, add.getBounds().toString().toRawUTF8(),
                                     del.getBounds().toString().toRawUTF8(), inspector.getWidth());
                }
        }
    check (right == places && places == 156, fmt ("%d of %d: both whole, nothing over them, Delete node works only with a middle node selected%s%s", right, places,
                                                  first.empty() ? "" : "; first other: ", first.c_str()));
    check (moved == 0, "they keep their place whatever else the row shows");

    // they do what they say, in the plug-in
    EditorRig rig (1100, 680);
    rig.proc.getDocument().setSelection ({ "b" }, std::string ("b"));
    rig.editor->refreshNow();
    rig.view().getInspector().getAddNode().onClick();
    rig.editor->refreshNow();
    const bool added = rig.proc.getDocument().rollState().mode == 2 && model::noteLane (rig.noteNow ("b"), LaneId::pitch).size() == 3
                    && rig.view().getInspector().getDeleteNode().isEnabled() && rig.proc.undoLabel() == std::optional<std::string> ("Add node");
    rig.view().getInspector().getDeleteNode().onClick();
    rig.editor->refreshNow();
    check (added && model::noteLane (rig.noteNow ("b"), LaneId::pitch).size() == 2 && ! rig.view().getInspector().getDeleteNode().isEnabled(),
           "from Build + Node goes to Pitch and adds a node, and Delete node takes it away again");
}

SL_TEST ("ui", handsUnderThePointer)
{
    section ("Hands: under the pointer in the plug-in: the hint line, the pointer's shape, the tip after 600 ms, and Build pulses");

    EditorRig rig (1100, 680);
    auto& roll = rig.roll();
    auto& bar = rig.view().getHintBar();
    const auto cursor = [&] { return roll.getCanvas().getMouseCursor(); };
    const auto b = rig.noteNow ("b");
    const auto end = rig.at ((b.s + b.l) * rig.geo().beatWidth() - 3.0, rig.geo().endDot (b).y);

    const auto modeLine = bar.getSpot();
    roll.hoverAt (end, {});
    const bool endWords = bar.getSpot() == "END: drag sideways for the length, up or down to bend it" && cursor() == juce::MouseCursor::LeftRightResizeCursor;
    roll.hoverAt (rig.onLine ("b", 0.5), {});
    const bool noteWords = bar.getSpot().startsWith ("NOTE: ") && cursor() == juce::MouseCursor::DraggingHandCursor
                        && roll.getPaintState().hover.id == "b";
    roll.hoverLeft();
    check (modeLine.isEmpty() && endWords && noteWords && bar.getSpot().isEmpty() && roll.getPaintState().hover.id.empty(),
           "on an end and on a note the hint line and the pointer say so; away from the roll the mode's line is back");

    roll.hoverAt (end, {});
    roll.tick (msNow() + 300.0);
    const bool early = roll.getPaintState().tip.has_value();
    roll.tick (msNow() + 700.0);
    const auto tip = roll.getPaintState().tip;
    roll.hoverAt (end.translated (1.0f, 0.0f), {});
    const bool stays = roll.getPaintState().tip.has_value();
    roll.press (end, {}, 1e6);
    const bool goneAtPress = ! roll.getPaintState().tip.has_value();
    roll.release();
    check (! early && tip && tip->text == "Drag: length, or bend" && stays && goneAtPress,
           fmt ("a tip beside the pointer after 600 ms (\"%s\"), not after 300, and gone at the press", tip ? tip->text.c_str() : "none"));
    roll.hoverAt (rig.onLine ("b", 0.5), {});
    roll.tick (msNow() + 5000.0);
    check (! roll.getPaintState().tip.has_value(), "on a note's middle no tip comes");

    // Shift while the mouse rests: a press would slide now
    rig.proc.getDocument().setSelection ({ "a" }, std::string ("a"));
    rig.editor->refreshNow();
    roll.hoverAt (rig.onLine ("b", 0.5), {});
    roll.hoverMods (juce::ModifierKeys (juce::ModifierKeys::shiftModifier));
    const bool slides = bar.getSpot().startsWith ("SLIDE: click to join") && cursor() == juce::MouseCursor::PointingHandCursor;
    roll.hoverMods ({});
    check (slides && bar.getSpot().startsWith ("NOTE: "), "with Shift held the same note says that a click makes a slide");

    // a note dragged in Volume: the toast, and the Build button pulses
    rig.view().setMode (3, 0);
    rig.editor->refreshNow();

    // a pull: the words are the curve's until the node is there, and then the node's
    {
        const auto place = [&rig] { return rig.onCurve ("c", LaneId::amp, 0.4); };
        roll.hoverAt (place(), {});
        const bool curve = bar.getSpot() == "CURVE: pull here to add a node";
        roll.press (place(), {}, 15e5);
        const bool pressed = bar.getSpot() == "CURVE: pull here to add a node";
        rig.editor->refreshNow();
        const auto from = place();
        roll.dragTo (from.translated (0.0f, 6.0f), {});
        roll.dragTo (from.translated (4.0f, 14.0f), {});
        const auto during = bar.getSpot();
        roll.release();
        check (curve && pressed && during == "NODE: drag it. Backspace or a double-click deletes it", fmt ("while a pulled node is dragged the hint line speaks about the node (\"%s\")", during.toRawUTF8()));
        // and a node made by a double-click, still held
        const auto line = [&rig] { return rig.onLine ("b", 0.4); };
        roll.press (line(), {}, 17e5);
        roll.release();
        rig.editor->refreshNow();
        roll.press (line(), {}, 17e5 + 100.0);
        const auto held = bar.getSpot();
        roll.release();
        check (held.startsWith ("NODE: "), fmt ("and so it does for a node that a double-click has just made (\"%s\")", held.toRawUTF8()));
    }
    const auto from = rig.onLine ("b", 0.5);
    const auto before = rig.proc.getDocument().current();
    roll.press (from, {}, 2e6);
    const bool quiet = ! rig.view().isBuildPulsing();
    roll.dragTo (from.translated (40.0f, 0.0f), {});
    const bool pulses = rig.view().isBuildPulsing();
    roll.release();
    check (quiet && pulses && rig.proc.getDocument().current() == before, "a note dragged in Volume stays where it is, and the Build button pulses");
}

//==================================================================================================
// The pictures, dark and light.

namespace
{
    enum class HandsState { noteBuild, noteVolume, end, node, ghostDot, pulled, tip, buttons };

    juce::Image shootHands (ThemeId theme, HandsState what)
    {
        const bool narrow = what == HandsState::buttons;
        EditorRig rig (narrow ? 900 : 1100, narrow ? 560 : 680, theme);
        auto& roll = rig.roll();
        const bool build = what == HandsState::noteBuild || what == HandsState::end || what == HandsState::tip;
        rig.view().setMode (build ? 1 : 3, 0);
        rig.editor->refreshNow();
        const auto b = rig.noteNow ("b");
        const auto end = rig.at ((b.s + b.l) * rig.geo().beatWidth() - 3.0, rig.geo().endDot (b).y);
        switch (what)
        {
            case HandsState::noteBuild:
            case HandsState::noteVolume: roll.hoverAt (rig.onLine ("a", 0.6), {}); break;
            case HandsState::end:        roll.hoverAt (end, {}); break;
            case HandsState::node:       roll.hoverAt (rig.onNode ("a", LaneId::amp, 1), {}); break;
            case HandsState::ghostDot:   roll.hoverAt (rig.onCurve ("a", LaneId::amp, 0.15), {}); break;
            case HandsState::pulled:
            {
                // the press selects the note, and the row of its settings opens above the roll: the places are worked out again
                roll.press (rig.onCurve ("c", LaneId::amp, 0.4), {}, 1e6);
                const auto c = rig.noteNow ("c");
                const double x = (c.s + c.l * 0.4) * rig.geo().beatWidth(), y = rig.geo().valueY (c, LaneId::amp, 0.4, 0.8);
                rig.editor->refreshNow();
                roll.dragTo (rig.at (x, y + 6.0), {});
                roll.dragTo (rig.at (x + 30.0, y + 14.0), {});
                break;
            }
            case HandsState::tip:
                roll.hoverAt (end, {});
                roll.tick (msNow() + 700.0);
                break;
            case HandsState::buttons:
                rig.proc.getDocument().setSelection ({ "a" }, std::string ("a"));
                rig.proc.getDocument().setActiveNode (doc::ActiveNode { "a", LaneId::amp, 1, 0 });
                break;
        }
        rig.roll().refresh();
        rig.editor->refreshNow();
        const auto image = rig.editor->createComponentSnapshot (rig.editor->getLocalBounds(), true, 1.0f);
        if (roll.getGestures().isDragging())
            roll.release();
        return image;
    }
}

SL_SNAPSHOT (t1_hands_note_build_dark)    { return shootHands (ThemeId::dark, HandsState::noteBuild); }
SL_SNAPSHOT (t1_hands_note_build_light)   { return shootHands (ThemeId::light, HandsState::noteBuild); }
SL_SNAPSHOT (t1_hands_note_volume_dark)   { return shootHands (ThemeId::dark, HandsState::noteVolume); }
SL_SNAPSHOT (t1_hands_note_volume_light)  { return shootHands (ThemeId::light, HandsState::noteVolume); }
SL_SNAPSHOT (t1_hands_end_dark)           { return shootHands (ThemeId::dark, HandsState::end); }
SL_SNAPSHOT (t1_hands_end_light)          { return shootHands (ThemeId::light, HandsState::end); }
SL_SNAPSHOT (t1_hands_node_dark)          { return shootHands (ThemeId::dark, HandsState::node); }
SL_SNAPSHOT (t1_hands_node_light)         { return shootHands (ThemeId::light, HandsState::node); }
SL_SNAPSHOT (t1_hands_ghost_dot_dark)     { return shootHands (ThemeId::dark, HandsState::ghostDot); }
SL_SNAPSHOT (t1_hands_ghost_dot_light)    { return shootHands (ThemeId::light, HandsState::ghostDot); }
SL_SNAPSHOT (t1_hands_pulled_node_dark)   { return shootHands (ThemeId::dark, HandsState::pulled); }
SL_SNAPSHOT (t1_hands_pulled_node_light)  { return shootHands (ThemeId::light, HandsState::pulled); }
SL_SNAPSHOT (t1_hands_tip_dark)           { return shootHands (ThemeId::dark, HandsState::tip); }
SL_SNAPSHOT (t1_hands_tip_light)          { return shootHands (ThemeId::light, HandsState::tip); }
SL_SNAPSHOT (t1_hands_buttons_900_dark)   { return shootHands (ThemeId::dark, HandsState::buttons); }
SL_SNAPSHOT (t1_hands_buttons_900_light)  { return shootHands (ThemeId::light, HandsState::buttons); }
