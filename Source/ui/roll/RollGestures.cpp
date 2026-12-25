#include "RollGestures.h"

#include "InspectorText.h"

#include "core/JsCompat.h"
#include "core/Music.h"
#include "model/Generators.h"
#include "model/LaneFormat.h"
#include "model/Node.h"
#include "model/NoteSettings.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <unordered_map>
#include <utility>

namespace sl::ui::roll
{
    namespace
    {
        // isDouble's kinds of thing: two presses only make a double-click on the same kind
        constexpr int kWhatNode = 0, kWhatSeg = 1, kWhatNote = 2, kWhatEmpty = 3;
        constexpr double kDoubleMs = 320.0, kDoublePixels = 22.0;

        constexpr double kHearEveryMs = 120.0;   // a note dragged sideways starts at most once in this time (7.14 decision 2)
        constexpr double kSideways = 8.0;        // an end goes sideways from here on, however crooked the pull (decision 15)

        // The middle dot of the readouts (U+00B7), written as UTF-8 so the source stays ASCII.
        const std::string kDot = "\xc2\xb7";

        double clampD (double v, double a, double b) noexcept { return v < a ? a : v > b ? b : v; }

        /** The same node, value for value: setLaneNodes keeps every node it does not drop exactly as it was. */
        bool sameNode (const model::Node& a, const model::Node& b) noexcept
        {
            const std::equal_to<double> same {};
            return same (a.t, b.t) && same (a.v, b.v) && a.shape == b.shape && same (a.bend, b.bend);
        }
        std::string num (double v) { return core::jsNumberToString (v); }

        /** Math.sign (x) || 1: the sign, and 1 for 0, -0 and NaN. */
        double signOr1 (double x) noexcept { return x > 0.0 ? 1.0 : x < 0.0 ? -1.0 : 1.0; }

        bool isPitch (const std::optional<core::LaneId>& lane) noexcept { return lane && *lane == core::LaneId::pitch; }

        const model::Note* noteIn (const model::Clip& c, const std::string& id) noexcept
        {
            for (const auto& n : c.notes)
                if (n->id == id)
                    return n.get();
            return nullptr;
        }

        /** The nodes a deletion means: the picked ones, else the selected one, on notes that are selected. */
        std::vector<doc::NodePick> chosenNodes (const doc::RollState& st)
        {
            const auto lane = st.activeLane();
            if (! lane)
                return {};
            if (st.pickCount() > 0)
                return st.picks;
            if (st.activeNode && st.activeNode->lane == *lane && st.isSelected (st.activeNode->id))
            {
                doc::NodePick one;
                one.id = st.activeNode->id;
                one.ks.push_back (st.activeNode->k);
                return { one };
            }
            return {};
        }

        /** The furthest two lists of nodes are from each other, over the whole note. */
        double furthest (const model::NodeList& a, const model::NodeList& b)
        {
            const auto va = model::sampleNodes (a, 513), vb = model::sampleNodes (b, 513);
            double d = 0.0;
            for (std::size_t i = 0; i < va.size() && i < vb.size(); ++i)
                d = std::max (d, std::abs ((double) va[i] - (double) vb[i]));
            return d;
        }

        /** The list with one node more, on its curve at t, and the new node's place; the curve stays as it was. A straight, a
            stepped and a bent piece split exactly. A smooth one takes the shape that comes nearest, and where that would be
            heard (over 0.002 of the lane) it is cut there as Divide cuts it. */
        std::pair<model::NodeList, int> withNodeAt (const model::NodeList& src, double t)
        {
            std::size_t k = 1;
            while (k + 1 < src.size() && src[k].t <= t)
                ++k;
            const model::Node& A = src[k - 1];
            const double v = clampD (model::evalNodes (src, t), 0.0, 1.0);
            const double f = (t - A.t) / std::max (1e-9, src[k].t - A.t);
            const auto split = [&] (model::NodeShape shape, double bendA, double bendB)
            {
                model::NodeList nd = src;
                nd[k - 1].shape = shape;
                nd[k - 1].bend = bendA;
                nd.insert (nd.begin() + (std::ptrdiff_t) k, model::mkNode (t, v, shape, bendB));
                return nd;
            };
            if (A.shape == model::NodeShape::bend)
                return { split (A.shape, A.bend * f, A.bend * (1.0 - f)), (int) k };
            model::NodeList best = split (A.shape, A.bend, 0.0);
            if (A.shape != model::NodeShape::smooth)
                return { best, (int) k };
            double off = furthest (src, best);
            if (auto straight = split (model::NodeShape::linear, 0.0, 0.0); furthest (src, straight) < off)
            {
                off = furthest (src, straight);
                best = std::move (straight);
            }
            if (off <= 0.002)
                return { best, (int) k };
            model::NodeList cut = model::sliceNodes (src, 0.0, t);
            const model::NodeList right = model::sliceNodes (src, t, 1.0);
            if (cut.size() < 2 || right.size() < 2)
                return { best, (int) k };
            for (auto& q : cut)
                q.t *= t;
            cut.pop_back();
            const int at = (int) cut.size();
            for (auto q : right)
            {
                q.t = t + q.t * (1.0 - t);
                cut.push_back (q);
            }
            cut.back().t = 1.0;
            if (cut.size() > (std::size_t) model::kMaxNodes || furthest (src, cut) >= off)
                return { best, (int) k };
            return { cut, at };
        }

        /** Whether the row p is taken for a new note that starts at from, up to the pointer at to (in beats): a note sounds there on it. */
        bool isTaken (const model::Clip& c, double p, double from, double to) noexcept
        {
            return std::any_of (c.notes.begin(), c.notes.end(), [p, from, to] (const model::NotePtr& n)
            {
                return std::abs (n->p - p) < 0.5 && n->s <= to + 1e-9 && n->s + n->l > from + 1e-9;
            });
        }

        std::string fullLane()
        {
            return "A lane holds at most " + std::to_string (model::kMaxNodes) + " nodes, so this one has no room for another";
        }

        /** "1 note", "3 notes". */
        std::string notesText (std::size_t n)
        {
            return std::to_string (n) + (n == 1 ? " note" : " notes");
        }

        /** How many notes of src (in time order) have a copy that starts before the clip's end T when every copy moves
            by off: sl-ui.js duplicateSel keeps those and leaves the others out. A copy starts at max (0, s + off), which
            never falls as s grows, so the copies kept are always the first ones in time order. */
        std::size_t copiesBeforeEnd (const std::vector<model::NotePtr>& src, double off, double T) noexcept
        {
            std::size_t k = 0;
            while (k < src.size() && std::max (0.0, src[k]->s + off) < T)
                ++k;
            return k;
        }

        /** sl-ui.js fmtBeats: '1 beat', '1.5 beats' (to 3 decimals). */
        std::string fmtBeats (double x)
        {
            const double r = core::jsRound (x * 1000.0) / 1000.0;
            return num (r) + (r == 1.0 ? " beat" : " beats");
        }

        /** sl-ui.js beatLabel: 'bar 2 beat 1.5'. */
        std::string beatLabel (double b, int beatsPerBar)
        {
            const double bpb = (double) beatsPerBar;
            const double bar = std::floor (b / bpb) + 1.0, beat = b - std::floor (b / bpb) * bpb + 1.0;
            return "bar " + num (bar) + " beat " + num (core::jsRound (beat * 100.0) / 100.0);
        }

        std::string percent (double x)
        {
            return (x > 0.0 ? "+" : "") + num (core::jsRound (x * 100.0)) + "%";
        }

        //==========================================================================================
        // sl-ui.js sameClip: two clips the same to 7 decimals (what a drag back to its start gives), as JSON.stringify
        // with every number rounded (NaN and the infinities print as null, -0 as 0).

        bool near7 (double a, double b) noexcept
        {
            const bool aNull = ! std::isfinite (a), bNull = ! std::isfinite (b);
            if (aNull || bNull)
                return aNull && bNull;
            const double ra = core::jsRound (a * 1e7) / 1e7, rb = core::jsRound (b * 1e7) / 1e7;
            const bool raNull = ! std::isfinite (ra), rbNull = ! std::isfinite (rb);
            if (raNull || rbNull)
                return raNull && rbNull;
            return ra == rb;
        }

        bool near7 (const std::optional<double>& a, const std::optional<double>& b) noexcept
        {
            return a.has_value() == b.has_value() && (! a || near7 (*a, *b));
        }

        bool nodesNear (const model::NodeList& a, const model::NodeList& b) noexcept
        {
            if (a.size() != b.size())
                return false;
            for (std::size_t i = 0; i < a.size(); ++i)
                if (! near7 (a[i].t, b[i].t) || ! near7 (a[i].v, b[i].v) || a[i].shape != b[i].shape || ! near7 (a[i].bend, b[i].bend))
                    return false;
            return true;
        }

        bool genNear (const std::optional<model::Gen>& a, const std::optional<model::Gen>& b) noexcept
        {
            if (a.has_value() != b.has_value())
                return false;
            if (! a)
                return true;
            return a->kind == b->kind && a->shape == b->shape && a->rate == b->rate && near7 (a->d0, b->d0) && near7 (a->d1, b->d1)
                && near7 (a->warp, b->warp) && a->lockToBeat == b->lockToBeat && near7 (a->amount, b->amount) && near7 (a->smooth, b->smooth)
                && a->perNote == b->perNote && a->seed == b->seed && a->invert == b->invert && a->key == b->key;
        }

        bool sampleNear (const model::NoteSample& a, const model::NoteSample& b) noexcept
        {
            return a.motion == b.motion && a.travel == b.travel && a.start.mode == b.start.mode && near7 (a.start.pos, b.start.pos)
                && near7 (a.start.range, b.start.range) && a.start.seed == b.start.seed && a.tape == b.tape && a.rev == b.rev && a.jump == b.jump
                && a.engine == b.engine && a.lock == b.lock && a.restart == b.restart;
        }

        bool noteNear (const model::Note& a, const model::Note& b) noexcept
        {
            if (a.id != b.id || ! near7 (a.p, b.p) || ! near7 (a.s, b.s) || ! near7 (a.l, b.l) || ! near7 (a.vel, b.vel) || ! near7 (a.glide, b.glide)
                || ! near7 (a.gc, b.gc) || a.glideTo != b.glideTo || ! sampleNear (a.sample, b.sample))
                return false;
            for (int li = 0; li < core::kNumLanes; ++li)
            {
                const auto lane = static_cast<core::LaneId> (li);
                if (! nodesNear (model::noteLane (a, lane), model::noteLane (b, lane)) || ! genNear (a.genOf (lane), b.genOf (lane)))
                    return false;
            }
            return true;
        }

        bool nearlySameClip (const model::Clip& a, const model::Clip& b) noexcept
        {
            if (&a == &b)
                return true;
            if (a.bars != b.bars || a.notes.size() != b.notes.size() || a.beatsPerBar != b.beatsPerBar || ! near7 (a.offsetBeats, b.offsetBeats)
                || a.loop != b.loop || a.tieAcrossLoop != b.tieAcrossLoop)
                return false;
            for (std::size_t i = 0; i < a.notes.size(); ++i)
                if (a.notes[i] != b.notes[i] && ! noteNear (*a.notes[i], *b.notes[i]))
                    return false;
            return true;
        }

        const char* dragLabel (int type) noexcept
        {
            // sl-ui.js DRAG_LABELS, by Drag::Type (a box has none: "Edit")
            static constexpr const char* labels[] = { "Slide length", "Slide curve", "Move node", "Bend segment", "Change length",
                                                      "Move note start", "Draw lane by hand", "Move notes", "Edit", "Move nodes" };
            return type >= 0 && type < 10 ? labels[type] : "Edit";
        }
    }

    //==============================================================================================
    RollGestures::RollGestures (RollHost h)
        : host (std::move (h))
    {
        copyMask.fill (true);
        sync();
    }

    void RollGestures::sync()
    {
        geo.setInst (set.inst);
        geo.setBpm (set.bpm);
        geo.setClip (clip());
    }

    model::NotePtr RollGestures::noteById (const std::string& id) const
    {
        if (id.empty())
            return nullptr;
        const auto c = clip();
        for (const auto& n : c->notes)
            if (n->id == id)
                return n;
        return nullptr;
    }

    model::NotePtr RollGestures::primaryNote() const
    {
        return noteById (roll().primary);
    }

    std::vector<std::string> RollGestures::selectionInTimeOrder() const
    {
        std::vector<std::string> ids;
        for (const auto& n : RollGeometry::selectedNotes (*clip(), roll()))
            ids.push_back (n->id);
        return ids;
    }

    double RollGestures::total() const
    {
        return RollGeometry::totalBeats (*clip());
    }

    double RollGestures::snapR (double b) const
    {
        return set.snap > 0.0 ? core::jsRound (b / set.snap) * set.snap : b;
    }

    double RollGestures::scaleSnap (double p) const
    {
        return set.inst.scaleLock ? core::snapScale (p, set.inst.key, set.inst.scale) : p;
    }

    model::LaneCtx RollGestures::formatCtx (const model::Note* n) const
    {
        return model::formatCtx (set.inst, set.bpm, n);
    }

    bool RollGestures::isDouble (double x, double y, int what, double timeMs)
    {
        const bool d = timeMs - lastTap.t < kDoubleMs && jsHypot (x - lastTap.x, y - lastTap.y) < kDoublePixels && lastTap.what == what;
        lastTap = { d ? 0.0 : timeMs, x, y, what };
        return d;
    }

    bool RollGestures::show (model::Clip c)
    {
        model::EditResult r;
        r.clip = std::move (c);
        return show (std::move (r));
    }

    bool RollGestures::show (model::EditResult r)
    {
        const auto out = host.doc.apply (std::move (r));
        if (out.refused)
            toast (out.message);
        geo.setClip (clip());
        return ! out.refused;
    }

    bool RollGestures::setClipLabelled (model::Clip c, const std::string& label)
    {
        // a cap refused it: its toast stays, and the clip and the history are as they were
        if (! show (std::move (c)))
            return false;
        return host.commit ? host.commit (label) : false;
    }

    void RollGestures::toast (const std::string& text) const
    {
        if (host.toast)
            host.toast (text);
    }

    //==============================================================================================
    // What is heard (T1, plan 7.14 decisions 1 to 5).

    void RollGestures::hearNote (const std::string& id)
    {
        if (id.empty() || ! host.hear.note)
            return;
        host.hear.note (id);
        heard.any = true;
        heard.waits = false;
        heard.tone.reset();
        heard.at = now();
        if (const auto n = noteById (id))
        {
            heard.p = n->p;
            heard.s = n->s;
        }
    }

    void RollGestures::hearEdit (const std::string& id)
    {
        if (host.hear.playing && host.hear.playing())
            return;
        hearNote (id);
    }

    void RollGestures::hearPlace()
    {
        if (! drag)
            return;
        const auto n = noteById (drag->hid);
        if (n == nullptr)
            return;
        if (! heard.chord)
        {
            hearNote (n->id);
            return;
        }
        if (host.hear.chord)
            host.hear.chord (n->id);
        heard.any = true;
        heard.waits = false;
        heard.at = now();
        heard.p = n->p;
        heard.s = n->s;
    }

    void RollGestures::hearMoved (double p, double s)
    {
        const bool row = std::abs (p - heard.p) > 1e-9, place = std::abs (s - heard.s) > 1e-9;
        if (! row && ! place)
            heard.waits = false;   // back where it was heard
        else if (row || now() - heard.at >= kHearEveryMs)
            hearPlace();
        else
            heard.waits = true;   // tick () plays it once the time has passed, wherever the note is then
    }

    bool RollGestures::takeCtrl (bool down)
    {
        if (! down)
        {
            heard.ctrlUp = true;
            heard.chord = false;
            return false;
        }
        if (! heard.ctrlUp || heard.chord)
            return false;
        heard.chord = true;
        return true;
    }

    void RollGestures::tick()
    {
        if (! drag || drag->t != Drag::Type::move)
            return;
        const bool chordNow = host.keys && takeCtrl (host.keys().ctrl);
        if (chordNow || (heard.waits && now() - heard.at >= kHearEveryMs))
            hearPlace();
    }

    void RollGestures::hearTone (double pitch, double velocity, bool shift)
    {
        if (! std::isfinite (pitch) || ! host.hear.tone)
            return;
        if (heard.tone && std::abs (*heard.tone - pitch) < 1e-6)
            return;
        // a new start at every new semitone; with Shift (and between the semitones on a Free grid) the tone follows
        const bool again = ! heard.tone || (! shift && std::abs (core::jsRound (*heard.tone) - core::jsRound (pitch)) > 0.5);
        heard.tone = pitch;
        heard.any = true;
        host.hear.tone (pitch, velocity, again);
    }

    void RollGestures::hearLetGo()
    {
        if (heard.any && host.hear.letGo)
            host.hear.letGo();
        heard = Heard {};
    }

    void RollGestures::hearStop()
    {
        if (host.hear.stop)
            host.hear.stop();
        heard.any = false;
        heard.waits = false;
        heard.tone.reset();
    }

    void RollGestures::showReadout (double x, double y, std::string text)
    {
        shown = Readout { x, y, std::move (text) };
    }

    std::optional<RollGestures::Box> RollGestures::box() const
    {
        if (! drag || drag->t != Drag::Type::box || ! drag->moved)
            return std::nullopt;
        return SelectBox::between (drag->x0, drag->y0, drag->x1, drag->y1);
    }

    bool RollGestures::isNodeBox() const noexcept
    {
        return drag.has_value() && drag->t == Drag::Type::box && drag->nodeBox;
    }

    //==============================================================================================
    // A press: spotAt says what it takes (sl-ui.js rollDown's gestures, in T1's order, 7.14 decision 13).

    void RollGestures::selectForHandle (const model::Note& n, bool add)
    {
        const doc::RollState st = roll();
        if (st.isSelected (n.id))
        {
            if (st.primary != n.id)
                host.doc.setPrimary (n.id);
            return;
        }
        auto ids = add ? st.selected : std::vector<std::string>();
        ids.push_back (n.id);
        host.doc.setSelection (std::move (ids), n.id);
    }

    void RollGestures::pointerDown (double x, double y, Mods mods, double timeMs)
    {
        sync();
        drag.reset();
        heard = Heard {};
        heard.ctrlUp = ! mods.ctrl;
        const model::ClipPtr c = clip();
        const doc::RollState st = roll();
        const auto AL = st.activeLane();
        const model::NotePtr P = primaryNote();
        const bool addMode = set.multi || mods.ctrl;
        const Spot spot = spotAt (x, y, mods);
        const model::NotePtr h = noteById (spot.id);

        const auto begin = [&] (Drag::Type type, const std::string& id)
        {
            Drag d;
            d.t = type;
            d.id = id;
            d.clip0 = clip();
            d.x0 = d.x1 = x;
            d.y0 = d.y1 = y;
            d.shift = mods.shift;
            d.ctrl = mods.ctrl;
            return d;
        };
        // a press that is done already: its note is heard when the button goes up
        const auto done = [&] (const std::string& id)
        {
            Drag d = begin (Drag::Type::stay, id);
            d.editId = id;
            drag = std::move (d);
        };

        // the slide handles
        if (h != nullptr && (spot.kind == SpotKind::slideLength || spot.kind == SpotKind::slideCurve))
        {
            const auto gh = geo.glideHandles (*h);
            selectForHandle (*h, addMode);
            Drag d = begin (spot.kind == SpotKind::slideLength ? Drag::Type::gstart : Drag::Type::gmid, h->id);
            d.c0 = std::isnan (h->gc) || h->gc == 0.0 ? 0.0 : h->gc;
            d.d = gh ? gh->glide.d : 0.0;
            drag = std::move (d);
            return;
        }

        // a node of the active lane
        if (h != nullptr && AL && spot.kind == SpotKind::node)
        {
            const model::Note& n = *h;
            const model::NodeList nd = model::noteLane (n, *AL);
            if (isDouble (x, y, kWhatNode, timeMs))
            {
                if (spot.k > 0 && spot.k < (int) nd.size() - 1)
                {
                    // the picks after the deleted node move down one place, so they stay on the same nodes
                    std::vector<int> moved;
                    if (const auto* pk = st.picksOf (n.id))
                        for (const int q : pk->ks)
                            if (q != spot.k)
                                moved.push_back (q > spot.k ? q - 1 : q);
                    model::NodeList cut = nd;
                    cut.erase (cut.begin() + spot.k);
                    host.doc.setActiveNode (std::nullopt);
                    setClipLabelled (model::setLaneNodes (*c, n.id, *AL, cut), "Delete node");
                    if (! moved.empty())
                        host.doc.setNotePicks (n.id, std::move (moved), (int) nd.size() - 1);
                    done (n.id);
                }
                else
                {
                    toast ("The first and last nodes stay: drag them up or down");
                }
                return;
            }
            // the Nodes switch: a press on one of several picked nodes drags them all together
            const auto* ks = st.picksOf (n.id);
            if (set.nodes && ks != nullptr && ks->has (spot.k) && st.pickCount() > 1)
            {
                Drag d = begin (Drag::Type::nodes, n.id);
                d.lane = *AL;
                d.baseNodes = st.picks;
                d.label = "Move nodes";
                drag = std::move (d);
                return;
            }
            // a plain press on a node that is not among the picked ones lets go of those: Backspace means this one now
            if (! addMode && ! mods.shift && (ks == nullptr || ! ks->has (spot.k)))
                host.doc.setNodePicks ({});
            selectForHandle (n, addMode);
            host.doc.setActiveNode (doc::ActiveNode { n.id, *AL, spot.k, 0 });
            // the node keeps its distance to the pointer, and it moves only once the mouse has moved 3 px
            const Point hp = geo.nodeXY (n, *AL, spot.k);
            Drag d = begin (Drag::Type::node, n.id);
            d.lane = *AL;
            d.k = spot.k;
            d.nodes0 = nd;
            d.label = "Move node";
            d.hasDeadZone = true;
            d.gx = x - hp.x;
            d.gy = y - hp.y;
            drag = std::move (d);
            showReadout (x, y, laneReadout (*AL, nd[(std::size_t) spot.k].v, formatCtx (&n)));
            return;
        }

        // a segment's diamond
        if (h != nullptr && AL && spot.kind == SpotKind::segment)
        {
            selectForHandle (*h, addMode);
            const model::NodeList nd = model::noteLane (*h, *AL);
            const auto k = (std::size_t) spot.k;
            const auto& q = nd[k];
            const bool bent = q.shape == model::NodeShape::bend && std::abs (q.bend) > 1e-3;
            if (isDouble (x, y, kWhatSeg, timeMs))
            {
                // a curved segment straightens; on a straight one the double-click adds a node there, on the curve, which stays as
                // it is: in Pitch the diamond lies on the note's own line, where a person clicks twice to hear the note
                if (! bent)
                {
                    if (! addNodeOnCurve (*h, *AL, x, y))
                        done (h->id);
                    return;
                }
                model::NodeList nn = nd;
                nn[k].shape = model::NodeShape::linear;
                nn[k].bend = 0.0;
                setClipLabelled (model::setLaneNodes (*c, h->id, *AL, nn), "Straighten segment");
                done (h->id);
                return;
            }
            Drag d = begin (Drag::Type::seg, h->id);
            d.lane = *AL;
            d.k = spot.k;
            d.nodes0 = nd;
            d.b0 = q.shape == model::NodeShape::bend ? q.bend : 0.0;
            drag = std::move (d);
            return;
        }

        // Freehand: paint the active lane of the primary note; with no note there, the note under the mouse is selected
        // and painted in the same drag
        if (h != nullptr && AL && spot.kind == SpotKind::paint)
        {
            if (P == nullptr || h->id != P->id)
                host.doc.setSelection ({ h->id }, h->id);
            Drag d = begin (Drag::Type::free, h->id);
            d.lane = *AL;
            for (const float v : model::sampleNodes (model::noteLane (*h, *AL), 97))
                d.arr.push_back ((double) v);
            d.li = -1;
            d.lv = 0.0;
            drag = std::move (d);
            paint (x, y);
            return;
        }

        // a double-click on a note in a lane mode adds a node. On the note's line and on the lane's curve it goes on the curve, so a note
        // clicked twice to hear it again never changes its sound; in the band above the line it goes where the pointer is.
        const auto addNodeHere = [&] (const model::Note& n)
        {
            if (spot.kind == SpotKind::area)
                addNodeAt (n, *AL, x, y);
            else if (! addNodeOnCurve (n, *AL, x, y))
                done (n.id);   // no room for a node: the note is heard again all the same
        };

        // a note
        if (h != nullptr)
        {
            // the Nodes switch: a drag that starts on a selected note (off its nodes) draws the node box, except a
            // double-click on the primary note's line, which adds a node there (as with the switch off)
            if (spot.box && set.nodes && AL && spot.selected && ! set.multi)
            {
                if (isDouble (x, y, kWhatNote, timeMs) && P != nullptr && h->id == P->id)
                {
                    addNodeHere (*h);
                    return;
                }
                Drag d = begin (Drag::Type::box, {});
                d.base = st.selected;
                d.nodeBox = true;
                d.clickNote = h->id;
                d.baseNodes = st.picks;
                drag = std::move (d);
                return;
            }
            // with Shift or Ctrl held, a press on the faint band above a note's line waits: a drag draws a box, a
            // click does what a click on the line does
            if (spot.box)
            {
                Drag d = begin (Drag::Type::box, {});
                d.base = st.selected;
                d.baseNodes = st.picks;
                d.clickId = h->id;
                d.clickLink = spot.link;
                d.clickAdd = addMode;
                drag = std::move (d);
                return;
            }
            if (spot.link && P != nullptr)
            {
                done (linkNotes (*P, *h));
                return;
            }

            // In Build the band above a line is empty space for a double-click: it makes a note on the row it is on, so a note
            // does not take the two rows above it away from a chord. The first click has picked and played the note below.
            if (! AL && spot.kind == SpotKind::area && ! linkArm && isDouble (x, y, kWhatEmpty, timeMs))
            {
                newNoteAt (x, y, mods, true);
                return;
            }

            // On an end or a curve of a selected note, Ctrl or Multi may mean a drag as well as a click that takes the note
            // out of the selection: the release decides
            const bool pulls = spot.kind == SpotKind::start || spot.kind == SpotKind::end || spot.kind == SpotKind::curve;
            const bool waits = pulls && addMode && spot.selected && h->id != st.primary;
            if (! waits && ! pickNote (*h, addMode))
                return;
            if (AL && spot.kind != SpotKind::start && spot.kind != SpotKind::end && isDouble (x, y, kWhatNote, timeMs)
                && P != nullptr && h->id == P->id)
            {
                addNodeHere (*h);
                return;
            }
            if (! waits)
                hearNote (h->id);

            const auto& pitch = model::noteLane (*h, core::LaneId::pitch);
            const double bw = geo.beatWidth();
            if (spot.kind == SpotKind::end)
            {
                // the end keeps its distance to the pointer, as a node does
                Drag d = begin (Drag::Type::end, h->id);
                d.v0 = pitch.back().v;
                d.gx = x - (h->s + h->l) * bw;
                d.label = "Change length";
                d.click = waits;
                drag = std::move (d);
                return;
            }
            if (spot.kind == SpotKind::start)
            {
                Drag d = begin (Drag::Type::start, h->id);
                d.v0 = pitch.front().v;
                d.gx = x - h->s * bw;
                d.endBeat = h->s + h->l;
                d.click = waits;
                drag = std::move (d);
                return;
            }
            if (spot.kind == SpotKind::curve && AL)
            {
                Drag d = begin (Drag::Type::pull, h->id);
                d.lane = *AL;
                d.click = waits;
                drag = std::move (d);
                return;
            }
            if (st.mode != 1)
            {
                Drag d = begin (Drag::Type::stay, h->id);
                d.drags = true;
                drag = std::move (d);
                return;
            }
            const doc::RollState after = roll();
            Drag d = begin (Drag::Type::move, h->id);
            d.b0 = x / bw;
            d.p0 = geo.pitchAt (y);
            d.ids = after.selected;
            for (const auto& id : d.ids)
            {
                const model::Note* n = noteIn (*d.clip0, id);
                d.orig.emplace_back (n != nullptr ? n->s : 0.0, n != nullptr ? n->p : 60.0);
            }
            d.hid = h->id;
            drag = std::move (d);
            return;
        }

        // empty space: a double-click makes a note (Build); a drag draws a box
        if (isDouble (x, y, kWhatEmpty, timeMs))
        {
            if (st.mode != 1)
            {
                toast ("Notes stay put in " + std::string (AL ? core::laneInfo (*AL).name : "this mode") + ". Press 1 for Build to add notes.");
                return;
            }
            newNoteAt (x, y, mods, false);
            return;
        }
        // a box on empty space: it selects notes, or with the Nodes switch (a lane mode, notes selected) picks nodes
        hearStop();
        Drag d = begin (Drag::Type::box, {});
        d.base = st.selected;
        d.nodeBox = set.nodes && AL.has_value() && ! st.selected.empty();
        d.baseNodes = st.picks;
        drag = std::move (d);
    }

    /** A new note on the pointer's row (Build), as long as max (1 beat, grid); the drag that goes on from here drags its end. With Scale
        lock on, one above a note never lands on a note that sounds there already (the scale's nearest pitch may well be the note
        below): it takes the scale's next pitch above the row, and when that is taken as well, no note is made. */
    void RollGestures::newNoteAt (double x, double y, Mods mods, bool aboveANote)
    {
        const double b = x / geo.beatWidth();
        const double s = set.snap > 0.0 ? std::floor (b / set.snap) * set.snap : b;
        if (s >= total())
            return;
        const double row = (double) geo.pitchAt (y);
        double p = scaleSnap (row);
        if (aboveANote && set.inst.scaleLock && isTaken (*clip(), p, s, b))
        {
            p = row + 1.0;
            while (p <= (double) kMaxPitch && ! core::inScale (p, set.inst.key, set.inst.scale))
                p += 1.0;
            if (p > (double) kMaxPitch || isTaken (*clip(), p, s, b))
            {
                toast ("No free note of the scale there");
                return;
            }
        }
        auto r = model::addNote (*clip(), p, std::max (0.0, s), std::min (std::max (1.0, minLen()), total() - s));
        if (r.refused || r.ids.empty())
        {
            toast (host.doc.refusal (r));
            return;
        }
        const std::string id = r.ids.front();
        const auto out = host.doc.apply (std::move (r));
        geo.setClip (clip());
        if (! out.accepted)
        {
            toast (out.message);
            return;
        }
        host.doc.setSelection ({ id }, id);
        hearNote (id);
        Drag d;
        d.t = Drag::Type::end;
        d.id = id;
        d.clip0 = clip();
        d.x0 = d.x1 = x;
        d.y0 = d.y1 = y;
        d.shift = mods.shift;
        d.ctrl = mods.ctrl;
        d.v0 = 0.5;
        d.label = "Add note";
        d.force = true;
        drag = std::move (d);
    }

    //==============================================================================================
    // A move (sl-ui.js rollMove): every step is shown and played, none is an undo step.

    double RollGestures::lengthTo (const model::Note& n0, double endBeat) const
    {
        // the clip end stops it, or (M8.5) one loop while the clip holds notes over the loop end
        return std::max (minLen(), std::min (RollGeometry::longestNote (*drag->clip0, n0.s), snapR (endBeat) - n0.s));
    }

    double RollGestures::startTo (double endBeat, double startBeat) const
    {
        // a note held over the clip end is one loop long at most, and it still starts inside the clip: a note that
        // starts on the clip end or after it never plays
        const double first = RollGeometry::holdsOver (*drag->clip0) ? std::max (0.0, endBeat - total()) : 0.0;
        const double last = std::min (endBeat, total()) - minLen();
        return clampD (snapR (startBeat), first, first > 0.0 ? std::max (first, last) : last);
    }

    double RollGestures::endPitch (const model::Note& n, const model::NodeList& pitch, bool start) const
    {
        return n.p + ((start ? pitch.front().v : pitch.back().v) - 0.5) * 24.0;
    }

    /** An end's drag goes sideways once it is clearly meant: a pull up that is a little askew keeps the length. */
    bool RollGestures::endMoved (double x, double y)
    {
        Drag& d = *drag;
        const double dx = std::abs (x - d.x0), dy = std::abs (y - d.y0);
        if (! d.moved && jsHypot (dx, dy) < 3.0)
            return false;
        d.moved = true;
        d.side = d.side || dx >= kSideways || (dx >= 3.0 && dx >= 2.0 * dy);
        return true;
    }

    void RollGestures::moveEnd (double x, double y, bool shift)
    {
        const model::Note* n0 = noteIn (*drag->clip0, drag->id);
        if (n0 == nullptr || ! endMoved (x, y))
            return;
        const Drag& d = *drag;
        const double l = d.side ? lengthTo (*n0, (x - d.gx) / geo.beatWidth()) : n0->l;
        const bool over = RollGeometry::carriedBeats (*d.clip0, n0->s, l) > 0.0;
        model::NotePatch patch;
        patch.l = l;
        model::Clip next = model::updateNotes (*d.clip0, d.id, patch);
        const auto nd = bendsEnds() ? bendEndNodes (*n0, false, y, d.y0, d.v0, shift) : std::nullopt;
        if (nd)
            next = model::setLaneNodes (next, d.id, core::LaneId::pitch, *nd);
        const auto ctx = formatCtx (n0);
        show (std::move (next));
        showReadout (x, y, "Length " + fmtBeats (l) + (over ? " " + kDot + " holds over the loop end" : std::string())
                               + (nd ? " " + kDot + " end " + laneReadout (core::LaneId::pitch, nd->back().v, ctx) : std::string()));
        hearEnd (*n0, nd, false, shift);
    }

    void RollGestures::moveStart (double x, double y, bool shift)
    {
        const model::Note* n0 = noteIn (*drag->clip0, drag->id);
        if (n0 == nullptr || ! endMoved (x, y))
            return;
        const Drag& d = *drag;
        const double ns = d.side ? startTo (d.endBeat, (x - d.gx) / geo.beatWidth()) : n0->s;
        model::NotePatch patch;
        patch.s = ns;
        patch.l = d.side ? d.endBeat - ns : n0->l;
        model::Clip next = model::updateNotes (*d.clip0, d.id, patch);
        const auto nd = bendsEnds() ? bendEndNodes (*n0, true, y, d.y0, d.v0, shift) : std::nullopt;
        if (nd)
            next = model::setLaneNodes (next, d.id, core::LaneId::pitch, *nd);
        const auto ctx = formatCtx (n0);
        show (std::move (next));
        showReadout (x, y, beatLabel (ns, clip()->beatsPerBar)
                               + (nd ? " " + kDot + " start " + laneReadout (core::LaneId::pitch, nd->front().v, ctx) : std::string()));
        hearEnd (*n0, nd, true, shift);
    }

    bool RollGestures::bendsEnds() const
    {
        const auto st = roll();
        return st.mode == 1 || isPitch (st.activeLane());
    }

    void RollGestures::hearEnd (const model::Note& n0, const std::optional<model::NodeList>& nd, bool start, bool shift)
    {
        // the pitch where the end is going, from the moment it is another one (7.14 decision 4)
        const double was = endPitch (n0, model::noteLane (n0, core::LaneId::pitch), start);
        const double p = nd ? endPitch (n0, *nd, start) : was;
        if (heard.tone || std::abs (p - was) > 1e-6)
            hearTone (p, n0.vel, shift);
    }

    void RollGestures::moveNode (double x, double y, bool shift)
    {
        Drag& d = *drag;
        const model::Note* n = noteIn (*d.clip0, d.id);
        if (n == nullptr)
            return;
        if (! d.moved && d.hasDeadZone && jsHypot (x - d.x0, y - d.y0) < 3.0)
            return;
        const double bw = geo.beatWidth();
        const double nx = x - d.gx, ny = y - d.gy;
        model::NodeList nd = d.nodes0;
        const int k = d.k, last = (int) nd.size() - 1;
        if (k < 0 || k > last)
            return;   // a node a full lane had no room for: nothing to move (fix pass F1)
        const double x0 = n->s * bw, x1 = (n->s + n->l) * bw;
        double t = (nx - x0) / std::max (1.0, x1 - x0);
        t = k == 0 ? 0.0 : k == last ? 1.0 : clampD (t, nd[(std::size_t) k - 1].t + 0.004, nd[(std::size_t) k + 1].t - 0.004);
        double v = clampD (geo.laneValue (*n, d.lane, t, ny), 0.0, 1.0);
        if (d.lane == core::LaneId::pitch && ! shift)
        {
            v = clampD (0.5 + core::jsRound ((v - 0.5) * 24.0) / 24.0, 0.0, 1.0);   // semitones
        }
        else if (d.lane == core::LaneId::travel && n->sample.travel != model::TravelKind::path && ! shift)
        {
            for (const double s : { 0.25, 0.5, 0.75 })   // 1/8x backwards, stopped, 1x forwards
                if (std::abs (v - s) < 0.012)
                    v = s;
        }
        else if (d.lane == core::LaneId::pan && ! shift && std::abs (v - 0.5) < 0.05)
        {
            v = 0.5;   // M8.6: the centre, about 2 px each way
        }
        // The first and the last node are the note's start and end: well sideways they move those too (7.14 decision 15). And the
        // other way round: a drag sideways keeps the node's value until the hand is clearly up or down as well.
        d.side = d.side || ((k == 0 || k == last) && std::abs (x - d.x0) >= kSideways);
        d.upDown = d.upDown || std::abs (y - d.y0) >= kSideways;
        if (d.side && ! d.upDown)
            v = d.nodes0[(std::size_t) k].v;
        nd[(std::size_t) k].t = t;
        nd[(std::size_t) k].v = v;
        const auto ctx = formatCtx (n);

        std::string place;
        model::Clip next = *d.clip0;
        if (d.side)
        {
            model::NotePatch patch;
            if (k == last)
            {
                const double l = lengthTo (*n, nx / bw);
                patch.l = l;
                place = " " + kDot + " length " + fmtBeats (l);
            }
            else
            {
                const double end = n->s + n->l, ns = startTo (end, nx / bw);
                patch.s = ns;
                patch.l = end - ns;
                place = " " + kDot + " " + beatLabel (ns, d.clip0->beatsPerBar);
            }
            next = model::updateNotes (next, d.id, patch);
        }
        const double pitch = n->p + (v - 0.5) * 24.0, velocity = n->vel;
        const bool other = std::abs (v - d.nodes0[(std::size_t) k].v) > 1e-9;
        show (model::setLaneNodes (next, d.id, d.lane, nd));
        d.moved = true;
        showReadout (x, y, laneReadout (d.lane, v, ctx) + place);
        if (d.lane == core::LaneId::pitch && (heard.tone || other))
            hearTone (pitch, velocity, shift);
    }

    void RollGestures::pointerMove (double x, double y, Mods mods)
    {
        if (! drag)
            return;
        sync();
        Drag& d = *drag;
        const double bw = geo.beatWidth();
        const double b = x / bw;
        switch (d.t)
        {
            case Drag::Type::move:
            {
                const bool chordNow = takeCtrl (mods.ctrl);
                const double db = snapR (b - d.b0);
                const int dp = geo.pitchAt (y) - d.p0;
                // a click near the border of two rows must not move the note a row: up and down it takes 3 px too
                if (! d.moved && (std::abs (b - d.b0) * bw > 5.0 || (dp != 0 && std::abs (y - d.y0) >= 3.0)))
                    d.moved = true;
                if (! d.moved)
                {
                    if (chordNow)
                        hearPlace();
                    return;
                }
                model::Clip next = model::editNotes (*d.clip0, model::Ids (d.ids), [&] (model::Note& n, const model::Note&)
                {
                    for (std::size_t i = 0; i < d.ids.size(); ++i)
                    {
                        if (d.ids[i] != n.id)
                            continue;
                        n.p = clampD (scaleSnap (d.orig[i].second + dp), (double) kMinPitch, (double) kMaxPitch);
                        n.s = clampD (d.orig[i].first + db, 0.0, RollGeometry::latestStart (*d.clip0, d.orig[i].first, n.l));
                        break;
                    }
                });
                const model::Note* h = noteIn (next, d.hid);
                const double hp = h != nullptr ? h->p : 0.0, hs = h != nullptr ? h->s : 0.0;
                const bool found = h != nullptr;
                show (std::move (next));
                if (! found)
                    break;
                if (chordNow)
                    hearPlace();
                else
                    hearMoved (hp, hs);
                showReadout (x, y, core::noteName (hp) + " " + kDot + " " + beatLabel (hs, clip()->beatsPerBar));
                break;
            }
            case Drag::Type::end:
                moveEnd (x, y, mods.shift);
                break;
            case Drag::Type::start:
                moveStart (x, y, mods.shift);
                break;
            case Drag::Type::node:
                moveNode (x, y, mods.shift);
                break;
            case Drag::Type::pull:
            {
                // 7.14 decision 17: 4 px make a node where the press was, and it follows the pointer from there
                if (jsHypot (x - d.x0, y - d.y0) < 4.0)
                    break;
                const model::ClipPtr c0 = d.clip0;
                const model::Note* n = noteIn (*c0, d.id);
                const double px = d.x0, py = d.y0;
                d.t = Drag::Type::stay;   // until there is a node: a refused one is not tried again at every move
                if (n == nullptr)
                    break;
                if (model::noteLane (*n, d.lane).size() >= (std::size_t) model::kMaxNodes)
                {
                    toast (fullLane());   // and the lane stays as it is
                    break;
                }
                const Point at = pullPoint (geo, *n, d.lane, px, py);
                addNodeAt (*n, d.lane, px, at.y);
                if (drag->t != Drag::Type::node)
                    break;
                drag->x0 = px;
                drag->y0 = py;
                drag->gx = px - at.x;
                drag->gy = py - at.y;
                moveNode (x, y, mods.shift);
                break;
            }
            case Drag::Type::stay:
                if (d.drags && ! d.moved && jsHypot (x - d.x0, y - d.y0) > 5.0)
                {
                    // 7.14 decision 16, once per drag
                    d.moved = true;
                    const auto lane = roll().activeLane();
                    toast ("Notes stay put in " + std::string (lane ? core::laneInfo (*lane).name : "this mode") + ". Press 1 for Build to move them.");
                    if (host.showBuild)
                        host.showBuild();
                }
                break;
            case Drag::Type::seg:
            {
                model::NodeList nd = d.nodes0;
                const auto k = (std::size_t) d.k;
                const double sgn = signOr1 (nd[k + 1].v - nd[k].v);
                const double bend = clampD (d.b0 + (y - d.y0) / 60.0 * sgn, -1.0, 1.0);
                nd[k].shape = model::NodeShape::bend;
                nd[k].bend = bend;
                show (model::setLaneNodes (*d.clip0, d.id, d.lane, nd));
                d.moved = true;
                showReadout (x, y, "Curve " + percent (bend));
                break;
            }
            case Drag::Type::free:
                paint (x, y);
                break;
            case Drag::Type::gstart:
            {
                const model::Note* n = noteIn (*d.clip0, d.id);
                if (n == nullptr)
                    break;
                const double len = clampD (n->s + n->l - snapR (b), 0.0625, n->l * 0.95);
                model::NotePatch patch;
                patch.glide = std::optional<double> (len);
                show (model::updateNotes (*d.clip0, d.id, patch));
                d.moved = true;
                showReadout (x, y, "Slide " + fmtBeats (len));
                break;
            }
            case Drag::Type::gmid:
            {
                const double gc = clampD (d.c0 + (d.y0 - y) / 60.0 * signOr1 (d.d), -1.0, 1.0);
                model::NotePatch patch;
                patch.gc = gc;
                show (model::updateNotes (*d.clip0, d.id, patch));
                d.moved = true;
                showReadout (x, y, "Slide curve " + percent (gc));
                break;
            }
            case Drag::Type::box:
            {
                d.x1 = x;
                d.y1 = y;
                if (! d.moved && jsHypot (x - d.x0, y - d.y0) > 4.0)
                    d.moved = true;
                // once it has moved, every move selects what the box meets (or picks the nodes inside it)
                if (d.moved)
                    applyBox();
                break;
            }
            case Drag::Type::nodes:
                moveNodes (x, y, mods.shift);
                break;
        }
    }

    void RollGestures::applyBox()
    {
        // sl-ui.js applyBox: the notes whose box meets the box (with the lane band outside Build), or the nodes of the
        // selected notes inside it; Shift adds to what the box started with, Ctrl toggles it
        const Drag& d = *drag;
        const auto b = SelectBox::between (d.x0, d.y0, d.x1, d.y1);
        const model::ClipPtr c = clip();
        const doc::RollState st = roll();
        if (d.nodeBox)
        {
            if (const auto AL = st.activeLane())
                host.doc.setNodePicks (combineNodes (d.baseNodes, nodesInBox (geo, *c, st, *AL, b), d.shift, d.ctrl));
            return;
        }
        auto out = combineNotes (d.base, notesInBox (geo, *c, st.mode != 1, b), d.shift, d.ctrl);
        const bool keepPrimary = ! st.primary.empty() && std::find (out.begin(), out.end(), st.primary) != out.end();
        chooseNotes (std::move (out), keepPrimary ? st.primary : std::string());
    }

    /** Notes chosen as notes (a box, Select all, Duplicate, Paste): a node chosen before is let go, as by a click on a note's
        line, so Backspace takes what was chosen last. */
    void RollGestures::chooseNotes (std::vector<std::string> ids, const std::string& primary)
    {
        host.doc.setSelection (std::move (ids), primary);
        host.doc.setActiveNode (std::nullopt);
        host.doc.setNodePicks ({});
    }

    void RollGestures::moveNodes (double x, double y, bool shift)
    {
        // sl-ui.js rollMove 'nodes': every picked node moves by the same amount, up and down in the lane's units and
        // sideways in time; a node never passes one that stays put, and a note's first and last nodes keep their time
        Drag& d = *drag;
        const double bw = geo.beatWidth();
        const double dB = (x - d.x0) / bw, dyPx = d.y0 - y;
        double dv = d.lane == core::LaneId::pitch ? dyPx / geo.rowHeight() / 24.0 : dyPx / geo.laneHeight();
        if (d.lane == core::LaneId::pitch && ! shift)
            dv = core::jsRound (dv * 24.0) / 24.0;
        std::map<std::string, model::NodeList> moved;
        const model::Note* shownNote = nullptr;
        double shownV = 0.0;
        for (const auto& pk : d.baseNodes)
        {
            const model::Note* n = noteIn (*d.clip0, pk.id);
            if (n == nullptr)
                continue;
            const model::NodeList& src = model::noteLane (*n, d.lane);
            const int last = (int) src.size() - 1;
            model::NodeList nd = src;
            std::vector<int> moving;
            for (const int k : pk.ks)
                if (k > 0 && k < last)
                    moving.push_back (k);
            const auto isMoving = [&moving] (int k) { return std::find (moving.begin(), moving.end(), k) != moving.end(); };
            double lo = -std::numeric_limits<double>::infinity(), hi = std::numeric_limits<double>::infinity();
            for (const int k : moving)
            {
                if (! isMoving (k - 1))
                    lo = std::max (lo, src[(std::size_t) k - 1].t - src[(std::size_t) k].t + 0.003);
                if (! isMoving (k + 1))
                    hi = std::min (hi, src[(std::size_t) k + 1].t - src[(std::size_t) k].t - 0.003);
            }
            const double dt = clampD (dB / std::max (1e-3, n->l), lo, hi);
            for (const int k : pk.ks)
            {
                if (k < 0 || k > last)
                    continue;
                auto& q = nd[(std::size_t) k];
                q.v = clampD (src[(std::size_t) k].v + dv, 0.0, 1.0);
                if (isMoving (k))
                    q.t = src[(std::size_t) k].t + (std::isfinite (dt) ? dt : 0.0);
                if (shownNote == nullptr)
                {
                    shownNote = n;
                    shownV = q.v;
                }
            }
            moved[pk.id] = std::move (nd);
        }
        show (model::setLaneNodesMany (*d.clip0, d.lane, moved));
        d.moved = true;
        if (shownNote != nullptr)
            showReadout (x, y, laneReadout (d.lane, shownV, formatCtx (shownNote)));
    }

    //==============================================================================================
    // The release (sl-ui.js rollUp): one undo step for a gesture that changed the clip, none for one that did not. What
    // was heard is let go last (7.14 decisions 2 and 5).

    void RollGestures::pointerUp()
    {
        shown.reset();
        if (! drag)
            return;
        sync();
        if (drag->t == Drag::Type::move && heard.waits)
            hearPlace();   // the place where the note rests is always heard
        Drag d = std::move (*drag);
        drag.reset();
        finish (d);
        hearLetGo();
    }

    void RollGestures::finish (const Drag& d)
    {
        if (d.t == Drag::Type::box)
        {
            // a box that never moved 4 px was a click: on a note's band, the click on the note; on a selected note
            // with the Nodes switch, that note becomes the primary one (a plain click lets go of the picks); on empty
            // space a plain click lets go of the picks, or with none of the selection (sl-ui.js rollUp)
            if (! d.moved && d.clickId)
            {
                bandClick (*d.clickId, d.clickLink, d.clickAdd);
                return;
            }
            if (! d.moved && d.clickNote)
            {
                if (! d.shift && ! d.ctrl)
                    host.doc.setNodePicks ({});
                host.doc.setPrimary (*d.clickNote);
                host.doc.setActiveNode (std::nullopt);
                hearNote (*d.clickNote);
                return;
            }
            if (! d.moved && ! d.shift && ! d.ctrl)
            {
                if (set.nodes && ! roll().picks.empty())
                {
                    host.doc.setNodePicks ({});
                }
                else
                {
                    host.doc.setSelection ({}, std::string());
                    host.doc.setActiveNode (std::nullopt);
                }
            }
            return;
        }
        if (d.t == Drag::Type::stay)
        {
            if (d.editId)
                hearEdit (*d.editId);
            return;
        }
        const bool onEnd = d.t == Drag::Type::end || d.t == Drag::Type::start;
        if (d.t == Drag::Type::pull || (onEnd && ! d.moved && ! d.force))
        {
            // only a click: with Ctrl or Multi it takes the note out of the selection
            if (d.click)
                if (const auto n = noteById (d.id); n != nullptr && pickNote (*n, true))
                    hearNote (d.id);
            return;
        }
        if (d.t == Drag::Type::free)
        {
            // the painted line becomes nodes (Ramer-Douglas-Peucker at 0.012), every segment smooth
            if (const auto n = noteById (d.id))
            {
                model::NodeList pts = model::rdp (model::noteLane (*n, d.lane), 0.012);
                for (auto& q : pts)
                    q.shape = model::NodeShape::smooth;
                show (model::setLaneNodes (*clip(), d.id, d.lane, pts));
            }
        }
        if (d.t == Drag::Type::move && ! d.moved)
            return;
        const model::ClipPtr nowClip = clip();
        // a drag that ended where it started changes nothing: no undo step, and the values go back exactly
        const bool back = ! d.force && (nowClip == d.clip0 || nearlySameClip (*nowClip, *d.clip0));
        if (back && nowClip != d.clip0)
            show (*d.clip0);
        if (! back && host.commit)
            host.commit (d.label.empty() ? std::string (dragLabel ((int) d.t)) : d.label);

        // the note as it is now: after an edit, and after a click on a handle; a moved note has just been heard
        if (d.t != Drag::Type::move && (onEnd ? d.moved && ! back : true))
            hearEdit (d.id);
    }

    //==============================================================================================
    bool RollGestures::pickNote (const model::Note& h, bool add)
    {
        const doc::RollState st = roll();
        const std::string id = h.id;
        if (add)
        {
            if (st.isSelected (id) && id != st.primary)
            {
                auto s = st.selected;
                s.erase (std::remove (s.begin(), s.end(), id), s.end());
                host.doc.setSelection (std::move (s));
                return false;
            }
            auto s = st.selected;
            s.push_back (id);
            host.doc.setSelection (std::move (s), id);
        }
        else if (! st.isSelected (id))
        {
            host.doc.setSelection ({ id }, id);
        }
        else
        {
            host.doc.setPrimary (id);
        }
        // the note itself was clicked: Backspace means the note again, not the node selected before (decision 21)
        host.doc.setActiveNode (std::nullopt);
        if (! add)
            host.doc.setNodePicks ({});
        return true;
    }

    std::string RollGestures::linkNotes (const model::Note& P, const model::Note& h)
    {
        // the earlier note slides into the later one; again = the link goes
        const bool hLater = h.s >= P.s;
        const model::Note& a = hLater ? P : h;
        const model::Note& z = hLater ? h : P;
        const std::string aId = a.id, zId = z.id;
        model::NotePatch patch;
        if (a.glideTo == zId)
        {
            patch.glideTo = std::string();
            toast ("Slide removed");
        }
        else
        {
            patch.glideTo = zId;
            toast (core::noteName (a.p) + " now slides into " + core::noteName (z.p));
        }
        linkArm = false;
        const model::ClipPtr c = clip();
        setClipLabelled (model::updateNotes (*c, aId, patch), "Slide into");
        host.doc.setSelection ({ zId }, zId);
        return aId;
    }

    void RollGestures::bandClick (const std::string& id, bool link, bool add)
    {
        const auto h = noteById (id);
        const auto P = primaryNote();
        if (h == nullptr)
            return;
        if (link && P != nullptr && h->id != P->id)
            hearEdit (linkNotes (*P, *h));
        else if (pickNote (*h, add))
            hearNote (id);
    }

    double RollGestures::timeIn (const model::Note& n, double x) const
    {
        const double bw = geo.beatWidth();
        const double x0 = n.s * bw, x1 = (n.s + n.l) * bw;
        return clampD ((x - x0) / std::max (1.0, x1 - x0), 0.001, 0.999);
    }

    /** A node where the pointer is. */
    void RollGestures::addNodeAt (const model::Note& n, core::LaneId lane, double x, double y)
    {
        const double t = timeIn (n, x);
        const model::NodeList& src = model::noteLane (n, lane);
        model::NodeList nd = src;
        int k = -1;
        for (int i = 0; i < (int) nd.size(); ++i)
            if (nd[(std::size_t) i].t > t)
            {
                k = i;
                break;
            }
        if (k <= 0)
            k = (int) nd.size() - 1;
        const model::Node prev = nd[(std::size_t) k - 1];
        const double v = geo.laneValue (n, lane, t, y);
        const auto shape = prev.shape == model::NodeShape::step ? model::NodeShape::step
                         : prev.shape == model::NodeShape::linear ? model::NodeShape::linear : model::NodeShape::smooth;
        const model::Node added = model::mkNode (t, clampD (v, 0.0, 1.0), shape, 0.0);
        nd.insert (nd.begin() + k, added);
        const std::string id = n.id;
        // the picks from the new node's place on move up one place, so they stay on the same nodes
        std::vector<int> movedPicks;
        const doc::RollState before = roll();
        if (const auto* pk = before.picksOf (id))
            for (const int q : pk->ks)
                movedPicks.push_back (q >= k ? q + 1 : q);
        const auto out = host.doc.apply (model::setLaneNodes (*clip(), id, lane, nd));
        geo.setClip (clip());
        if (out.refused)
        {
            toast (out.message);
            return;
        }
        if (! movedPicks.empty())
        {
            // on a full lane the cap may have simplified the list: the picks would name other nodes, so they go then
            // (the prototype keeps them until its next clip change drops them)
            const model::Note* m = noteIn (*clip(), id);
            const bool kept = m != nullptr && model::noteLane (*m, lane).size() == nd.size();
            host.doc.setNotePicks (id, kept ? std::move (movedPicks) : std::vector<int>(), (int) nd.size());
        }

        // A lane holds at most 128 nodes: on a full lane setLaneNodes simplifies the list (capNodes), which can move
        // the new node to an earlier place or drop it. The drag and the inspector take the place it has in the lane
        // as stored, or none, so a move never reaches past the end of the list (fix pass F1; in the prototype that
        // move throws, or drags another node).
        Drag d;
        d.t = Drag::Type::node;
        d.id = id;
        d.lane = lane;
        d.k = -1;
        d.clip0 = clip();
        if (const model::Note* m = noteIn (*d.clip0, id))
            d.nodes0 = model::noteLane (*m, lane);
        if (k < (int) d.nodes0.size() && sameNode (d.nodes0[(std::size_t) k], added))
        {
            d.k = k;   // the usual case: the lane had room
        }
        else
        {
            for (std::size_t i = 0; i < d.nodes0.size() && d.k < 0; ++i)
                if (sameNode (d.nodes0[i], added))
                    d.k = (int) i;
        }
        if (d.k >= 0)
        {
            host.doc.setActiveNode (doc::ActiveNode { id, lane, d.k, 0 });
        }
        else
        {
            host.doc.setActiveNode (std::nullopt);
            toast (fullLane());
        }
        // the release is one undo step "Add node" when the lane changed (the cap may simplify it even when the new
        // node did not stay), as in the prototype
        d.label = "Add node";
        d.force = true;
        drag = std::move (d);
    }

    /** A node on the lane's curve at the pointer's time: the sound stays as it was. The drag that goes on from here moves the node by
        the way the hand moves. False: the lane is full, and stays as it is. */
    bool RollGestures::addNodeOnCurve (const model::Note& n, core::LaneId lane, double x, double y)
    {
        const std::string id = n.id;
        const model::NodeList src = model::noteLane (n, lane);
        if (src.size() < 2 || src.size() >= (std::size_t) model::kMaxNodes)
        {
            toast (fullLane());
            return false;
        }
        const double t = timeIn (n, x);
        const auto [nodes, at] = withNodeAt (src, t);
        // the picked nodes after the new one move up by as many as came in before them (a smooth piece may be cut in more places)
        const int more = (int) nodes.size() - (int) src.size();
        std::vector<int> movedPicks;
        const doc::RollState before = roll();
        if (const auto* pk = before.picksOf (id))
            for (const int q : pk->ks)
                movedPicks.push_back (q >= 0 && q < (int) src.size() && src[(std::size_t) q].t > t ? q + more : q);
        if (! show (model::setLaneNodes (*clip(), id, lane, nodes)))
            return false;
        if (! movedPicks.empty())
            host.doc.setNotePicks (id, std::move (movedPicks), (int) nodes.size());
        host.doc.setActiveNode (doc::ActiveNode { id, lane, at, 0 });

        Drag d;
        d.t = Drag::Type::node;
        d.id = id;
        d.lane = lane;
        d.k = at;
        d.clip0 = clip();
        d.x0 = d.x1 = x;
        d.y0 = d.y1 = y;
        d.hasDeadZone = true;
        if (const model::Note* m = noteIn (*d.clip0, id))
        {
            d.nodes0 = model::noteLane (*m, lane);
            const Point hp = geo.nodeXY (*m, lane, at);
            d.gx = x - hp.x;
            d.gy = y - hp.y;
        }
        d.label = "Add node";
        d.force = true;
        drag = std::move (d);
        return true;
    }

    void RollGestures::paint (double x, double y)
    {
        Drag& d = *drag;
        const model::Note* n = noteIn (*d.clip0, d.id);
        if (n == nullptr || d.arr.size() < 2)
            return;
        const double bw = geo.beatWidth();
        const double x0 = n->s * bw, x1 = (n->s + n->l) * bw;
        const int M2 = (int) d.arr.size();
        const double fi = core::jsRound ((x - x0) / (x1 - x0) * (double) (M2 - 1));
        const int i = std::isnan (fi) ? 0 : (int) clampD (fi, 0.0, (double) (M2 - 1));
        const double v = clampD (geo.laneValue (*n, d.lane, (double) i / (double) (M2 - 1), y), 0.0, 1.0);
        if (d.li < 0)
        {
            d.arr[(std::size_t) i] = v;
        }
        else
        {
            const int a = d.li, step = a < i ? 1 : -1;
            for (int j = a; j != i + step; j += step)
            {
                const double t = a == i ? 1.0 : (double) (j - a) / (double) (i - a);
                d.arr[(std::size_t) j] = d.lv + (v - d.lv) * t;
            }
        }
        d.li = i;
        d.lv = v;
        model::NodeList nd;
        nd.reserve (d.arr.size());
        for (int j = 0; j < M2; ++j)
            nd.push_back (model::mkNode ((double) j / (double) (M2 - 1), d.arr[(std::size_t) j], model::NodeShape::linear, 0.0));
        show (model::setLaneNodes (*d.clip0, d.id, d.lane, nd));
    }

    std::optional<model::NodeList> RollGestures::bendEndNodes (const model::Note& n, bool start, double y, double y0, double v0, bool shift) const
    {
        const double rh = geo.rowHeight();
        if (std::abs (y - y0) < rh * 0.4)
            return std::nullopt;
        double semi = (v0 - 0.5) * 24.0 + (y0 - y) / rh;
        if (set.snap > 0.0 && ! shift)
            semi = core::jsRound (semi);
        semi = clampD (semi, -12.0, 12.0);
        model::NodeList nd = model::noteLane (n, core::LaneId::pitch);
        const std::size_t k = start ? 0 : nd.size() - 1;
        nd[k].v = 0.5 + semi / 24.0;
        return nd;
    }

    //==============================================================================================
    // Commands.

    void RollGestures::setMode (int m)
    {
        host.doc.setMode ((double) m);
        const auto st = roll();
        if (st.mode == 1)
            set.free = false;
        if (linkArm && ! (st.mode == 1 || isPitch (st.activeLane())))
            linkArm = false;
    }

    void RollGestures::setSubLane (core::LaneId lane)
    {
        host.doc.setSubLane (lane);
        const auto st = roll();
        if (linkArm && ! (st.mode == 1 || isPitch (st.activeLane())))
            linkArm = false;
    }

    void RollGestures::toggleFreehand()
    {
        if (roll().mode == 1 && ! set.free)
        {
            toast ("Freehand draws a lane: pick a lane mode (2 to 9, or 0) first");
            return;
        }
        set.free = ! set.free;
    }

    void RollGestures::armLink()
    {
        const auto st = roll();
        if (! (st.mode == 1 || isPitch (st.activeLane())))
        {
            toast ("Slides are made in Build (1) or Pitch (2)");
            return;
        }
        if (st.primary.empty())
        {
            toast ("Select the note that should slide first");
            return;
        }
        linkArm = ! linkArm;
        if (linkArm)
            toast ("Now click the note it should slide into");
    }

    void RollGestures::toggleNodes()
    {
        // sl-ui.js toggleNodes: a lane mode's switch; every switch lets go of the picks
        const auto st = roll();
        if (st.mode == 1)
        {
            toast ("Nodes works in a lane mode (2 to 9, or 0)");
            return;
        }
        set.nodes = ! set.nodes;
        host.doc.setNodePicks ({});
        if (set.nodes && st.selected.empty())
            toast ("Select notes first, then drag a box around their nodes");
    }

    std::optional<std::vector<std::string>> RollGestures::placeCopies (const model::EditResult& made, const std::string& label)
    {
        // sl-ui.js duplicateSel: the copies that start before the clip's end stay, each cut to end at it
        const double T = total();
        std::unordered_map<std::string, const model::Note*> byId;
        for (const auto& n : made.clip.notes)
            byId.emplace (n->id, n.get());
        std::vector<std::string> keep, gone;
        for (const auto& id : made.ids)
        {
            const auto it = byId.find (id);
            (it != byId.end() && it->second->s < T ? keep : gone).push_back (id);
        }
        model::Clip next = model::removeNotes (made.clip, gone);
        next = model::editNotes (next, keep, [T] (model::Note& n, const model::Note&) { n.l = std::min (n.l, T - n.s); });

        // one document edit, one undo step; a cap the document holds (the size, the snapshot budget) refuses it whole
        model::EditResult proposed;
        proposed.clip = std::move (next);
        const auto out = host.doc.apply (std::move (proposed));
        geo.setClip (clip());
        if (out.refused)
        {
            toast (out.message);
            return std::nullopt;
        }
        if (host.commit)
            host.commit (label);
        return keep;
    }

    void RollGestures::duplicateSelection()
    {
        sync();
        const auto ids = selectionInTimeOrder();
        if (ids.empty())
            return;
        const auto c = clip();
        const auto src = model::timeOrder (model::selected (*c, ids));
        if (src.empty())
            return;
        // The model is asked only for the copies that start before the clip's end, the ones placeCopies keeps, so the
        // 4096 cap counts only the notes the edit makes (review P3: a copy left out never counts). They are the first
        // ones in time order, moved by the whole selection's offset (its length, as model::duplicateNotes works it
        // out), so their ids, links and places are those of the whole call: the ids come from each note's place in
        // time order and the offset, and a link to a copy left out is dropped either way.
        double s0 = src.front()->s, s1 = src.front()->s + src.front()->l;
        for (const auto& n : src)
        {
            s0 = std::min (s0, n->s);
            s1 = std::max (s1, n->s + n->l);
        }
        const double off = s1 - s0;
        std::vector<std::string> fit;
        const std::size_t kept = copiesBeforeEnd (src, off, total());
        for (std::size_t k = 0; k < kept; ++k)
            fit.push_back (src[k]->id);
        const auto r = model::duplicateNotes (*c, fit, off);
        if (r.refused)
        {
            toast (host.doc.refusal (r));
            return;
        }
        const auto keep = placeCopies (r, "Duplicate");
        if (! keep)
            return;
        chooseNotes (*keep, keep->empty() ? std::string() : keep->front());
        if (keep->empty())
            toast ("No room after the selection: add bars first");
    }

    void RollGestures::copyNotes()
    {
        sync();
        const auto ids = selectionInTimeOrder();
        if (ids.empty())
        {
            toast ("Select the notes to copy first");
            return;
        }
        copiedNotes = model::timeOrder (model::selected (*clip(), ids));
        toast ("Copied " + notesText (copiedNotes.size()));
    }

    void RollGestures::pasteNotes()
    {
        if (copiedNotes.empty())
        {
            toast ("Copy some notes first");
            return;
        }
        sync();
        // where the selected notes end (as Duplicate puts its copies), else where the copied notes ended
        const auto sel = model::selected (*clip(), selectionInTimeOrder());
        const std::vector<model::NotePtr>* from = sel.empty() ? &copiedNotes : &sel;
        double end = from->front()->s + from->front()->l;
        for (const auto& n : *from)
            end = std::max (end, n->s + n->l);
        pasteNotesAt (end);
    }

    void RollGestures::pasteNotesAt (double beat)
    {
        if (copiedNotes.empty())
        {
            toast ("Copy some notes first");
            return;
        }
        sync();
        // as Duplicate: the model is asked only for the copies that start before the clip's end (review P3). The copied
        // notes are in time order, and every copy moves so the earliest starts at beat.
        double s0 = copiedNotes.front()->s;
        for (const auto& n : copiedNotes)
            s0 = std::min (s0, n->s);
        const std::size_t kept = copiesBeforeEnd (copiedNotes, beat - s0, total());
        const std::vector<model::NotePtr> fit (copiedNotes.begin(), copiedNotes.begin() + (std::ptrdiff_t) kept);
        const auto r = model::pasteNotes (*clip(), fit, beat);
        if (r.refused)
        {
            toast (host.doc.refusal (r));
            return;
        }
        const auto keep = placeCopies (r, "Paste notes");
        if (! keep)
            return;
        if (keep->empty())
        {
            toast ("No room there: add bars first");
            return;
        }
        chooseNotes (*keep, keep->front());
        toast (keep->size() == copiedNotes.size() ? "Pasted " + notesText (keep->size())
                                                  : "Pasted " + std::to_string (keep->size()) + " of " + notesText (copiedNotes.size())
                                                        + ": the rest would start after the clip's end");
    }

    void RollGestures::deleteSelection()
    {
        sync();
        const auto ids = selectionInTimeOrder();
        if (ids.empty())
            return;
        hearStop();   // a note that is gone does not play on
        setClipLabelled (model::removeNotes (*clip(), ids), ids.size() == 1 ? "Delete note" : "Delete notes");
        host.doc.setSelection ({}, std::string());
    }

    RollGestures::Deleted RollGestures::deleteChosen()
    {
        sync();
        Deleted out;
        if (drag)
            return out;   // the mouse is still at work on what the key would take away
        const model::ClipPtr c = clip();
        const doc::RollState st = roll();
        const auto lane = st.activeLane();
        const auto chosen = chosenNodes (st);   // none in Build: there lane is empty

        bool named = false;   // a node that is still there was chosen
        std::map<std::string, model::NodeList> cut;
        for (const auto& pk : chosen)
        {
            const model::Note* n = noteIn (*c, pk.id);
            if (n == nullptr)
                continue;
            const model::NodeList& src = model::noteLane (*n, *lane);
            const int last = (int) src.size() - 1;
            model::NodeList keep;
            for (int k = 0; k <= last; ++k)
            {
                named = named || pk.has (k);
                if (k == 0 || k == last || ! pk.has (k))
                    keep.push_back (src[(std::size_t) k]);
            }
            if (keep.size() == src.size())
                continue;
            out.nodes += (int) (src.size() - keep.size());
            cut[pk.id] = std::move (keep);
        }
        if (out.nodes > 0)
        {
            host.doc.setActiveNode (std::nullopt);
            host.doc.setNodePicks ({});
            setClipLabelled (model::setLaneNodesMany (*c, *lane, cut), out.nodes == 1 ? "Delete node" : "Delete nodes");
            if (cut.size() == 1)
            {
                hearEdit (cut.begin()->first);
                hearLetGo();
            }
            return out;
        }
        if (named)
        {
            toast ("The first and last nodes stay. To delete the note, click its line first.");
            out.refused = true;
            return out;
        }

        out.notes = (int) selectionInTimeOrder().size();
        deleteSelection();
        return out;
    }

    bool RollGestures::canDeleteNode() const
    {
        const auto st = roll();
        const auto lane = st.activeLane();
        for (const auto& pk : chosenNodes (st))
            if (const auto n = noteById (pk.id))
                for (const int k : pk.ks)
                    if (k > 0 && k < (int) model::noteLane (*n, *lane).size() - 1)
                        return true;
        return false;
    }

    void RollGestures::deleteNode()
    {
        if (canDeleteNode())
            (void) deleteChosen();
    }

    void RollGestures::addNodeInWidestGap()
    {
        sync();
        if (drag)
            return;
        const auto n = primaryNote();
        if (n == nullptr)
        {
            toast ("Select a note first");
            return;
        }
        if (roll().mode == 1)
            setMode (2);
        set.free = false;   // the new node is there to be dragged: Freehand would paint over it
        const auto lane = roll().activeLane();
        if (! lane)
            return;
        const model::NodeList& src = model::noteLane (*n, *lane);
        if (src.size() < 2)
            return;
        if (src.size() >= (std::size_t) model::kMaxNodes)
        {
            toast (fullLane());
            return;
        }
        std::size_t wide = 0;
        for (std::size_t k = 1; k + 1 < src.size(); ++k)
            if (src[k + 1].t - src[k].t > src[wide + 1].t - src[wide].t + 1e-9)
                wide = k;
        const auto [nodes, at] = withNodeAt (src, (src[wide].t + src[wide + 1].t) / 2.0);
        const std::string id = n->id;
        host.doc.setNodePicks ({});
        if (! show (model::setLaneNodes (*clip(), id, *lane, nodes)))
            return;
        host.doc.setActiveNode (doc::ActiveNode { id, *lane, at, 0 });
        if (host.commit)
            host.commit ("Add node");
        hearEdit (id);
        hearLetGo();
    }

    Spot RollGestures::spotAt (double x, double y, Mods mods) const
    {
        SpotAsk ask;
        ask.free = set.free;
        ask.nodes = set.nodes;
        ask.multi = set.multi;
        ask.linkArm = linkArm;
        ask.shift = mods.shift;
        ask.ctrl = mods.ctrl;
        return sl::ui::roll::spotAt (geo, *clip(), roll(), ask, x, y);
    }

    std::string RollGestures::hintOf (const Spot& s) const
    {
        const auto st = roll();
        const auto lane = st.activeLane();
        const auto n = s.kind == SpotKind::node && lane ? noteById (s.id) : nullptr;
        return spotHint (s, st.mode, lane, n != nullptr ? (int) model::noteLane (*n, *lane).size() : 0);
    }

    std::string RollGestures::dragHint() const
    {
        if (! drag || drag->t != Drag::Type::node || drag->k < 0)
            return {};
        Spot s;
        s.kind = SpotKind::node;
        s.id = drag->id;
        s.k = drag->k;
        return hintOf (s);
    }

    std::string RollGestures::tipOf (const Spot& s) const
    {
        const auto st = roll();
        return spotTip (s, st.mode, st.activeLane());
    }

    PointerShape RollGestures::pointerOf (const Spot& s) const
    {
        return spotPointer (s, roll().mode);
    }

    void RollGestures::selectAll()
    {
        const auto c = clip();
        std::vector<std::string> ids;
        for (const auto& n : c->notes)
            ids.push_back (n->id);
        const auto st = roll();
        const std::string primary = c->notes.empty() ? std::string() : st.primary.empty() ? c->notes.front()->id : st.primary;
        chooseNotes (std::move (ids), primary);
    }

    void RollGestures::clearSelection()
    {
        // sl-ui.js Escape: setSel ([], null) and setNodePicks (new Map ())
        host.doc.setSelection ({}, std::string());
        host.doc.setNodePicks ({});
        hearStop();
    }

    void RollGestures::copyLanes()
    {
        const auto n = primaryNote();
        if (n == nullptr)
        {
            toast ("Select a note to copy from");
            return;
        }
        clipboard = model::copyLanes (*n, copyMask);
        const int count = (int) std::count (copyMask.begin(), copyMask.end(), true);
        toast ("Copied " + std::to_string (count) + (count == 1 ? " lane" : " lanes"));
    }

    void RollGestures::pasteLanes()
    {
        if (! clipboard)
        {
            toast ("Nothing copied yet");
            return;
        }
        sync();
        const auto ids = selectionInTimeOrder();
        if (ids.empty())
        {
            toast ("Select the notes to paste onto");
            return;
        }
        // the lanes the clipboard holds grow every note they go on, so the document's 32 MiB cap can refuse a paste onto
        // many notes: then the cap's toast stays and nothing changed (review P2); the prototype has no cap
        if (! show (model::pasteLanes (*clip(), ids, *clipboard)))
            return;
        if (host.commit)
            host.commit ("Paste lanes");
        toast ("Pasted onto " + std::to_string (ids.size()) + (ids.size() == 1 ? " note" : " notes"));
    }

    //==============================================================================================
    // The right-click menu (sl-ui.js's contextmenu handler and openContextMenu).

    std::vector<MenuItem> RollGestures::contextMenu (double x, double y, double timeMs)
    {
        sync();
        const auto c = clip();
        const auto st = roll();
        // the note a press would take (Freehand and the Nodes switch make no difference to a menu)
        const auto h = noteById (sl::ui::roll::spotAt (geo, *c, st, SpotAsk {}, x, y).id);
        if (h != nullptr)
        {
            if (! st.isSelected (h->id))
                host.doc.setSelection ({ h->id }, h->id);
            else
                host.doc.setPrimary (h->id);
        }
        menuX = x;
        menuY = y;
        menuTime = timeMs;
        menuNote = h != nullptr ? h->id : std::string();
        return openMenu (x, y, menuNote);
    }

    std::optional<model::Clip> RollGestures::menuItemGhost (const MenuItem& item) const
    {
        if (item.disabled || item.hover < 0 || item.hover >= (int) menuHovers.size())
            return std::nullopt;
        return menuHovers[(std::size_t) item.hover]();
    }

    std::optional<std::vector<MenuItem>> RollGestures::runMenuItem (const MenuItem& item)
    {
        if (item.disabled || item.action < 0 || item.action >= (int) menuActions.size())
            return std::nullopt;
        const auto fn = menuActions[(std::size_t) item.action];   // a copy: the action may open the menu again
        const bool reopen = menuReopens[(std::size_t) item.action];
        sync();
        fn();
        if (reopen)
            return openMenu (menuX, menuY, menuNote);
        return std::nullopt;
    }

    std::vector<MenuItem> RollGestures::shapeItems (core::LaneId lane, const std::vector<std::string>& ids, const std::string& header)
    {
        std::vector<MenuItem> items;
        const auto P = primaryNote();
        const auto kind = lane == core::LaneId::travel && P != nullptr ? P->sample.travel : model::TravelKind::speed;
        const double seed = std::floor (std::fmod (menuTime, 100000.0)) + 1.0;   // the menu's Random seed: (Date.now () % 100000) + 1

        auto action = [this] (std::function<void()> fn, bool reopen)
        {
            menuActions.push_back (std::move (fn));
            menuReopens.push_back (reopen);
            return (int) menuActions.size() - 1;
        };

        MenuItem h;
        h.kind = MenuItem::Kind::header;
        h.label = header;
        h.colour = lane;
        items.push_back (h);

        MenuItem row;
        row.kind = MenuItem::Kind::row;
        MenuItem each;
        each.label = "Each note";
        each.on = set.scope == model::ShapeScope::each;
        each.keepOpen = true;
        each.action = action ([this] { set.scope = model::ShapeScope::each; }, true);
        MenuItem across;
        across.label = "Across";
        across.on = set.scope == model::ShapeScope::across;
        across.keepOpen = true;
        across.action = action ([this] { set.scope = model::ShapeScope::across; }, true);
        row.row = { each, across };
        items.push_back (row);

        const std::string laneName = core::laneInfo (lane).name;
        for (const auto key : model::shapeKeysFor (lane, kind))
        {
            // the shape with the menu's seed and the scope now, for the click and for its ghost (sl-ui.js shapeItems)
            auto make = [this, lane, key, ids, seed]
            {
                model::ShapeOpts opts;
                opts.seed = seed;
                opts.bpm = set.bpm;
                opts.sampleSeconds = set.sampleSeconds;
                opts.inst = set.inst;
                return model::applyShape (*clip(), ids, lane, key, set.scope, opts);
            };
            MenuItem it;
            it.label = model::shapeName (key);
            it.action = action ([this, make, key, laneName]
            {
                if (auto r = make())
                    setClipLabelled (std::move (*r), std::string (model::shapeName (key)) + " (" + laneName + ")");
            }, false);
            menuHovers.push_back (make);
            it.hover = (int) menuHovers.size() - 1;
            items.push_back (it);
        }
        return items;
    }

    std::vector<MenuItem> RollGestures::openMenu (double x, double y, const std::string& noteId)
    {
        menuActions.clear();
        menuReopens.clear();
        menuHovers.clear();
        auto action = [this] (std::function<void()> fn)
        {
            menuActions.push_back (std::move (fn));
            menuReopens.push_back (false);
            return (int) menuActions.size() - 1;
        };
        auto header = [] (std::string label)
        {
            MenuItem m;
            m.kind = MenuItem::Kind::header;
            m.label = std::move (label);
            return m;
        };
        auto separator = []
        {
            MenuItem m;
            m.kind = MenuItem::Kind::separator;
            return m;
        };
        auto item = [&action] (std::string label, std::function<void()> fn, bool disabled = false)
        {
            MenuItem m;
            m.label = std::move (label);
            m.disabled = disabled;
            m.action = action (std::move (fn));
            return m;
        };

        const auto st = roll();
        const auto AL = st.activeLane();
        const auto ids = selectionInTimeOrder();
        std::vector<MenuItem> items;
        if (st.mode == 1)
        {
            items.push_back (header ("Build"));
            if (! ids.empty())
            {
                // the prototype starts this label with a link emoji; JUCE's fonts have none
                items.push_back (item ("Slide into the next note I click", [this] { armLink(); }));
                items.push_back (item ("Remove slide links", [this, ids]
                {
                    model::NotePatch patch;
                    patch.glideTo = std::string();
                    setClipLabelled (model::updateNotes (*clip(), ids, patch), "Remove slide");
                }));
                items.push_back (item ("Jump, no slide", [this, ids]
                {
                    model::NotePatch patch;
                    patch.glide = std::optional<double> (0.0);
                    setClipLabelled (model::updateNotes (*clip(), ids, patch), "Slide: jump");
                }));
            }
        }
        else if (! ids.empty() && AL)
        {
            for (auto& m : shapeItems (*AL, ids, std::string (core::laneInfo (*AL).name) + " shape"))
                items.push_back (std::move (m));
        }
        if (! ids.empty())
        {
            items.push_back (separator());
            items.push_back (item ("Copy lanes", [this] { copyLanes(); }));
            items.push_back (item ("Paste lanes", [this] { pasteLanes(); }, ! clipboard.has_value()));
            items.push_back (item ("Duplicate", [this] { duplicateSelection(); }));
            items.push_back (item ("Delete", [this] { deleteSelection(); }));
        }
        if (! noteId.empty() && host.noteItem)
        {
            auto [label, fn] = host.noteItem (noteId);
            items.push_back (separator());
            items.push_back (item (std::move (label), std::move (fn)));
        }
        if (noteId.empty() && st.mode == 1)
        {
            items.push_back (separator());
            items.push_back (item ("New note here", [this, x, y]
            {
                const double bw = geo.beatWidth();
                const double s = set.snap > 0.0 ? std::floor (x / bw / set.snap) * set.snap : x / bw;
                if (s >= total())
                    return;
                auto r = model::addNote (*clip(), scaleSnap ((double) geo.pitchAt (y)), std::max (0.0, s), std::min (1.0, total() - s));
                if (r.refused || r.ids.empty())
                {
                    toast (host.doc.refusal (r));
                    return;
                }
                const std::string id = r.ids.front();
                show (std::move (r));
                if (host.commit)
                    host.commit ("Add note");
                host.doc.setSelection ({ id }, id);
                hearNote (id);
                hearLetGo();
            }));
            // M5 S3: the copied notes, the earliest on the grid line at or before the click (as New note here)
            if (! copiedNotes.empty())
                items.push_back (item ("Paste notes here", [this, x]
                {
                    const double bw = geo.beatWidth();
                    const double s = set.snap > 0.0 ? std::floor (x / bw / set.snap) * set.snap : x / bw;
                    pasteNotesAt (std::max (0.0, s));
                }));
        }
        if (items.empty())
            items.push_back (header ("Select a note first"));
        return items;
    }
}
