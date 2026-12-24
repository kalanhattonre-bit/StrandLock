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

    Spot spotAt (const RollGeometry& geo, const model::Clip& c, const doc::RollState& st, const SpotAsk& ask, double x, double y);
}
