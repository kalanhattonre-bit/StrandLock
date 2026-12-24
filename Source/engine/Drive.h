#pragma once

// M8.6 Drive (docs/shaping/drive-spec.md): the saturation stage of one voice, right after the heads and before Hollow, and
// the level reference that says how hard a sound is driven. A line by line port of tools/shaping/drive-ref.js: plain
// doubles, only + - * / sqrt floor and compares in the audio path, so Windows and Linux give the reference's own bits.
//
// How the voice uses a stage (the spec, section 1; NOTES-M8.6 "D" has the hand-off):
//   prepare (sr)                 when the sample rate is set
//   reset()                      a new voice, or a voice after a chase: the next tick is a first tick
//   beginTick (values)           once per 32-sample tick, after the lanes were read
//   if (on()) process (...)      each run of the tick, after the heads: buf is changed in place
//   retake (ph)                  the voice takes its place again after ph samples of the tick
// While on() is false the voice does not call process at all, and its sound is bit for bit the undriven one.
//
// Both channels run together, one SSE2 register per pair of doubles (left low, right high). The same steps also run one
// channel at a time in plain C++ (useScalar, and every machine without SSE2); test_drive compares the two bit for bit.
//
// Nothing here allocates, locks or waits, except DriveLevels::build, which belongs off the audio thread.

#include "engine/EngineConfig.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace sl::engine
{
    /** The Characters and Qualities, in the order of the parameters' choices. */
    inline constexpr int kDriveSoft = 0, kDriveTape = 1, kDriveHarmonic = 2, kDriveHard = 3, kDriveFold = 4;
    inline constexpr int kNumDriveCharacters = 5;
    inline constexpr int kDriveOff = 0, kDrive2x = 1, kDrive4x = 2;
    inline constexpr int kNumDriveQualities = 3;

    inline constexpr double kDriveMaxDb = 60;        // the knob's 36 and the lane's 24
    inline constexpr double kDriveRefFloor = 0.001;  // -60 dBFS: the quietest Region the drive is measured against

    /** What one tick asks of the stage. */
    struct DriveTick
    {
        double db = 0;                    // the Drive knob + 24 x the lane, read at the tick's start
        bool armed = false;               // some note of the slide chain has a Drive lane above 0 anywhere
        int character = kDriveSoft;
        double harmonics = 0.5;           // 0 = even, 1 = odd (Harmonic only)
        double mix = 1;
        bool autoGain = true;
        int quality = kDrive2x;
        double ref = 0;                   // DriveLevels::ref of the Region (0: silent, the floor is used)
    };

    /** The tracked values: what the stage has got to on its way to a tick's values. */
    struct DriveTracked
    {
        double d = 0, ref = 1, mix = 1, harm = 0.5, autoGain = 1;
    };

    /** One tick's numbers for a curve: input gain, dry, curve, and Harmonic's even and odd parts. */
    struct DriveCoefs
    {
        double gi = 0, cx = 0, cw = 0, ce = 0, co = 0;
    };

    /** JS coefs (ch, t, out). */
    DriveCoefs driveCoefs (int character, const DriveTracked& t) noexcept;

    // The reference's own small functions (for the tests; the audio path has them inside).
    double drivePow2 (double x) noexcept;               // 2^x: a power series and an exact power of two
    double driveDbGain (double db) noexcept;            // 10^(db / 20)
    double driveSin (double u) noexcept;                // Fold's curve
    double driveHardMean (double a, double b) noexcept; // the mean of the hard clip over the line from a to b

    /** The level reference (plan 7.12 decision 12): sum x^2 / (1.2533 x sum |x|) over the Region, which is the RMS on noise
        and does not move with the silence round a hit. Two running sums kept at every 256th frame; the audio thread reads
        four points of them. */
    class DriveLevels
    {
    public:
        static constexpr std::int64_t kStep = 256;

        /** Builds the tables of a sound of `frames` frames; read (channel, frame) gives a sample as a double (mono: the
            right channel reads the left one). Allocates: off the audio thread only. */
        template <class Read>
        void build (std::int64_t frames, Read&& read)
        {
            n = frames > 0 ? frames : 0;
            const std::int64_t m = (n + kStep - 1) / kStep;
            sq.assign (static_cast<std::size_t> (m + 1), 0.0);
            ab.assign (static_cast<std::size_t> (m + 1), 0.0);
            double s = 0, a = 0;
            for (std::int64_t i = 0; i < n; ++i)
            {
                double l = read (0, i), r = read (1, i);
                if (! (l > -1e6 && l < 1e6))
                    l = 0;   // NaN and infinity count as silence
                if (! (r > -1e6 && r < 1e6))
                    r = 0;
                s += 0.5 * (l * l + r * r);
                a += 0.5 * (std::abs (l) + std::abs (r));
                if (i % kStep == kStep - 1 || i == n - 1)
                {
                    const auto k = static_cast<std::size_t> (i / kStep + 1);
                    sq[k] = s;
                    ab[k] = a;
                }
            }
        }

        /** JS levelRef (tab, rs, len): the reference of the Region from frame rs over len frames (RegionState rs and L).
            0 for silence, for an empty sound and before build. */
        double ref (double rs, double len) const noexcept;

        std::int64_t frames() const noexcept { return n; }
        std::size_t entries() const noexcept { return sq.size(); }
        double squares (std::size_t i) const noexcept { return sq[i]; }
        double sums (std::size_t i) const noexcept { return ab[i]; }

    private:
        double at (const std::vector<double>& sum, double x) const noexcept;

        std::int64_t n = 0;
        std::vector<double> sq, ab;
    };

    /** JS DriveStage: one voice's stage, both channels. Plain data, no pointers. */
    class DriveStage
    {
    public:
        /** The constructor's part: the numbers that hang on the sample rate. Resets the stage too. */
        void prepare (double sampleRate) noexcept;

        void reset() noexcept;
        void beginTick (const DriveTick& tick) noexcept;
        void retake (int ph) noexcept;

        /** False: the plain sound; do not call process. */
        bool on() const noexcept { return running && ! (kind == Fade::toDry && fadeLeft == 0); }

        /** Samples ph .. ph + n of the tick (ph + n <= 32), in place. Returns how many channels broke (NaN or a runaway
            state) and were started again: the voice adds that to Stats::filterResets. */
        int process (double* bufL, double* bufR, int n, int ph) noexcept;

        /** True: one channel at a time in plain C++, the same bits (the tests). */
        void useScalar (bool scalar) noexcept { scalarOnly = scalar; }

        // For the tests: where the running curve's numbers start and end in this tick.
        const DriveCoefs& tickStart() const noexcept { return cores[static_cast<std::size_t> (cur)].c0; }
        const DriveCoefs& tickEnd() const noexcept { return cores[static_cast<std::size_t> (cur)].c1; }
        int fadeSamples() const noexcept { return fadeLen; }

        static constexpr int kOuter = 8, kInner = 3;   // half-band sections, 1x <-> 2x and 2x <-> 4x

        /** JS Path, both channels: [0] left, [1] right. */
        struct Path
        {
            double u1[kOuter][4] {}, u2[kInner][4] {};   // up: last input (l, r) and last output (l, r) of each section
            double d1[kOuter][4] {}, d2[kInner][4] {};   // down
            double x1[2] {}, x2[2] {}, x3[2] {};         // the last three oversampled inputs
            double v1[2] {}, s1[2] {};                   // the curve's last input, and sqrt (1 + v1^2)
            double px[2] {}, py[2] {}, qx[2] {}, qy[2] {};   // Tape's emphasis and its inverse
            double mean[2] {}, c[2] {}, slow[2] {};      // the even part's mean and its speed; the slow average of the curve
            bool fresh[2] {};                            // nothing played yet: the first sample primes the state

            void reset (int channel) noexcept;
            bool ok (int channel) const noexcept;
        };

        /** JS Core: one Character at one Quality. */
        struct Core
        {
            int character = 0, quality = 0;
            double dcMin = 0, slowC = 0, eb0 = 0, eb1 = 0, ea1 = 0, eb0i = 0;
            DriveCoefs c0, c1;
            Path path;

            void begin (double sr, int ch, int q) noexcept;
            void prime (int channel, double x) noexcept;
            void run (const double* inL, const double* inR, double* outL, double* outR, int n, int ph, bool scalar) noexcept;
        };

    private:
        enum class Fade : std::uint8_t { none, fromDry, core, toDry };   // what a running crossfade goes from and to

        void startOn (int ch, int q, const DriveTracked& at) noexcept;

        double sr = 48000, stepDb = 0, stepRef = 1, stepUnit = 0;
        int fadeLen = kCtrl, idleTicks = 1;

        bool first = true, running = false;
        bool stale = false;           // retake moved c1 off the curve's own numbers: work them out again
        bool scalarOnly = false;
        Fade kind = Fade::none;
        int cur = 0, fadeLeft = 0, idle = 0;
        DriveTracked t, t0;           // the tracked values at the tick's end and at its start
        std::array<Core, 2> cores;
    };
}
