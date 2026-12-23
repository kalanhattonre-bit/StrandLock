#pragma once

// Rec (PLUGIN-PLAN 7.10 decisions 1 and 2; sl-ui.js "record"): the notes played live become notes of the clip. The audio
// thread's RecTap (engine/RecTap.h) says what was played and exactly when; the Recorder, on the message thread, builds the
// notes and their curves, as the prototype's commitRec does.
//
// - Each played note joins the clip when its key comes up (or the pedal that held it), with no undo step of its own.
// - A pass is one undo step "Record (n notes)". It ends when the clip goes round, on Stop, when Rec goes off, when the
//   position jumps, and just before any other edit (endPass; the processor calls it).
// - A note still sounding when the clip goes round is written up to the loop end and carries on from beat 0.
// - The Grid snaps a note's start, never its end. A key outside the roll's rows (C0 to C6) lands octaves inside them.
// - The bend goes to the Pitch lane as 0.5 + bend x bendRange / 24. The lane holds 12 semitones either way, so a bend past
//   that is recorded as 12, and a toast says so once a pass. Each wheel that was moved goes to its target lane. The
//   curves keep the played values within 0.012 (recordedCurve).
// - With a live template (W4) the note takes the template's lanes first, as the key played them: timed from key-down in the
//   template's beats, the last values held. The wheels and the bend go over them.
// - Past 4096 notes (or any other cap) the pass stops adding notes and says so; what it has is still one undo step.
//
// No JUCE. Message thread only.

#include "ClipDocument.h"

#include "core/Lanes.h"
#include "engine/RecTap.h"
#include "model/Clip.h"
#include "model/ClipEdit.h"
#include "model/Node.h"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace sl::doc
{
    /** The roll's rows (C0 to C6; sl-ui.js MINP, MAXP). */
    inline constexpr int kRecLowestKey = 24, kRecHighestKey = 96;

    /** The curves' tolerance (the M8 table; the prototype's is 0.015). */
    inline constexpr double kRecCurveTol = 0.012;

    /** One value a lane was played at: t over the note (0..1), v the lane's value (0..1). */
    struct RecPoint
    {
        double t = 0.0, v = 0.0;
    };

    /** The played values as a lane: Ramer-Douglas-Peucker at kRecCurveTol, every segment smooth (as the prototype's), then
        more of the played points where the smooth curve would stray further than that from one. points: t from 0 to 1, each
        later than the one before. At most 128 nodes; a longer curve is simplified until it fits (model::capNodes). */
    model::NodeList recordedCurve (const std::vector<RecPoint>& points);

    /** The live template's lane as a key played it (W4, plan 7.10 decision 4), as the lane of a note length beats long that
        began into beats after its key-down. The template's own nodes, cut or with its last value held on; where they cannot
        draw the same curve (a pattern, or a smooth last segment that would bow), the curve the engine plays in straight
        lines, as Turn into nodes makes it. */
    model::NodeList templateLane (const model::Note& note, core::LaneId lane, double into, double length);

    /** What the Recorder needs from the project (the processor; a test gives its own). */
    struct RecorderHost
    {
        std::function<model::ClipPtr()> clip;
        std::function<EditOutcome (model::EditResult)> add;           // the clip with one more note: shown and played, no undo step
        std::function<void (const std::string&)> commit;             // an undo step with this label
        std::function<double()> grid;                                 // beats, 0 for Free
        std::function<int()> bendRange;                               // semitones
        std::function<std::array<int, 2>()> wheelTargets;             // lane indices, -1 for off
        std::function<void (const std::string&, int)> toast;          // the text, and how long it shows (ms)
        std::function<model::NotePtr()> liveTemplate;                 // the note live keys follow, or null (W4)
    };

    class Recorder
    {
    public:
        explicit Recorder (RecorderHost host);

        /** Rec went on: this session's events count from now. droppedSoFar: the tap's count now. */
        void arm (std::uint32_t session, std::uint32_t droppedSoFar);

        /** Rec went off: the events taken so far are played, the keys still down end at beat, and the pass ends. droppedSoFar:
            the tap's count now (no later event may tell it). */
        void finish (double beat, std::uint32_t droppedSoFar);

        /** Another project was loaded: nothing recorded so far is this clip's. */
        void forget();

        /** Takes the events waiting in the queue. */
        void take (engine::RecQueue& queue);

        /** Builds the notes of the events taken. */
        void play();

        /** The notes added since the last step become one undo step. */
        void endPass();

        /** Notes added that are no undo step yet. */
        int passNotes() const noexcept { return added; }

        /** The step endPass would make: "Record (3 notes)". */
        std::string passLabel() const;

        /** True while the Recorder itself changes the clip (that edit does not end the pass). */
        bool isAdding() const noexcept { return adding; }

    private:
        struct Sample
        {
            double beat = 0.0;
            double wheel[2] = { 0.0, 0.0 };   // NaN: the lanes rule
            double bend = 0.0;
        };

        struct Held
        {
            int key = 60;
            double velocity = 0.8;
            double start = 0.0;
            double into = 0.0;    // beats it sounded before start (it carried on over the loop end or a jump)
            bool pedal = false;   // the key is up; the sustain pedal holds the note
            std::int64_t since = -1;   // the engine's sample this start is on: a jump or an end there has nothing before it
            bool carried = false;      // it came over the loop end or a jump
            std::vector<Sample> samples;
        };

        void handle (const engine::RecEvent& e);
        void sayDropped();
        static Sample sampleOf (const engine::RecEvent& e, double beat);
        void endAll (double beat);
        void carryOver (double endBeat, double startBeat, const engine::RecEvent& e);
        void write (const Held& note, double endBeat, bool carriesOn);
        std::vector<RecPoint> pointsOf (const Held& note, double shift, double start, double length,
                                        const std::function<double (const Sample&, double t)>& value, bool moving) const;

        RecorderHost host;
        std::vector<engine::RecEvent> waiting;
        std::vector<Held> held;
        std::uint32_t session = 0;       // 0: Rec is off
        std::uint32_t dropped = 0;       // the tap's count at the last event
        std::uint32_t droppedAtArm = 0;
        bool droppedSaid = false;
        double lastBeat = 0.0;
        double step = 0.06;              // 30 ms in beats
        int added = 0;
        bool full = false;               // a cap refused a note: this pass adds no more
        bool fullSaid = false;
        bool bendSaid = false;           // this pass has said that a bend went past what the Pitch lane holds
        bool adding = false;
    };
}
