#pragma once

// The document of the whole instrument's notes (M8.5; PLUGIN-PLAN 4 "M8.5" deliverable 2, 7.11 decision 10): the bank of 16
// patterns, and which one is selected. The selected pattern is the ClipDocument itself, so every editor, tool, Rec, preset and
// import works on it without knowing about the bank. The other 15 wait here.
//
// - Selecting a slot shows its pattern. It is no edit: no undo step, and an empty slot stays empty. The notes selected and
//   the node shown are let go, because they belong to the pattern before.
// - An empty slot shows an empty 4-bar clip. The first edit there makes it a pattern.
// - The two caps (4096 notes, 32 MiB) hold for the bank: an edit counts what the other patterns hold.
// - The live template (INST) is a note of one pattern. It waits while another pattern is selected, and is cleared only when no
//   pattern holds that note any more.
//
// Threads and locks as ClipDocument's: the bank, the selected slot and its clip change together, so a save on another thread
// never sees one pattern's clip in another's slot.

#include "ClipDocument.h"

#include "model/Bank.h"

#include <array>
#include <cstdint>
#include <functional>
#include <string>

namespace sl::doc
{
    /** The bank with the selected pattern as it is now, and which slot that is. */
    struct BankState
    {
        model::Bank bank;
        int selected = 0;
    };

    class BankDocument final : public ClipDocument
    {
    public:
        /** One pattern (ClipDocument's empty 4-bar clip) in the first slot, selected; Play on Follow song. */
        explicit BankDocument (params::NonParamAtomics& atomicsToWrite);

        // Any thread.
        BankState state() const;
        model::Bank bank() const { return state().bank; }
        int selectedSlot() const;

        /** M8.5 P3: the bank as the compiler gets it (SnapshotPublisher): every pattern's clip, how Cubase plays them, and the versions,
            read together. Two calls never give the same count for two different banks. */
        BankVersion bankVersion() const;

        /** Called, as onClipChanged is, after a change of the bank that left the selected clip as it is: another pattern, or how
            the bank plays. */
        std::function<void()> onBankChanged;

        /** The selected pattern becomes this slot's (0 .. 15). False when it is already. A new clip version, no undo step. */
        bool select (int slot);

        /** Holds this bank as it is, with this slot selected (a state load, Undo and Redo, a kit): no caps, because the decoder
            and the edits hold the same limits. Always a new clip version. The same slot keeps the notes selected that its clip
            still holds. */
        void replaceBank (const model::Bank& next, int slot);

        /** A slot command's bank (model::duplicatePattern ...: its caps are checked there). The selected slot stays; there is a new
            clip version only when the selected pattern's clip changed. */
        void changeBank (const model::Bank& next);

    private:
        bool heldElsewhere (const std::string& noteId) const override;
        BankState stateLocked() const;
        void hold (const model::Bank& next, int slot, bool always);

        // Under readLock. stored holds the bank; the clip of slot `at` is the one ClipDocument has.
        model::Bank stored;
        std::array<model::BankLoad, model::kBankSlots> loads {};
        int at = 0;
        std::uint64_t holds = 0;   // how often hold changed the bank
    };
}
