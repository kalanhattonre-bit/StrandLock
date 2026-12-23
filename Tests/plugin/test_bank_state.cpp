// The pattern bank's state (PLUGIN-PLAN 4 M8.5 "bank state", 3's CLPS row and caps, 7.11 decision 10). All through the
// processor, with no window:
//   - bankOlderStates: a state with no CLPS is one pattern on Follow song, and plays bit for bit what the M8 build played.
//   - clpsRoundTrip: seeded banks save and load byte for byte; an independent writer of section 3's table gives the same bytes.
//   - bankForwardCompat, bankUnreadable: what a newer version adds is kept; a damaged CLPS or a blob that cannot be read is kept
//     until a pattern changes, and selecting one is no change.
//   - bankTruncation, bankBigTruncation, bankCorruption: section 3's tests with CLPS there. The second also times the load of a
//     2 MB state with 16 patterns, all of which are compiled before the load returns.
//   - bankCaps, bankByteCap: the two clip caps count the whole bank, for every tool, Rec, preset and import.
//   - bankEditsStayInTheirSlot, bankUndoAcrossSlots, bankSlotCommands, bankLiveTemplate, bankRecAcrossSlots.

#include "M8States.h"
#include "SongRig.h"
#include "StateCompare.h"

#include "core/Lanes.h"
#include "model/Bank.h"
#include "model/ClipCodec.h"
#include "model/ClipEdit.h"
#include "model/CodecSpec.h"
#include "model/Presets.h"
#include "model/Tools.h"
#include "state/Crc32.h"
#include "state/PresetFiles.h"
#include "state/StateChunks.h"
#include "state/StateFormat.h"
#include "support/AllocCounter.h"
#include "support/Check.h"
#include "support/FixtureJson.h"
#include "support/Harness.h"
#include "support/TestRegistry.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using model::kBankSlots;
    using state::Bytes;

    // What the M8 build printed for the four states it saved (branch m85-m8-baseline, run 51316976263). Its render differs in the
    // last bits between Windows and Linux (the C library's pow and exp), so each has its own; Linux' Release and sanitizer
    // builds printed the same.
   #if JUCE_WINDOWS
    constexpr const char* kM8Hashes[] = { "1c7a35a5", "4cb69220", "18718b3d", "3e0f5f11" };
   #else
    constexpr const char* kM8Hashes[] = { "f0838869", "4cb69220", "15201945", "018b8412" };
   #endif

    /** splitmix64. */
    struct Rng
    {
        std::uint64_t s;
        std::uint64_t next() noexcept
        {
            std::uint64_t z = (s += 0x9e3779b97f4a7c15ull);
            z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
            z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
            return z ^ (z >> 31);
        }
        int range (int lo, int hi) noexcept { return lo + (int) (next() % (std::uint64_t) (hi - lo + 1)); }
    };

    Bytes saveOf (StrandLockProcessor& p)
    {
        const auto m = songs::saveOf (p);
        const auto* d = static_cast<const std::uint8_t*> (m.getData());
        return Bytes (d, d + m.getSize());
    }

    void loadInto (StrandLockProcessor& p, const Bytes& b)
    {
        // a buffer of exactly this size, so the sanitizers see a read past its end
        const auto exact = std::make_unique<std::uint8_t[]> (std::max<std::size_t> (1, b.size()));
        if (! b.empty())
            std::memcpy (exact.get(), b.data(), b.size());
        p.setStateInformation (exact.get(), (int) b.size());
    }

    Bytes payloadOf (const Bytes& blob, std::uint32_t tag)
    {
        const auto parsed = state::parseContainer (blob.data(), blob.size());
        for (const auto& c : parsed.chunks)
            if (c.tag == tag && c.payload != nullptr)
                return Bytes (c.payload, c.payload + c.payloadLength);
        return {};
    }

    std::string tagsOf (const Bytes& blob)
    {
        std::string s;
        for (const auto& c : state::parseContainer (blob.data(), blob.size()).chunks)
            s += (s.empty() ? "" : " ") + state::tagName (c.tag);
        return s;
    }

    /** The container with this chunk's payload replaced (added at the end when it has none). */
    Bytes withPayload (const Bytes& blob, std::uint32_t tag, const Bytes& payload)
    {
        const auto parsed = state::parseContainer (blob.data(), blob.size());
        Bytes framed;
        bool there = false;
        for (const auto& c : parsed.chunks)
        {
            there = there || c.tag == tag;
            state::appendChunk (framed, c.tag, c.version, c.flags, c.tag == tag ? payload : Bytes (c.payload, c.payload + c.payloadLength));
        }
        if (! there)
            state::appendChunk (framed, tag, 1, 0, payload);
        return state::makeContainer (framed);
    }

    model::ClipPtr presetClip (const char* id) { return std::make_shared<const model::Clip> (*model::loadClipPreset (id)); }

    /** count plain notes over 64 bars. */
    model::Clip plainNotes (int count, const std::string& prefix)
    {
        model::Clip c = model::newClip (64.0);
        for (int i = 0; i < count; ++i)
            c.notes.push_back (std::make_shared<const model::Note> (model::mkNote (36 + i % 48, (i % 512) * 0.5, 0.25, prefix + std::to_string (i))));
        return c;
    }

    model::ClipPtr shared (model::Clip c) { return std::make_shared<const model::Clip> (std::move (c)); }

    std::vector<Bytes> encodings (const model::Bank& b)
    {
        std::vector<Bytes> out;
        for (const auto& s : b.slots)
            out.push_back (s.used() ? model::encodeClip (*s.clip) : Bytes {});
        return out;
    }

    /** The slots whose clip is not the same version in both. */
    std::vector<int> changedSlots (const model::Bank& a, const model::Bank& b)
    {
        std::vector<int> out;
        for (std::size_t i = 0; i < a.slots.size(); ++i)
            if (a.slots[i].clip != b.slots[i].clip || a.slots[i].name != b.slots[i].name)
                out.push_back ((int) i);
        return out;
    }

    bool onlySlot (const std::vector<int>& changed, int slot) { return changed.size() == 1 && changed[0] == slot; }

    std::string says (StrandLockProcessor& p, const char* words)
    {
        std::string found;
        for (const auto& r : p.takeSoundReports())
            if (r.message.find (words) != std::string::npos)
                found = r.message;
        return found;
    }

    //==============================================================================================
    // Section 3's CLPS row, written here by hand from the table and nothing else.

    struct SpecSlot
    {
        std::string name;
        bool used = false;
        Bytes clip;
    };

    Bytes specClps (int play, int start, int zone, int selected, const std::vector<SpecSlot>& slots, const Bytes& trailing = {})
    {
        Bytes b;
        const auto u8 = [&b] (int v) { b.push_back ((std::uint8_t) v); };
        u8 (play);
        u8 (start);
        u8 (zone);
        u8 (selected);
        u8 ((int) slots.size());
        for (std::size_t i = 0; i < slots.size(); ++i)
        {
            u8 ((int) slots[i].name.size());
            for (const char c : slots[i].name)
                b.push_back ((std::uint8_t) c);
            u8 (slots[i].used ? 1 : 0);
            if (! slots[i].used || i == 0)
                continue;
            const auto n = (std::uint32_t) slots[i].clip.size();
            for (int k = 0; k < 4; ++k)
                b.push_back ((std::uint8_t) ((n >> (8 * k)) & 0xffu));
            b.insert (b.end(), slots[i].clip.begin(), slots[i].clip.end());
        }
        b.insert (b.end(), trailing.begin(), trailing.end());
        return b;
    }

    std::vector<SpecSlot> specSlots (const model::Bank& bank)
    {
        std::vector<SpecSlot> out;
        for (const auto& s : bank.slots)
            out.push_back ({ s.name, s.used(), s.used() ? model::encodeClip (*s.clip) : Bytes {} });
        return out;
    }

    /** Three patterns with names, the third slot selected, on Triggered. */
    void fillThree (StrandLockProcessor& p)
    {
        model::Bank b = model::bankOf (presetClip ("legato-lead"));
        b.slots[0].name = "Verse";
        b.slots[1] = { "Refrain", presetClip ("bloom") };
        b.slots[4] = { "", presetClip ("vowel-morph") };
        b.play = 1;
        b.start = 1;
        b.triggerZoneStart = 24;
        p.getDocument().replaceBank (b, 1);
    }

    /** The processor with this bank as a project just opened: the undo history starts here. Returns the bank it holds. */
    model::Bank openBank (StrandLockProcessor& p, const model::Bank& bank, int slot)
    {
        p.getDocument().replaceBank (bank, slot);
        loadInto (p, saveOf (p));
        p.takeSoundReports();
        return p.getDocument().bank();
    }

    doc::EditOutcome movePitch (StrandLockProcessor& p, std::size_t note, double& newPitch)
    {
        const auto clip = p.getDocument().current();
        model::NotePatch patch;
        newPitch = clip->notes[note]->p + 7.0;
        patch.p = newPitch;
        return p.editClip ("Move a note", model::updateNotes (*clip, model::Ids (clip->notes[note]->id), patch));
    }

    /** Everything the project holds but the window: to see that nothing changed. */
    struct Held
    {
        Bytes state;
        std::size_t steps = 0;
        int slot = 0;
    };

    Held heldBy (StrandLockProcessor& p) { return { saveOf (p), p.historySize(), p.getSelectedPattern() }; }

    bool unchanged (StrandLockProcessor& p, const Held& h) { return saveOf (p) == h.state && p.historySize() == h.steps && p.getSelectedPattern() == h.slot; }

    bool parametersLegal (StrandLockProcessor& p)
    {
        for (int i = 0; i < params::kNumParams; ++i)
        {
            const float v = params::plainValueOf (p.getParam (i));
            if (! std::isfinite (v) || v < params::kParams[i].min || v > params::kParams[i].max)
                return false;
        }
        return true;
    }

    bool bankLegal (StrandLockProcessor& p)
    {
        const auto now = p.getDocument().state();
        return now.selected >= 0 && now.selected < kBankSlots && model::bankLoad (now.bank).withinCaps() && now.bank.triggerZoneStart <= model::kMaxTriggerZoneStart
            && p.getDocument().current() != nullptr;
    }

    void put32 (Bytes& b, std::size_t at, std::uint32_t v)
    {
        for (std::size_t i = 0; i < 4; ++i)
            b[at + i] = (std::uint8_t) ((v >> (8 * i)) & 0xffu);
    }

    std::uint32_t le32 (const Bytes& b, std::size_t at)
    {
        return (std::uint32_t) b[at] | ((std::uint32_t) b[at + 1] << 8) | ((std::uint32_t) b[at + 2] << 16) | ((std::uint32_t) b[at + 3] << 24);
    }

    /** A small bank's state (about 5 KB): four patterns of one or two notes. */
    Bytes smallBankState()
    {
        const auto small = [] (const std::string& id, int notes)
        {
            model::Clip c = model::newClip (2.0);
            for (int i = 0; i < notes; ++i)
            {
                auto n = model::mkNote (60.0 + i, i, 1.0, id + std::to_string (i));
                n.lane (core::LaneId::amp) = { model::mkNode (0.0, 0.2), model::mkNode (1.0, 0.9, model::NodeShape::linear) };
                c.notes.push_back (std::make_shared<const model::Note> (std::move (n)));
            }
            return shared (std::move (c));
        };
        StrandLockProcessor p;
        p.waitForSounds();
        model::Bank b = model::bankOf (small ("a", 1));
        b.slots[1] = { "Two", small ("b", 1) };
        b.slots[7] = { "Eight", small ("c", 2) };
        b.slots[15] = { "Last", small ("d", 1) };
        b.play = 1;
        p.getDocument().replaceBank (b, 7);
        return saveOf (p);
    }
}

//==================================================================================================
SL_TEST ("state", bankOlderStates)
{
    section ("A state with no CLPS (the M8 build's own files) is one pattern on Follow song and plays bit for bit what M8 played");

    int read = 0, plain = 0, same = 0, asM8 = 0, inBank = 0;
    std::string hashes;
    for (int i = 0; i < 4; ++i)
    {
        std::string text;
        if (! fixture::readFile (fixture::dir() + "/state/" + m8::kNames[i] + ".bin", text))
            continue;
        const Bytes old (text.begin(), text.end());
        read += tagsOf (old) == "PARM INST CLIP SMPL UIST" ? 1 : 0;

        StrandLockProcessor p;
        loadInto (p, old);
        const auto now = p.getDocument().state();
        int used = 0;
        for (const auto& s : now.bank.slots)
            used += s.used() ? 1 : 0;
        plain += used == 1 && now.bank.slots[0].used() && now.selected == 0 && now.bank.playMode() == model::BankPlay::followSong
                      && now.bank.startMode() == model::BankStart::fromTheNote && now.bank.triggerZoneStart == 0 && p.getStateBanner().isEmpty()
                   ? 1 : 0;
        // Saved again it holds the parameters and lanes that came after M8 too (7.12 decision 20): it loads back to the same document,
        // and from then on it is the same bytes. Without the Shape parameters PARM is M8's own.
        const auto again = saveOf (p);
        StrandLockProcessor r;
        loadInto (r, again);
        const auto differs = states::documentDifference (p, r);
        if (! differs.empty())
            note (fmt ("%s: %s", m8::kNames[i], differs.c_str()));
        same += differs.empty() && saveOf (r) == again && tagsOf (again) == tagsOf (old)
                     && payloadOf (states::withoutShape (again), state::kTagParm) == payloadOf (old, state::kTagParm) ? 1 : 0;
        const auto hash = m8::hashOf (m8::render (p));
        hashes += (hashes.empty() ? "" : " ") + hash;
        asM8 += hash == kM8Hashes[i] ? 1 : 0;

        // The same clip in the fifth slot of a full bank on Follow song sounds the same.
        StrandLockProcessor q;
        loadInto (q, old);
        model::Bank full;
        for (auto& s : full.slots)
            s.clip = presetClip ("pluck-decay");
        full.slots[4].clip = now.bank.slots[0].clip;
        q.getDocument().replaceBank (full, 4);
        inBank += m8::hashOf (m8::render (q)) == hash ? 1 : 0;
        if (i == 0)
        {
            model::NotePatch quieter;
            quieter.vel = 0.31;
            q.editClip ("Quieter", model::updateNotes (*q.getDocument().current(), model::Ids::all(), quieter));
            check (m8::hashOf (m8::render (q)) != hash, "negative control: with the notes' velocity changed the hash is another one");
        }
    }
    check (read == 4, fmt ("the M8 build's %d states, none with CLPS", read));
    check (plain == 4, fmt ("%d of 4 load as one pattern on Follow song, From the note, triggers from C-2, the first slot selected", plain));
    check (same == 4, fmt ("%d of 4 saved again load back to the same document, with M8's own PARM entries and no CLPS added", same));
    check (asM8 == 4, fmt ("%d of 4 play what the M8 build played, bit for bit (%s)", asM8, hashes.c_str()));
    check (inBank == 4, fmt ("%d of 4 sound the same from the fifth slot of a full bank on Follow song", inBank));
}

SL_TEST ("state", clpsRoundTrip)
{
    section ("CLPS: seeded banks through get, set and get byte for byte, and section 3's table written by hand gives the same bytes");

    Rng rng { 20261223 };
    const auto& presets = model::clipPresets();
    const std::string names[] = { "", "Verse", "Refrain \xc3\xa9t\xc3\xa9", "x", std::string (255, 'n') };
    const int rounds = 24;
    int hasChunk = 0, asSpec = 0, sameBytes = 0, sameBank = 0, reencodes = 0, sameSlot = 0, firstEmpty = 0, patterns = 0;
    for (int r = 0; r < rounds; ++r)
    {
        StrandLockProcessor a, b;
        model::Bank bank;
        for (std::size_t i = 0; i < bank.slots.size(); ++i)
        {
            bank.slots[i].name = names[rng.range (0, 4)];
            if (rng.range (0, 2) != 0)
                bank.slots[i].clip = presetClip (presets[(std::size_t) rng.range (0, (int) presets.size() - 1)].id.c_str());
        }
        firstEmpty += bank.slots[0].used() ? 0 : 1;
        bank.play = (std::uint8_t) rng.range (0, 1);
        bank.start = (std::uint8_t) rng.range (0, 1);
        bank.triggerZoneStart = (std::uint8_t) rng.range (0, model::kMaxTriggerZoneStart);
        const int selected = rng.range (0, kBankSlots - 1);
        a.getDocument().replaceBank (bank, selected);
        const auto saved = saveOf (a);
        const auto clps = payloadOf (saved, state::kTagClps);
        hasChunk += tagsOf (saved) == "PARM INST CLIP SMPL UIST CLPS" ? 1 : 0;
        asSpec += clps == specClps (bank.play, bank.start, bank.triggerZoneStart, selected, specSlots (bank)) ? 1 : 0;

        loadInto (b, saved);
        const auto got = b.getDocument().state();
        sameBytes += saveOf (b) == saved && b.getStateBanner().isEmpty() ? 1 : 0;
        bool same = got.bank.play == bank.play && got.bank.start == bank.start && got.bank.triggerZoneStart == bank.triggerZoneStart;
        for (std::size_t i = 0; i < bank.slots.size(); ++i)
        {
            same = same && got.bank.slots[i].name == bank.slots[i].name && got.bank.slots[i].used() == bank.slots[i].used();
            patterns += bank.slots[i].used() ? 1 : 0;
        }
        sameBank += same && encodings (got.bank) == encodings (bank) ? 1 : 0;
        sameSlot += got.selected == selected ? 1 : 0;
        reencodes += state::encodeClps ({ got.bank, got.selected }) == clps ? 1 : 0;   // not only the kept bytes
    }
    check (hasChunk == rounds && patterns > 200 && firstEmpty > 3, fmt ("%d of %d banks write CLPS after the other chunks (%d patterns; the first slot empty in %d)", hasChunk, rounds, patterns, firstEmpty));
    check (asSpec == rounds, fmt ("%d of %d are section 3's table, byte for byte", asSpec, rounds));
    check (sameBytes == rounds, fmt ("get -> set -> get is byte-identical: %d of %d", sameBytes, rounds));
    check (sameBank == rounds && sameSlot == rounds, fmt ("every name, clip and setting comes back in %d of %d, and the selected slot in %d", sameBank, rounds, sameSlot));
    check (reencodes == rounds, fmt ("the loaded bank encodes to the same CLPS: %d of %d", reencodes, rounds));

    // The settings a person makes, through the processor.
    StrandLockProcessor p;
    p.setBankPlay (model::BankPlay::triggered);
    p.setBankStart (model::BankStart::lockedToTheSong);
    p.setTriggerZoneStart (36);
    const auto clps = payloadOf (saveOf (p), state::kTagClps);
    check (clps.size() == 37 && clps[0] == 1 && clps[1] == 1 && clps[2] == 36 && clps[3] == 0 && clps[4] == 16 && p.undoLabel().value_or ("") == "Trigger notes from C1",
           fmt ("Triggered, Locked to the song and C1 are stored (%d bytes for a bank of one pattern), each one undo step", (int) clps.size()));
    p.undo();
    p.undo();
    p.undo();
    check (tagsOf (saveOf (p)) == "PARM INST CLIP SMPL UIST" && ! p.canUndo(), "three Undos take them back, and the project has no CLPS again");
}

SL_TEST ("state", bankForwardCompat)
{
    section ("CLPS from a newer version: more fields, more slots, unknown records in a pattern and an unknown Play are kept (plan 3)");

    StrandLockProcessor base;
    fillThree (base);
    const auto saved = saveOf (base);
    const auto bank = base.getDocument().bank();
    const Bytes extra { 0xde, 0xad, 0xbe, 0xef, 1, 2, 3, 4 };

    codecspec::Hooks odd;
    odd.trailing = extra;
    odd.unknownLaneNote = 1;
    odd.unknownLanes = { codecspec::laneRecord ("sparkle", 3, true) };
    odd.oddNote = 2;
    odd.motion = "spiral";
    odd.oddLane = static_cast<int> (core::LaneId::tone);
    odd.shapeCode = 9;
    std::vector<std::size_t> pOffsets;
    const Bytes oddClip = codecspec::write (*bank.slots[1].clip, odd, &pOffsets);

    auto slots = specSlots (bank);
    auto more = slots;
    more.push_back ({ "Seventeen", true, model::encodeClip (*bank.slots[4].clip) });
    more.push_back ({ "", false, {} });
    auto strange = slots;
    strange[1].clip = oddClip;

    struct Case
    {
        const char* name;
        Bytes payload;
    };
    const std::vector<Case> cases {
        { "8 more bytes at the end", specClps (1, 1, 24, 1, slots, extra) },
        { "18 slots", specClps (1, 1, 24, 1, more, extra) },
        { "a pattern with unknown lanes, motion, node shape and trailing bytes", specClps (1, 1, 24, 1, strange) },
        { "a Play and a Start this version does not know", specClps (7, 9, 24, 1, slots) },
    };
    for (const auto& c : cases)
    {
        const auto blob = withPayload (saved, state::kTagClps, c.payload);
        StrandLockProcessor p;
        loadInto (p, blob);
        const bool loaded = p.getSelectedPattern() == 1 && p.getDocument().current()->notes.size() == bank.slots[1].clip->notes.size() && p.getStateBanner().isEmpty()
                         && saveOf (p) == blob;
        // Selecting another slot writes CLPS anew: only the selected slot's byte is another one.
        p.selectPattern (4);
        auto want = c.payload;
        want[3] = 4;
        const bool selects = payloadOf (saveOf (p), state::kTagClps) == want;
        p.selectPattern (1);
        const bool back = saveOf (p) == blob;
        // An edit in the selected pattern changes that note's p and nothing else of the chunk.
        double pitch = 0.0;
        const auto edit = movePitch (p, 0, pitch);
        const auto after = payloadOf (saveOf (p), state::kTagClps);
        int differ = 0;
        for (std::size_t i = 0; i < std::min (after.size(), c.payload.size()); ++i)
            differ += after[i] != c.payload[i] ? 1 : 0;
        check (loaded && selects && back && edit.accepted && after.size() == c.payload.size() && differ > 0 && differ <= 8,
               fmt ("%s: loads with no banner, saves again byte for byte, and after a pitch edit only that pitch is different (%d bytes)", c.name, differ));
    }
    check (pOffsets.size() == bank.slots[1].clip->notes.size(), "the odd pattern was written by the tests' own writer");

    // An unknown Play plays as Follow song.
    StrandLockProcessor q;
    loadInto (q, withPayload (saved, state::kTagClps, specClps (7, 9, 200, 77, slots)));
    const auto now = q.getDocument().state();
    check (now.bank.playMode() == model::BankPlay::followSong && now.bank.startMode() == model::BankStart::fromTheNote && now.bank.triggerZoneStart == 112 && now.selected == 0,
           "an unknown Play and Start read as the defaults, a zone past 112 as 112, a selected slot past 16 as the first");
}

SL_TEST ("state", bankUnreadable)
{
    section ("A damaged CLPS, and a blob from a newer version, are kept until a pattern changes; selecting one is no change (plan 3 (e))");

    StrandLockProcessor base;
    fillThree (base);
    const auto good = saveOf (base);
    const auto parsed = state::parseContainer (good.data(), good.size());

    // a bad CLPS CRC
    {
        Bytes b = good;
        const auto at = (std::size_t) (parsed.chunks[5].raw - good.data());
        b[at + 12] ^= 0x01u;
        StrandLockProcessor p;
        loadInto (p, b);
        const auto now = p.getDocument().state();
        check (parsed.chunks[5].tag == state::kTagClps && now.selected == 0 && now.bank.slots[0].used() && ! now.bank.slots[1].used()
                   && p.getDocument().current()->notes.size() == presetClip ("legato-lead")->notes.size(),
               "a bad CLPS CRC: the first pattern (CLIP) loads, the others stay empty");
        check (saveOf (p) == b && p.getStateBanner().isNotEmpty(), "saved again byte for byte, with the banner");
        p.selectPattern (6);
        check (saveOf (p) == b && p.getStateBanner().isNotEmpty(), "with another slot selected it is still the same");
        p.selectPattern (0);
        double pitch = 0.0;
        movePitch (p, 0, pitch);
        const auto kept = saveOf (p);
        check (payloadOf (kept, state::kTagClps) == payloadOf (b, state::kTagClps) && payloadOf (kept, state::kTagClip) != payloadOf (b, state::kTagClip) && p.getStateBanner().isNotEmpty(),
               "an edit of the first pattern writes CLIP and keeps the damaged CLPS");
        p.selectPattern (1);
        p.loadClipPreset ("bloom");
        const auto after = saveOf (p);
        state::ClpsChunk read;
        const auto clps = payloadOf (after, state::kTagClps);
        check (p.getStateBanner().isEmpty() && state::decodeClps (clps.data(), clps.size(), read) && read.bank.slots[1].used() && ! read.bank.slots[4].used()
                   && state::parseContainer (after.data(), after.size()).chunks[5].crcOk,
               "a pattern made in the second slot replaces it, and the banner goes");
    }

    // formatVersion 2
    {
        Bytes b = good;
        b[4] = 2;
        put32 (b, 12, state::crc32 (b.data(), 12));
        StrandLockProcessor p;
        loadInto (p, b);
        p.selectPattern (9);
        check (saveOf (p) == b && p.getStateBanner().isNotEmpty(), "a newer project is written back unchanged after another slot was selected");
        p.renamePattern (9, "Mine");
        const auto after = saveOf (p);
        check (after != b && state::parseContainer (after.data(), after.size()).status == state::HeaderStatus::ok && p.getStateBanner().isEmpty(),
               "a slot command is an edit: this version's project replaces it");
    }

    // patterns that are past the caps together: no StrandLock writes them
    {
        const auto big = model::encodeClip (plainNotes (3000, "big"));
        auto slots = specSlots (base.getDocument().bank());
        slots[2] = { "", true, big };
        slots[3] = { "", true, big };
        const auto blob = withPayload (good, state::kTagClps, specClps (0, 0, 0, 2, slots));
        StrandLockProcessor p;
        loadInto (p, blob);
        check (p.getSelectedPattern() == 0 && ! p.getDocument().bank().slots[2].used() && p.getDocument().current()->notes.size() > 0 && saveOf (p) == blob && p.getStateBanner().isNotEmpty(),
               "patterns with 6000 notes together are not loaded; they are kept, with the banner");
        const auto clip = model::encodeClip (plainNotes (2000, "first"));
        slots[3].used = false;
        const auto withFirst = withPayload (withPayload (good, state::kTagClps, specClps (0, 0, 0, 2, slots)), state::kTagClip, clip);
        StrandLockProcessor q;
        loadInto (q, withFirst);
        check (! q.getDocument().bank().slots[2].used() && q.getDocument().current()->notes.size() == 2000 && saveOf (q) == withFirst && q.getStateBanner().isNotEmpty(),
               "the first pattern counts too: 2000 notes in CLIP and 3000 in CLPS");
    }
}

SL_TEST ("state", bankTruncation)
{
    section ("Truncation with CLPS (plan 3): every prefix of a small bank's state: no crash, no exception, a legal bank");

    const auto small = smallBankState();
    const auto parsed = state::parseContainer (small.data(), small.size());
    const std::size_t clpsAt = parsed.chunks.empty() ? 0 : (std::size_t) (parsed.chunks.back().raw - small.data());
    check (small.size() >= 4096 && small.size() < 12000 && parsed.chunks.size() == 6 && parsed.chunks.back().tag == state::kTagClps,
           fmt ("the state is %d bytes, CLPS from byte %d", (int) small.size(), (int) clpsAt));

    StrandLockProcessor p, q;
    int illegal = 0, unsound = 0, unstable = 0, whole = 0, cutClps = 0, keptFirst = 0;
    int cuts = 0;
    for (std::size_t n = 0; n <= small.size(); ++n)
    {
        ++cuts;
        Bytes cut (small.begin(), small.begin() + (std::ptrdiff_t) n);
        loadInto (p, cut);
        illegal += parametersLegal (p) && bankLegal (p) ? 0 : 1;
        if (n < state::kHeaderSize)
            continue;
        put32 (cut, 8, (std::uint32_t) n);
        put32 (cut, 12, state::crc32 (cut.data(), 12));
        loadInto (p, cut);
        illegal += parametersLegal (p) && bankLegal (p) ? 0 : 1;
        const auto resaved = saveOf (p);
        unsound += state::parseContainer (resaved.data(), resaved.size()).status == state::HeaderStatus::ok ? 0 : 1;
        loadInto (q, resaved);
        unstable += saveOf (q) == resaved ? 0 : 1;
        if (n >= clpsAt)
        {
            const auto now = p.getDocument().state();
            const bool all = now.bank.slots[15].used() && now.selected == 7;
            whole += all ? 1 : 0;
            cutClps += all ? 0 : 1;
            keptFirst += ! all && now.selected == 0 && now.bank.slots[0].used() && ! now.bank.slots[1].used() && ! now.bank.slots[7].used() ? 1 : 0;
        }
    }
    check (illegal == 0, fmt ("%d prefixes, and each with its header fixed up: %d left a parameter or the bank out of range", cuts, illegal));
    check (unsound == 0 && unstable == 0, fmt ("each saves a container that reads (%d not), and that one saves the same bytes again (%d not)", unsound, unstable));
    check (whole >= 1 && whole <= 4 && cutClps > 2000 && cutClps == (int) (small.size() - clpsAt) + 1 - whole && keptFirst == cutClps,
           fmt ("a cut CLPS loads none of its patterns, never half of them: %d of %d keep the first pattern alone", keptFirst, cutClps));

    // The payload itself, cut and with the chunk framed anew.
    const auto clps = payloadOf (small, state::kTagClps);
    int read = 0;
    for (std::size_t n = 0; n < clps.size(); ++n)
    {
        const std::vector<std::uint8_t> cut (clps.begin(), clps.begin() + (std::ptrdiff_t) n);
        state::ClpsChunk out;
        read += state::decodeClps (cut.data(), cut.size(), out) ? 1 : 0;
    }
    state::ClpsChunk out;
    check (read == 0 && state::decodeClps (clps.data(), clps.size(), out), fmt ("%d cut CLPS payloads are all refused (%d read), the whole one is read", (int) clps.size(), read));
}

SL_TEST ("state", bankBigTruncation)
{
    section ("Truncation with CLPS, the big half: 200 cuts of a 2 MB state with 16 patterns, and how long its load takes");

    // 16 patterns of 64 notes, each with its ten lanes drawn with 8 nodes
    Bytes big;
    {
        StrandLockProcessor p;
        p.waitForSounds();
        model::Bank b = model::bankOf (shared (model::newClip (4.0)));
        for (int slot = 0; slot < kBankSlots; ++slot)
        {
            model::Clip c = model::newClip (4.0);
            for (int i = 0; i < 64; ++i)
            {
                auto n = model::mkNote (40.0 + (i * 7 + slot) % 40, 0.25 * i, 1.0, "p" + std::to_string (slot) + "n" + std::to_string (i));
                for (int lane = 0; lane < core::kNumLanes; ++lane)
                {
                    model::NodeList nodes;
                    for (int k = 0; k < 8; ++k)
                        nodes.push_back (model::mkNode (k / 7.0, 0.1 * ((k * 3 + i + lane + slot) % 10), model::NodeShape::linear));
                    n.lane (static_cast<core::LaneId> (lane)) = nodes;
                }
                c.notes.push_back (std::make_shared<const model::Note> (std::move (n)));
            }
            b.slots[(std::size_t) slot] = { "Pattern " + std::to_string (slot + 1), shared (std::move (c)) };
        }
        b.play = 1;
        p.getDocument().replaceBank (b, 5);
        big = saveOf (p);
    }
    const auto parsed = state::parseContainer (big.data(), big.size());
    const bool last = ! parsed.chunks.empty() && parsed.chunks.back().tag == state::kTagClps;
    const std::size_t clpsAt = last ? (std::size_t) (parsed.chunks.back().raw - big.data()) : 0;
    check (last && big.size() > 1900000 && big.size() < 2600000, fmt ("the state is %.2f MB, its CLPS from byte %d", (double) big.size() / 1048576.0, (int) clpsAt));
    if (! last)
        return;

    const auto now = [] { return juce::Time::getMillisecondCounterHiRes(); };
    StrandLockProcessor p;
    p.waitForSounds();
    Rng rng { 852 };
    std::vector<std::size_t> cuts = { 0, 1, 15, 16, 17, clpsAt - 1, clpsAt, clpsAt + 1, clpsAt + 16, clpsAt + 17, big.size() - 1, big.size() };
    while (cuts.size() < 200)
        cuts.push_back ((std::size_t) rng.range (0, (int) big.size()));
    int illegal = 0, unsound = 0, framed = 0, firstAlone = 0;
    double slowestCut = 0.0;
    for (std::size_t i = 0; i < cuts.size(); ++i)
    {
        const auto n = cuts[i];
        Bytes cut (big.begin(), big.begin() + (std::ptrdiff_t) n);
        const bool fixed = n >= state::kHeaderSize && (i % 2 == 0 || n == clpsAt + 17);
        if (fixed)
        {
            put32 (cut, 8, (std::uint32_t) n);
            put32 (cut, 12, state::crc32 (cut.data(), 12));
        }
        const double t0 = now();
        loadInto (p, cut);
        if (n < big.size())
            slowestCut = std::max (slowestCut, now() - t0);
        illegal += parametersLegal (p) && bankLegal (p) ? 0 : 1;
        const auto again = saveOf (p);
        unsound += again == cut || state::parseContainer (again.data(), again.size()).status == state::HeaderStatus::ok ? 0 : 1;
        if (fixed && n >= clpsAt && n < big.size())
        {
            ++framed;
            const auto bank = p.getDocument().bank();
            int used = 0;
            for (const auto& s : bank.slots)
                used += s.used() ? 1 : 0;
            firstAlone += used == 1 && bank.slots[0].used() && bank.slots[0].clip->notes.size() == 64 ? 1 : 0;
        }
    }
    check (illegal == 0 && unsound == 0, fmt ("%d cuts, half of them with the header fixed up: %d left something out of range, %d saves do not read", (int) cuts.size(), illegal, unsound));
    check (framed > 50 && firstAlone == framed, fmt ("a cut inside CLPS keeps the first pattern alone: %d of %d", firstAlone, framed));

    double slowest = 0.0, quickest = 1e9;
    int whole = 0;
    for (int i = 0; i < 5; ++i)
    {
        const double t0 = now();
        loadInto (p, big);
        const double ms = now() - t0;
        slowest = std::max (slowest, ms);
        quickest = std::min (quickest, ms);
        whole += p.getSelectedPattern() == 5 && p.getDocument().bank().slots[15].used() && saveOf (p) == big ? 1 : 0;
    }
    check (whole == 5, "the whole state loads all 16 patterns and saves the same bytes");
    note (fmt ("the whole load, 16 patterns compiled: %.2f to %.2f ms in 5 loads; the slowest cut: %.2f ms (target 50 ms, gate 250 ms)", quickest, slowest, slowestCut));
   #if ! defined (STRANDLOCK_SANITIZE)
    check (std::max (slowest, slowestCut) <= 250.0, fmt ("no load is slower than 250 ms (%.2f ms)", std::max (slowest, slowestCut)));
   #endif
}

SL_TEST ("state", bankCorruption)
{
    section ("Corruption with CLPS (plan 3): 10,000 single-byte mutations of CLPS with the CRCs fixed up, and 2,000 random payloads");

    const auto ref = smallBankState();
    const auto parsed = state::parseContainer (ref.data(), ref.size());
    const std::size_t at = (std::size_t) (parsed.chunks.back().raw - ref.data());
    const std::size_t length = parsed.chunks.back().payloadLength;
    StrandLockProcessor p;
    Rng rng { 85 };
    int illegal = 0, unsound = 0, overAlloc = 0, overLive = 0, loaded = 0, refused = 0;
    std::size_t largest = 0;
    long long peak = 0;
    const auto run = [&] (const Bytes& b)
    {
        alloc::reset();
        {
            const alloc::Scope counting;
            loadInto (p, b);
        }
        const auto c = alloc::counts();
        largest = std::max (largest, c.largest);
        peak = std::max (peak, c.peakLiveBytes);
        overAlloc += c.largest > 51u * 1024u * 1024u ? 1 : 0;
        overLive += c.peakLiveBytes > 2 * (long long) b.size() + 64ll * 1024 * 1024 ? 1 : 0;
        illegal += parametersLegal (p) && bankLegal (p) ? 0 : 1;
        const auto s = saveOf (p);
        unsound += s == b || state::parseContainer (s.data(), s.size()).status == state::HeaderStatus::ok ? 0 : 1;
        ++(p.getStateBanner().isEmpty() ? loaded : refused);
    };
    for (int i = 0; i < 10000; ++i)
    {
        Bytes b = ref;
        // four in ten hit the bytes that frame the bank: its header, names, flags and lengths
        const std::size_t offset = i % 10 < 4 ? (std::size_t) rng.range (0, 40) : (std::size_t) rng.range (0, (int) length - 1);
        auto& byte = b[at + state::kChunkHeaderSize + offset];
        byte = (std::uint8_t) (byte ^ (std::uint8_t) rng.range (1, 255));
        put32 (b, at + 12, state::crc32 (b.data() + at + state::kChunkHeaderSize, length));
        run (b);
    }
    check (illegal == 0 && unsound == 0, fmt ("10,000 mutations: %d left something out of range, %d unsound saves", illegal, unsound));
    check (loaded > 1000 && refused > 300, fmt ("the decoder saw them: %d banks were read, %d refused and kept", loaded, refused));
    check (overAlloc == 0 && overLive == 0, fmt ("largest allocation %d bytes (limit 51 MiB), most live %lld (limit 2 x blob + 64 MiB)", (int) largest, peak));

    int random = 0;
    for (int i = 0; i < 2000; ++i)
    {
        Bytes payload ((std::size_t) rng.range (0, 4000));
        for (auto& x : payload)
            x = (std::uint8_t) (rng.next() & 0xffu);
        if (payload.size() > 5 && i % 2 == 0)
        {
            payload[4] = 16;   // the slots are walked
            payload[5] = 0;
        }
        state::ClpsChunk out;
        if (state::decodeClps (payload.data(), payload.size(), out))
            random += model::bankLoad (out.bank).withinCaps() ? 0 : 1;
    }
    check (random == 0 && le32 (ref, at + 8) == length, fmt ("2,000 random payloads: no crash, %d past the caps", random));
}

//==================================================================================================
SL_TEST ("state", bankCaps)
{
    section ("4096 notes over the whole bank: every tool, Rec, preset, import and slot command refuses past it, says so, and changes nothing");

    StrandLockProcessor p;
    p.waitForSounds();
    model::Bank bank = model::bankOf (shared (plainNotes (96, "a")));
    bank.slots[1] = { "Full", shared (plainNotes (4000, "b")) };
    openBank (p, bank, 0);
    const auto held = heldBy (p);
    const auto clip = [&p] { return p.getDocument().current(); };

    int refused = 0, asked = 0;
    std::string words;
    const auto expect = [&] (const char* what, const doc::EditOutcome& out, int would)
    {
        const std::string want = "That would make " + std::to_string (would) + " notes over all patterns; the limit is 4096.";
        ++asked;
        const bool ok = out.refused && ! out.accepted && out.message == want && unchanged (p, held);
        refused += ok ? 1 : 0;
        if (! ok)
            words += std::string (what) + ": \"" + out.message + "\" ";
    };
    expect ("Add note", p.editClip ("Add note", model::addNote (*clip(), 60, 0, 1)), 4097);
    expect ("Duplicate", p.editClip ("Duplicate", model::duplicateNotes (*clip(), model::Ids { "a0", "a1" })), 4098);
    expect ("Paste", p.editClip ("Paste notes", model::pasteNotes (*clip(), { clip()->notes[0], clip()->notes[1], clip()->notes[2] }, 8.0)), 4099);
    expect ("Chop", p.editClip ("Chop", model::chop (*clip(), "a0", core::RateId::r1_64)), 4099);
    expect ("Divide", p.editClip ("Divide", model::divide (*clip(), "a0", 5)), 4100);
    check (refused == 5 && asked == 5, fmt ("Add, Duplicate, Paste, Chop and Divide: %d of 5 refused with the cap named %s", refused, words.c_str()));
    double pitch = 0.0;
    check (movePitch (p, 0, pitch).accepted, "an edit that adds no note still works in a full bank");
    p.undo();

    // An empty slot: 0 notes of its own, and still no room.
    p.selectPattern (2);
    const auto held3 = heldBy (p);
    const auto preset = p.loadClipPreset ("strand-demo");
    check (preset.refused && preset.message == "That would make 4122 notes over all patterns; the limit is 4096." && unchanged (p, held3) && ! p.getDocument().bank().slots[2].used(),
           fmt ("a clip preset into an empty slot: \"%s\", and the slot stays empty", preset.message.c_str()));
    {
        StrandLockProcessor other;
        other.waitForSounds();
        other.saveClipPreset ("cap test");
    }
    const auto mine = p.loadClipPresetFile (state::presetFile (state::PresetKind::clip, "cap test"));
    check (mine.refused && mine.message.find ("4122 notes over all patterns") != std::string::npos && unchanged (p, held3), "a .slclip too");
    std::string save;
    fixture::readText (fixture::dir() + "/state/prototype-v4-demo.json", save);
    p.importPrototypeSave (save);
    p.waitForSounds();
    const auto importSays = says (p, "over all patterns");
    check (importSays == "That would make 4122 notes over all patterns; the limit is 4096." && unchanged (p, held3), fmt ("an import: \"%s\"", importSays.c_str()));

    // The slot commands.
    const auto copy = p.duplicatePattern (0);
    const auto said = says (p, "over all patterns");
    check (copy.refused && ! copy.done && said == "That would make 4192 notes over all patterns; the limit is 4096." && copy.message == said && unchanged (p, held3),
           fmt ("Duplicate a pattern: \"%s\"", said.c_str()));
    const bool copied = p.copyPattern (0);
    const auto pasted = p.pastePattern (5);
    check (copied && pasted.refused && says (p, "4192 notes over all patterns").size() > 0 && unchanged (p, held3), "Paste a pattern too");
    check (p.pastePattern (1).done && model::bankLoad (p.getDocument().bank()).notes == 192, "pasted over the full one it fits: what it replaces does not count");
    p.undo();

    // Rec: the pass stops and says so.
    {
        p.selectPattern (2);
        const auto before = p.getDocument().bank();
        harness::FakePlayHead head;
        head.info.setBpm (120.0);
        head.info.setIsPlaying (true);
        p.setPlayHead (&head);
        p.takeSoundReports();
        p.setRecArmed (true);
        harness::render (p, 48000.0, 48000, harness::fixedBlocks (480), { harness::noteOn (2400, 60, 100), harness::noteOff (12000, 60) }, 480, [&] (juce::int64 at, int)
        {
            head.info.setPpqPosition ((double) at / 24000.0);
            p.hearAudioThread();
        });
        p.setRecArmed (false);
        p.setPlayHead (nullptr);
        p.releaseResources();
        const auto full = says (p, "Rec stopped");
        check (full == "The patterns are full (4096 notes in all), so Rec stopped adding notes" && changedSlots (before, p.getDocument().bank()).empty(),
               fmt ("Rec: \"%s\"", full.c_str()));
    }

    // Room again: one pattern gone, and the same edit goes in.
    p.clearPattern (1);
    check (p.loadClipPreset ("strand-demo").accepted && p.getDocument().bank().slots[2].used(), "with the full pattern cleared the preset loads into the slot");

    // A bank at the cap: 16 patterns of 256 notes.
    StrandLockProcessor q;
    model::Bank full;
    for (std::size_t i = 0; i < full.slots.size(); ++i)
        full.slots[i].clip = shared (plainNotes (256, "s" + std::to_string (i) + "-"));
    q.getDocument().replaceBank (full, 11);
    const auto saved = saveOf (q);
    StrandLockProcessor r;
    loadInto (r, saved);
    check (saveOf (r) == saved && encodings (r.getDocument().bank()) == encodings (full) && r.getSelectedPattern() == 11
               && r.editClip ("Add note", model::addNote (*r.getDocument().current(), 60, 0, 1)).refused,
           "16 patterns of 256 notes (4096) save and load; one more note is refused");
}

SL_TEST ("state", bankByteCap)
{
    section ("32 MiB over the whole bank: a pattern of 18 MB cannot be duplicated, and what the others hold counts for every edit");

    // Notes with every lane full: about 35 KB each.
    const auto heavy = [] (int count, const std::string& prefix)
    {
        model::Clip c = model::newClip (64.0);
        for (int i = 0; i < count; ++i)
        {
            auto n = model::mkNote (36 + i % 48, i % 256, 1.0, prefix + std::to_string (i));
            for (int lane = 0; lane < core::kNumLanes; ++lane)
            {
                model::NodeList nodes;
                for (int k = 0; k < model::kMaxNodes; ++k)
                    nodes.push_back (model::mkNode ((double) k / (model::kMaxNodes - 1), (double) ((k + i) % 10) / 10.0, model::NodeShape::linear));
                n.lane (static_cast<core::LaneId> (lane)) = nodes;
            }
            c.notes.push_back (std::make_shared<const model::Note> (std::move (n)));
        }
        return c;
    };
    StrandLockProcessor p;
    p.waitForSounds();
    const auto first = p.editClip ("Heavy", heavy (560, "h"));
    const auto one = p.getDocument().encodedBytes();
    check (first.accepted && one > 17u * 1024u * 1024u && one < 20u * 1024u * 1024u, fmt ("a pattern of %.1f MB", (double) one / 1048576.0));
    p.takeSoundReports();
    const auto bank = p.getDocument().bank();
    const auto steps = p.historySize();
    const auto dup = p.duplicatePattern (0);
    const auto said = says (p, "the limit is 32 MB");
    check (dup.refused && ! said.empty() && said.rfind ("That would make the patterns ", 0) == 0 && changedSlots (bank, p.getDocument().bank()).empty() && p.historySize() == steps,
           fmt ("Duplicate: \"%s\"", said.c_str()));
    p.selectPattern (3);
    const auto small = p.editClip ("Heavy", heavy (300, "k"));
    check (small.accepted, "300 more such notes fit in another pattern");
    const auto more = p.editClip ("Heavy", heavy (500, "m"));
    check (more.refused && more.message.rfind ("That would make the patterns ", 0) == 0 && p.getDocument().current()->notes.size() == 300
               && p.getDocument().elsewhere().bytes == one,
           fmt ("500 do not, though they would alone: \"%s\"", more.message.c_str()));
    const auto saved = saveOf (p);
    StrandLockProcessor q;
    loadInto (q, saved);
    check (saveOf (q) == saved && q.getDocument().bank().slots[3].used() && q.getStateBanner().isEmpty(), fmt ("the bank saves and loads (%.1f MB)", (double) saved.size() / 1048576.0));
}

//==================================================================================================
SL_TEST ("state", bankEditsStayInTheirSlot)
{
    section ("With slot 3 selected every editor, tool, preset and import changes slot 3 and nothing else; selecting is no edit");

    StrandLockProcessor p;
    p.waitForSounds();
    model::Bank bank = model::bankOf (presetClip ("legato-lead"));
    bank.slots[1] = { "Two", presetClip ("bloom") };
    bank.slots[2] = { "Three", presetClip ("pluck-decay") };
    bank.slots[9] = { "Ten", presetClip ("vowel-morph") };
    bank = openBank (p, bank, 0);
    const auto clip0 = p.getDocument().current();
    p.getDocument().setSelection ({ clip0->notes[0]->id });

    const auto steps = p.historySize();
    const auto version = p.getDocument().version();
    const bool moved = p.selectPattern (2);
    check (moved && ! p.selectPattern (2) && p.historySize() == steps && ! p.canUndo() && p.getDocument().version() == version + 1 && p.getDocument().rollState().selected.empty()
               && p.getDocument().current() == bank.slots[2].clip && changedSlots (bank, p.getDocument().bank()).empty(),
           "selecting slot 3 shows its clip, lets go of the notes selected in the first, and is no undo step");

    // an empty slot
    p.selectPattern (6);
    check (p.getDocument().current()->notes.empty() && p.getDocument().current()->bars == 4 && ! p.getDocument().bank().slots[6].used() && ! p.canUndo(),
           "an empty slot shows an empty 4-bar clip and stays empty");
    p.selectPattern (2);

    using Edit = std::function<bool()>;
    const auto clip = [&p] { return p.getDocument().current(); };
    const auto id = [&clip] { return clip()->notes[0]->id; };
    {
        StrandLockProcessor other;
        other.waitForSounds();
        other.saveClipPreset ("slot test");
    }
    std::string save;
    fixture::readText (fixture::dir() + "/state/prototype-v4-region.json", save);
    const std::vector<std::pair<const char*, Edit>> edits {
        { "Add note", [&] { return p.editClip ("Add note", model::addNote (*clip(), 60, 0, 1)).accepted; } },
        { "Delete", [&] { return p.editClip ("Delete", model::removeNotes (*clip(), id())).accepted; } },
        { "Duplicate", [&] { return p.editClip ("Duplicate", model::duplicateNotes (*clip(), id())).accepted; } },
        { "Chop", [&] { return p.editClip ("Chop", model::chop (*clip(), id(), core::RateId::r1_32)).accepted; } },
        { "Divide", [&] { return p.editClip ("Divide", model::divide (*clip(), id(), 7)).accepted; } },
        { "Reverse", [&] { return p.editClip ("Reverse", model::reverseLane (*clip(), model::Ids::all(), core::LaneId::amp)).accepted; } },
        { "Legato", [&] { return p.editClip ("Legato", model::legato (*clip(), model::Ids::all())).accepted; } },
        { "Clip preset", [&] { return p.loadClipPreset ("backward-vowel").accepted; } },
        { "My clip", [&] { return p.loadClipPresetFile (state::presetFile (state::PresetKind::clip, "slot test")).accepted; } },
        { "Import", [&] { const bool ok = p.importPrototypeSave (save).ok; p.waitForSounds(); return ok; } },
    };
    int only = 0, oneStep = 0, undone = 0;
    std::string wrong;
    for (const auto& [name, edit] : edits)
    {
        const auto before = p.getDocument().bank();
        const auto count = p.historySize();
        const bool ok = edit();
        const bool there = ok && onlySlot (changedSlots (before, p.getDocument().bank()), 2) && p.getSelectedPattern() == 2;
        only += there ? 1 : 0;
        oneStep += p.historySize() == count + 1 ? 1 : 0;
        p.undo();
        p.waitForSounds();
        undone += model::sameBank (before, p.getDocument().bank()) ? 1 : 0;
        p.redo();
        p.waitForSounds();
        if (! there)
            wrong += std::string (name) + " ";
    }
    const int n = (int) edits.size();
    check (only == n && oneStep == n && undone == n, fmt ("%d of %d change only slot 3, %d are one undo step, Undo takes back %d (%s)", only, n, oneStep, undone, wrong.empty() ? "none wrong" : wrong.c_str()));
    check (p.getDocument().bank().slots[2].name == "Three", "the pattern keeps its name");
}

SL_TEST ("state", bankUndoAcrossSlots)
{
    section ("One undo history over the bank: each step remembers its slot, and Undo and Redo select it first (7.11 decision 10)");

    StrandLockProcessor p;
    p.waitForSounds();
    const auto addIn = [&p] (int slot, double pitch)
    {
        p.selectPattern (slot);
        return p.editClip ("Add in " + std::to_string (slot + 1), model::addNote (*p.getDocument().current(), pitch, 0, 1)).accepted;
    };
    const auto start = p.getDocument().bank();
    const bool made = addIn (2, 60) && addIn (5, 64) && addIn (0, 67);
    p.selectPattern (5);
    songs::setPlain (p, params::P::drift, 0.5f);
    p.pushUndoStep ("Drift", { params::P::drift });
    p.selectPattern (9);
    check (made && p.historySize() == 5 && p.getDocument().bank().slots[2].used() && p.getDocument().bank().slots[5].used(), "four steps in slots 3, 6, 1 and 6; then slot 10 is selected");

    struct Seen
    {
        int slot;
        std::size_t notes;
        std::string next;
    };
    std::vector<Seen> back;
    while (p.canUndo())
    {
        p.undo();
        back.push_back ({ p.getSelectedPattern(), p.getDocument().current()->notes.size(), p.undoLabel().value_or ("") });
    }
    const bool undone = back.size() == 4 && back[0].slot == 5 && back[0].notes == 1 && back[1].slot == 0 && back[1].notes == 26 && back[2].slot == 5 && back[2].notes == 0
                     && back[3].slot == 2 && back[3].notes == 0;
    check (undone && model::sameBank (p.getDocument().bank(), start) && std::abs (songs::plainOf (p, params::P::drift)) < 1e-9f,
           fmt ("Undo goes to slots %d, %d, %d and %d, and the patterns are as they were at the start (the two new ones empty slots again)", back.size() > 0 ? back[0].slot + 1 : 0,
                back.size() > 1 ? back[1].slot + 1 : 0, back.size() > 2 ? back[2].slot + 1 : 0, back.size() > 3 ? back[3].slot + 1 : 0));
    std::vector<Seen> again;
    while (p.canRedo())
    {
        p.redo();
        again.push_back ({ p.getSelectedPattern(), p.getDocument().current()->notes.size(), {} });
    }
    check (again.size() == 4 && again[0].slot == 2 && again[0].notes == 1 && again[1].slot == 5 && again[1].notes == 1 && again[2].slot == 0 && again[2].notes == 27 && again[3].slot == 5,
           "Redo goes to slots 3, 6, 1 and 6");
    // what plays follows
    p.waitForSnapshot();
    check (p.getSnapshotPublisher().stats().publishedVersion == p.getDocument().version(), "the engine gets the selected pattern each time");
}

SL_TEST ("state", bankSlotCommands)
{
    section ("Rename, Duplicate, Paste and Clear are one undo step each; Copy and selecting are none; the selected slot stays");

    StrandLockProcessor p;
    p.waitForSounds();
    model::Bank bank = model::bankOf (presetClip ("legato-lead"));
    bank.slots[1] = { "Two", presetClip ("bloom") };
    const auto start = openBank (p, bank, 0);
    const auto version = p.getDocument().version();
    const auto steps = p.historySize();

    const auto renamed = p.renamePattern (0, "  Verse \xc3\xa9\n ");
    check (renamed.done && p.historySize() == steps + 1 && p.getDocument().bank().slots[0].name == "Verse \xc3\xa9" && p.undoLabel().value_or ("") == "Rename pattern 1", "Rename, one step, the name tidied");
    check (! p.renamePattern (0, "Verse \xc3\xa9").done && p.historySize() == steps + 1, "the same name again is no step");
    p.renamePattern (0, std::string (60, 'a') + "\xc3\xa9");
    check (p.getDocument().bank().slots[0].name == std::string (40, 'a'), "a name is at most 40 characters");
    p.undo();

    const auto dup = p.duplicatePattern (0);
    auto now = p.getDocument().bank();
    check (dup.done && dup.slot == 2 && p.historySize() == steps + 2 && now.slots[2].clip == now.slots[0].clip && now.slots[2].name == "Verse \xc3\xa9" && p.getSelectedPattern() == 0
               && p.undoLabel().value_or ("") == "Duplicate pattern 1",
           "Duplicate puts the pattern and its name into the next empty slot (3), one step; slot 1 stays selected");
    const auto undoLabels = p.historySize();
    check (p.copyPattern (1) && p.canPastePattern() && p.historySize() == undoLabels && ! p.copyPattern (12), "Copy is no step; an empty slot has nothing to copy");
    const auto pasted = p.pastePattern (9);
    now = p.getDocument().bank();
    check (pasted.done && now.slots[9].name == "Two" && now.slots[9].clip == start.slots[1].clip && p.historySize() == steps + 3, "Paste, one step");
    const auto cleared = p.clearPattern (1);
    now = p.getDocument().bank();
    check (cleared.done && ! now.slots[1].used() && now.slots[1].name.empty() && p.historySize() == steps + 4 && now.slots[9].used(), "Clear empties the slot and its name, one step; the copy pasted stays");
    check (! p.clearPattern (1).done && p.historySize() == steps + 4, "an empty slot cleared again is no step");
    check (p.getDocument().version() == version + 1, "none of them touched the selected pattern, so nothing was compiled for them (the one Undo did)");

    // the selected pattern itself
    p.clearPattern (0);
    check (p.getDocument().current()->notes.empty() && p.getDocument().version() == version + 2 && ! p.getDocument().bank().slots[0].used(), "the selected pattern cleared: the roll is empty at once");
    const auto empty = saveOf (p);
    StrandLockProcessor q;
    loadInto (q, empty);
    check (saveOf (q) == empty && ! q.getDocument().bank().slots[0].used() && q.getDocument().bank().slots[9].used(), "a first slot that is empty saves and loads as one");
    p.pastePattern (0);
    check (p.getDocument().current() == start.slots[1].clip && p.getDocument().bank().slots[0].name == "Two", "and pasted into, it shows the pattern");

    // Undo takes each back, in the slot it was made in.
    std::string slots;
    while (p.canUndo())
    {
        p.undo();
        slots += std::to_string (p.getSelectedPattern() + 1) + " ";
    }
    check (slots == "1 1 2 10 3 1 " && model::sameBank (p.getDocument().bank(), start), fmt ("Undo takes them back in slots %s", slots.c_str()));

    // Nothing to duplicate, and no room.
    const auto none = p.duplicatePattern (12);
    check (none.refused && ! says (p, "This pattern is empty").empty(), "an empty pattern cannot be duplicated, and a toast says so");
    int filled = 0;
    while (filled < 20 && p.duplicatePattern (1).done)
        ++filled;
    check (filled == 14 && ! says (p, "All 16 patterns are in use").empty(), fmt ("%d copies fill the bank; the next one says that all 16 are in use", filled));
    p.clearPattern (0);
    const auto round = p.duplicatePattern (15);
    check (round.done && round.slot == 0, "after slot 16 the search goes round to slot 1");
}

SL_TEST ("state", bankLiveTemplate)
{
    section ("The live template belongs to a note of one pattern: it waits while another is selected and goes only with its note");

    StrandLockProcessor p;
    p.waitForSounds();
    const auto id = p.getDocument().current()->notes[3]->id;
    p.setLiveTemplate (id);
    p.selectPattern (4);
    const bool waits = p.getLiveTemplate() == nullptr && p.getInstState().liveTemplate == id;
    p.loadClipPreset ("bloom");
    const bool afterEdit = p.getInstState().liveTemplate == id;
    const auto saved = saveOf (p);
    StrandLockProcessor q;
    loadInto (q, saved);
    const bool loads = q.getSelectedPattern() == 4 && q.getInstState().liveTemplate == id && saveOf (q) == saved;
    q.selectPattern (0);
    check (waits && afterEdit && loads && q.getLiveTemplate() != nullptr && q.getLiveTemplate()->id == id,
           "in another pattern no note is the template; edits there and a save keep it; back in its pattern it is there again");
    p.clearPattern (0);
    const bool gone = p.getInstState().liveTemplate.empty();
    p.undo();
    check (gone && p.getInstState().liveTemplate == id && p.getSelectedPattern() == 0 && p.getLiveTemplate() != nullptr, "cleared with its pattern, and back with Undo");
}

SL_TEST ("state", bankRecAcrossSlots)
{
    section ("Rec records into the selected pattern; a key held while another slot is selected ends in the pattern it was played in");

    StrandLockProcessor p;
    p.waitForSounds();
    p.editClip ("Empty", model::newClip (4.0));
    auto ui = p.getUiState();
    ui.gridBeats = 0.0f;   // Free: the keys land where they were played
    p.setUiState (ui);
    const auto steps = p.historySize();
    harness::FakePlayHead head;
    head.info.setBpm (120.0);
    head.info.setIsPlaying (true);
    p.setPlayHead (&head);
    p.setRecArmed (true);
    bool dragRefused = false;
    harness::render (p, 48000.0, 96000, harness::fixedBlocks (480),
                     { harness::noteOn (2400, 60, 100), harness::noteOff (40800, 60), harness::noteOn (48000, 64, 100), harness::noteOff (60000, 64) }, 480, [&] (juce::int64 at, int)
    {
        head.info.setPpqPosition ((double) at / 24000.0);
        if (at == 24000)
        {
            p.setEditHeldCheck ([] { return true; });
            dragRefused = ! p.selectPattern (2);
            p.setEditHeldCheck (nullptr);
            p.selectPattern (2);
        }
        p.hearAudioThread();
    });
    const bool stillOn = p.isRecArmed();
    p.setRecArmed (false);
    p.setPlayHead (nullptr);
    p.releaseResources();
    const auto bank = p.getDocument().bank();
    const auto& one = bank.slots[0].clip->notes;
    const bool two = bank.slots[2].used() && bank.slots[2].clip->notes.size() == 1;
    check (stillOn && one.size() == 1 && std::abs (one[0]->s - 0.1) < 1e-9 && std::abs (one[0]->s + one[0]->l - 1.0) < 0.03,
           fmt ("the first key's note is in slot 1, up to the change (%d notes, end %.3f)", (int) one.size(), one.empty() ? 0.0 : one[0]->s + one[0]->l));
    check (two && std::abs (bank.slots[2].clip->notes[0]->s - 2.0) < 1e-9 && std::abs (bank.slots[2].clip->notes[0]->l - 0.5) < 1e-9 && p.historySize() == steps + 2,
           "the next key's is in slot 3, and each pass is its own undo step");
    check (dragRefused, "while a drag is held on the roll no other slot can be selected");
    p.undo();
    p.undo();
    check (p.getSelectedPattern() == 0 && p.getDocument().current()->notes.empty() && ! p.getDocument().bank().slots[2].used(), "Undo takes both back");
}
