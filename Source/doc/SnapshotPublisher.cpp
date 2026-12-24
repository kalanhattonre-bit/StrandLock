#include "SnapshotPublisher.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <new>
#include <string>
#include <utility>

namespace sl::doc
{
    namespace
    {
        bool sameBits (double a, double b) noexcept { return std::memcmp (&a, &b, sizeof a) == 0; }

        /** No generator and every node the same value: the compiler's table holds one value repeated, which it
            stores as 2 floats. (A lane with no nodes reads flat at its default.) */
        bool surelyFlat (const model::Note& n, std::size_t lane) noexcept
        {
            if (n.gen[lane].has_value())
                return false;
            const model::NodeList& nd = n.c[lane];
            for (std::size_t i = 1; i < nd.size(); ++i)
                if (! sameBits (nd[i].v, nd[0].v))
                    return false;
            return true;
        }

        /** compileSnapshot's table length for a note of length l at res: laneTable's max (2, ceil (l x res) + 1),
            capped at kMaxTableLength, on the length normalizeNote leaves (at least 1e-3; 1 when not finite). */
        double tableFloats (double l, int res) noexcept
        {
            const double len = std::isfinite (l) ? std::max (1e-3, l) : 1.0;
            const double n = std::ceil (len * static_cast<double> (res)) + 1.0;
            return std::min (std::isfinite (n) ? std::max (2.0, n) : 2.0, static_cast<double> (model::kMaxTableLength));
        }
    }

    //==============================================================================================
    std::size_t SnapshotSizer::bytesAt (const model::Clip& clip, int res)
    {
        std::unordered_map<std::uint64_t, NoteInfo> now;
        now.reserve (clip.notes.size());
        double floats = 0.0;
        for (const auto& np : clip.notes)
        {
            if (np == nullptr)
                continue;
            const std::uint64_t serial = np->serial.get();
            NoteInfo info;
            if (const auto it = notes.find (serial); it != notes.end())
            {
                info = it->second;
            }
            else
            {
                info.l = np->l;
                for (std::size_t lane = 0; lane < static_cast<std::size_t> (core::kNumLanes); ++lane)
                    info.fullLanes += surelyFlat (*np, lane) ? 0 : 1;
            }
            now[serial] = info;
            floats += info.fullLanes * tableFloats (info.l, res) + (core::kNumLanes - info.fullLanes) * 2.0;
        }
        notes = std::move (now);
        const double bytes = floats * static_cast<double> (sizeof (float));
        return bytes >= 1.8e19 ? static_cast<std::size_t> (-1) : static_cast<std::size_t> (bytes);
    }

    int SnapshotSizer::resolutionFor (const model::Clip& clip, std::size_t* bytes)
    {
        std::size_t b = 0;
        for (const int res : kSnapshotResolutions)
        {
            b = bytesAt (clip, res);
            if (b <= kSnapshotBudgetBytes)
            {
                if (bytes != nullptr)
                    *bytes = b;
                return res;
            }
        }
        if (bytes != nullptr)
            *bytes = b;
        return 0;
    }

    std::size_t snapshotTableBytes (const core::Snapshot& snapshot) noexcept
    {
        std::size_t total = 0;
        for (const auto& t : snapshot.tables)
            if (t != nullptr)
                for (const auto& lane : t->lanes)
                    total += lane.size() * sizeof (float);
        return total;
    }

    //==============================================================================================
    SnapshotExchanges makeSnapshotExchanges (bool poisonFreed)
    {
        SnapshotExchanges out;
        for (auto& e : out)
            e = std::make_unique<SnapshotExchange> (poisonFreed);
        return out;
    }

    std::uint32_t BankPlaySettings::pack() const noexcept
    {
        return (triggered ? 1u : 0u) | (locked ? 2u : 0u) | (static_cast<std::uint32_t> (selected & 0xff) << 8)
             | (static_cast<std::uint32_t> (zoneStart & 0xff) << 16);
    }

    BankPlaySettings BankPlaySettings::unpack (std::uint32_t word) noexcept
    {
        BankPlaySettings s;
        s.triggered = (word & 1u) != 0;
        s.locked = (word & 2u) != 0;
        s.selected = static_cast<int> ((word >> 8) & 0xffu);
        s.zoneStart = static_cast<int> ((word >> 16) & 0xffu);
        return s;
    }

    BankPlaySettings BankPlaySettings::of (const model::Bank& bank, int selectedSlot) noexcept
    {
        BankPlaySettings s;
        s.triggered = bank.playMode() == model::BankPlay::triggered;
        s.locked = bank.startMode() == model::BankStart::lockedToTheSong;
        s.zoneStart = std::min (static_cast<int> (bank.triggerZoneStart), model::kMaxTriggerZoneStart);
        s.selected = model::bankSlot (selectedSlot);
        return s;
    }

    //==============================================================================================
    SnapshotPublisher::SnapshotPublisher (SnapshotExchange& out)
        : juce::Thread ("StrandLock snapshots")
    {
        exchanges[0] = &out;
        startThread();
    }

    SnapshotPublisher::SnapshotPublisher (const SnapshotExchanges& out)
        : juce::Thread ("StrandLock snapshots")
    {
        for (std::size_t i = 0; i < out.size(); ++i)
            exchanges[i] = out[i].get();
        startThread();
    }

    SnapshotPublisher::~SnapshotPublisher()
    {
        stopThread (10000);
    }

    void SnapshotPublisher::submit (model::ClipPtr clip, std::uint64_t version)
    {
        if (clip == nullptr)
            return;
        BankVersion bank;
        bank.clips[0] = std::move (clip);
        bank.clipVersion = bank.change = version;
        {
            const std::lock_guard<std::mutex> hold (lock);
            pendingAlways = true;
        }
        submit (std::move (bank));
    }

    void SnapshotPublisher::submit (BankVersion bank)
    {
        {
            const std::lock_guard<std::mutex> hold (lock);
            ++st.submitted;
            if (hasNewest && bank.change < newest.change)
            {
                // Older than one already handed over (a state load and an edit on two threads can hand their
                // versions over in the wrong order): it would replace the newer one (fix pass RT2-4).
                ++st.stale;
                return;
            }
            if (hasPending)
                ++st.skipped;   // the thread never took the one waiting: only the newest is compiled
            newest = std::move (bank);
            hasNewest = hasPending = true;
            ++asked;
        }
        notify();
    }

    void SnapshotPublisher::refresh()
    {
        {
            const std::lock_guard<std::mutex> hold (lock);
            if (! hasNewest)
                return;   // no clip yet: the first submit asks for the template itself
            hasPending = pendingAlways = true;
            ++asked;
        }
        notify();
    }

    bool SnapshotPublisher::waitForNewest (int timeoutMs)
    {
        std::unique_lock<std::mutex> hold (lock);
        const auto want = asked;
        return published.wait_for (hold, std::chrono::milliseconds (std::max (0, timeoutMs)), [this, want] { return served >= want; });
    }

    bool SnapshotPublisher::waitForVersion (std::uint64_t version, int timeoutMs)
    {
        std::unique_lock<std::mutex> hold (lock);
        return published.wait_for (hold, std::chrono::milliseconds (std::max (0, timeoutMs)),
                                   [this, version] { return st.publishedVersion >= version; });
    }

    SnapshotPublisher::Stats SnapshotPublisher::stats() const
    {
        const std::lock_guard<std::mutex> hold (lock);
        return st;
    }

    void SnapshotPublisher::setHeld (bool nowHeld)
    {
        {
            const std::lock_guard<std::mutex> hold (lock);
            held = nowHeld;
        }
        notify();
    }

    void SnapshotPublisher::run()
    {
        while (! threadShouldExit())
        {
            BankVersion bank;
            bool take = false, always = false;
            std::uint64_t taken = 0;
            {
                const std::lock_guard<std::mutex> hold (lock);
                taken = asked;
                if (hasPending && ! held)
                {
                    bank = newest;
                    always = pendingAlways;
                    take = true;
                    hasPending = pendingAlways = false;
                }
            }
            if (! take)
            {
                wait (-1.0);
                continue;
            }
            compileBank (bank, always);
            {
                const std::lock_guard<std::mutex> hold (lock);
                served = taken;
            }
            published.notify_all();
        }
    }

    void SnapshotPublisher::failNextCompile()
    {
        failNext.store (true);
    }

    //==============================================================================================
    // The compiler thread.

    std::size_t SnapshotPublisher::bytesOf (Slot& slot, const model::ClipPtr& clip, int step)
    {
        if (clip == nullptr || step >= kResolutions)
            return 0;
        if (slot.measured != clip)
        {
            slot.measured = clip;
            slot.known.fill (false);
        }
        const auto i = static_cast<std::size_t> (step);
        if (! slot.known[i])
        {
            slot.bytes[i] = slot.sizer.bytesAt (*clip, kSnapshotResolutions[i]);
            slot.known[i] = true;
        }
        return slot.bytes[i];
    }

    std::array<int, model::kBankSlots> SnapshotPublisher::stepsFor (const BankVersion& bank)
    {
        std::array<int, model::kBankSlots> steps {};
        for (std::size_t i = 0; i < steps.size(); ++i)   // each as if it were alone (SnapshotSizer::resolutionFor)
            while (steps[i] < kResolutions && bytesOf (slots[i], bank.clips[i], steps[i]) > kSnapshotBudgetBytes)
                ++steps[i];

        // Follow song: the selected pattern plays exactly as the one clip did, whatever the others hold.
        const std::size_t first = bank.play.triggered ? steps.size() : static_cast<std::size_t> (bank.play.selected);
        std::size_t room = kSnapshotBudgetBytes;
        if (first < steps.size())
            room -= std::min (room, bytesOf (slots[first], bank.clips[first], steps[first]));

        for (int limit = 0; limit < kResolutions; ++limit)
        {
            std::size_t total = 0;
            for (std::size_t i = 0; i < steps.size() && total <= room; ++i)
                if (i != first)
                    total += bytesOf (slots[i], bank.clips[i], std::max (steps[i], limit));
            if (total > room)
                continue;
            for (std::size_t i = 0; i < steps.size(); ++i)
                if (i != first)
                    steps[i] = std::max (steps[i], limit);
            return steps;
        }

        // Too much even at the coarsest: as many patterns as fit, from the first slot on.
        for (std::size_t i = 0; i < steps.size(); ++i)
        {
            if (i == first || steps[i] >= kResolutions)
                continue;
            const std::size_t needs = bytesOf (slots[i], bank.clips[i], kResolutions - 1);
            steps[i] = needs <= room ? kResolutions - 1 : kSilent;
            room -= steps[i] == kSilent ? 0 : needs;
        }
        return steps;
    }

    void SnapshotPublisher::publishSilence (SnapshotExchange& out, const model::Clip& clip, std::uint64_t version)
    {
        // The clip's settings and no notes: silence rather than a stale clip.
        model::Clip empty;
        empty.bars = clip.bars;
        empty.beatsPerBar = clip.beatsPerBar;
        empty.offsetBeats = clip.offsetBeats;
        empty.loop = clip.loop;
        empty.tieAcrossLoop = clip.tieAcrossLoop;
        if (auto snap = model::compileSnapshot (empty, 8); snap != nullptr)
        {
            snap->clipVersion = version;
            out.publish (std::move (snap));
            out.collect();
        }
    }

    void SnapshotPublisher::compileSlot (Slot& slot, SnapshotExchange& out, const model::ClipPtr& clip, int step, const std::string& liveNote,
                                         std::uint64_t version)
    {
        if (failNext.exchange (false))
            throw std::bad_alloc();

        std::unique_ptr<core::Snapshot> snap;
        std::size_t bytes = 0;
        int at = step;
        while (at < kResolutions)
        {
            snap = model::compileSnapshot (*clip, kSnapshotResolutions[at], &slot.cache, &slot.cache);
            bytes = snap != nullptr ? snapshotTableBytes (*snap) : 0;
            if (snap == nullptr || bytes <= kSnapshotBudgetBytes)
                break;
            // Over the budget after all (the estimate is an upper bound but for floating-point corner cases):
            // one step coarser, and nothing at all past res 8.
            ++at;
            snap.reset();
        }

        slot.silent = at >= kResolutions;
        if (slot.silent)
        {
            publishSilence (out, *clip, version);
            slot.cache.clear();
            bytes = 0;
        }
        else if (snap != nullptr)
        {
            snap->clipVersion = version;
            // M8 (A4): the note live keys follow, found by its id (gone from the clip, or none picked: no template)
            if (! liveNote.empty())
                if (const auto found = std::find (snap->ids.begin(), snap->ids.end(), liveNote); found != snap->ids.end())
                    snap->liveTemplate = static_cast<std::int32_t> (found - snap->ids.begin());
            out.publish (std::move (snap));
            out.collect();
        }
        slot.clip = clip;
        slot.step = step;
        slot.liveTemplate = liveNote;
        slot.tableBytes = bytes;
    }

    void SnapshotPublisher::compileBank (const BankVersion& bank, bool always)
    {
        const auto t0 = std::chrono::steady_clock::now();
        const auto selected = static_cast<std::size_t> (model::bankSlot (bank.play.selected));
        const std::string liveNote = liveTemplate ? liveTemplate() : std::string();
        std::uint64_t compiled = 0, failed = 0;
        std::array<int, model::kBankSlots> steps {};
        bool measured = false;
        try
        {
            steps = stepsFor (bank);
            measured = true;
        }
        catch (...)
        {
            // no memory even to count: each pattern below gets its silence
        }

        for (std::size_t i = 0; i < slots.size(); ++i)
        {
            Slot& slot = slots[i];
            SnapshotExchange* const out = exchanges[i];
            model::ClipPtr clip = bank.clips[i];
            if (clip == nullptr && slot.clip != nullptr)
                clip = model::emptyPatternClip();   // cleared: its old notes must not play
            if (out == nullptr || clip == nullptr)
                continue;
            const bool same = slot.clip == clip && slot.step == steps[i];
            if (same && ! (i == selected && (always || slot.liveTemplate != liveNote)))
                continue;
            try
            {
                if (! measured)
                    throw std::bad_alloc();
                compileSlot (slot, *out, clip, steps[i], liveNote, bank.clipVersion);
                ++compiled;
            }
            catch (...)
            {
                // Out of memory, most likely (up to 256 MiB of lane tables). The thread must live on, and the
                // waits for this version must end (fix pass RT2-3). Its notes are silent, not stale, and the next change tries
                // again.
                slot.cache.clear();
                slot.clip = nullptr;
                slot.tableBytes = 0;
                slot.silent = true;
                ++failed;
                try
                {
                    publishSilence (*out, *clip, bank.clipVersion);
                }
                catch (...)
                {
                    // still no memory: the snapshot before plays on
                }
            }
        }
        // after the snapshots: a block that sees this also finds them
        playWord.store (bank.play.pack(), std::memory_order_release);
        servedVersion.store (bank.clipVersion, std::memory_order_release);

        const double ms = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();
        {
            const std::lock_guard<std::mutex> hold (lock);
            st.compiled += compiled;
            st.failed += failed;
            st.publishedVersion = std::max (st.publishedVersion, bank.clipVersion);
            const Slot& shown = slots[selected];
            st.lastRes = shown.silent || shown.step >= kResolutions ? 0 : kSnapshotResolutions[shown.step];
            st.lastTableBytes = shown.tableBytes;
            st.lastCompileMs = ms;
            st.cachedNotes = shown.cache.size();
            st.tooDetailed = shown.silent;
            st.patternsSilent = false;
            st.bankTableBytes = 0;
            for (std::size_t i = 0; i < slots.size(); ++i)
            {
                const Slot& slot = slots[i];
                const bool plays = bank.clips[i] != nullptr;
                st.slotRes[i] = ! plays || slot.silent || slot.step >= kResolutions ? 0 : kSnapshotResolutions[slot.step];
                st.bankTableBytes += slot.tableBytes;
                st.patternsSilent = st.patternsSilent || (plays && slot.silent && i != selected && bank.play.triggered);
            }
        }
        published.notify_all();
    }
}
