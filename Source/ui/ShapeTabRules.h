#pragma once

// What the Shape tab's controls (M8.6, PLUGIN-PLAN 7.12; docs/shaping/ui-spec.md section 3) can do with the settings and the
// notes now: a control with nothing to do is dim and says why, as on the Sample tab. These rules are the plugin's own (the
// prototype has no Shape tab), so they stand apart from SampleTabRules, whose list the fixtures compare with the prototype's.
//
// To add a rule: a line in ShapeRule, its sentence in shapeRuleWhy, its test in shapeFades, and kNumShapeRules.

#include "ui/SampleTabRules.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace sl::ui::rules
{
    enum class ShapeRule : std::uint8_t
    {
        filterOpen,   // Filter Type and Resonance: the filter is fully open everywhere
        noDecay,      // Decay: Sustain is at 100 %, so there is nothing to fall to
        nothingDriven,   // Harmonics, Mix, Auto Gain and Quality: no note, key or wheel is driven
        notHarmonic   // Harmonics: another Character is picked
    };

    inline constexpr int kNumShapeRules = 4;

    /** From this Sustain on it counts as 100 % (it reads so): Decay does nothing, and the envelope's picture shows none. */
    inline constexpr double kFullSustain = 0.995;

    using ShapeFades = std::array<Fade, kNumShapeRules>;

    inline const Fade& shapeFadeOf (const ShapeFades& f, ShapeRule r) noexcept { return f[static_cast<std::size_t> (r)]; }

    /** The sentence a dim control's hint line and tooltip end with. */
    const char* shapeRuleWhy (ShapeRule rule) noexcept;

    /** The two mod wheels' values now, 0..1; not a number while a wheel has not been moved (or was let go). Wheel 2 is aimed
        at Tone from the start, so its aim alone says nothing: only a wheel that has moved counts. */
    using WheelValues = std::array<double, 2>;
    inline constexpr WheelValues kWheelsAtRest { std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::quiet_NaN() };

    /** True while a mod wheel holds Tone below fully open for the live keys. */
    bool wheelLowersTone (const core::Inst& inst, const WheelValues& wheels) noexcept;

    /** True when no note, no live key and no wheel lowers Tone: every Tone line with the whole-clip offset and the Tone
        macro added (as the engine adds them) stays fully open. */
    bool filterFullyOpen (const core::Inst& inst, const model::Clip* clip, const WheelValues& wheels = kWheelsAtRest);

    /** True while a mod wheel adds Drive to the live keys. */
    bool wheelDrives (const core::Inst& inst, const WheelValues& wheels) noexcept;

    /** True when nothing goes through the Drive stage: the knob is at 0, every note's Drive line is flat 0 with no pattern or
        random on it (the note the live keys follow is one of them), and no wheel adds Drive. */
    bool nothingDriven (const core::Inst& inst, const model::Clip* clip, const WheelValues& wheels = kWheelsAtRest);

    /** Every rule's state now. clip may be null (no notes). */
    ShapeFades shapeFades (const core::Inst& inst, const model::Clip* clip, const WheelValues& wheels = kWheelsAtRest);
}
