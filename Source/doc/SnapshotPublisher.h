#pragma once

// The compiler thread (PLUGIN-PLAN 1.3): one juce::Thread that waits on an event, takes the newest clip version
// the document handed it (older ones that arrived meanwhile are never compiled), compiles it with the
// SnapshotCache it keeps between compiles (a note seen before shares its tables), and publishes the snapshot to
// the audio thread through rt::VersionExchange<core::Snapshot>.
//
// Memory (NOTES-M1: "the memory a snapshot may take is for M2's SnapshotPublisher to bound"). A snapshot's lane
// tables take max (2, ceil (l x res) + 1) floats per lane that is not flat, so 4096 long notes with drawn lanes
// could ask for gigabytes. SnapshotSizer gives an upper bound of the table memory at a resolution (a lane counts
// as flat only when it has no generator and every node holds the same value, which the compiler always stores
// as 2 floats); the publisher compiles at the finest of 256, 128, 64, 32, 16 and 8 whose tables fit
// kSnapshotBudgetBytes, measures what it made, and goes one step coarser when the result is over. A clip whose
// tables do not fit even at 8 is not compiled: an empty snapshot (the clip's settings, no notes) is published
// and tooDetailed () says so. ClipDocument refuses an edit that would make such a clip, so only a hand-made
// state can hold one.
//
// M8.5: the whole bank is compiled ahead of time, so that a trigger only switches which snapshot the engine reads. Every
// pattern has its own exchange, cache and sizer, and only what changed is compiled again. The 16 snapshots together hold at
// most kSnapshotBudgetBytes too:
// - on Follow song the selected pattern comes first, at the resolution it would have alone, and the others share what is left
//   (they do not play);
// - on Triggered every pattern has the resolution it would have alone, or one coarser limit for all of them when that is too
//   much. It does not depend on which one is selected. When even the coarsest is too much, patterns are left silent from the
//   last slot on, and patternsSilent says so.
// How the bank plays (BankPlaySettings) is told to the audio thread here too, after the snapshots it needs.

#include "core/Snapshot.h"
#include "model/Bank.h"
#include "model/Clip.h"
#include "model/SnapshotCompiler.h"
#include "rt/VersionExchange.h"

#include <juce_core/juce_core.h>

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

namespace sl::doc
{
    /** The most lane-table memory one snapshot may hold. */
    inline constexpr std::size_t kSnapshotBudgetBytes = 256u * 1024u * 1024u;

    /** The resolutions the publisher tries, finest first (compileSnapshot's default is 256, its minimum 8). */
    inline constexpr int kSnapshotResolutions[] = { 256, 128, 64, 32, 16, 8 };

    /** An upper bound of a snapshot's lane-table bytes. Each note's flat lanes are found once, by its serial;
        the cache keeps only the notes of the last clip it measured (the ClipSizer rule). One thread at a time. */
    class SnapshotSizer
    {
    public:
        std::size_t bytesAt (const model::Clip& clip, int res);

        /** The finest of kSnapshotResolutions whose bytesAt fits kSnapshotBudgetBytes, or 0 when none does.
            bytes (when given) gets the estimate at that resolution (at 8 when none fits). */
        int resolutionFor (const model::Clip& clip, std::size_t* bytes = nullptr);

    private:
        struct NoteInfo
        {
            double l = 1.0;
            int fullLanes = 0;   // lanes that are not surely flat
        };

        std::unordered_map<std::uint64_t, NoteInfo> notes;
    };

    /** The lane-table bytes a compiled snapshot holds (every table's values, as stored). */
    std::size_t snapshotTableBytes (const core::Snapshot& snapshot) noexcept;

    /** One exchange per pattern of the bank. */
    using SnapshotExchange = rt::VersionExchange<core::Snapshot>;
    using SnapshotExchanges = std::array<std::unique_ptr<SnapshotExchange>, model::kBankSlots>;

    SnapshotExchanges makeSnapshotExchanges (bool poisonFreed);

    /** How the bank plays, for the audio thread: one word (CLPS play, start and zone, and the selected slot). */
    struct BankPlaySettings
    {
        bool triggered = false;
        bool locked = false;   // Start: Locked to the song
        int zoneStart = 0;
        int selected = 0;

        std::uint32_t pack() const noexcept;
        static BankPlaySettings unpack (std::uint32_t word) noexcept;
        static BankPlaySettings of (const model::Bank& bank, int selected) noexcept;
    };

    /** The bank as the compiler gets it. */
    struct BankVersion
    {
        std::array<model::ClipPtr, model::kBankSlots> clips;   // null = an empty slot; the selected one is never null
        BankPlaySettings play;
        std::uint64_t clipVersion = 0;   // the document's version of the selected clip
        std::uint64_t change = 0;        // counts every change of the bank: an older one never replaces a newer one
    };

    class SnapshotPublisher final : private juce::Thread
    {
    public:
        /** Starts the compiler thread, for one clip (the first slot alone). */
        explicit SnapshotPublisher (SnapshotExchange& out);

        /** The same for the whole bank. */
        explicit SnapshotPublisher (const SnapshotExchanges& out);

        /** Stops the thread (a compile in progress finishes first). */
        ~SnapshotPublisher() override;

        /** Any thread but the audio thread: the newest clip version (version counts up with every change). The
            thread wakes, takes the newest version handed to it and compiles that one only. A version older than
            one handed over before is dropped (stats ().stale). */
        void submit (model::ClipPtr clip, std::uint64_t version);

        /** The same with the whole bank: the patterns that changed are compiled. */
        void submit (BankVersion bank);

        /** How the bank plays (any thread, the audio thread's one read a block). The snapshots it needs are published before it.
            Read it before the exchanges. */
        BankPlaySettings playSettings() const noexcept { return BankPlaySettings::unpack (playWord.load (std::memory_order_acquire)); }

        /** T1: every pattern's snapshot is at least as new as this version of the document (any thread, the audio thread's one read
            a block). Read it before the exchanges. (Snapshot::clipVersion alone does not tell: a pattern that did not change is not
            compiled again.) */
        std::uint64_t servedClipVersion() const noexcept { return servedVersion.load (std::memory_order_acquire); }

        /** M8 (A4): the id of the note live keys follow, empty for none; asked for on the compiler thread at every
            compile, so a snapshot always holds the newest one. Set it before the first submit. */
        std::function<std::string()> liveTemplate;

        /** Any thread but the audio thread: compiles the newest clip version again (liveTemplate changed). */
        void refresh();

        /** Waits until everything asked for before this call (submit, refresh) has been published, at most timeoutMs.
            True when it was. */
        bool waitForNewest (int timeoutMs);

        /** Waits until a version at least this new has been published, at most timeoutMs. True when it was. */
        bool waitForVersion (std::uint64_t version, int timeoutMs);

        struct Stats
        {
            std::uint64_t submitted = 0;      // submit calls
            std::uint64_t compiled = 0;       // snapshots compiled (each one of the newest version at the time)
            std::uint64_t skipped = 0;        // versions replaced by a newer one before the thread took them
            std::uint64_t publishedVersion = 0;
            int lastRes = 0;                  // the selected clip's resolution (0 = too detailed: empty snapshot)
            std::size_t lastTableBytes = 0;   // its lane tables
            double lastCompileMs = 0.0;
            bool tooDetailed = false;         // it did not fit even at res 8 (an empty snapshot plays)
            std::size_t cachedNotes = 0;      // its SnapshotCache
            std::array<int, model::kBankSlots> slotRes {};   // M8.5: each pattern's resolution (0: empty, or too detailed)
            std::size_t bankTableBytes = 0;                  // M8.5: the lane tables of all the snapshots
            bool patternsSilent = false;                     // M8.5: on Triggered, another pattern is silent: it did not fit
            std::uint64_t stale = 0;          // versions dropped because a newer one had been handed over (fix pass)
            std::uint64_t failed = 0;         // compiles that threw (out of memory): an empty snapshot played instead
        };

        Stats stats() const;

        /** For the tests: while held, the thread takes nothing new (a compile already running finishes). */
        void setHeld (bool held);

        /** For the tests: the next compile throws std::bad_alloc, as one that runs out of memory would. */
        void failNextCompile();

    private:
        static constexpr int kResolutions = static_cast<int> (std::size (kSnapshotResolutions));
        static constexpr int kSilent = kResolutions;   // the step after the coarsest: no notes

        /** What the compiler thread keeps of one pattern. */
        struct Slot
        {
            model::ClipPtr clip;          // what is compiled now, or (failed) null
            model::ClipPtr measured;      // the clip bytes belongs to
            std::array<std::size_t, static_cast<std::size_t> (kResolutions)> bytes {};
            std::array<bool, static_cast<std::size_t> (kResolutions)> known {};
            int step = kSilent;           // the index of its resolution
            std::string liveTemplate;     // the live template it was compiled with
            std::size_t tableBytes = 0;
            bool silent = false;          // too detailed, or its compile failed
            model::SnapshotCache cache;
            SnapshotSizer sizer;
        };

        void run() override;
        void compileBank (const BankVersion& bank, bool always);
        void compileSlot (Slot& slot, SnapshotExchange& out, const model::ClipPtr& clip, int step, const std::string& liveNote, std::uint64_t version);
        void publishSilence (SnapshotExchange& out, const model::Clip& clip, std::uint64_t version);
        std::size_t bytesOf (Slot& slot, const model::ClipPtr& clip, int step);
        std::array<int, model::kBankSlots> stepsFor (const BankVersion& bank);

        std::array<SnapshotExchange*, model::kBankSlots> exchanges {};
        std::atomic<std::uint32_t> playWord { 0 };
        std::atomic<std::uint64_t> servedVersion { 0 };

        mutable std::mutex lock;                // guards pending*, stats, held; never held while compiling
        std::condition_variable published;
        BankVersion newest;                     // the newest bank handed over
        bool hasNewest = false, hasPending = false;
        bool pendingAlways = false;             // the selected pattern is compiled again whether it changed or not
        bool held = false;
        std::uint64_t asked = 0, served = 0;    // submits and refreshes taken in, and how many of them are published
        Stats st;
        std::atomic<bool> failNext { false };

        // The compiler thread's own.
        std::array<Slot, model::kBankSlots> slots;
    };
}
