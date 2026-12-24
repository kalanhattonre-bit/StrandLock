// T1 (PLUGIN-PLAN 7.14 decisions 1 to 8): hearing notes while they are edited. No JS counterpart: the prototype plays a plain
// tone of 220 ms.
//
// A heard note is a clip voice with a clock of its own (Voice::hearOn): the pattern's length, loop and tie, the tempo of the
// moment, and the note's start at the next sample. So it takes every value the song takes when it starts at that beat, and an
// edit, a jump, a Stop or another pattern does not reach it. It starts as a new note and never hands over (Voice::tick). A plain
// tone is a live voice without lanes, wheels and bend.
//
// Audio thread: no allocation, no lock. The voices come from the pool, so polyphony and the head budget count them.

#include "engine/Engine.h"

#include "core/JsCompat.h"
#include "engine/EngineMath.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace sl::engine
{
    namespace
    {
        /** The note a pattern plays under this id: the last one the filter keeps, as playSlot follows a voice. */
        const core::NoteSnap* noteOf (const core::Snapshot& snap, std::uint32_t idHash) noexcept
        {
            const core::NoteSnap* found = nullptr;
            auto it = std::lower_bound (snap.byHash.begin(), snap.byHash.end(),
                                        std::pair<std::uint32_t, std::int32_t> (idHash, std::numeric_limits<std::int32_t>::min()));
            for (; it != snap.byHash.end() && it->first == idHash; ++it)
                if (const core::NoteSnap* const n = snapshotNote (&snap, it->second); n != nullptr && (found == nullptr || n > found))
                    found = n;
            return found;
        }

        /** A held tone that nobody hears any more: a short sound has ended (At the end: Stop), or it has decayed to nothing. */
        bool fellSilent (const Voice& v) noexcept
        {
            if (v.vt == 0)
                return false;   // it has not begun
            if (v.ampEnv.st != EnvStage::attack && v.ampEnv.env < 1e-4)
                return true;
            if (! v.reg.stop)
                return false;
            for (const Head& h : v.heads)
                if (h.on && h.stopG > 0)
                    return false;
            return true;
        }
    }

    bool Engine::hearNote (int slot, std::uint32_t idHash, double bpm, bool chord) noexcept
    {
        hearStop();
        if (src == nullptr || voicePool == nullptr || slot < 0 || slot >= kPatternSlots)
            return false;
        const PatternSlot& p = slots[static_cast<std::size_t> (slot)];
        const core::NoteSnap* const X = p.snap != nullptr ? noteOf (*p.snap, idHash) : nullptr;
        if (X == nullptr)
            return false;

        Clock own;
        own.playing = true;
        own.loop = p.snap->loop;
        own.once = triggered && ! own.loop;   // on Triggered a pattern without loop ends at its length
        own.tie = p.snap->tieAcrossLoop;
        own.Lb = jsMax (1, static_cast<double> (p.snap->bars)) * jsMax (1, static_cast<double> (p.snap->beatsPerBar));
        own.bpm = clampJs (fin (bpm, 120), 10, 999);
        own.db = own.bpm / 60 / sr;
        if ((own.loop || own.once) && (X->s >= own.Lb || X->s < 0))
            return false;   // past the pattern's end: the song never plays it
        // The chord in the second pass, where notes held over the loop end sound at the start of the pattern too.
        const std::int64_t pass = chord && own.ties() ? 1 : 0;
        const double passBeat = static_cast<double> (pass) * own.Lb;
        own.anchorBeat = X->s + passBeat;
        own.anchorK = k;

        hearingHeld = true;
        anyHeard = true;
        // new clip voices take the context's clock and pattern: these, for the length of this call
        const Clock* const clockWas = std::exchange (ctx.clock, &own);
        const std::uint8_t slotWas = std::exchange (ctx.slot, static_cast<std::uint8_t> (slot));

        auto start = [this, &p, &own, passBeat, pass] (const core::NoteSnap& N) {
            Voice* const v = allocVoice();
            if (v == nullptr)
                return;
            const auto index = static_cast<std::int32_t> (&N - p.snap->notes.data());
            v->initClip (ctx, source, p.snap, p.epoch, index, N.s + passBeat, pass, k, ++serial);
            v->hearOn (own);
            addVoice (static_cast<int> (v - voicePool.get()), k);
        };
        if (chord)
        {
            hearChaseK = k;
            chaseNotes (own, p.snap, p.epoch, k, true);   // those under way, each from where it is
            int left = kVoicePool;
            for (const core::NoteSnap& N : p.snap->notes)
            {   // those that start at this very sample; the grabbed one last, so it is the newest and keeps its heads
                if (! noteOk (N) || &N == X || own.kOf (N.s + passBeat) != k || own.effLen (N) <= 0)
                    continue;
                if (left-- == 0)
                    break;
                start (N);
            }
        }
        start (*X);

        ctx.clock = clockWas;
        ctx.slot = slotWas;
        return true;
    }

    void Engine::hearTone (double pitch, double velocity, bool again) noexcept
    {
        if (src == nullptr || voicePool == nullptr)
            return;
        const double p = clampJs (fin (pitch, 60), 0, 127), vel = clampJs (fin (velocity, 0.8), 0, 1);
        const int key = static_cast<int> (core::jsRound (p));
        Voice* const now = again ? nullptr : soundingTone();
        if (now != nullptr && (key == toneKey || ! fellSilent (*now)))
        {
            now->setTonePitch (p, vel);   // from its next tick on, with no new attack
            hearingHeld = true;
            return;
        }
        hearStop();
        Voice* const v = allocVoice();
        if (v == nullptr)
            return;
        v->initLive (ctx, source, key, vel, k, ++serial);
        v->setTonePitch (p, vel);
        v->heard = true;
        v->audition = true;   // no live template
        v->key = -1;          // no key: no note-off and no pedal reaches it
        v->slot = static_cast<std::uint8_t> (selected);
        const core::ShapeSettings& shape = smoother.current().shape;
        v->ampEnv.init (sr, jsMin (shape.ampAttack, kToneAttackMs), shape.ampDecay, 0);
        toneKey = key;
        hearingHeld = true;
        anyHeard = true;
        addVoice (static_cast<int> (v - voicePool.get()), k);
    }

    Voice* Engine::soundingTone() noexcept
    {
        Voice* newest = nullptr;
        for (int i = 0; i < numVoices; ++i)
        {
            Voice& v = voiceAt (order[static_cast<std::size_t> (i)]);
            if (v.heard && v.kind == VoiceKind::live && ! v.done && ! v.released && (newest == nullptr || v.serial > newest->serial))
                newest = &v;
        }
        return newest;
    }

    void Engine::hearLetGo() noexcept
    {
        hearingHeld = false;   // endHeardNotes looks after the notes
        if (! anyHeard)
            return;
        for (int i = 0; i < numVoices; ++i)
        {
            Voice& v = voiceAt (order[static_cast<std::size_t> (i)]);
            if (v.heard && v.kind == VoiceKind::live && ! v.done)
                v.fadeOut (kHeardFadeMs);
        }
    }

    void Engine::hearStop() noexcept
    {
        hearOnly (-1);
        hearingHeld = false;
    }

    void Engine::hearOnly (int slot) noexcept
    {
        if (! anyHeard)
            return;
        for (int i = 0; i < numVoices; ++i)
        {
            Voice& v = voiceAt (order[static_cast<std::size_t> (i)]);
            if (v.heard && ! v.done && static_cast<int> (v.slot) != slot)
                v.fadeOut (kHeardFadeMs);
        }
        dropReleasedChases();
    }

    bool Engine::isHearing() const noexcept
    {
        for (int i = 0; i < numVoices; ++i)
        {
            const Voice& v = voiceAt (order[static_cast<std::size_t> (i)]);
            if (v.heard && ! v.done && v.ampEnv.st != EnvStage::steal)
                return true;
        }
        return false;
    }

    void Engine::endHeardNotes (std::int64_t kNow) noexcept
    {
        const auto longest = static_cast<std::int64_t> (kHeardSeconds * sr);
        bool any = false;
        for (int i = 0; i < numVoices; ++i)
        {
            Voice& v = voiceAt (order[static_cast<std::size_t> (i)]);
            if (! v.heard || v.done)
                continue;
            any = true;
            // ownClock.anchorK is where the hearing began (a chord's notes began before it in the pattern)
            if (! hearingHeld && v.kind == VoiceKind::clip && ! v.released && kNow - v.ownClock.anchorK >= longest)
                v.release();
        }
        anyHeard = any;
        dropReleasedChases();
    }
}
