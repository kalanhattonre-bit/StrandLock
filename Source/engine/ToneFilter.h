#pragma once

// The Tone filter of a voice (M8.6; docs/shaping/shape-spec.md section 4, a port of tools/shaping/shape-ref.js ToneCore and
// ToneFilter): Low-pass, Band-pass or High-pass, swept by the Tone lane, with Resonance.
//
// Two forms of the same filter:
// - plain: Low-pass with no Resonance, and the open Low-pass and Band-pass (Tone 1). It is M8.5's low-pass as it was
//   (Biquad::setLow and Biquad::run, stepping at the tick), so a project that never touches the new settings plays the same bits;
// - everything else: a state-variable filter whose settings move in a straight line across the tick. A biquad whose
//   settings move that fast overshoots at high Resonance; this form stays calm.
// Going from one to the other carries the two states across, so the change makes no step.
//
// A change of type while a note sounds fades from the old filter to a new one over 20 ms. No allocation; everything is a member.

#include "core/Inst.h"
#include "engine/Biquad.h"
#include "engine/EngineConfig.h"

#include <cstdint>

namespace sl::engine
{
    namespace tone
    {
        inline constexpr double kResOctaves = 4;                        // Resonance 1: Q = 0.7071 x 2^4 = 11.3, a peak of 21 dB
        inline constexpr double kOpenFrom[3] = { 0.9, 0.9, 0.75 };      // from here up to Tone 1 the type opens and Resonance fades out
        inline constexpr double kHighBase = 7.5, kHighOct = 11.3;       // High-pass: 7.5 Hz at Tone 1 .. 18.9 kHz at Tone 0
        inline constexpr double kLevelPow[3] = { 0.2, 0.4, 0.25 };      // the level goes down as (0.7071 / Q) ^ this, by type
        inline constexpr double kTypeFadeSeconds = 0.02;

        /** 1 up to kOpenFrom, down to exactly 0 at Tone 1 (smoothstep). */
        double closed (core::ToneType type, double v) noexcept;

        /** The Resonance in effect: it fades out as the filter opens. */
        double resNow (core::ToneType type, double v, double res) noexcept;

        double resQ (double rEff) noexcept;
        double toneHz (core::ToneType type, double v) noexcept;
        double toneLevel (core::ToneType type, double q) noexcept;

        /** The frequency as played: toneHz kept inside the filter's range at this sample rate (the display's lpHz). */
        double clampedHz (core::ToneType type, double sr, double v) noexcept;

        /** True where the Tone filter must be M8.5's: Low-pass with no Resonance, and the open Low-pass and Band-pass. */
        bool isPlain (core::ToneType type, double v, double res) noexcept;

        /** The state-variable filter's settings: y = m0 x + m1 v1 + m2 v2 (v1 the band, v2 the low-pass). */
        struct Svf
        {
            double g = 0, k = 0, m0 = 0, m1 = 0, m2 = 0;
        };

        Svf svfSet (core::ToneType type, double sr, double v, double res) noexcept;
    }

    /** Two of these live in a voice: the one that plays and, for 20 ms after a change of type, the one before. */
    class ToneCore
    {
    public:
        void start (core::ToneType type, double sampleRate, double v, double res) noexcept;

        /** Voice::retakePlace in the middle of a tick (ph > 0), before its new tick: the line ends where it has got to. Not for
            the plain form: it does not glide, and its settings belong to its coefficients. */
        void cut (int ph) noexcept;

        void tick (double v, double res) noexcept;

        /** No glide: the old filter of a type change stands still. */
        void hold() noexcept { p0 = p1; }

        /** Filters n samples of one channel (0 left, 1 right) from sample ph of the tick. True when the guard reset the state. */
        bool run (double* buf, int channel, int n, int ph) noexcept;

        core::ToneType getType() const noexcept { return type; }
        bool isPlainForm() const noexcept { return biquad; }
        const tone::Svf& lineStart() const noexcept { return p0; }
        const tone::Svf& lineEnd() const noexcept { return p1; }

    private:
        core::ToneType type = core::ToneType::low;
        double sr = 48000.0;
        Biquad lp[2];                // the plain form's settings, and both forms' states (z1, z2) per channel
        tone::Svf p0, p1;            // the settings at the tick's start and end
        double hz = 0;               // the frequency of the last tick
        bool biquad = true;          // the plain form plays
        bool landed = false;         // the last tick glided onto the plain settings
    };

    class ToneFilter
    {
    public:
        /** A voice starts: no filter yet; its first tick starts one at its settings, with no glide. */
        void init (double sampleRate) noexcept;

        /** Voice::retakePlace, before its new tick. The old filter of a type change stands still already; its fade goes on. */
        void cut (int ph) noexcept;

        /** Once per tick. */
        void tick (core::ToneType type, double v, double res) noexcept;

        /** Filters n (at most kCtrl) samples of both channels from sample ph of the tick. How many times the guard reset a state. */
        int run (double* left, double* right, int n, int ph) noexcept;

        bool isFading() const noexcept { return xLeft > 0; }
        const ToneCore& playing() const noexcept { return cores[now]; }

    private:
        double sr = 48000.0;
        ToneCore cores[2];
        int now = 0;                 // the one that plays; the other is the one before
        bool started = false;
        std::int32_t xLeft = 0, xLen = 1;
    };
}
