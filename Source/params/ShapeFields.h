#pragma once

// Which parameter is which field of core::ShapeSettings (M8.6): the one list. ParamBridge reads the parameters into an Inst and
// writes a patch back along it, so sound presets, kits, the prototype import and Undo take a new Shape parameter with them.

#include "ParamIds.h"
#include "core/Inst.h"

namespace sl::params
{
    /** fn (P, field) for every Shape parameter in parameter order. shape: a core::ShapeSettings, const or not. A field is a
        double, a bool or an enum whose values are the choice's indices. */
    template <class Shape, class Fn>
    constexpr void forEachShapeField (Shape& shape, Fn&& fn)
    {
        fn (P::ampAttack, shape.ampAttack);
        fn (P::ampDecay, shape.ampDecay);
        fn (P::ampSustain, shape.ampSustain);
        fn (P::ampRelease, shape.ampRelease);
        fn (P::driveAmount, shape.driveAmount);
        fn (P::driveChar, shape.driveChar);
        fn (P::driveHarm, shape.driveHarm);
        fn (P::driveMix, shape.driveMix);
        fn (P::driveAutoGain, shape.driveAutoGain);
        fn (P::driveQuality, shape.driveQuality);
        fn (P::toneRes, shape.toneRes);
        fn (P::toneType, shape.toneType);
    }
}
