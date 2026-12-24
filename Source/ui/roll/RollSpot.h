#pragma once

// What is under the pointer in the roll (T1, plan 7.14 decision 13): one answer for the press, the pointer's shape, the
// highlight, the hint line and the tip, so what is shown is what happens. Plain data and pure functions: no window, no
// mouse. All points are roll pixels (RollGeometry's).

#include "RollGeometry.h"

#include "core/Lanes.h"
#include "doc/RollState.h"
#include "model/Clip.h"

#include <optional>
#include <string>

namespace sl::ui::roll
{
    /** A handle drawn is taken within 7 px of its middle whatever lies under it, and within 13 px where nothing else is. */
    inline constexpr double kDotHit = 7.0, kNearHit = 13.0;

    /** The pointer is on a lane's curve within 7 px. */
    inline constexpr double kCurveHit = 7.0;

    /** A note's end: its last 10 px, at most 30 % of the note, and 4 px past it. Its start the same way, but a note under 12 px
        has no start of its own: there would be nothing left to move it by. */
    inline constexpr double kEndPixels = 10.0, kEndShare = 0.3, kPastNote = 4.0, kMinStartPixels = 12.0;

    enum class SpotKind
    {
        empty,         // nothing: a box, or with a double-click a new note
        node,          // node k of the active lane
        slideLength,   // the diamond where a slide starts
        slideCurve,    // the diamond in the middle of a slide
        segment,       // the diamond that bends segment k
        start, end,    // the first and the last pixels of a note's line
        curve,         // the active lane's curve (Pitch: the line): a pull adds a node
        line,          // a note's line
        area,          // the band above a note's line
        paint          // Freehand: the note that gets painted
    };

    struct Spot
    {
        SpotKind kind = SpotKind::empty;
        std::string id;          // the note (empty: none)
        int k = -1;              // the node or the segment
        bool selected = false;   // the note is selected
        bool link = false;       // the press makes the selected note slide into this one (or the other way round)
        bool box = false;        // the press waits: a drag draws a box, a click does what a click on the note does
        bool handles = false;    // the note's handles show although it is not selected: the pointer is on it
        Point at;                // the middle of the handle, or where a pull puts the node

        bool isHandle() const noexcept
        {
            return kind == SpotKind::node || kind == SpotKind::slideLength || kind == SpotKind::slideCurve || kind == SpotKind::segment;
        }
        bool isNote() const noexcept
        {
            return kind == SpotKind::start || kind == SpotKind::end || kind == SpotKind::curve || kind == SpotKind::line || kind == SpotKind::area;
        }
    };

    /** The switches and the keys that change what a press does. */
    struct SpotAsk
    {
        bool free = false;      // Freehand
        bool nodes = false;     // the Nodes switch
        bool multi = false;     // Multi
        bool linkArm = false;   // Slide into waits for its click
        bool shift = false, ctrl = false;
    };

    /** The order (decision 13): (a) a handle that shows, within 7 px; (b) a note's line, the nearest one, selected or not: its
        end, its start, the lane's curve where that runs along it, else the note; (c) in a lane mode a note's curve, the
        selected notes first; (d) a handle within 13 px; (e) the band above a line, in a lane mode the selected notes first,
        else the nearest line; (f) nothing. Handles show on the selected notes and on the note under the pointer. */
    Spot spotAt (const RollGeometry& geo, const model::Clip& c, const doc::RollState& st, const SpotAsk& ask, double x, double y);

    /** Node k shows its dot: the first, the last, the picked and the selected one always, the others from 6 px apart. */
    bool nodeShown (const RollGeometry& geo, const model::Note& n, core::LaneId lane, int k, const doc::RollState& st);

    /** The diamond that bends segment k. None on a segment under 20 px, and none on a level one: a bend changes nothing there,
        and its middle is where a hand pulls to add a node. */
    std::optional<Point> segmentDiamond (const RollGeometry& geo, const model::Note& n, core::LaneId lane, int k);

    /** Where a pull from (x, y) puts its node: on the lane's curve. */
    Point pullPoint (const RollGeometry& geo, const model::Note& n, core::LaneId lane, double x, double y);

    /** How far (x, y) is from the curve a lane's nodes make. */
    double curveDistance (const RollGeometry& geo, const model::Note& n, core::LaneId lane, double x, double y);

    /** What is under the pointer and what it does, for the hint line (empty: the mode's own line). nodeCount: how many nodes
        the lane of the spot's note has. */
    std::string spotHint (const Spot& s, int mode, std::optional<core::LaneId> lane, int nodeCount);

    /** The same in a few words beside the pointer, on an end, a node or a curve (else empty). */
    std::string spotTip (const Spot& s, int mode, std::optional<core::LaneId> lane);

    enum class PointerShape { arrow, leftRight, upDown, fourWays, hand, finger, cross };
    PointerShape spotPointer (const Spot& s, int mode);
}
