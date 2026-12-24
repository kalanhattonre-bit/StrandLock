#pragma once

// sl::engine::Engine: the port of sl-engine.js's Engine (PLUGIN-PLAN 1.2, 1.3, 1.8, 1.10). This header is the
// M2 contract (plan 7.4): the engine chain implements it, the plugin chain codes against it. Keep the public
// API; private members and helpers are the engine chain's to change. Every comment says what the call does,
// from the JS, and where the plugin differs (plan 8.2).
//
// Threads. prepare (), forgetVersions () and the destructor run on the message thread while the audio thread is
// idle (prepareToPlay, releaseResources). Everything else runs on the audio thread, inside processBlock: it
// never allocates, locks, waits, logs or touches a file. Inputs land between process () calls, so a caller who
// wants an event on sample s renders up to s first (MidiRouter and HostSync split the block, plan 1.10).
//
// Versions. The engine keeps raw pointers into the Snapshot and SampleData it was given, and every voice keeps
// pointers into the version it plays (a deleted note's voice reads its old note through its 60 ms release; a
// voice stolen by a sample swap fades on the old sample). minEpochInUse () tells rt::VersionExchange::setInUse
// which versions are still read, so the message side frees only what nothing reads.
//
// The processor's block, in order (plan 1.3; Integration builds it):
//   for each pattern: if (snapshots[s].acquire()) engine.setPattern (s, snapshots[s].current(), snapshots[s].currentEpoch());
//   engine.setBankPlay (triggered, selected);   (one clip alone: engine.setSnapshot does both)
//   if (samples.acquire())   engine.setSample (samples.current(), samples.currentEpoch());
//   engine.setInst (ParamBridge::readInst (...)); engine.setBypass (...);
//   commands, MIDI and transport, each at its sample, with engine.process () for the stretches between;
//   for each pattern s: snapshots[s].setReads (every epoch of engine.snapshotReads() for s);
//   samples.setInUse (engine.minEpochInUse (VersionKind::sample));
//   every displayEvery (sr) samples: engine.fillDisplay (displaySlot.beginWrite()); displaySlot.endWrite();

#include "core/Inst.h"
#include "core/Snapshot.h"
#include "engine/Clock.h"
#include "engine/DisplayFrame.h"
#include "engine/EngineConfig.h"
#include "engine/InstSmoother.h"
#include "engine/SampleData.h"
#include "engine/Voice.h"

#include <array>
#include <cstdint>
#include <limits>
#include <memory>

namespace sl::engine
{
    class Voice;   // engine/Voice.h (engine chain): one sounding chain
    class Head;    // engine/Head.h (engine chain): one playhead of a voice

    /** setController's names: the JS 'mod1', 'mod2', 'bend' and 'sustain'. */
    enum class Ctrl : std::uint8_t { mod1 = 0, mod2 = 1, bend = 2, sustain = 3 };

    /** The two kinds of version the engine reads (minEpochInUse). */
    enum class VersionKind : std::uint8_t { snapshot = 0, sample = 1 };

    /** noteOn's options (JS opts). */
    struct NoteOnOpts
    {
        double startPos = std::numeric_limits<double>::quiet_NaN();   // 0..1 of the Region: where the heads start
                                                                      // (hold-on-waveform audition); NaN = none
        bool audition = false;   // M8: the mouse on the waveform or on a note, not a key: it never takes the live template
    };

    /** stats (): everything the JS stats () returns, plus the plugin's counters (plan 1.2, 1.8). */
    struct Stats
    {
        // The JS stats (), in its order (the fixtures' stats rows).
        std::int32_t voices = 0;          // voices that are not done
        std::int32_t grains = 0;          // st.load: the measured load of the stretch rendered last (grains + Lock taps
                                          // + Tape heads)
        std::int32_t thinnedHeads = 0;    // st.thinned: heads that want to sound but the budget holds back
        std::int32_t maxGrains = 0;       // st.maxLoad: the highest load since resetStats
        std::int32_t budget = 0;          // B = max (16, floor (192 x 48000 / sr))
        std::int64_t cuts = 0;            // fade tails cut at once (last resort, and a full 64-voice pool)
        std::int64_t steals = 0;          // voices stolen by polyphony (5 ms fade)

        // The plugin's additions.
        std::int64_t deferredStarts = 0;  // starts past the 256 of one segment, moved to the next segment (1.2)
        std::int64_t chaseTicks = 0;      // control ticks replayed by chases (1.8)
        std::int64_t nonFinite = 0;       // output samples the guard replaced, counted before the limiter (1.8)
        std::int64_t filterResets = 0;    // biquad NaN resets (1.8)
        double preLimiterPeak = 0.0;      // the largest |sample| after outGain, before the limiter

        // E1's addition (NOTES-M2): voices that are not done whose note asks for an engine this build does not play
        // yet and plays as Tape instead (Voice::asTape). Always 0 since M3 part L (every engine plays itself); kept
        // so the engine tests can check that no note stands in. The diagnostics page no longer shows it.
        std::int32_t tapeStandIns = 0;

        // M7 V4: reads of an octave level (engine/OctaveLevels.h): a Tape or Lock head's runs, and Voice or Cloud grains,
        // that read one, in all and by level (levelUses[0] is level 1). 0 means everything played read the sound itself,
        // as M3 did.
        std::int64_t levelReads = 0;
        std::array<std::int64_t, kMaxOctaveLevels> levelUses {};
    };

    class Engine
    {
    public:
        /** The JS constructor's defaults (48 kHz, defaultInst, no sample, no snapshot, stopped at beat 0).
            Allocates nothing: call prepare before process. */
        Engine() noexcept;
        ~Engine();

        Engine (const Engine&) = delete;
        Engine& operator= (const Engine&) = delete;

        //==========================================================================================
        // Message thread, while the audio thread is idle.

        /** The JS constructor: sr = clamp (sampleRate, 8000, 384000) (48000 if not finite), the budget for that
            rate, the limiter's release coefficient. Allocates the 64-voice pool the first time (the only place the
            engine allocates); later calls reuse it. Resets everything else as a new engine: no voices, stopped,
            beat 0, clocks, control grid, limiter, ramps and stats at rest. Drops the snapshot and the sample (the
            processor hands them back: VersionExchange::setPrepared (true) makes the next acquire () true) and
            keeps the inst. */
        void prepare (double sampleRate);

        /** releaseResources: every voice stops at once and the engine forgets its snapshot and sample, so it
            points at no version the message side may free once the exchanges are not prepared. Allocates
            nothing. */
        void forgetVersions() noexcept;

        //==========================================================================================
        // Audio thread.

        /** AudioProcessor::reset: every voice stops at once (no fade), the live key stack, the wheels, bend and
            sustain clear, the limiter and the ramps go to rest (ramps snap to their targets). Keeps the sample,
            snapshot, inst, transport and clocks. */
        void reset() noexcept;

        /** JS setSample: every voice is stolen (5 ms fade). C++ change (8.2 #23): a stolen voice finishes its
            fade reading the sample it was playing (it keeps that sample's epoch until it is done). nullptr = no
            sound: process renders silence and noteOn is ignored. The source rate played is
            clamp (sample->sr, 4000, 768000), or the engine's rate when sample->sr is not finite. */
        void setSample (const SampleData* sample, std::uint64_t epoch) noexcept;

        /** JS setInst: the engine's own clamps (core::clampForEngine) and outGainLin = 10^(outGain / 20). Call it
            every block with the parameters' values. Parameters of the ramp20ms class (macros, offsets, outGain,
            speed, drift, pitch, rootCents; plan 2.1, 2.3) move to the new value over the ramp time, one step per
            32-sample boundary of the control grid (outGain and the bypass fade interpolated per sample in the
            output loop); the others apply at the next tick, as the prototype. A value that does not change never
            ramps. */
        void setInst (const core::Inst& inst) noexcept;

        /** JS setSnapshot: the clip the engine plays (nullptr = no clip). Lb = max (1, bars) x max (1,
            beatsPerBar). Notes the JS filter drops (non-finite p, s or l, or l <= 0) are skipped. Every clip voice
            that is not done follows its note by id (Snapshot::byHash): a note that survived moves the voice to the
            new note at once (U = s + m Lb) and to this epoch; a deleted note's voice releases and keeps reading
            its old note, and its old epoch, until it is done. The engine resolves the "follow the instrument"
            markers every tick with core::resolve (plan 1.4). M8.5: this is the selected pattern's snapshot (setPattern for the
            selected slot, taken up at once). */
        void setSnapshot (const core::Snapshot* snapshot, std::uint64_t epoch) noexcept;

        //==========================================================================================
        // M8.5: the pattern bank (PLUGIN-PLAN 1.10 "Triggered play", 4 "M8.5"). Every pattern has its snapshot here, compiled
        // ahead of time. On Follow song the clip scheduler reads the selected pattern's, and everything is as with one clip. On
        // Triggered it reads the one a trigger holds, or none. The keys played live, and Rec, then have the song's own clock.

        /** One pattern's snapshot (nullptr = an empty slot). It is looked over here, once; the next setBankPlay takes it up when
            the slot plays. */
        void setPattern (int slot, const core::Snapshot* snapshot, std::uint64_t epoch) noexcept;

        /** Triggered play or Follow song, and the selected slot. Takes up what setPattern brought. Turning the switch lets the
            notes of the clip go; back on Follow song the selected pattern comes in where the song is, through a chase. The
            processor calls it every block, after its setPattern calls; with nothing new it does nothing. */
        void setBankPlay (bool triggered, int selected) noexcept;

        /** A trigger's note-on, at the next sample: the pattern before lets go (its notes fade out as at their note-off), and
            this one starts. beat is where it starts: 0 for Start From the note, the song's place in it for Locked to the song
            (the notes sounding there come in through the bounded chase; a beat below 0 waits for bar 1). It loops while it is
            held when its clip loops, and plays once to its end when not. Ignored on Follow song. */
        void triggerPattern (int slot, double beat = 0.0) noexcept;

        /** The trigger's note-off: the pattern lets go. Nothing when another pattern has taken over. */
        void releasePattern (int slot) noexcept;

        /** The slot that plays now, or -1: the one a trigger holds (until its end, with its loop off); on Follow song the
            selected one while the song runs. */
        int playingPattern() const noexcept;

        bool isTriggered() const noexcept { return triggered; }

        /** JS setTransport (plan 1.10). Starting: anchor at beat (0 if NaN), chase pending, the control grid
            restarts here (8.2 #21). Stopping: clip voices release; the free clock continues from beat (or from
            where the song was). Playing: a beat more than 0.1 beat from the engine's own clock (reduced modulo the
            clip with loop on) is a jump (clip voices release, chase at the new place); a smaller difference with an
            unchanged tempo and loop changes nothing; a tempo or loop change re-anchors to the host, cur + d
            (8.2 #3, with the scan horizon). Stopped: a beat (not NaN) or a tempo change re-anchors the free clock.
            Negative beats are never wrapped into the clip (8.2 #4). bpm is clamped to 10..999. */
        void setTransport (const Transport& transport) noexcept;

        /** JS noteOn: a live key. p = clamp (round (p), 0, 127); vel above 1 reads as 0..127 (MidiRouter sends
            vel / 127); vel <= 0 is noteOff. Ignored with no sample. With liveLegato and a key held, the newest held
            voice takes the new pitch and keeps its playhead. Otherwise a held voice on the same key releases and
            a new voice starts (id "live:" + p), stealing the oldest (released first, 5 ms) above polyphony. */
        void noteOn (double p, double vel, const NoteOnOpts& opts = {}) noexcept;

        /** JS noteOff: with liveLegato and other keys still held, the voice falls back to the last of them (same
            playhead); with sustain down it is held until sustain lifts; otherwise it releases (60 ms). */
        void noteOff (double p) noexcept;

        /** JS allNotesOff: every voice is stolen (5 ms fade) and the live key stack clears. MidiRouter sends
            CC120 and CC123 here. */
        void allNotesOff() noexcept;

        /** JS setController (name, value). mod1, mod2: the wheel's value 0..1 rides the wheel's target lane on live
            voices (a NaN value lets go, as releaseController). bend: -1..1 (x bendRange semitones on live voices).
            sustain: down when value >= 0.5; lifting it releases every sustained voice whose key is no longer held. */
        void setController (Ctrl controller, double value) noexcept;

        /** JS setController (name, null): mod1, mod2 let go (the lanes rule again); bend returns to 0; sustain
            lifts. */
        void releaseController (Ctrl controller) noexcept;

        /** JS process: overwrites L and R (both non-null, n samples) with the next n samples. Splits at the
            32-sample control grid and at note starts; chases (bounded, 8.2 #22), scans starts (binary search,
            8.2 #29), plans the budget, renders the voices in their order (float accumulation, plan 1.6 rule 10),
            then outGain, the bypass fade, the output guard (non-finite or beyond +-1e6 -> 0, counted), the
            limiter (instant attack, 80 ms release, ceiling 0.9) and the clamp at +-0.98. With no sample it
            renders silence and only the clock moves. n <= 0 does nothing. */
        void process (float* L, float* R, int n) noexcept;

        /** JS getDisplay () + stats () into the frame (plan 1.5): the voices that are not done, in voice order, with
            their heads that are on; up to 128 grains; the beat (songBeat), playing, the sample time; the output
            peaks since the last call (then reset). Writes every field the frame's counts cover. */
        void fillDisplay (DisplayFrame& frame) noexcept;

        /** JS stats (), plus the plugin's counters. */
        Stats stats() const noexcept;

        /** M8.6: the longest Release (ms) among the voices that ring out with a long one, 0 when none does: what the host is told
            the tail is, when the knob has been turned down since. */
        double longestTailMs() const noexcept;

        /** JS resetStats (maxGrains, cuts, steals), plus every plugin counter and the pre-limiter peak. */
        void resetStats() noexcept;

        /** The lowest epoch of that kind the engine still reads: its current snapshot (or sample) and every voice
            that is not done. rt::kNoEpoch when it reads none (VersionExchange::setInUse clamps that). For the snapshots
            this is the selected pattern's. */
        std::uint64_t minEpochInUse (VersionKind kind) const noexcept;

        /** M8.5: the same for each pattern's snapshots (every slot has its own exchange, with its own epochs). */
        std::array<std::uint64_t, kPatternSlots> snapshotEpochsInUse() const noexcept;

        /** M8.6: every snapshot version still read, by pattern, for VersionExchange::setReads: a note that rings out for 20 s keeps
            its own version and no other. At most one entry per voice and two more; an epoch is named once. */
        struct SnapshotReads
        {
            static constexpr int kMost = kVoicePool + 2;
            std::array<int, kPatternSlots> count {};
            std::array<std::array<std::uint64_t, kMost>, kPatternSlots> epochs;   // the first count of each are filled
        };
        void snapshotReads (SnapshotReads& out) const noexcept;

        //==========================================================================================
        // The plugin's additions (plan 2.3, 2.1 #49), audio thread.

        /** The ramp20ms smoothers' time (default 20 ms; 0 = every value jumps at the next tick, as the prototype:
            the parity tests set 0). */
        void setRampMs (double ms) noexcept;

        /** The host bypass (parameter 49): the output fades to silence (true) or back (false) over the ramp
            time, per sample; the voices keep running underneath. */
        void setBypass (bool bypassed) noexcept;

        /** Sets every ramp to its target now (state load, plan 2.3). */
        void snapRamps() noexcept;

        /** Every clip voice releases and, while the transport plays, the clip notes sounding now start again
            through a chase at the next sample (a jump's rule, with the clock where it is). The fix pass's addition
            (NOTES-M2): the processor calls it when decision 3's silence ends, so the notes under way come in
            where they are instead of at their next start. */
        void rechase() noexcept;

        /** M7 V4, a test-only switch (plan 4 M7 "fast reads"): off, every read plays the sound itself, as M3 and the
            prototype do, even on a sound with octave levels; on (the default, and always in the plugin), a read faster
            than 1.25x reads a level (engine/OctaveLevels.h). Kept across prepare (). */
        void setOctaveLevels (bool on) noexcept
        {
            levelsOn = on;
            ctx.levels = on;
        }
        bool octaveLevelsOn() const noexcept { return levelsOn; }

        /** M7 V4 (plan 7.9 decision 7a; sl-ui.js rawAuditionStart): holding the mouse on the waveform outside the
            Region plays the sound as recorded from pos (0..1 of its frames, the frame floor (pos x n)) at its own rate
            (its rate over the engine's), at 0.7 with a 12 ms fade in, until rawAuditionOff or the sound's end. A held
            one fades out first (a second hold replaces the first). It is added after the output stage, as the
            prototype's goes straight to its master: outGain and the limiter do not touch it, the bypass fade does. A
            read above 1.25x reads an octave level, as every read does. Ignored with no sound. */
        void rawAuditionOn (double pos) noexcept;

        /** The raw audition fades out over 30 ms (sl-ui.js rawAuditionStop) and then stops. */
        void rawAuditionOff() noexcept;

        //==========================================================================================
        // T1 (plan 7.14 decisions 1 to 8, EngineHear.cpp): hearing notes while they are edited, beside the song. A heard note is a
        // clip voice on a clock of its own, which starts at the note's start with the first sample rendered next. Nothing of the
        // song's touches it, it hands over to no note, and the live keys, Rec and playingPattern () do not know it. A new hearing
        // fades the one before out in 20 ms. With no hearing the engine runs as it did without these.

        /** The note with this id (its hash) in a pattern, at this tempo, from its start. chord: every note that sounds at the beat
            where it starts too, each from where it is there, by the chase's own rules. False when the pattern does not play such
            a note: then nothing sounds. */
        bool hearNote (int slot, std::uint32_t idHash, double bpm, bool chord) noexcept;

        /** A plain tone: the instrument at a pitch (parts of a semitone count) with no lane, wheel or bend. again: a new start.
            Else the tone that sounds moves to the pitch; one that has fallen silent starts again at the next semitone. */
        void hearTone (double pitch, double velocity, bool again) noexcept;

        /** The mouse button is up: a tone ends, and a note plays on until 4 s after its start at most. (Every hearNote and hearTone
            counts as held until this.) */
        void hearLetGo() noexcept;

        /** Everything heard fades out in 20 ms. */
        void hearStop() noexcept;

        /** The same for the notes of every pattern but this one. */
        void hearOnly (int slot) noexcept;

        /** A heard note or tone sounds (one that fades out after a new one does not count). */
        bool isHearing() const noexcept;

        //==========================================================================================
        // Read-only (any thread while the audio thread is idle; the audio thread itself at any time).

        double sampleRate() const noexcept { return sr; }

        /** Samples rendered since prepare (JS this.k). */
        std::int64_t sampleTime() const noexcept { return k; }

        // M8 W3 (RecTap.h): the clock and the live controllers at the next sample to be rendered.
        // M8.5: Rec writes into the selected pattern, so on Triggered this is that pattern's clock while a trigger holds it,
        // and else the song's, as on Follow song.
        const Clock& recClock() const noexcept { return ! triggered || active == selected ? clock : song; }
        bool isPlaying() const noexcept { return recClock().playing; }
        bool clipLoops() const noexcept { return recClock().loop; }
        double clipBeat() const noexcept { return recClock().songBeat (k); }   // the clip's beat while playing (JS songBeat)
        double clipLength() const noexcept { return recClock().Lb; }           // beats
        double tempo() const noexcept { return recClock().bpm; }
        bool isSustained() const noexcept { return sustain; }
        double bendNow() const noexcept { return ctx.bend; }              // -1..1
        /** A mod wheel's value (0 = Mod 1, 1 = Mod 2), NaN while the lanes rule (never moved, or let go). */
        double wheelNow (int i) const noexcept
        {
            return ctx.wheelTouched[i] ? ctx.wheel[i] : std::numeric_limits<double>::quiet_NaN();
        }

        /** Every version the engine reads now: its own snapshot and sample, and those of every voice that is not
            done (a releasing voice's old note, a stolen voice's old sample). f (VersionKind, const void* version,
            std::uint64_t epoch) once per pointer held, repeats included. The integration step's addition
            (NOTES-M2): the exchange test checks that none of them was freed. Audio thread, or while it is idle. */
        template <class F>
        void forEachVersionRead (F&& f) const
        {
            forEachSnapshotRead ([&f] (int, const core::Snapshot* s, std::uint64_t epoch) { f (VersionKind::snapshot, static_cast<const void*> (s), epoch); });
            if (src != nullptr)
                f (VersionKind::sample, static_cast<const void*> (src), srcEpoch);
            for (int i = 0; i < numVoices; ++i)
            {
                const Voice& v = voiceAt (order[static_cast<std::size_t> (i)]);
                if (v.done)
                    continue;
                if (v.src.data != nullptr)
                    f (VersionKind::sample, static_cast<const void*> (v.src.data), v.src.epoch);
            }
            for (const RawPlayer& r : raw)   // M7 V4: a raw audition fades out on the sound it started on
                if (r.data != nullptr)
                    f (VersionKind::sample, static_cast<const void*> (r.data), r.epoch);
        }

        /** M8.5: the snapshots alone, each with its slot: f (int slot, const core::Snapshot*, std::uint64_t epoch). */
        template <class F>
        void forEachSnapshotRead (F&& f) const
        {
            if (snap != nullptr)
                f (static_cast<int> (ctx.slot), snap, snapEpoch);
            for (int s = 0; s < kPatternSlots; ++s)
                if (const PatternSlot& p = slots[static_cast<std::size_t> (s)]; p.snap != nullptr)
                    f (s, p.snap, p.epoch);
            for (int i = 0; i < numVoices; ++i)
            {
                const Voice& v = voiceAt (order[static_cast<std::size_t> (i)]);
                if (! v.done && v.kind == VoiceKind::clip && v.snap != nullptr)
                    f (static_cast<int> (v.slot), v.snap, v.snapEpoch);
            }
        }

    private:
        /** M8.5: one pattern's snapshot, and what setSnapshot works out of it (setPattern does it once per version, so a
            trigger only switches). */
        struct PatternSlot
        {
            const core::Snapshot* snap = nullptr;
            std::uint64_t epoch = 0;
            int noteCount = 0;                               // notes the JS filter keeps
            bool searchable = false;                         // every note kept and sorted by s
            const core::NoteSnap* liveTemplate = nullptr;    // the note live keys follow
            bool fresh = false;                              // setBankPlay has not seen it yet
        };

        /** M7 V4: one raw audition (rawAuditionOn). It keeps the sound it started on, and that sound's epoch, until it is
            done, as a stolen voice does (8.2 #23). */
        struct RawPlayer
        {
            const SampleData* data = nullptr;   // null: free
            std::uint64_t epoch = 0;
            double pos = 0;                     // the frame it reads at the next sample
            double step = 1;                    // frames of the sound per output sample: its rate over the engine's
            int level = 0;                      // the octave level its step reads (0 = the sound itself)
            double age = 0;                     // samples played: the envelope rises from 0 to 1 over 12 ms of them
            double relEnv = 0, relAge = 0;      // once let go: the envelope then, and the samples since (it falls to 0 in 30 ms)
            bool held = false;                  // the output is 0.7 x the envelope x the sound
            std::uint64_t serial = 0;           // newer ones have higher numbers (the display shows the newest)
        };
        static constexpr int kRawPlayers = 4;

        struct VoicePoolDeleter
        {
            void operator() (Voice* pool) const noexcept;   // Engine.cpp: delete[] once Voice is complete
        };

        /** One start found by scanStarts (the JS {kS, X, U, m}). kKey is the sample the start belongs to (the
            sort key, as the JS kS); kS is where it really starts (kKey, or the segment's first sample for a start
            deferred past the 256 of a segment or caught up after a forward re-anchor). */
        struct StartEvent
        {
            std::int64_t kS = 0, kKey = 0;
            double U = 0, s = 0, p = 0;
            std::int64_t m = 0;
            std::int32_t index = 0;   // the note in snap->notes
        };

        /** A clock that was replaced at a tempo or loop change (8.2 #3): every start with kOf (U) < kR under
            it was already emitted, so scanStarts never emits it again. Expires once the scan has passed it. */
        struct ScanRule
        {
            double anchorBeat = 0, db = 1, horizonU = 0;
            std::int64_t anchorK = 0, kR = 0;
        };

        static constexpr int kMaxScanRules = 8;
        static constexpr std::int64_t kChaseNotBegun = std::numeric_limits<std::int64_t>::min();

        //------------------------------------------------------------------------------------------
        // Engine.cpp
        Voice& voiceAt (int slot) noexcept { return voicePool[static_cast<std::size_t> (slot)]; }
        const Voice& voiceAt (int slot) const noexcept { return voicePool[static_cast<std::size_t> (slot)]; }
        void releaseClipVoices (const Clock& was) noexcept;
        void letClipGo() noexcept;                 // M8.5: the clip's voices fade out, each on its own clock
        void playSlot (int slot) noexcept;         // M8.5: the clip scheduler reads this slot (setSnapshot's work)
        void playNothing() noexcept;               // M8.5: the clip scheduler reads no pattern
        void endPattern() noexcept;                // M8.5: no trigger is held any more
        void moveClip (const Transport& transport) noexcept;   // setTransport for the clip scheduler's clock
        void dropReleasedChases() noexcept;
        void compactVoices() noexcept;
        void clearScanState() noexcept;
        void liveStackRemove (int p) noexcept;
        bool liveStackHas (int p) const noexcept;
        void outputStage (float* L, float* R, int from, int count, int gridPos) noexcept;
        bool noteOk (const core::NoteSnap& X) const noexcept;

        // EngineSchedule.cpp
        Voice* allocVoice() noexcept;
        void admitVoice (int slot) noexcept;
        void addVoice (int slot, std::int64_t k0) noexcept;
        void scanStarts (std::int64_t k0, std::int64_t k1) noexcept;
        void collectStarts (double ua, double ub, std::int64_t k0, std::int64_t k1, std::int64_t lowK) noexcept;
        void offerStart (std::int32_t index, std::int64_t m, double U, std::int64_t k0, std::int64_t k1, std::int64_t lowK) noexcept;
        bool suppressed (double U) const noexcept;
        void startClip (const StartEvent& e) noexcept;
        /** A bounded chase's voice replays the chain up to this start and hands over to it by itself. */
        bool chaseReaches (const Voice& v, const StartEvent& e) const noexcept;
        void doChase (std::int64_t kNow) noexcept;
        /** T1: doChase for any clock and snapshot; hearing: its voices are heard ones, each with a copy of that clock. */
        void chaseNotes (const Clock& C, const core::Snapshot* sn, std::uint64_t epoch, std::int64_t kNow, bool hearing) noexcept;
        void continueChases (std::int64_t kNow) noexcept;
        void chaseSome (std::int64_t kNow, std::int64_t& budget32, bool hearing) noexcept;
        void finishChase (int slot, std::int64_t kNow) noexcept;

        // EnginePlan.cpp
        void plan() noexcept;
        void measure() noexcept;

        // EngineHear.cpp (T1)
        void endHeardNotes (std::int64_t kNow) noexcept;   // the 4 s of a note that is let go
        Voice* soundingTone() noexcept;                    // the newest tone that is not fading out, or null

        // EngineRaw.cpp (M7 V4): the raw audition. renderRaw adds the players to out[from .. from + count), the bypass
        // fade going from byp0 to byp1 over the grid cell (gridPos, as outputStage); stopRaw ends them at once.
        void renderRaw (float* L, float* R, int from, int count, int gridPos, double byp0, double byp1) noexcept;
        void stopRaw() noexcept;

        //------------------------------------------------------------------------------------------
        std::unique_ptr<Voice[], VoicePoolDeleter> voicePool;   // kVoicePool voices, made by the first prepare
        std::array<std::uint8_t, kVoicePool> order {};          // the voice list: pool slots in insertion order
        int numVoices = 0;
        std::array<bool, kVoicePool> slotUsed {};
        std::uint64_t serial = 0;
        bool anyChasing = false;

        // T1: hearing notes
        bool anyHeard = false;                  // a voice may be a heard one
        bool hearingHeld = false;               // the mouse button is down: a heard note plays to its end
        std::int64_t hearChaseK = kChaseNotBegun;   // where the last chord's chase ran: it goes on at the next grid cell, as doChase's
        int toneKey = 0;                        // the semitone the tone started at

        double sr = kDefaultSampleRate;
        std::int64_t k = 0;
        InstSmoother smoother;                  // what the voices read: ctx.inst points at smoother.current ()
        VoiceContext ctx;
        Clock clock;
        const core::Snapshot* snap = nullptr;
        std::uint64_t snapEpoch = 0;

        // M8.5: the bank. snap is always one slot's snapshot, or null. ctx.slot says which.
        std::array<PatternSlot, kPatternSlots> slots {};
        bool triggered = false;                 // Play on Triggered
        int selected = 0;                       // the pattern the roll shows: Follow song plays it, live keys take its template
        int active = -1;                        // Triggered: the slot a trigger holds
        Clock song;                             // Triggered: the song's clock, as clock is on Follow song (live keys, Rec)

        int noteCount = 0;                      // notes the JS filter keeps (this.notes.length)
        bool notesSearchable = false;           // every note kept and sorted by s: scanStarts may binary search
        const SampleData* src = nullptr;
        std::uint64_t srcEpoch = 0;
        VoiceSource source;                     // the current sample at its played rate (new voices get it)

        // transport (JS pendingChase, playStartK) and the plugin's control grid origin (8.2 #21)
        bool pendingChase = false;
        bool rejoin = false;             // M8.5: another slot was selected while the song plays: the next setTransport is a jump
        std::int64_t playStartK = 0;
        std::int64_t gridOrigin = 0;

        // live input
        std::array<std::uint8_t, 128> liveStack {};
        int liveCount = 0;
        bool sustain = false;

        // scanStarts: the fixed start list, the deferral past 256 starts, the scan rules of re-anchors
        std::array<StartEvent, kMaxStarts> starts {};
        int numStarts = 0;
        std::int64_t startCandidates = 0;
        bool deferActive = false;
        StartEvent deferCut {};                 // the last start emitted before the deferral (its key)
        std::array<ScanRule, kMaxScanRules> rules {};
        int numRules = 0;
        bool catchUpPending = false;
        double catchUpLowU = 0;

        // plan (): the wait list holds (slot, head) pairs; scratch voice orders
        std::array<std::uint16_t, kWaitList> waitList {};
        std::array<std::uint8_t, kVoicePool> scratch {};

        // output
        int budget = kBudget48k;
        double limG = 1, limRel = 0;
        double cellOut0 = 0, cellOut1 = 0, cellByp0 = 1, cellByp1 = 1;   // outGain (dB) and bypass at the grid cell's ends
        double rampMs = kRampMs;
        Stats st;
        float peakL = 0.0f, peakR = 0.0f;

        // M7 V4: the octave levels' switch (kept across prepare) and the raw auditions
        bool levelsOn = true;
        std::array<RawPlayer, kRawPlayers> raw {};
        std::uint64_t rawSerial = 0;
    };
}
