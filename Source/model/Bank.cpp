#include "Bank.h"

#include "History.h"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace sl::model
{
    int bankSlot (int slot) noexcept
    {
        return std::clamp (slot, 0, kBankSlots - 1);
    }

    Bank bankOf (ClipPtr first)
    {
        Bank b;
        b.slots[0].clip = std::move (first);
        return b;
    }

    const ClipPtr& emptyPatternClip()
    {
        static const ClipPtr clip = std::make_shared<const Clip> (newClip (4.0));
        return clip;
    }

    bool sameBank (const Bank& a, const Bank& b) noexcept
    {
        if (a.play != b.play || a.start != b.start || a.triggerZoneStart != b.triggerZoneStart || a.extras != b.extras)
            return false;
        const SameClipPtr sameClips;
        for (std::size_t i = 0; i < a.slots.size(); ++i)
            if (a.slots[i].name != b.slots[i].name || ! sameClips (a.slots[i].clip, b.slots[i].clip))
                return false;
        return true;
    }

    BankLoad clipLoad (const Clip& clip)
    {
        return { clip.notes.size(), encodedClipSize (clip) };
    }

    BankLoad bankLoad (const Bank& bank)
    {
        BankLoad all;
        if (bank.extras != nullptr)
            all.bytes = bank.extras->bytes();
        for (const auto& p : bank.slots)
            if (p.clip != nullptr)
            {
                const auto one = clipLoad (*p.clip);
                all.notes += one.notes;
                all.bytes += one.bytes;
            }
        return all;
    }

    std::optional<int> nextEmptySlot (const Bank& bank, int slot) noexcept
    {
        const int from = bankSlot (slot);
        for (int k = 1; k < kBankSlots; ++k)
        {
            const int at = (from + k) % kBankSlots;
            if (! bank.slots[static_cast<std::size_t> (at)].used())
                return at;
        }
        return std::nullopt;
    }

    std::string patternName (std::string_view typed)
    {
        std::string s;
        for (const char c : typed)
            if (static_cast<unsigned char> (c) >= 0x20 && static_cast<unsigned char> (c) != 0x7f)
                s += c;
        const auto first = s.find_first_not_of (' ');
        if (first == std::string::npos)
            return {};
        s.erase (0, first);
        // at most kMaxPatternName characters: a UTF-8 character starts at every byte that is no continuation byte
        int characters = 0;
        for (std::size_t i = 0; i < s.size(); ++i)
            if ((static_cast<unsigned char> (s[i]) & 0xc0u) != 0x80u && ++characters > kMaxPatternName)
            {
                s.resize (i);
                break;
            }
        s.erase (s.find_last_not_of (' ') + 1);
        return s;
    }

    std::string capText (const BankLoad& would, bool overAllPatterns)
    {
        const char* const where = overAllPatterns ? " over all patterns" : "";
        char text[200];
        if (would.notes > static_cast<std::size_t> (kMaxClipNotes))
        {
            std::snprintf (text, sizeof (text), "That would make %.0f notes%s; the limit is %d.", static_cast<double> (would.notes), where, kMaxClipNotes);
            return text;
        }
        constexpr double mb = 1024.0 * 1024.0;
        std::snprintf (text, sizeof (text), "That would make the %s %.1f MB; the limit is %.0f MB.", overAllPatterns ? "patterns" : "clip",
                       static_cast<double> (would.bytes) / mb, static_cast<double> (kMaxClipBytes) / mb);
        return text;
    }

    //==============================================================================================
    namespace
    {
        BankEdit unchanged (const Bank& bank, int slot)
        {
            BankEdit e;
            e.bank = bank;
            e.slot = slot;
            return e;
        }

        BankEdit refusal (const Bank& bank, int slot, std::string why)
        {
            auto e = unchanged (bank, slot);
            e.refused = true;
            e.message = std::move (why);
            return e;
        }

        /** pattern into the slot, through the caps. */
        BankEdit put (const Bank& bank, int slot, const Pattern& pattern)
        {
            auto e = unchanged (bank, slot);
            e.bank.slots[static_cast<std::size_t> (slot)] = pattern;
            const auto all = bankLoad (e.bank);
            if (! all.withinCaps())
                return refusal (bank, slot, capText (all, true));
            e.changed = ! sameBank (e.bank, bank);
            return e;
        }
    }

    BankEdit renamePattern (const Bank& bank, int slot, std::string_view typed)
    {
        const int at = bankSlot (slot);
        auto e = unchanged (bank, at);
        auto& name = e.bank.slots[static_cast<std::size_t> (at)].name;
        auto next = patternName (typed);
        e.changed = next != name;
        name = std::move (next);
        return e;
    }

    BankEdit duplicatePattern (const Bank& bank, int slot)
    {
        const int from = bankSlot (slot);
        const auto& pattern = bank.slots[static_cast<std::size_t> (from)];
        if (! pattern.used())
            return refusal (bank, from, "This pattern is empty, so there is nothing to duplicate");
        const auto to = nextEmptySlot (bank, from);
        if (! to)
            return refusal (bank, from, "All 16 patterns are in use. Clear one first");
        return put (bank, *to, pattern);
    }

    BankEdit pastePattern (const Bank& bank, int slot, const Pattern& pattern)
    {
        const int at = bankSlot (slot);
        if (! pattern.used())
            return refusal (bank, at, "Copy a pattern first");
        return put (bank, at, pattern);
    }

    BankEdit clearPattern (const Bank& bank, int slot)
    {
        const int at = bankSlot (slot);
        auto e = unchanged (bank, at);
        auto& p = e.bank.slots[static_cast<std::size_t> (at)];
        e.changed = p.used() || ! p.name.empty();
        p = {};
        return e;
    }
}
