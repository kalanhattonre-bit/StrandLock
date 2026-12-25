#include "RollSpot.h"

#include "model/Node.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace sl::ui::roll
{
    namespace
    {
        double clampD (double v, double a, double b) noexcept { return v < a ? a : v > b ? b : v; }
        double dist (double x, double y, Point p) noexcept { return jsHypot (x - p.x, y - p.y); }

        /** How far (x, y) is from the piece of line a to b. */
        double distToPiece (double x, double y, Point a, Point b) noexcept
        {
            const double dx = b.x - a.x, dy = b.y - a.y, len2 = dx * dx + dy * dy;
            const double u = len2 > 0.0 ? clampD (((x - a.x) * dx + (y - a.y) * dy) / len2, 0.0, 1.0) : 0.0;
            return dist (x, y, { a.x + dx * u, a.y + dy * u });
        }

        /** A note the pointer's x is on, or up to 4 px beside. */
        struct NoteHere
        {
            model::NotePtr n;
            double x0 = 0.0, x1 = 0.0;
            double off = 0.0;      // how far the pointer is below the note's line (negative: above)
            bool inside = false;   // between its start and its end
            bool selected = false;
            int place = 0;         // in the clip's order: later notes are drawn over earlier ones

            double width() const noexcept { return x1 - x0; }
            /** The pointer is on the last or the first pixels of the note. */
            bool onEnd (double x) const noexcept { return x >= x1 - std::min (kEndPixels, kEndShare * width()); }
            bool onStart (double x) const noexcept
            {
                return width() >= kMinStartPixels && x < x0 + std::min (kEndPixels, kEndShare * width());
            }
        };

        /** The one whose line is nearest. On the same line (two notes on one row that overlap): the one whose start or end is
            here, then the shorter one, which would else be out of reach under the longer one, then the one drawn last. */
        const NoteHere* nearest (const std::vector<const NoteHere*>& of, double x) noexcept
        {
            double best = std::numeric_limits<double>::infinity();
            for (const auto* q : of)
                best = std::min (best, std::abs (q->off));
            const NoteHere* pick = nullptr;
            for (const auto* q : of)
            {
                if (std::abs (q->off) > best + 0.5)
                    continue;
                if (pick == nullptr)
                {
                    pick = q;
                    continue;
                }
                const bool qEdge = q->onEnd (x) || q->onStart (x), pEdge = pick->onEnd (x) || pick->onStart (x);
                if (qEdge != pEdge)
                {
                    if (qEdge)
                        pick = q;
                }
                else if (q->width() < pick->width() - 0.5 || (std::abs (q->width() - pick->width()) <= 0.5 && q->place > pick->place))
                {
                    pick = q;
                }
            }
            return pick;
        }

        /** Those whose start and end the pointer is between, when there are any: beside a note counts only where no other
            note is, so where two notes touch the side of the boundary decides. */
        std::vector<const NoteHere*> insideFirst (std::vector<const NoteHere*> of)
        {
            const bool any = std::any_of (of.begin(), of.end(), [] (const NoteHere* q) { return q->inside; });
            if (any)
                of.erase (std::remove_if (of.begin(), of.end(), [] (const NoteHere* q) { return ! q->inside; }), of.end());
            return of;
        }

        struct Handle
        {
            Spot spot;
            double d = 0.0;
        };
    }

    bool nodeShown (const RollGeometry& geo, const model::Note& n, core::LaneId lane, int k, const doc::RollState& st)
    {
        const int count = (int) model::noteLane (n, lane).size();
        if (k <= 0 || k >= count - 1)
            return k == 0 || k == count - 1;
        if ((n.l * geo.beatWidth()) / (double) (count - 1) >= 6.0)
            return true;
        const auto* picks = st.picksOf (n.id);
        const auto& act = st.activeNode;
        return (picks != nullptr && picks->has (k)) || (act && act->id == n.id && act->lane == lane && act->k == k);
    }

    std::optional<Point> segmentDiamond (const RollGeometry& geo, const model::Note& n, core::LaneId lane, int k)
    {
        const auto& nd = model::noteLane (n, lane);
        if (k < 0 || k + 1 >= (int) nd.size())
            return std::nullopt;
        if (std::abs (nd[(std::size_t) k + 1].v - nd[(std::size_t) k].v) < 0.005)
            return std::nullopt;
        return geo.segXY (n, lane, k);
    }

    Point pullPoint (const RollGeometry& geo, const model::Note& n, core::LaneId lane, double x, double y)
    {
        const double x0 = n.s * geo.beatWidth(), x1 = (n.s + n.l) * geo.beatWidth();
        const double t = clampD ((x - x0) / std::max (1.0, x1 - x0), 0.001, 0.999);
        Point p { x0 + (x1 - x0) * t, geo.valueY (n, lane, t, model::evalNodes (model::noteLane (n, lane), t)) };
        // on an upright piece of the curve (a step) the node goes where the pointer is on it
        if (lane != core::LaneId::pitch && std::abs (p.y - y) > kCurveHit)
            p.y = geo.valueY (n, lane, t, clampD (geo.laneValue (n, lane, t, y), 0.0, 1.0));
        return p;
    }

    double curveDistance (const RollGeometry& geo, const model::Note& n, core::LaneId lane, double x, double y)
    {
        const double x0 = n.s * geo.beatWidth(), x1 = (n.s + n.l) * geo.beatWidth(), w = std::max (1e-6, x1 - x0);
        const auto& nd = model::noteLane (n, lane);
        const auto at = [&] (double px)
        {
            const double t = clampD ((px - x0) / w, 0.0, 1.0);
            return Point { x0 + w * t, geo.valueY (n, lane, t, model::evalNodes (nd, t)) };
        };
        double best = std::numeric_limits<double>::infinity();
        Point before = at (x - 8.0);
        for (int i = -7; i <= 8; ++i)
        {
            const Point p = at (x + (double) i);
            best = std::min (best, distToPiece (x, y, before, p));
            before = p;
        }
        return best;
    }

    Spot spotAt (const RollGeometry& geo, const model::Clip& c, const doc::RollState& st, const SpotAsk& ask, double x, double y)
    {
        const auto AL = st.activeLane();
        const bool pitchLane = AL && *AL == core::LaneId::pitch;
        const bool linkMode = (ask.shift || ask.linkArm) && (st.mode == 1 || pitchLane);
        const bool painting = ask.free && AL.has_value();
        const bool boxing = ask.nodes && AL.has_value();   // the Nodes switch in a lane mode
        const double bw = geo.beatWidth(), rh = geo.rowHeight(), lh = geo.laneHeight();

        // the notes at this x, and of the notes whose handles always show (every selected one up to 16, else the primary one)
        // those near it
        const bool allSelected = st.selected.size() <= 16;
        model::NotePtr P;
        std::vector<model::NotePtr> drawn;
        std::vector<NoteHere> here;
        for (std::size_t i = 0; i < c.notes.size(); ++i)
        {
            const auto& n = c.notes[i];
            const bool isP = ! st.primary.empty() && n->id == st.primary;
            if (isP)
                P = n;
            const double x0 = n->s * bw, x1 = (n->s + n->l) * bw;
            if (! (x >= x0 - kNearHit && x <= x1 + kNearHit))
                continue;   // nothing of this note is within reach, not even a handle
            if (isP || (allSelected && st.isSelected (n->id)))
                drawn.push_back (n);
            if (x < x0 - kPastNote || x > x1 + kPastNote)
                continue;
            NoteHere q;
            q.selected = st.isSelected (n->id);
            if (! q.selected && model::pastTheEnd (c, *n))
                continue;   // M9 R5: a note nobody sees
            // nothing of a note is more than its line's room away (the line is worked out only for notes near this row)
            const auto& G = geo.geom (*n);
            if (y < geo.cy (n->p) - G.smax * rh - lh - 24.0 - rh || y > geo.cy (n->p) - G.smin * rh + rh * 2.0 + 24.0)
                continue;
            q.n = n;
            q.x0 = x0;
            q.x1 = x1;
            q.off = y - geo.baseYAt (*n, (x - x0) / std::max (1.0, x1 - x0));
            q.inside = x >= x0 && x < x1;
            q.place = (int) i;
            here.push_back (std::move (q));
        }
        if (P != nullptr)
            std::stable_partition (drawn.begin(), drawn.end(), [&P] (const model::NotePtr& n) { return n == P; });

        const auto found = [&st] (SpotKind kind, const model::Note& n, int k, Point at)
        {
            Spot s;
            s.kind = kind;
            s.id = n.id;
            s.k = k;
            s.selected = st.isSelected (n.id);
            s.at = at;
            return s;
        };

        // Freehand paints the primary note wherever the mouse is over its length, else the note under the mouse
        if (painting && P != nullptr && x >= P->s * bw - 6.0 && x <= (P->s + P->l) * bw + 6.0)
            return found (SpotKind::paint, *P, -1, { x, y });

        // the note's line, the lane's curve and the band above a line: the note each of them would name
        std::vector<const NoteHere*> onLine, inBand;
        for (const auto& q : here)
        {
            if (q.off >= -rh * 0.7 && q.off <= rh * 0.8)
                onLine.push_back (&q);
            if (q.off >= -lh - 2.0 && q.off <= rh * 0.8)
                inBand.push_back (&q);
        }
        const NoteHere* line = nearest (insideFirst (std::move (onLine)), x);

        const NoteHere* curve = nullptr;
        const bool pulls = AL && ! painting && ! boxing && ! ask.shift && ! ask.ctrl && ! ask.linkArm;
        if (line == nullptr && pulls && ! pitchLane)
        {
            double best = kCurveHit;
            for (const auto& q : here)
            {
                if (curve != nullptr && curve->selected && ! q.selected)
                    continue;
                if (q.off < -lh - 2.0 * kCurveHit || q.off > 2.0 * kCurveHit)
                    continue;
                const double d = curveDistance (geo, *q.n, *AL, x, y);
                const bool first = curve != nullptr && q.selected && ! curve->selected;   // the selected notes first
                if (d < (first ? kCurveHit : best))
                {
                    best = d;
                    curve = &q;
                }
            }
        }
        const NoteHere* band = nullptr;
        if (line == nullptr && curve == nullptr)
        {
            auto of = insideFirst (std::move (inBand));
            if (AL && std::any_of (of.begin(), of.end(), [] (const NoteHere* q) { return q->selected; }))
                of.erase (std::remove_if (of.begin(), of.end(), [] (const NoteHere* q) { return ! q->selected; }), of.end());
            band = nearest (of, x);
        }
        const NoteHere* under = line != nullptr ? line : curve != nullptr ? curve : band;

        const bool link = under != nullptr && linkMode && P != nullptr && under->n->id != P->id;
        const bool ends = line != nullptr && ! painting && ! link && ! ask.linkArm;   // under the Nodes switch too

        // the handles that show: those of the selected notes, and of the note under the pointer
        std::optional<Handle> handle;
        model::NotePtr hovered;
        if (! painting && ! ask.linkArm)
        {
            if (under != nullptr && ! ask.shift && ! ask.ctrl)
                hovered = under->n;
            const auto offer = [&] (SpotKind kind, const model::Note& n, int k, Point at)
            {
                const double d = dist (x, y, at);
                if (d < kNearHit && (! handle || d < handle->d))
                    handle = Handle { found (kind, n, k, at), d };
            };
            const auto offerAll = [&] (const model::NotePtr& n, bool single)
            {
                if (AL)
                {
                    const auto& nd = model::noteLane (*n, *AL);
                    for (int k = 0; k < (int) nd.size(); ++k)
                    {
                        const double nx = (n->s + n->l * nd[(std::size_t) k].t) * bw;
                        if (std::abs (nx - x) < kNearHit && nodeShown (geo, *n, *AL, k, st))
                            offer (SpotKind::node, *n, k, geo.nodeXY (*n, *AL, k));
                    }
                }
                if (! single)
                    return;   // the diamonds: the primary note's and the one's under the pointer
                if (AL && ! (ask.nodes && ! st.picks.empty()))
                {
                    const auto& nd = model::noteLane (*n, *AL);
                    for (int k = 0; k + 1 < (int) nd.size(); ++k)
                    {
                        const double mid = (n->s + n->l * (nd[(std::size_t) k].t + nd[(std::size_t) k + 1].t) / 2.0) * bw;
                        if (std::abs (mid - x) < kNearHit)
                            if (const auto at = segmentDiamond (geo, *n, *AL, k))
                                offer (SpotKind::segment, *n, k, *at);
                    }
                }
                if (st.mode == 1 || pitchLane)
                    if (const auto gh = geo.glideHandles (*n))
                    {
                        // a short slide's diamonds lie on the note's end: where the end's dot is as near, the end is meant
                        const bool atEnd = ends && line->n == n && line->onEnd (x), atStart = ends && line->n == n && line->onStart (x);
                        const auto offerSlide = [&] (SpotKind kind, Point at)
                        {
                            const double d = dist (x, y, at);
                            if ((atEnd && dist (x, y, geo.endDot (*n)) <= d) || (atStart && dist (x, y, geo.startDot (*n)) <= d))
                                return;
                            offer (kind, *n, -1, at);
                        };
                        offerSlide (SpotKind::slideLength, gh->start);
                        offerSlide (SpotKind::slideCurve, gh->mid);
                    }
            };
            for (const auto& n : drawn)
                offerAll (n, n == P || n == hovered);
            if (hovered != nullptr && std::find (drawn.begin(), drawn.end(), hovered) == drawn.end())
                offerAll (hovered, true);
        }

        if (handle)
            handle->spot.handles = hovered != nullptr && handle->spot.id == hovered->id;

        // (a) a handle, right on its dot
        if (handle && handle->d < kDotHit)
            return handle->spot;

        // what a press on the note itself does
        const auto onNote = [&] (SpotKind kind, const NoteHere& q)
        {
            Spot s = found (painting ? SpotKind::paint : kind, *q.n, -1, { x, y });
            if (painting)
                return s;
            s.handles = hovered != nullptr;
            s.link = link;
            const bool atEnd = kind == SpotKind::start || kind == SpotKind::end;   // an end is dragged; the node box starts anywhere else
            s.box = (boxing && s.selected && ! ask.multi && ! atEnd) || ((ask.shift || ask.ctrl) && ! ask.linkArm && kind == SpotKind::area);
            if (kind == SpotKind::curve)
                s.at = pullPoint (geo, *q.n, *AL, x, y);
            return s;
        };

        // (b) a note's line, whether the note is selected or not
        if (line != nullptr)
        {
            if (ends && line->onEnd (x))
                return onNote (SpotKind::end, *line);
            if (ends && line->onStart (x))
                return onNote (SpotKind::start, *line);
            if (pulls && ! link && (pitchLane || curveDistance (geo, *line->n, *AL, x, y) < kCurveHit))
                return onNote (SpotKind::curve, *line);
            return onNote (SpotKind::line, *line);
        }
        // (c) a lane's curve
        if (curve != nullptr)
            return onNote (SpotKind::curve, *curve);
        // (d) a handle nearby
        if (handle)
            return handle->spot;
        // (e) the band above a line, (f) nothing
        return band != nullptr ? onNote (SpotKind::area, *band) : Spot {};
    }

    //==============================================================================================
    // The words (decision 20): short enough for the hint line's half of a window 900 px wide.

    namespace
    {
        bool bendsHere (int mode, std::optional<core::LaneId> lane) noexcept
        {
            return mode == 1 || (lane && *lane == core::LaneId::pitch);
        }
    }

    std::string spotHint (const Spot& s, int mode, std::optional<core::LaneId> lane, int nodeCount)
    {
        if (s.box)
            return {};
        if (s.link)
            return "SLIDE: click to join this note and the selected one with a slide";
        switch (s.kind)
        {
            case SpotKind::node:
                return s.k == 0               ? "FIRST NODE: drag it up or down, or sideways for the start"
                     : s.k == nodeCount - 1   ? "LAST NODE: drag it up or down, or sideways for the length"
                                              : "NODE: drag it. Backspace or a double-click deletes it";
            case SpotKind::slideLength: return "SLIDE: drag sideways to make it longer or shorter";
            case SpotKind::slideCurve:  return "SLIDE: drag up or down to curve it";
            case SpotKind::segment:     return "DIAMOND: drag up or down to curve this stretch";
            case SpotKind::start:
                return bendsHere (mode, lane) ? "START: drag sideways to move it, up or down to bend it" : "START: drag sideways to move it";
            case SpotKind::end:
                return bendsHere (mode, lane) ? "END: drag sideways for the length, up or down to bend it" : "END: drag sideways for the length";
            case SpotKind::curve: return "CURVE: pull here to add a node";
            case SpotKind::area:
                // above the note's line a double-click makes something new, where the pointer is
                if (mode == 1 || ! lane)
                    return "NOTE: drag to move it. Double-click: a new note on this row";
                return "NOTE: click to hear it. Double-click: a node at the pointer";
            case SpotKind::line:
                if (mode == 1 || ! lane)
                    return "NOTE: drag to move it. Ctrl while you drag plays the chord";
                return "NOTE: click to hear it. It stays put in " + std::string (core::laneInfo (*lane).name) + "; press 1 to move notes";
            case SpotKind::empty:
            case SpotKind::paint:
                break;
        }
        return {};
    }

    std::string spotTip (const Spot& s, int mode, std::optional<core::LaneId> lane)
    {
        if (s.box || s.link)
            return {};
        switch (s.kind)
        {
            case SpotKind::start: return bendsHere (mode, lane) ? "Drag: start, or bend" : "Drag: start";
            case SpotKind::end:   return bendsHere (mode, lane) ? "Drag: length, or bend" : "Drag: length";
            case SpotKind::node:  return "Drag this node";
            case SpotKind::curve: return "Pull: new node";
            case SpotKind::empty:
            case SpotKind::slideLength:
            case SpotKind::slideCurve:
            case SpotKind::segment:
            case SpotKind::line:
            case SpotKind::area:
            case SpotKind::paint:
                break;
        }
        return {};
    }

    PointerShape spotPointer (const Spot& s, int mode)
    {
        if (s.box)
            return PointerShape::arrow;
        if (s.link)
            return PointerShape::finger;
        switch (s.kind)
        {
            case SpotKind::node:        return PointerShape::fourWays;
            case SpotKind::slideLength:
            case SpotKind::start:
            case SpotKind::end:         return PointerShape::leftRight;
            case SpotKind::slideCurve:
            case SpotKind::segment:     return PointerShape::upDown;
            case SpotKind::curve:       return PointerShape::cross;
            case SpotKind::line:
            case SpotKind::area:        return mode == 1 ? PointerShape::hand : PointerShape::arrow;
            case SpotKind::empty:
            case SpotKind::paint:
                break;
        }
        return PointerShape::arrow;
    }
}
