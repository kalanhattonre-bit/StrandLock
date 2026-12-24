#include "RollSpot.h"

namespace sl::ui::roll
{
    namespace
    {
        double dist (double x, double y, Point p) noexcept { return jsHypot (x - p.x, y - p.y); }
    }

    Spot spotAt (const RollGeometry& geo, const model::Clip& c, const doc::RollState& st, const SpotAsk& ask, double x, double y)
    {
        // The order of sl-ui.js rollDown, as RollGestures::pointerDown has it in 1.0's first build (T1 changes it next).
        const auto AL = st.activeLane();
        const bool pitchLane = AL && *AL == core::LaneId::pitch;
        const bool linkMode = (ask.shift || ask.linkArm) && (st.mode == 1 || pitchLane);
        model::NotePtr P;
        for (const auto& n : c.notes)
            if (! st.primary.empty() && n->id == st.primary)
                P = n;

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

        // 1. the slide handles of the primary note
        if (P != nullptr && ! ask.free && (st.mode == 1 || pitchLane))
            if (const auto gh = geo.glideHandles (*P))
            {
                if (dist (x, y, gh->start) < kGlideHandleHit)
                    return found (SpotKind::slideLength, *P, -1, gh->start);
                if (dist (x, y, gh->mid) < kGlideHandleHit)
                    return found (SpotKind::slideCurve, *P, -1, gh->mid);
            }

        // 2. a node of the active lane, and 3. a segment's diamond
        if (AL && ! ask.free)
        {
            if (const auto h = geo.hitNode (c, st, x, y, *AL))
                return found (SpotKind::node, *h->note, h->k, geo.nodeXY (*h->note, *AL, h->k));
            if (P != nullptr && ! (ask.nodes && ! st.picks.empty()))
                if (const int k = geo.hitSeg (*P, x, y, *AL); k >= 0)
                    return found (SpotKind::segment, *P, k, geo.segXY (*P, *AL, k).value_or (Point {}));
        }

        // 4. Build: the end dots of the selected notes
        if (st.mode == 1 && ! linkMode)
            for (const auto& n : RollGeometry::selectedNotes (c, st))
            {
                if (dist (x, y, geo.endDot (*n)) < kEndDotHit)
                    return found (SpotKind::end, *n, -1, geo.endDot (*n));
                if (dist (x, y, geo.startDot (*n)) < kEndDotHit)
                    return found (SpotKind::start, *n, -1, geo.startDot (*n));
            }

        // 5. Freehand, 6. a note, 7. empty space
        const auto h = geo.hitNote (c, st, x, y);
        if (ask.free && AL)
        {
            const double bw = geo.beatWidth();
            if (P != nullptr && x >= P->s * bw - 6.0 && x <= (P->s + P->l) * bw + 6.0)
                return found (SpotKind::paint, *P, -1, { x, y });
            if (h != nullptr)
                return found (SpotKind::paint, *h, -1, { x, y });
        }
        if (h == nullptr)
            return {};
        Spot s = found (geo.onNoteLine (*h, x, y) ? SpotKind::line : SpotKind::area, *h, -1, { x, y });
        s.link = linkMode && P != nullptr && h->id != P->id;
        s.box = (ask.nodes && AL && s.selected && ! ask.multi)
             || ((ask.shift || ask.ctrl) && ! ask.linkArm && s.kind == SpotKind::area);
        return s;
    }
}
