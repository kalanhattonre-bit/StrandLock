// sl-engine.js Voice: the constructor (in place), setNote, switchTo, release, steal, and the plugin's follow and
// live-pitch helpers (PLUGIN-PLAN 1.2: "Voice::init (...) (in place; the pool never allocates)").

#include "engine/Voice.h"

#include "core/JsCompat.h"
#include "core/Seeds.h"
#include "engine/EngineMath.h"

#include <cmath>
#include <string_view>

namespace sl::engine
{
    VoiceSource VoiceSource::of (const SampleData* sample, std::uint64_t sampleEpoch, double engineRate) noexcept
    {
        // JS setSample: sr = clamp (fin (s.sampleRate, this.sr), 4000, 768000)
        VoiceSource s;
        s.data = sample;
        s.epoch = sample != nullptr ? sampleEpoch : 0;
        s.sr = sample != nullptr ? clampJs (fin (sample->sr, engineRate), kMinSourceRate, kMaxSourceRate) : engineRate;
        return s;
    }

    const core::NoteSnap* snapshotNote (const core::Snapshot* snap, std::int32_t index) noexcept
    {
        if (snap == nullptr || index < 0 || static_cast<std::size_t> (index) >= snap->notes.size())
            return nullptr;
        const core::NoteSnap& n = snap->notes[static_cast<std::size_t> (index)];
        // JS setSnapshot: ok = n => n && n.id != null && isFinite(n.p) && isFinite(n.s) && isFinite(n.l) && n.l > 0
        if (! (std::isfinite (n.p) && std::isfinite (n.s) && std::isfinite (n.l) && n.l > 0))
            return nullptr;
        return &n;
    }

    std::uint32_t liveIdHash (int p) noexcept
    {
        char text[16] = { 'l', 'i', 'v', 'e', ':' };
        std::size_t len = 5;
        const int v = p < 0 ? 0 : p > 999 ? 999 : p;
        if (v >= 100)
            text[len++] = static_cast<char> ('0' + v / 100);
        if (v >= 10)
            text[len++] = static_cast<char> ('0' + (v / 10) % 10);
        text[len++] = static_cast<char> ('0' + v % 10);
        return core::idHash (std::string_view (text, len));
    }

    //==============================================================================================

    void Voice::initCommon (VoiceContext& context, const VoiceSource& source, VoiceKind voiceKind, double startBeat, std::int64_t pass,
                            std::int64_t kStart, std::uint64_t voiceSerial) noexcept
    {
        ctx = &context;
        clock = voiceKind == VoiceKind::live && context.liveClock != nullptr ? context.liveClock : context.clock;
        detached = false;
        heard = false;
        slot = context.slot;
        src = source;
        kind = voiceKind;
        U = startBeat;
        m = pass;
        startK = kStart;
        serial = voiceSerial;

        for (int i = 0; i < kMaxHeads; ++i)
            heads[static_cast<std::size_t> (i)].init (i);

        vt = 0;
        ph = 0;
        first = true;
        posInit = false;
        startPos = std::numeric_limits<double>::quiet_NaN();
        pre = false;

        const double sr = context.sr;
        const core::ShapeSettings& shape = context.inst->shape;
        ampEnv.init (sr, shape.ampAttack, shape.ampDecay, 0);   // initClip begins it again for a piece of a divided note
        envStartU = startBeat;
        sus0 = 1;
        sus1 = 1;
        dSus = 0;

        released = false;
        done = false;
        bridging = false;
        sustained = false;
        key = -1;
        keyBeats = 0;
        audition = false;

        vibPh = 0;
        refPh = 0;
        refIdx = 0;
        refInit = false;
        jIdx = 0;
        jInit = false;
        vibBefore = 0;
        refBefore = 0;

        hL.init();
        hR.init();
        fL.init();
        fR.init();
        drive.prepare (sr);   // and off, until its first tick
        toneFilter.init (sr);
        pan.init (sr);

        g0 = 0;
        g1 = 0;
        dg = 0;
        for (int j = 0; j < kCtrl; ++j)
        {
            bufL[j] = 0;
            bufR[j] = 0;
        }

        reg = RegionState();
        for (double& v : lanes)
            v = 0;

        kc = Kc::voice;
        lastKc = -1;
        Hf = 1;
        level = 0;
        semis = 0;
        nh = 0;
        rev = false;

        engineName = Kc::voice;
        motion = core::Motion::forward;
        asTape = false;
        lpHz = 0;
        fmtDb = 0;
        fmtHz = 0;
        hollowDb = 0;

        chasing = false;
        chaseK = 0;
        pathSteer = false;
        reanchorSlack = 0;
        placeHeld = false;
        heldPlace = 0;
    }

    void Voice::seedHeads() noexcept
    {
        // Drift and the tiny head offsets belong to the voice, seeded from its chain's first note (chain.id), so a
        // chain hand-over never bends or jumps a head (D2) and a chain plays exactly like one long note.
        std::int32_t vh = nh;
        if (kind == VoiceKind::clip && snap != nullptr)
        {
            const std::int32_t first0 = resolved().chain.firstIndex;
            if (first0 >= 0 && static_cast<std::size_t> (first0) < snap->notes.size())
                vh = static_cast<std::int32_t> (snap->notes[static_cast<std::size_t> (first0)].idHash);
        }
        const std::int32_t seed = ctx->inst->seed;
        for (Head& h : heads)
        {
            h.drift = core::rand01 (core::hash32 (vh, h.i, kSaltDrift, seed)) * 2 - 1;
            h.tiny = h.i > 0 ? core::rand01 (core::hash32 (vh, h.i, kSaltTiny, seed)) * 0.008 : 0;   // seconds of source
        }
    }

    void Voice::initClip (VoiceContext& context, const VoiceSource& source, const core::Snapshot* snapshot, std::uint64_t snapshotEpoch,
                          std::int32_t noteIndex, double startBeat, std::int64_t pass, std::int64_t kStart, std::uint64_t voiceSerial) noexcept
    {
        initCommon (context, source, VoiceKind::clip, startBeat, pass, kStart, voiceSerial);
        snap = snapshot;
        snapEpoch = snapshot != nullptr ? snapshotEpoch : 0;
        const core::NoteSnap* X = snapshot != nullptr && noteIndex >= 0 && static_cast<std::size_t> (noteIndex) < snapshot->notes.size()
                                      ? &snapshot->notes[static_cast<std::size_t> (noteIndex)]
                                      : &liveNote;
        setNote (X);
        if (X->attackMax > 0 || X->releaseMax > 0)
        {   // M8.5: a restarted piece; M8.6: the first piece, when its attack is longer than a piece leaves room for
            const core::ShapeSettings& shape = context.inst->shape;
            const double attack = amp::firstPieceAttack (shape.ampAttack, X->l, X->attackMax, X->releaseMax, clock->db, context.sr);
            ampEnv.init (context.sr, attack, shape.ampDecay, pieceSamples (X->attackMax));
        }
        seedHeads();
    }

    void Voice::initLive (VoiceContext& context, const VoiceSource& source, int p, double vel, std::int64_t kStart, std::uint64_t voiceSerial) noexcept
    {
        initCommon (context, source, VoiceKind::live, 0, 0, kStart, voiceSerial);
        snap = nullptr;
        snapEpoch = 0;

        // { id: 'live:' + p, idHash, p, s: 0, l: Infinity, vel, start: { mode: 'region', pos: 0, range: 0 }, lanes: null,
        //   glide: null, chain: null }
        liveNote = core::NoteSnap();
        liveNote.idHash = liveIdHash (p);
        liveNote.p = p;
        liveNote.s = 0;
        liveNote.l = std::numeric_limits<double>::infinity();
        liveNote.vel = vel;
        liveNote.start.mode = 0;   // region
        liveNote.start.pos = 0;
        liveNote.start.range = 0;
        liveNote.start.seed = 0;
        for (core::LaneTab& t : liveNote.lanes)
            t = core::LaneTab();   // no tables: every lane reads its default
        key = p;
        setNote (&liveNote);
        seedHeads();
    }

    void Voice::setNote (const core::NoteSnap* X) noexcept
    {
        note = X;
        nh = static_cast<std::int32_t> (X->idHash);
    }

    void Voice::switchTo (const core::NoteSnap* X, double startBeat) noexcept
    {
        setNote (X);
        U = startBeat;
        bridging = false;
    }

    double Voice::placeRho (const Head& h, double from) const noexcept
    {
        constexpr int points = 32;
        const double step = h.spd * kTapeXfadeSeconds * ctx->sr / points, to = h.raw + h.off;
        double ab = 0, aa = 0, bb = 0;
        for (int q = 0; q < points; ++q)
        {
            double xa = from + q * step, xb = to + q * step;
            if (reg.fold)
            {
                xa = mapPos (reg, xa);
                xb = mapPos (reg, xb);
            }
            double al = 0, ar = 0, bl = 0, br = 0;
            readReg (*src.data, reg, xa, al, ar);
            readReg (*src.data, reg, xb, bl, br);
            const double a = al + ar, b = bl + br;
            ab += a * b;
            aa += a * a;
            bb += b * b;
        }
        const double r = aa > 1e-20 && bb > 1e-20 ? ab / std::sqrt (aa * bb) : 0;
        return r > 0 ? (r < 1 ? r : 1) : 0;
    }

    void Voice::retakePlace (std::int64_t kAbs) noexcept
    {
        const double sr = ctx->sr;
        double from[kMaxHeads] {}, gate[kMaxHeads] {};
        bool fading[kMaxHeads] {};
        const Kc before = kc;
        for (Head& h : heads)
        {
            const auto i = static_cast<std::size_t> (h.i);
            from[i] = h.raw + h.off;
            gate[i] = h.stopG;
            fading[i] = h.on;
            if (ph > 0)
            {   // the tick is cut short here: the next one's gains go on from where these have got to
                h.g1L = h.g0L + h.dL * ph;
                h.g1R = h.g0R + h.dR * ph;
            }
            h.gIdx = 0;          // Spray scatters each pass the same
            h.rendered = true;   // tick must not move a silent head on from the place it takes now
            if (h.stopG <= 0)
                h.clearGrains();   // silent past the Region's end (Stop): nothing of the old place is left to fade out
        }
        if (ph > 0)
        {
            g1 = g0 + dg * ph;
            sus1 = sus0 + dSus * ph;
            drive.retake (ph);
        }
        pan.cut (ph);
        toneFilter.cut (ph);
        const core::ShapeSettings& shape = ctx->inst->shape;
        ampEnv.retake (shape.ampAttack, shape.ampDecay, shape.ampSustain);
        ph = 0;
        posInit = false;
        vibPh = 0;
        refPh = 0;
        refIdx = 0;
        refInit = false;
        jIdx = 0;
        jInit = false;
        tick (kAbs, false);
        pre = true;   // render skips its first tick, as after startAt
        for (Head& h : heads)
        {
            const auto i = static_cast<std::size_t> (h.i);
            if (! h.on || ! fading[i] || kc != before)
                continue;
            if (kc == Kc::tape)
            {
                h.xRaw = from[i] - h.off;
                h.xLen = static_cast<int> (jsMax (1, core::jsRound (kTapeXfadeSeconds * sr)));
                h.xLeft = h.xLen;
                h.xOld = gate[i];
                h.xRho = gate[i] > 0 ? placeRho (h, from[i]) : 0;
                h.stopG = 1;
            }
            else if (kc == Kc::lock)
            {
                h.regrab = true;
            }
        }
    }

    void Voice::follow (const core::Snapshot* snapshot, std::uint64_t epoch, const core::NoteSnap* X, double startBeat) noexcept
    {
        snap = snapshot;
        snapEpoch = epoch;
        setNote (X);
        U = startBeat;
    }

    void Voice::setLivePitch (int p, double vel) noexcept
    {
        liveNote.p = p;
        liveNote.vel = vel;
        key = p;
        keyBeats = 0;   // M8 (A4): the live template starts again with the new key
    }

    void Voice::setLivePitch (int p) noexcept
    {
        liveNote.p = p;
        key = p;
    }

    void Voice::release (double pieceBeats) noexcept
    {
        if (released)
            return;
        released = true;
        const core::ShapeSettings& shape = ctx->inst->shape;
        ampEnv.release (shape.ampRelease, pieceSamples (pieceBeats), shape.ampSustain);
    }

    void Voice::letGo (const Clock& was) noexcept
    {
        if (! detached)
        {
            ownClock = was;
            clock = &ownClock;
            detached = true;
        }
        release();
    }

    void Voice::steal() noexcept
    {
        released = true;
        ampEnv.steal();
    }

    const core::NoteSnap* Voice::chainNext() const noexcept
    {
        if (kind != VoiceKind::clip || snap == nullptr)
            return nullptr;
        return snapshotNote (snap, resolved().chain.nextIndex);
    }

    const core::NoteSnap* Voice::chainPrev() const noexcept
    {
        if (kind != VoiceKind::clip || snap == nullptr)
            return nullptr;
        return snapshotNote (snap, resolved().chain.prevIndex);
    }
}
