#pragma once

// The pattern bank (M8.5; PLUGIN-PLAN 3's CLPS row, section 4 "M8.5" deliverable 2, 7.11): 16 patterns, each a full clip with
// a name, and how Cubase plays them. A slot with no clip is empty: the roll shows an empty 4-bar clip there, and the first
// edit makes it a pattern. Like a clip, a bank is a value: an edit makes a new one and shares every clip it did not touch.
//
// The two caps of the limits table (kMaxClipNotes, kMaxClipBytes) hold for the whole bank, notes and bytes added up.

#include "Clip.h"
#include "ClipCodec.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sl::model
{
    inline constexpr int kBankSlots = 16;

    /** The trigger zone is 16 notes: its first one is MIDI 0 .. 112. */
    inline constexpr int kMaxTriggerZoneStart = 112;

    /** The longest name a person can give a pattern (the presets' length). A loaded one may be longer (str8). */
    inline constexpr int kMaxPatternName = 40;

    /** CLPS play and start. A value this version does not know is kept, and plays as the default (0). */
    enum class BankPlay : std::uint8_t { followSong = 0, triggered = 1 };
    enum class BankStart : std::uint8_t { fromTheNote = 0, lockedToTheSong = 1 };

    struct Pattern
    {
        std::string name;   // UTF-8; empty = none given
        ClipPtr clip;       // null = an empty slot

        bool used() const noexcept { return clip != nullptr; }
    };

    /** What a newer CLPS chunk held that this version does not know: more slots than 16, and bytes after the last one. Kept
        and written back. */
    struct BankExtras
    {
        std::uint8_t slotCount = kBankSlots;     // as it was read (more than 16)
        std::vector<std::uint8_t> moreSlots;     // the records of slots 16 and up, as they were
        std::vector<std::uint8_t> trailing;

        std::size_t bytes() const noexcept { return moreSlots.size() + trailing.size(); }
    };

    struct Bank
    {
        std::array<Pattern, kBankSlots> slots;
        std::uint8_t play = 0;               // BankPlay
        std::uint8_t start = 0;              // BankStart
        std::uint8_t triggerZoneStart = 0;   // MIDI 0 (C-2)
        std::shared_ptr<const BankExtras> extras;

        BankPlay playMode() const noexcept { return play == 1 ? BankPlay::triggered : BankPlay::followSong; }
        BankStart startMode() const noexcept { return start == 1 ? BankStart::lockedToTheSong : BankStart::fromTheNote; }
    };

    /** The slot, kept to 0 .. 15. */
    int bankSlot (int slot) noexcept;

    /** A bank whose first slot is this clip: what a project without CLPS holds. */
    Bank bankOf (ClipPtr first);

    /** The clip the roll shows for an empty slot: newClip (4), one object for the whole process. */
    const ClipPtr& emptyPatternClip();

    /** The same patterns (sameClip, names) and the same settings. */
    bool sameBank (const Bank& a, const Bank& b) noexcept;

    /** What the caps count: every note of the bank, and the CLIP payloads its patterns encode to (with a newer version's bytes,
        which are written back too). */
    struct BankLoad
    {
        std::size_t notes = 0;
        std::size_t bytes = 0;

        bool withinCaps() const noexcept { return notes <= static_cast<std::size_t> (kMaxClipNotes) && bytes <= kMaxClipBytes; }
    };

    BankLoad clipLoad (const Clip& clip);
    BankLoad bankLoad (const Bank& bank);

    /** The first empty slot after slot, going round to the slots before it; nothing when all 16 are in use. */
    std::optional<int> nextEmptySlot (const Bank& bank, int slot) noexcept;

    /** A typed name as a pattern keeps it: no control characters, no spaces at its ends, at most kMaxPatternName characters. */
    std::string patternName (std::string_view typed);

    /** The toast for a clip or a bank past a cap ("That would make 4157 notes over all patterns; the limit is 4096."). The words
        "over all patterns" stand only when other patterns hold some of it. */
    std::string capText (const BankLoad& would, bool overAllPatterns);

    //==============================================================================================
    /** What a slot command did. refused: the bank is the one it was given, and message says why. */
    struct BankEdit
    {
        Bank bank;
        int slot = 0;          // the slot it changed
        bool changed = false;
        bool refused = false;
        std::string message;
    };

    BankEdit renamePattern (const Bank& bank, int slot, std::string_view typed);

    /** The pattern (its clip and name) into the next empty slot after it. */
    BankEdit duplicatePattern (const Bank& bank, int slot);

    /** pattern over what the slot holds. */
    BankEdit pastePattern (const Bank& bank, int slot, const Pattern& pattern);

    /** The slot becomes empty, its name too. */
    BankEdit clearPattern (const Bank& bank, int slot);
}
