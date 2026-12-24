#pragma once

// The amp envelope of a voice (M8.6; docs/shaping/shape-spec.md section 1, a port of tools/shaping/shape-ref.js AmpEnvelope):
// Attack, Decay, Sustain and Release, the 5 ms steal, and the 10 ms fade-in of a chased voice.
//
// The attack is a straight line. Decay and Release are one family of falls from 1 to 0: straight up to 60 ms, bent into a natural
// fall from 600 ms on, and always over after exactly the time that is set. At the defaults (8 ms, 300 ms, 100 %, 60 ms) the envelope
// is M8.5's, bit for bit.
//
// The picture on the Shape tab draws amp::makeFall and amp::fallAt too, so it cannot disagree with the sound.

#include "engine/EngineConfig.h"

#include <cstdint>

namespace sl::engine
{
    /** The envelope's stage (JS ST_ATTACK .. ST_STEAL; M8.6 adds the decay). */
    enum class EnvStage : std::uint8_t { attack = 1, sustain = 2, release = 3, steal = 4, decay = 5 };

    namespace amp
    {
        inline constexpr double kLineMs = 60;             // a fall up to this long is a straight line ...
        inline constexpr double kBentMs = 600;            // ... and from here on it is fully bent
        inline constexpr double kBend = 5;                // e^-5 (-43 dB) of the exponential is left when it lands on 0
        inline constexpr double kChaseSkipAttackMs = 10;  // a chase takes an attack this short as finished

        /** One fall from 1 to 0: y = y * r + c every sample. step = 1 / (its length in samples). */
        struct Fall
        {
            double r = 1, c = 0, k = 0, step = 0, E = 0;
        };

        /** How bent a fall of this many ms is: 0 = a line, kBend = fully. */
        double bend (double ms) noexcept;

        Fall makeFall (double step, double ms) noexcept;

        /** The fall's value n samples after its start. */
        double fallAt (const Fall& f, double n) noexcept;

        /** The step of a fade that takes ms, or pieceSamples when that is shorter (M8.5's quarter piece; 0 = no piece). */
        double fadeStep (double ms, double sr, double pieceSamples) noexcept;

        /** The length the bend is taken from: ms while the step is ms's own, else what the piece allows. */
        double effMs (double ms, double sr, double step) noexcept;

        /** The first piece of a divided note has no attackMax, though every later piece has one. So when the note that cuts it is
            at least as long as it is (pieces are equal), its attack keeps to the same quarter piece. l, attackMax and releaseMax in
            beats, db = beats per sample. An Attack of 8 ms or less is never touched. */
        double firstPieceAttack (double ms, double l, double attackMax, double releaseMax, double db, double sr) noexcept;

        /** The whole samples an attack with this step takes. */
        std::int64_t attackSamples (double aStep) noexcept;

        /** Where a chase into a chain that closes on itself counts from. */
        struct ClosingChase
        {
            std::int64_t n = 1;      // the passes one envelope covers: more than 1 when the attack is longer than a pass
            std::int64_t back = 0;   // the passes from the envelope's start to this one
            bool again = false;      // it began at a closing step, not with the voice
        };

        /** pass = the closing steps since bar 1 (0 = the first pass), na = the attack's samples. */
        ClosingChase closingChase (std::int64_t pass, std::int64_t na, double passSamples) noexcept;
    }

    class AmpEnvelope
    {
    public:
        /** A voice starts: the attack begins from silence. attackPieceSamples: a restarted piece's limit, 0 = none. */
        void init (double sampleRate, double attack, double decay, double attackPieceSamples) noexcept;

        /** Voice::retakePlace: the closing step of a chain that goes round for ever. A new attack from the level the envelope has,
            in the Attack's own time, then the decay. An attack still under way goes on as it is. At Sustain 100 % nothing changes. */
        void retake (double attack, double decay, double sustain) noexcept;

        /** The envelope a voice has age samples after it began, in one step, and its 10 ms chase fade-in from silence. */
        void chase (std::int64_t age) noexcept;

        /** The same for an envelope that began at a closing step, age samples ago. len = the samples from the closing step where the
            envelope before it began to that one. */
        void chaseClosing (std::int64_t age, std::int64_t len, double sustain) noexcept;

        /** Once: the fall over ms (or pieceSamples, when the note's own end cuts it short) from the level the note has. */
        void release (double ms, double pieceSamples, double sustain) noexcept;

        void steal() noexcept;

        /** T1: a heard note is replaced or stopped. As steal, over ms, whatever the Release says; a steal under way goes on. */
        void fadeOut (double ms) noexcept;

        /** The envelope of n samples into out. s0, ds = Sustain at the tick's start and its step per sample (0 when it does not
            move), ph = the samples into the tick. */
        void run (double* out, int n, double s0, double ds, int ph) noexcept;

        /** The attack's length in samples. */
        std::int64_t attackLength() const noexcept { return na; }

        //==========================================================================================
        // State. Public, as the voice's own fields are: the planner, the display and the scheduler read it.

        EnvStage st = EnvStage::attack;
        double env = 0;                  // the level with the chase fade in it, after the last sample
        bool done = false;               // a release or a steal has landed on 0
        double relMs = 0;                // the length a release really plays, once released

    private:
        void begin (std::int64_t age, double from) noexcept;

        double sr = kDefaultSampleRate;
        double aStep = 0, sStep = 0;     // the attack's and the steal's step
        double attackMs = 0;
        amp::Fall dec;
        std::int64_t na = 1, aLeft = 1;  // the attack's samples, and those still to come
        bool again = false;              // the attack ends when aLeft is out, not at the level 1
        bool fresh = false;              // chased to this very sample: e comes from y and Sustain
        double e = 0;                    // the level before the chase fade; in a release or a steal the level itself
        double y = 1;                    // how much of the decay is left, 1..0: apart from Sustain, so Sustain may move at any time
        double fade = 1, fStep = 0;      // the chase's fade-in
        double rr = 1, rc = 0;           // the release
    };
}
