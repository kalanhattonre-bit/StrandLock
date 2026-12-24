#include "ShapeTabRules.h"

#include "core/Lanes.h"

#include <cmath>

namespace sl::ui::rules
{
    namespace
    {
        double finiteOr (double x, double d) noexcept { return std::isfinite (x) ? x : d; }

        /** What the engine adds to a Tone line or a wheel on it (VoiceTick: O.tone + (M[6] - 0.5)). */
        double addedToTone (const core::Inst& I) noexcept
        {
            return finiteOr (I.offsets.tone, 0.0) + (finiteOr (I.macros[6], 0.5) - 0.5);
        }
    }

    const char* shapeRuleWhy (ShapeRule rule) noexcept
    {
        switch (rule)
        {
            case ShapeRule::filterOpen:
                return "Every note's Tone line is fully open, so the filter does nothing. Draw the Tone lines lower (5) to hear it.";
            case ShapeRule::noDecay:
                return "Decay falls to the Sustain level, and Sustain is at 100%. Turn Sustain down to hear it.";
            case ShapeRule::nothingDriven:
                return "Nothing is driven yet. Turn up Drive, or draw a Drive line on a note (9).";
            case ShapeRule::notHarmonic:
                return "Only the Harmonic character uses it. Pick Harmonic to hear it.";
        }
        return "";
    }

    bool wheelLowersTone (const core::Inst& I, const WheelValues& wheels) noexcept
    {
        const auto tone = static_cast<std::int8_t> (core::laneIndex (core::LaneId::tone));
        const double added = addedToTone (I);
        const auto lowers = [tone, added] (const core::ModWheel& wheel, double value)
        {
            return wheel.target == tone && std::isfinite (value) && value + added < 0.999;   // toneAllOpen's edge
        };
        return lowers (I.mod1, wheels[0]) || lowers (I.mod2, wheels[1]);
    }

    bool filterFullyOpen (const core::Inst& I, const model::Clip* clip, const WheelValues& wheels)
    {
        if (wheelLowersTone (I, wheels))
            return false;
        // the offset and the macro count as one, as the engine adds them
        core::Inst together = I;
        together.offsets.tone = addedToTone (I);
        return toneAllOpen (together, clip);
    }

    bool wheelDrives (const core::Inst& I, const WheelValues& wheels) noexcept
    {
        const auto drive = static_cast<std::int8_t> (core::laneIndex (core::LaneId::drive));
        const auto adds = [drive] (const core::ModWheel& wheel, double value)
        {
            return wheel.target == drive && std::isfinite (value) && value > 0.0;
        };
        return adds (I.mod1, wheels[0]) || adds (I.mod2, wheels[1]);
    }

    bool nothingDriven (const core::Inst& I, const model::Clip* clip, const WheelValues& wheels)
    {
        if (I.shape.driveAmount > 0.0 || wheelDrives (I, wheels))
            return false;
        if (clip == nullptr)
            return true;
        for (const auto& note : clip->notes)
        {
            if (note == nullptr)
                continue;
            if (note->genOf (core::LaneId::drive).has_value())
                return false;
            for (const auto& q : note->lane (core::LaneId::drive))
                if (q.v > 0.0)
                    return false;
        }
        return true;
    }

    ShapeFades shapeFades (const core::Inst& I, const model::Clip* clip, const WheelValues& wheels)
    {
        ShapeFades out;
        const auto set = [&out] (ShapeRule r, bool faded)
        {
            Fade& f = out[static_cast<std::size_t> (r)];
            f.faded = faded;
            f.notes = 0;
            f.reason = faded ? shapeRuleWhy (r) : "";
        };
        set (ShapeRule::filterOpen, filterFullyOpen (I, clip, wheels));
        set (ShapeRule::noDecay, I.shape.ampSustain >= kFullSustain);
        set (ShapeRule::nothingDriven, nothingDriven (I, clip, wheels));
        set (ShapeRule::notHarmonic, I.shape.driveChar != core::DriveCharacter::harmonic);
        return out;
    }
}
