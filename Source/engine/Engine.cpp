// sl-engine.js Engine: the inputs, the clocks, process () and the output stage (PLUGIN-PLAN 1.2, 1.3, 1.8, 1.10).
// The scheduler (scanStarts, startClip, doChase, addVoice) is EngineSchedule.cpp, the budget planner EnginePlan.cpp,
// the display and stats EngineDisplay.cpp. Ported line by line from the JS; the plugin's changes are marked with
// their number in plan 8.2:
//   #3  a tempo or loop change re-anchors to the host (cur + d), with scan rules so no start is doubled or missed;
//   #4  negative beats are never wrapped into the clip (setTransport's wrap () and the jump anchor);
//   #6  ramp20ms parameters ramp on the control grid; outGain and the bypass fade ramp per sample;
//   #8  a 64-voice pool;
//   #21 the control grid counts from the last transport start;
//   #22 the chase is bounded (EngineSchedule.cpp);
//   #23 a voice stolen by a sample swap fades on its own sample (VoiceSource).
// M8.5: the 16 patterns' snapshots and the triggers (setPattern, setBankPlay, triggerPattern, releasePattern).
// Everything here except prepare () runs on the audio thread: no allocation, no lock, no wait.

#include "engine/Engine.h"

#include "core/JsCompat.h"
#include "core/JsMath.h"
#include "engine/EngineMath.h"
#include "rt/VersionExchange.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace sl::engine
{
    void Engine::VoicePoolDeleter::operator() (Voice* pool) const noexcept
    {
        delete[] pool;
    }

    Engine::Engine() noexcept
    {
        smoother.prepare (sr, rampMs);
        smoother.setTarget (core::clampForEngine (core::defaultInst()));
        ctx.sr = sr;
        ctx.inst = &smoother.current();
        ctx.clock = ctx.liveClock = &clock;
        clock.db = 2 / sr;
        budget = budgetFor (sr);
        st.budget = budget;
        limRel = 1 - core::jsExp (-1 / (kLimiterReleaseSeconds * sr));
        source = VoiceSource::of (nullptr, 0, sr);
    }

    Engine::~Engine() = default;

    //==============================================================================================
    // Message thread, audio idle.

    void Engine::prepare (double rate)
    {
        // JS constructor: this.sr = clamp (fin (opts.sampleRate, 48000), 8000, 384000)
        sr = std::isfinite (rate) ? clampJs (rate, kMinSampleRate, kMaxSampleRate) : kDefaultSampleRate;
        if (voicePool == nullptr)
            voicePool.reset (new Voice[kVoicePool]);   // the only allocation the engine makes
        numVoices = 0;
        slotUsed.fill (false);
        serial = 0;
        anyChasing = false;
        anyHeard = hearingHeld = false;
        k = 0;

        smoother.prepare (sr, rampMs);
        smoother.snap();
        ctx = VoiceContext();
        ctx.sr = sr;
        ctx.inst = &smoother.current();
        ctx.clock = ctx.liveClock = &clock;
        ctx.levels = levelsOn;   // M7 V4: the tests' switch survives prepare
        stopRaw();
        rawSerial = 0;

        clock = Clock();
        clock.db = 2 / sr;   // this.db = 2 / this.sr (120 bpm)
        song = clock;
        slots.fill (PatternSlot());
        triggered = false;
        selected = 0;
        active = -1;
        snap = nullptr;
        snapEpoch = 0;
        noteCount = 0;
        notesSearchable = false;
        src = nullptr;
        srcEpoch = 0;
        source = VoiceSource::of (nullptr, 0, sr);

        pendingChase = false;
        playStartK = 0;
        gridOrigin = 0;
        liveCount = 0;
        sustain = false;
        clearScanState();

        budget = budgetFor (sr);
        limG = 1;
        limRel = 1 - core::jsExp (-1 / (kLimiterReleaseSeconds * sr));
        cellOut0 = cellOut1 = smoother.value (InstSmoother::outGain);
        cellByp0 = cellByp1 = smoother.value (InstSmoother::bypass);
        st = Stats();
        st.budget = budget;
        peakL = peakR = 0.0f;
    }

    void Engine::forgetVersions() noexcept
    {
        for (int i = 0; i < numVoices; ++i)
            voiceAt (order[static_cast<std::size_t> (i)]).done = true;
        stopRaw();   // M7 V4: a raw audition holds a sound too
        numVoices = 0;
        slotUsed.fill (false);
        anyChasing = false;
        slots.fill (PatternSlot());
        if (active >= 0)
            endPattern();
        snap = nullptr;
        snapEpoch = 0;
        ctx.liveTemplate = nullptr;
        noteCount = 0;
        notesSearchable = false;
        clock.Lb = song.Lb = 16;
        clock.tie = song.tie = false;
        src = nullptr;
        srcEpoch = 0;
        source = VoiceSource::of (nullptr, 0, sr);
        clearScanState();
    }

    //==============================================================================================
    // Small helpers.

    bool Engine::noteOk (const core::NoteSnap& X) const noexcept
    {
        // JS setSnapshot: ok = n => n && n.id != null && isFinite (n.p) && isFinite (n.s) && isFinite (n.l) && n.l > 0
        return std::isfinite (X.p) && std::isfinite (X.s) && std::isfinite (X.l) && X.l > 0;
    }

    void Engine::compactVoices() noexcept
    {
        // JS: let w = 0; for (const v of this.voices) if (!v.done) this.voices[w++] = v; this.voices.length = w;
        int w = 0;
        bool chasing = false;
        for (int i = 0; i < numVoices; ++i)
        {
            const std::uint8_t slot = order[static_cast<std::size_t> (i)];
            const Voice& v = voiceAt (slot);
            if (v.done)
            {
                slotUsed[static_cast<std::size_t> (slot)] = false;
                continue;
            }
            chasing = chasing || v.chasing;
            order[static_cast<std::size_t> (w++)] = slot;
        }
        numVoices = w;
        anyChasing = chasing;
    }

    void Engine::dropReleasedChases() noexcept
    {
        // A voice still chasing has never sounded: released or stolen, it is done at once (the JS release of a
        // voice at env 0 ends it at its next sample).
        if (! anyChasing)
            return;
        for (int i = 0; i < numVoices; ++i)
        {
            Voice& v = voiceAt (order[static_cast<std::size_t> (i)]);
            if (v.chasing && v.released)
            {
                v.chasing = false;
                v.done = true;
            }
        }
    }

    void Engine::releaseClipVoices (const Clock& was) noexcept
    {
        // for (const v of this.voices) if (v.kind === 'clip') v.release ();
        // M8.6: a long tail plays on with the clock as it was, also one that was already ringing out
        for (int i = 0; i < numVoices; ++i)
        {
            Voice& v = voiceAt (order[static_cast<std::size_t> (i)]);
            if (v.kind != VoiceKind::clip || v.heard)
                continue;
            if (! v.done && v.longRelease())
                v.letGo (was);
            else
                v.release();
        }
        dropReleasedChases();
    }

    void Engine::clearScanState() noexcept
    {
        numStarts = 0;
        deferActive = false;
        numRules = 0;
        catchUpPending = false;
    }

    void Engine::liveStackRemove (int p) noexcept
    {
        // this.liveStack = this.liveStack.filter (q => q !== p)
        int w = 0;
        for (int i = 0; i < liveCount; ++i)
            if (liveStack[static_cast<std::size_t> (i)] != p)
                liveStack[static_cast<std::size_t> (w++)] = liveStack[static_cast<std::size_t> (i)];
        liveCount = w;
    }

    bool Engine::liveStackHas (int p) const noexcept
    {
        for (int i = 0; i < liveCount; ++i)
            if (liveStack[static_cast<std::size_t> (i)] == p)
                return true;
        return false;
    }

    //==============================================================================================
    // Audio thread: inputs.

    void Engine::reset() noexcept
    {
        for (int i = 0; i < numVoices; ++i)
            voiceAt (order[static_cast<std::size_t> (i)]).done = true;
        stopRaw();   // M7 V4: the raw audition stops at once too
        numVoices = 0;
        slotUsed.fill (false);
        anyChasing = false;
        liveCount = 0;
        sustain = false;
        ctx.wheel[0] = ctx.wheel[1] = 0;
        ctx.wheelTouched[0] = ctx.wheelTouched[1] = false;
        ctx.bend = 0;
        limG = 1;
        smoother.snap();
        cellOut0 = cellOut1 = smoother.value (InstSmoother::outGain);
        cellByp0 = cellByp1 = smoother.value (InstSmoother::bypass);
        peakL = peakR = 0.0f;
        numStarts = 0;
        deferActive = false;
        catchUpPending = false;
        if (active >= 0)
            endPattern();   // M8.5: the trigger's note-off may never come
        // The clip notes that were sounding come back through a chase at the next sample (their voices are gone).
        pendingChase = clock.playing;
    }

    void Engine::setSample (const SampleData* sample, std::uint64_t epoch) noexcept
    {
        // for (const v of this.voices) v.steal (); a stolen voice keeps its own source to the end (8.2 #23)
        for (int i = 0; i < numVoices; ++i)
            voiceAt (order[static_cast<std::size_t> (i)]).steal();
        dropReleasedChases();
        rawAuditionOff();   // M7 V4: a raw audition fades out on the sound it started on, as a stolen voice does
        if (sample == nullptr || ! sample->hasSamples() || sample->n < 8)
        {
            src = nullptr;
            srcEpoch = 0;
            source = VoiceSource::of (nullptr, 0, sr);
            return;
        }
        src = sample;
        srcEpoch = epoch;
        source = VoiceSource::of (sample, epoch, sr);
    }

    void Engine::setInst (const core::Inst& next) noexcept
    {
        // this.inst = normInst (inst); outGainLin = 10^(outGain / 20) is the output stage's (from the smoother)
        smoother.setTarget (core::clampForEngine (next));
    }

    //==============================================================================================
    // M8.5: the patterns' snapshots, and which one the clip scheduler reads.

    void Engine::setSnapshot (const core::Snapshot* snapshot, std::uint64_t epoch) noexcept
    {
        setPattern (selected, snapshot, epoch);
        setBankPlay (triggered, selected);
    }

    void Engine::setPattern (int slot, const core::Snapshot* snapshot, std::uint64_t epoch) noexcept
    {
        if (slot < 0 || slot >= kPatternSlots)
            return;
        PatternSlot p;
        p.fresh = true;
        if (snapshot != nullptr)
        {
            p.snap = snapshot;
            p.epoch = epoch;
            p.searchable = true;
            double lastS = -std::numeric_limits<double>::infinity();
            for (const core::NoteSnap& X : snapshot->notes)
            {
                if (noteOk (X))
                    ++p.noteCount;
                else
                    p.searchable = false;
                if (! (X.s >= lastS))
                    p.searchable = false;
                lastS = X.s;
            }
            // M8 (A4): the note live keys follow. It is always the current snapshot's, which stays alive while the engine
            // holds it, so a held key follows an edit of the template at once.
            if (snapshot->liveTemplate >= 0 && static_cast<std::size_t> (snapshot->liveTemplate) < snapshot->notes.size())
            {
                const core::NoteSnap& T = snapshot->notes[static_cast<std::size_t> (snapshot->liveTemplate)];
                p.liveTemplate = noteOk (T) ? &T : nullptr;
            }
        }
        slots[static_cast<std::size_t> (slot)] = p;
    }

    void Engine::setBankPlay (bool nowTriggered, int nowSelected) noexcept
    {
        const int sel = nowSelected < 0 ? 0 : nowSelected >= kPatternSlots ? kPatternSlots - 1 : nowSelected;
        const bool otherMode = nowTriggered != triggered, otherSlot = sel != selected;
        const bool otherSelected = otherMode || otherSlot || slots[static_cast<std::size_t> (sel)].fresh;
        if (otherMode)
        {
            letClipGo();
            if (nowTriggered)
            {
                song = clock;   // the song goes on for the keys played live and for Rec
            }
            else
            {
                clock = song;   // the clip follows the song again: what sounds there now is chased
                clock.once = false;
            }
            triggered = nowTriggered;
            active = -1;
            ctx.liveClock = triggered ? &song : &clock;
            for (int i = 0; i < numVoices; ++i)
            {
                Voice& v = voiceAt (order[static_cast<std::size_t> (i)]);
                if (v.kind == VoiceKind::live)
                    v.clock = ctx.liveClock;
            }
            if (triggered)
                playNothing();
            pendingChase = clock.playing;
            rejoin = false;
            playStartK = k;
            clearScanState();
        }
        else if (! triggered && otherSlot && clock.playing)
        {
            // Another pattern takes over in the middle of the song: the old one fades out, and the new one's notes that are
            // under way are chased, as when Play is turned back to Follow song. The next setTransport puts the clock on
            // the new pattern's own beat. (A new version of the same pattern is an edit: its voices follow, as in M8.)
            letClipGo();
            pendingChase = true;
            rejoin = true;
            playStartK = k;
            clearScanState();
        }
        selected = sel;
        const PatternSlot& shown = slots[static_cast<std::size_t> (sel)];
        if (otherSelected)
            ctx.liveTemplate = shown.liveTemplate;
        if (! triggered)
        {
            if (otherSelected)
                playSlot (sel);
        }
        else
        {
            if (otherSelected)
            {
                // the song's clock counts the selected pattern's passes, as on Follow song
                song.Lb = shown.snap != nullptr ? jsMax (1, shown.snap->bars) * jsMax (1, shown.snap->beatsPerBar) : 16;
                song.tie = shown.snap != nullptr && shown.snap->tieAcrossLoop;
            }
            if (active >= 0 && slots[static_cast<std::size_t> (active)].fresh)
                playSlot (active);   // an edit of the pattern that plays is heard at once
        }
        for (PatternSlot& p : slots)
            p.fresh = false;
    }

    void Engine::playNothing() noexcept
    {
        snap = nullptr;
        snapEpoch = 0;
        noteCount = 0;
        notesSearchable = false;
        clock.playing = false;
        clock.once = false;
    }

    void Engine::playSlot (int slot) noexcept
    {
        const PatternSlot& p = slots[static_cast<std::size_t> (slot)];
        const core::Snapshot* const snapshot = p.snap;
        snap = snapshot;
        snapEpoch = p.epoch;
        noteCount = p.noteCount;
        notesSearchable = p.searchable;
        ctx.slot = static_cast<std::uint8_t> (slot);
        const Clock before = clock;
        // this.Lb = max (1, fin (bars, 4)) x max (1, fin (beatsPerBar, 4))
        const double bars = snapshot != nullptr ? static_cast<double> (snapshot->bars) : 4;
        const double bpb = snapshot != nullptr ? static_cast<double> (snapshot->beatsPerBar) : 4;
        clock.Lb = jsMax (1, bars) * jsMax (1, bpb);
        clock.tie = snapshot != nullptr && snapshot->tieAcrossLoop;   // F3 (M8): notes hold on over the loop end
        // the start list's deferral names notes by index: a new snapshot ends it
        deferActive = false;

        for (int i = 0; i < numVoices; ++i)
        {
            Voice& v = voiceAt (order[static_cast<std::size_t> (i)]);
            if (v.kind != VoiceKind::clip || v.done || v.detached)
                continue;   // (M8.5: a voice let go keeps the version it reads, as a deleted note's does)
            if (v.released && v.longRelease())
            {   // M8.6: an edit does not move a long tail to another place of its note. With another clip length it keeps the old one
                // too, or its Scatter and Refresh beats would jump.
                if (clock.Lb < before.Lb || clock.Lb > before.Lb || clock.tie != before.tie)
                    v.letGo (before);
                continue;
            }
            // this.byId.get (v.note.id): the last note with that id that the filter keeps
            const core::NoteSnap* nx = nullptr;
            if (snapshot != nullptr && v.snap != nullptr && v.note != nullptr)
            {
                const std::uint32_t h = v.note->idHash;
                const std::string* id = nullptr;
                const auto idIndex = static_cast<std::size_t> (v.note->idIndex);
                if (v.note->idIndex >= 0 && idIndex < v.snap->ids.size())
                    id = &v.snap->ids[idIndex];
                const auto& byHash = snapshot->byHash;
                auto it = std::lower_bound (byHash.begin(), byHash.end(),
                                            std::pair<std::uint32_t, std::int32_t> (h, std::numeric_limits<std::int32_t>::min()));
                for (; it != byHash.end() && it->first == h; ++it)
                {
                    if (it->second < 0 || static_cast<std::size_t> (it->second) >= snapshot->notes.size())
                        continue;
                    const core::NoteSnap& cand = snapshot->notes[static_cast<std::size_t> (it->second)];
                    if (! noteOk (cand))
                        continue;
                    const auto ci = static_cast<std::size_t> (cand.idIndex);
                    const bool sameId = id == nullptr || (cand.idIndex >= 0 && ci < snapshot->ids.size() && snapshot->ids[ci] == *id);
                    if (sameId && (nx == nullptr || &cand > nx))
                        nx = &cand;
                }
            }
            if (nx == nullptr)
            {
                v.release();   // deleted notes release (and keep reading their old note, and its epoch)
                continue;
            }
            v.follow (snapshot, snapEpoch, nx, nx->s + static_cast<double> (v.m) * clock.Lb);   // edited notes follow at once
            v.slot = ctx.slot;
        }
        dropReleasedChases();
    }

    void Engine::letClipGo() noexcept
    {
        for (int i = 0; i < numVoices; ++i)
        {
            Voice& v = voiceAt (order[static_cast<std::size_t> (i)]);
            if (v.kind == VoiceKind::clip && ! v.done && ! v.heard)
                v.letGo();
        }
        dropReleasedChases();
    }

    //==============================================================================================
    // M8.5: the triggers.

    void Engine::triggerPattern (int slot, double beat) noexcept
    {
        if (! triggered || slot < 0 || slot >= kPatternSlots)
            return;
        letClipGo();
        active = slot;
        playSlot (slot);   // no voice follows into it: letClipGo has let every one go
        clock.playing = true;
        clock.bpm = song.bpm;
        clock.db = song.db;
        clock.loop = snap == nullptr || snap->loop;
        clock.once = ! clock.loop;
        const double from = fin (beat, 0);
        clock.anchorBeat = clock.wrapped (from);
        clock.anchorK = k;
        pendingChase = from > 0;   // at beat 0 nothing sounds yet
        playStartK = k;
        gridOrigin = k;            // 8.2 #21: a trigger copied to another place plays the same samples there
        clearScanState();
    }

    void Engine::releasePattern (int slot) noexcept
    {
        if (triggered && active >= 0 && slot == active)
            endPattern();
    }

    void Engine::endPattern() noexcept
    {
        letClipGo();
        active = -1;
        playNothing();
        pendingChase = false;
        clearScanState();
    }

    int Engine::playingPattern() const noexcept
    {
        if (! triggered)
            return clock.playing ? selected : -1;
        if (active < 0 || (clock.once && clock.uAt (k) >= clock.Lb))
            return -1;
        return active;
    }

    //==============================================================================================

    void Engine::setTransport (const Transport& t) noexcept
    {
        if (! triggered)
        {
            moveClip (t);
            return;
        }
        // M8.5: the song's clock follows the host, and the pattern a trigger holds has its own beat
        const ClockMove moved = song.move (t, sr, k);
        if (active < 0)
        {
            if (moved.kind == ClockMove::Kind::started)
                gridOrigin = k;   // 8.2 #21, for the keys played live
            return;
        }
        if (moved.kind == ClockMove::Kind::stopped)
        {
            endPattern();   // the host stopped: a pattern stops with it, whether or not its note-off comes
            return;
        }
        Transport p = t;
        p.playing = true;
        p.beat = t.patternBeat;
        p.loop = snap == nullptr || snap->loop;
        moveClip (p);
        clock.once = ! clock.loop;
    }

    void Engine::moveClip (const Transport& t) noexcept
    {
        Clock& C = clock;
        const Clock before = C;
        const ClockMove moved = C.move (t, sr, k, std::exchange (rejoin, false));
        switch (moved.kind)
        {
            case ClockMove::Kind::none:
                return;

            case ClockMove::Kind::started:
                pendingChase = true;
                playStartK = k;
                gridOrigin = k;   // 8.2 #21: the control grid counts from here
                clearScanState();
                return;

            case ClockMove::Kind::stopped:
                releaseClipVoices (before);   // stopping releases clip voices
                pendingChase = false;
                clearScanState();
                return;

            case ClockMove::Kind::jumped:   // release clip voices and chase at the new place
                releaseClipVoices (before);
                pendingChase = true;
                playStartK = k;
                clearScanState();
                return;

            case ClockMove::Kind::reanchored:
                break;
        }

        // 8.2 #3: a tempo or loop change re-anchored to the host, cur + d. The old clock emitted every start with
        // kOf (U) < k: a rule keeps those from starting again. The first scan after this starts at once the
        // starts the new clock has already passed and the old one had not emitted: the notes the clock jumped
        // over (d > 0), and, at any d, a note in the last fraction of a sample before k when the tempo falls
        // (the old clock put it at k, the slower new one before k: the JS loses it).
        if (numRules == kMaxScanRules)
        {
            // Full: drop the rule with the lowest horizon. Each rule keeps back every start below its horizon
            // (less about one of its samples), so the rule with the highest horizon covers it exactly.
            int lowest = 0;
            for (int r = 1; r < numRules; ++r)
            {
                const ScanRule& a = rules[static_cast<std::size_t> (r)];
                const ScanRule& b = rules[static_cast<std::size_t> (lowest)];
                if (a.horizonU - a.db < b.horizonU - b.db)
                    lowest = r;
            }
            for (int r = lowest + 1; r < numRules; ++r)
                rules[static_cast<std::size_t> (r - 1)] = rules[static_cast<std::size_t> (r)];
            --numRules;
        }
        ScanRule& rule = rules[static_cast<std::size_t> (numRules++)];
        rule.anchorBeat = before.anchorBeat;
        rule.anchorK = before.anchorK;
        rule.db = before.db;
        rule.kR = k;
        rule.horizonU = moved.cur;
        // the rules keep every start the old clock emitted out of the catch-up, so it may reach back each time
        const double lowU = moved.cur - 2 * before.db;
        catchUpLowU = catchUpPending ? jsMin (catchUpLowU, lowU) : lowU;
        catchUpPending = true;
        deferActive = false;   // a deferral's keys are samples of the old clock
        // a clock moved back leaves the notes that started in the last |d| beats ahead of it: they keep sounding
        // (their voices would otherwise release at once, by the rule meant for a note edited to start later)
        const double uNew = moved.cur + moved.d;
        for (int i = 0; i < numVoices; ++i)
        {
            Voice& v = voiceAt (order[static_cast<std::size_t> (i)]);
            if (v.kind == VoiceKind::clip && ! v.done && ! v.detached && v.U > uNew)
                v.reanchorSlack = jsMax (v.reanchorSlack, v.U - uNew);
        }
    }

    void Engine::noteOn (double pIn, double velIn, const NoteOnOpts& opts) noexcept
    {
        const int p = static_cast<int> (clampJs (core::jsRound (fin (pIn, 60)), 0, 127));
        double vel = fin (velIn, 0.8);
        if (vel > 1)
            vel /= 127;
        vel = clampJs (vel, 0, 1);
        if (src == nullptr || voicePool == nullptr)
            return;
        if (vel <= 0)
        {
            noteOff (p);
            return;
        }
        const core::Inst& I = smoother.current();
        if (I.liveLegato)
        {   // a new key while another is held carries its playhead
            Voice* held = nullptr;
            for (int i = 0; i < numVoices; ++i)
            {
                Voice& v = voiceAt (order[static_cast<std::size_t> (i)]);
                if (v.kind == VoiceKind::live && ! v.heard && ! v.released && ! v.done && (held == nullptr || v.serial > held->serial))
                    held = &v;
            }
            if (held != nullptr)
            {
                liveStackRemove (p);
                liveStack[static_cast<std::size_t> (liveCount++)] = static_cast<std::uint8_t> (p);
                held->setLivePitch (p, vel);
                held->audition = opts.audition;
                return;
            }
        }
        for (int i = 0; i < numVoices; ++i)
        {
            Voice& v = voiceAt (order[static_cast<std::size_t> (i)]);
            if (v.kind == VoiceKind::live && v.key == p && ! v.released)
                v.release();
        }
        Voice* v = allocVoice();
        if (v == nullptr)
            return;
        v->initLive (ctx, source, p, vel, k, ++serial);
        if (! std::isnan (opts.startPos))
            v->startPos = clampJs (fin (opts.startPos, 0), 0, 1);
        v->audition = opts.audition;
        addVoice (static_cast<int> (v - voicePool.get()), k);
        liveStackRemove (p);
        liveStack[static_cast<std::size_t> (liveCount++)] = static_cast<std::uint8_t> (p);
    }

    void Engine::noteOff (double pIn) noexcept
    {
        const int p = static_cast<int> (clampJs (core::jsRound (fin (pIn, 60)), 0, 127));
        liveStackRemove (p);
        const core::Inst& I = smoother.current();
        for (int i = 0; i < numVoices; ++i)
        {
            Voice& v = voiceAt (order[static_cast<std::size_t> (i)]);
            if (v.kind != VoiceKind::live || v.released || v.key != p)
                continue;
            if (I.liveLegato && liveCount > 0)
                v.setLivePitch (liveStack[static_cast<std::size_t> (liveCount - 1)]);   // fall back to the last key still held
            else if (sustain)
                v.sustained = true;
            else
                v.release();
        }
    }

    void Engine::allNotesOff() noexcept
    {
        for (int i = 0; i < numVoices; ++i)
            voiceAt (order[static_cast<std::size_t> (i)]).steal();
        dropReleasedChases();
        liveCount = 0;
        rawAuditionOff();   // M7 V4
        if (active >= 0)
            endPattern();   // M8.5: a trigger is a note too
    }

    void Engine::setController (Ctrl controller, double value) noexcept
    {
        if (controller == Ctrl::mod1 || controller == Ctrl::mod2)
        {
            const int i = controller == Ctrl::mod1 ? 0 : 1;
            if (value != value)
            {
                ctx.wheelTouched[i] = false;   // null = let go (the lanes rule again)
                return;
            }
            ctx.wheel[i] = clampJs (fin (value, 0), 0, 1);
            ctx.wheelTouched[i] = true;
        }
        else if (controller == Ctrl::bend)
        {
            ctx.bend = clampJs (fin (value, 0), -1, 1);
        }
        else
        {
            sustain = value >= 0.5;   // !!value && value >= 0.5 (NaN is false)
            if (! sustain)
                for (int i = 0; i < numVoices; ++i)
                {
                    Voice& v = voiceAt (order[static_cast<std::size_t> (i)]);
                    if (v.kind == VoiceKind::live && v.sustained && ! v.released)
                    {
                        v.sustained = false;
                        if (! liveStackHas (v.key))
                            v.release();
                    }
                }
        }
    }

    void Engine::releaseController (Ctrl controller) noexcept
    {
        // setController (name, null): the wheels let go; fin (null, 0) is 0 for bend; !!null is false for sustain
        if (controller == Ctrl::bend || controller == Ctrl::sustain)
            setController (controller, 0);
        else
            setController (controller, std::numeric_limits<double>::quiet_NaN());
    }

    //==============================================================================================
    // Audio thread: process.

    void Engine::process (float* L, float* R, int n) noexcept
    {
        if (n <= 0)
            return;
        std::fill (L, L + n, 0.0f);
        std::fill (R, R + n, 0.0f);
        if (src == nullptr || voicePool == nullptr)
        {
            k += n;
            catchUpPending = false;
            const double byp = smoother.value (InstSmoother::bypass);
            renderRaw (L, R, 0, n, 0, byp, byp);   // M7 V4: a raw audition fading on the sound before
            return;
        }
        int i = 0;
        while (i < n)
        {
            const std::int64_t k0 = k;
            std::int64_t cell = (k0 - gridOrigin) % kCtrl;
            if (cell < 0)
                cell += kCtrl;
            const int gridPos = static_cast<int> (cell);
            if (gridPos == 0)
            {
                // a boundary of the control grid (8.2 #21): the ramps move one step; outGain and the bypass fade are
                // interpolated per sample between the values before and after it
                const double out0 = smoother.value (InstSmoother::outGain), byp0 = smoother.value (InstSmoother::bypass);
                smoother.step();
                cellOut0 = out0;
                cellOut1 = smoother.value (InstSmoother::outGain);
                cellByp0 = byp0;
                cellByp1 = smoother.value (InstSmoother::bypass);
            }
            else
            {
                // a value set since the boundary without a ramp (ramp time 0) applies at once, as the JS
                const double out = smoother.value (InstSmoother::outGain), byp = smoother.value (InstSmoother::bypass);
                if (out != cellOut1)
                    cellOut0 = cellOut1 = out;
                if (byp != cellByp1)
                    cellByp0 = cellByp1 = byp;
            }

            if (anyHeard)
                endHeardNotes (k0);   // T1

            bool chasedNow = false;
            if (pendingChase)
            {
                pendingChase = false;
                doChase (k0);
                chasedNow = true;
            }
            if (anyChasing && gridPos == 0 && ! chasedNow)
                continueChases (k0);

            const int seg = std::min (n - i, kCtrl - gridPos);
            scanStarts (k0, k0 + seg);
            int pos = 0, ei = 0;
            bool needPlan = gridPos == 0;
            while (pos < seg)
            {
                while (ei < numStarts && starts[static_cast<std::size_t> (ei)].kS == k0 + pos)
                {
                    startClip (starts[static_cast<std::size_t> (ei)]);
                    ++ei;
                    needPlan = false;
                }
                if (needPlan)
                {
                    plan();
                    needPlan = false;
                }
                const int nextE = ei < numStarts ? static_cast<int> (starts[static_cast<std::size_t> (ei)].kS - k0) : seg;
                const int len = nextE - pos;
                if (len > 0)
                {
                    for (int vi = 0; vi < numVoices; ++vi)
                    {
                        Voice& v = voiceAt (order[static_cast<std::size_t> (vi)]);
                        if (! v.done)
                            v.render (L, R, i + pos, len, k0 + pos);
                    }
                    measure();
                }
                pos = nextE;
            }
            compactVoices();
            outputStage (L, R, i, seg, gridPos);
            renderRaw (L, R, i, seg, gridPos, cellByp0, cellByp1);   // M7 V4: the raw audition, after the output stage
            k += seg;
            i += seg;
        }
    }

    void Engine::outputStage (float* L, float* R, int from, int count, int gridPos) noexcept
    {
        // output: outGain, the bypass fade, the guard (never NaN / inf; counted), the soft limiter (instant attack,
        // 80 ms release, ceiling 0.9), peak <= 0.98. Per segment: the limiter runs sample by sample, so this is the
        // JS loop over the whole call.
        const double g0 = std::pow (10.0, cellOut0 / 20), g1 = cellOut1 == cellOut0 ? g0 : std::pow (10.0, cellOut1 / 20);
        const double b0 = cellByp0, b1 = cellByp1;
        const double T = kLimiterCeiling, rel = limRel;
        double lg = limG, prePeak = st.preLimiterPeak;
        std::int64_t bad = 0;
        float pkL = peakL, pkR = peakR;
        for (int j = 0; j < count; ++j)
        {
            const double c = static_cast<double> (gridPos + j + 1) / kCtrl;
            const double g = g1 == g0 ? g0 : g0 + (g1 - g0) * c;
            const double bp = b1 == b0 ? b0 : b0 + (b1 - b0) * c;
            const int o = from + j;
            double l = L[o] * g, r = R[o] * g;
            if (bp != 1)
            {
                l *= bp;
                r *= bp;
            }
            if (! (l > -kOutputGuard && l < kOutputGuard))
            {
                l = 0;
                ++bad;
            }
            if (! (r > -kOutputGuard && r < kOutputGuard))
            {
                r = 0;
                ++bad;
            }
            const double al = l < 0 ? -l : l, ar = r < 0 ? -r : r, pk = al > ar ? al : ar;
            if (pk > prePeak)
                prePeak = pk;
            const double tg = pk > T ? T / pk : 1;
            if (tg < lg)
                lg = tg;
            else
                lg += (tg - lg) * rel;
            l *= lg;
            r *= lg;
            const float ol = static_cast<float> (l > kOutputClamp ? kOutputClamp : l < -kOutputClamp ? -kOutputClamp : l);
            const float orr = static_cast<float> (r > kOutputClamp ? kOutputClamp : r < -kOutputClamp ? -kOutputClamp : r);
            L[o] = ol;
            R[o] = orr;
            const float aol = ol < 0 ? -ol : ol, aor = orr < 0 ? -orr : orr;
            if (aol > pkL)
                pkL = aol;
            if (aor > pkR)
                pkR = aor;
        }
        limG = lg;
        st.preLimiterPeak = prePeak;
        st.nonFinite += bad;
        peakL = pkL;
        peakR = pkR;
    }

    //==============================================================================================

    std::uint64_t Engine::minEpochInUse (VersionKind kind) const noexcept
    {
        if (kind == VersionKind::snapshot)
            return snapshotEpochsInUse()[static_cast<std::size_t> (selected)];
        std::uint64_t e = rt::kNoEpoch;
        if (src != nullptr && srcEpoch != 0)
            e = srcEpoch;
        for (int i = 0; i < numVoices; ++i)
        {
            const Voice& v = voiceAt (order[static_cast<std::size_t> (i)]);
            if (! v.done && v.src.data != nullptr && v.src.epoch != 0 && v.src.epoch < e)
                e = v.src.epoch;
        }
        for (const RawPlayer& r : raw)   // M7 V4: a raw audition fading on the sound it started on
            if (r.data != nullptr && r.epoch != 0 && r.epoch < e)
                e = r.epoch;
        return e;
    }

    std::array<std::uint64_t, kPatternSlots> Engine::snapshotEpochsInUse() const noexcept
    {
        std::array<std::uint64_t, kPatternSlots> lowest;
        lowest.fill (rt::kNoEpoch);
        forEachSnapshotRead ([&lowest] (int slot, const core::Snapshot*, std::uint64_t epoch) {
            std::uint64_t& e = lowest[static_cast<std::size_t> (slot)];
            if (epoch != 0 && epoch < e)
                e = epoch;
        });
        return lowest;
    }

    void Engine::snapshotReads (SnapshotReads& out) const noexcept
    {
        out.count.fill (0);
        forEachSnapshotRead ([&out] (int slot, const core::Snapshot*, std::uint64_t epoch) {
            const auto s = static_cast<std::size_t> (slot);
            auto& list = out.epochs[s];
            const auto have = static_cast<std::size_t> (out.count[s]);
            for (std::size_t i = 0; i < have; ++i)
                if (list[i] == epoch)
                    return;
            if (have < list.size())
            {
                list[have] = epoch;
                ++out.count[s];
            }
        });
    }

    void Engine::setRampMs (double ms) noexcept
    {
        rampMs = std::isfinite (ms) && ms > 0.0 ? ms : 0.0;
        smoother.setRampMs (rampMs);
    }

    void Engine::setBypass (bool on) noexcept
    {
        smoother.setBypass (on);
    }

    void Engine::snapRamps() noexcept
    {
        smoother.snap();
        cellOut0 = cellOut1 = smoother.value (InstSmoother::outGain);
        cellByp0 = cellByp1 = smoother.value (InstSmoother::bypass);
    }

    void Engine::rechase() noexcept
    {
        releaseClipVoices (clock);
        pendingChase = clock.playing;
    }
}
