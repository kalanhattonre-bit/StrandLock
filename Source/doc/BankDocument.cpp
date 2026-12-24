#include "BankDocument.h"

#include <cstdint>
#include <utility>

namespace sl::doc
{
    BankDocument::BankDocument (params::NonParamAtomics& atomicsToWrite)
        : ClipDocument (atomicsToWrite)
    {
        stored.slots[0].clip = clip;
    }

    BankState BankDocument::stateLocked() const
    {
        BankState s;
        s.bank = stored;
        s.bank.slots[static_cast<std::size_t> (at)].clip = placeholder ? nullptr : clip;
        s.selected = at;
        return s;
    }

    BankState BankDocument::state() const
    {
        const std::lock_guard<std::mutex> reading (readLock);
        return stateLocked();
    }

    BankVersion BankDocument::bankVersion() const
    {
        const std::lock_guard<std::mutex> reading (readLock);
        BankVersion b;
        for (std::size_t i = 0; i < b.clips.size(); ++i)
            b.clips[i] = i == static_cast<std::size_t> (at) ? clip : stored.slots[i].clip;
        b.play = BankPlaySettings::of (stored, at);
        b.clipVersion = ver;
        b.change = ver + holds;   // both only grow
        return b;
    }

    int BankDocument::selectedSlot() const
    {
        const std::lock_guard<std::mutex> reading (readLock);
        return at;
    }

    bool BankDocument::select (int slot)
    {
        const auto now = state();
        const int to = model::bankSlot (slot);
        if (to == now.selected)
            return false;
        hold (now.bank, to, true);
        return true;
    }

    void BankDocument::replaceBank (const model::Bank& next, int slot)
    {
        hold (next, slot, true);
    }

    void BankDocument::changeBank (const model::Bank& next)
    {
        hold (next, selectedSlot(), false);
    }

    void BankDocument::hold (const model::Bank& next, int slot, bool always)
    {
        const int to = model::bankSlot (slot);
        const auto toIndex = static_cast<std::size_t> (to);
        const model::ClipPtr shown = next.slots[toIndex].used() ? next.slots[toIndex].clip : model::emptyPatternClip();
        std::uint64_t v = 0;
        {
            const std::lock_guard<std::mutex> edit (editLock);

            // What each pattern holds: measured once per clip (32 MiB of it takes a while).
            std::array<model::BankLoad, model::kBankSlots> measured {};
            {
                const std::lock_guard<std::mutex> reading (readLock);
                stored = stateLocked().bank;
                loads[static_cast<std::size_t> (at)] = { clip->notes.size(), bytes };
                measured = loads;
            }
            model::BankLoad rest;
            if (next.extras != nullptr)
                rest.bytes = next.extras->bytes();
            for (std::size_t i = 0; i < measured.size(); ++i)
            {
                const auto& c = next.slots[i].clip;
                if (c == nullptr)
                    measured[i] = {};
                else if (c != stored.slots[i].clip)   // only this function writes stored, and it holds editLock
                    measured[i] = model::clipLoad (*c);
                if (i != toIndex)
                {
                    rest.notes += measured[i].notes;
                    rest.bytes += measured[i].bytes;
                }
            }
            const std::size_t size = sizer.measure (*shown);
            (void) snapshotSizer.bytesAt (*shown, kSnapshotResolutions[0]);   // keeps its note cache on this clip

            const std::lock_guard<std::mutex> writing (readLock);
            const bool otherSlot = to != at;
            const bool otherClip = always || otherSlot || shown != clip;
            stored = next;
            loads = measured;
            others = rest;
            at = to;
            ++holds;
            placeholder = ! next.slots[toIndex].used();
            clip = shown;
            bytes = size;
            if (otherSlot)
            {
                roll.selected.clear();
                roll.primary.clear();
            }
            else if (otherClip)
            {
                pruneLocked (*shown, true);
            }
            if (otherClip)
            {
                roll.activeNode.reset();
                roll.picks.clear();
                v = ++ver;
            }
            dropGoneTemplateLocked (*shown);
        }
        if (v != 0 && onClipChanged)
            onClipChanged (shown, v);
        else if (v == 0 && onBankChanged)
            onBankChanged();
    }

    bool BankDocument::heldElsewhere (const std::string& noteId) const
    {
        for (std::size_t i = 0; i < stored.slots.size(); ++i)
        {
            const auto& c = stored.slots[i].clip;
            if (i == static_cast<std::size_t> (at) || c == nullptr)
                continue;
            for (const auto& n : c->notes)
                if (n->id == noteId)
                    return true;
        }
        return false;
    }
}
