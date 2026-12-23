// Kits (PLUGIN-PLAN 4 M8.5 "kit", 3 "Whole instruments"): a .slkit is the whole instrument in one file.
//   - kitRoundTrip: saved, loaded into another StrandLock and saved again it is the same file, byte for byte; loading is one
//     undo step that replaces everything (every parameter, the wheels, key, scale, live template, sound and all 16 patterns).
//   - kitCarriesItsSample: with the original sample deleted and the library off it loads with no Locate banner and renders bit
//     for bit as before; with Link only it holds no SAUD.
//   - kitRefusesHalf: a kit with a damaged part is refused whole, with a toast.
//   - kitWaitsForADrag: a kit that arrives while a drag is held on the roll waits until it ends; Rec goes on after it.

#include "SongRig.h"

#include "model/Bank.h"
#include "model/ClipCodec.h"
#include "model/ClipEdit.h"
#include "model/Presets.h"
#include "state/PresetFiles.h"
#include "state/StateChunks.h"
#include "state/StateFormat.h"
#include "support/Check.h"
#include "support/Harness.h"
#include "support/TestRegistry.h"
#include "support/TestSignals.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using state::Bytes;
    using Keep = StrandLockProcessor::PresetKeep;
    using Notice = StrandLockProcessor::SoundNotice::Kind;

    Bytes fileBytes (const juce::File& f)
    {
        juce::MemoryBlock m;
        f.loadFileAsData (m);
        const auto* d = static_cast<const std::uint8_t*> (m.getData());
        return Bytes (d, d + m.getSize());
    }

    std::string tagsOf (const Bytes& b)
    {
        std::string s;
        for (const auto& c : state::parseContainer (b.data(), b.size()).chunks)
            s += (s.empty() ? "" : " ") + state::tagName (c.tag);
        return s;
    }

    Bytes payloadOf (const Bytes& b, std::uint32_t tag)
    {
        for (const auto& c : state::parseContainer (b.data(), b.size()).chunks)
            if (c.tag == tag && c.payload != nullptr)
                return Bytes (c.payload, c.payload + c.payloadLength);
        return {};
    }

    Bytes stateOf (StrandLockProcessor& p)
    {
        const auto m = songs::saveOf (p);
        const auto* d = static_cast<const std::uint8_t*> (m.getData());
        return Bytes (d, d + m.getSize());
    }

    /** How many of the chunks a kit replaces are the same bytes in both states (of 5: a plain bank's CLPS is none). */
    int sameParts (const Bytes& a, const Bytes& b)
    {
        int n = 0;
        for (const auto tag : { state::kTagParm, state::kTagInst, state::kTagClip, state::kTagSmpl, state::kTagClps })
            n += payloadOf (a, tag) == payloadOf (b, tag) ? 1 : 0;
        return n;
    }

    juce::File kitFile (const char* name) { return state::presetFile (state::PresetKind::kit, name); }

    bool saveKit (StrandLockProcessor& p, const char* name, Keep keep = Keep::automatic)
    {
        return p.saveKit (name, keep) && p.waitForPresetSaves (60000) && kitFile (name).existsAsFile();
    }

    bool loadKit (StrandLockProcessor& p, const juce::File& file)
    {
        const bool asked = p.loadKitFile (file) != 0;
        p.waitForSounds (60000);
        return asked;
    }

    std::string said (StrandLockProcessor& p, const char* words)
    {
        std::string found;
        for (const auto& r : p.takeSoundReports())
            if (r.message.find (words) != std::string::npos)
                found = r.message;
        return found;
    }

    model::ClipPtr presetClip (const char* id) { return std::make_shared<const model::Clip> (*model::loadClipPreset (id)); }

    /** Every parameter but bypass somewhere else than its default, by seed. */
    void moveEverything (StrandLockProcessor& p, std::uint32_t seed)
    {
        songs::Noise noise (seed);
        for (int i = 0; i < params::kNumParams; ++i)
        {
            const auto& s = params::kParams[i];
            const double u = (double) (noise.next() * 0.5f + 0.5f);
            if (i != params::index (params::P::bypass))
                songs::setPlain (p, static_cast<params::P> (i), params::legalPlain (i, (float) (s.min + u * (s.max - s.min))));
        }
    }

    /** Patterns in slots 1, 2, 6 and 16, slot 6 selected, on Triggered. */
    void fillBank (StrandLockProcessor& p)
    {
        model::Bank b = model::bankOf (presetClip ("legato-lead"));
        b.slots[0].name = "Verse";
        b.slots[1] = { "Refrain", presetClip ("bloom") };
        b.slots[5] = { "Bridge", presetClip ("vowel-morph") };
        b.slots[15] = { "", presetClip ("scatter-18t") };
        b.play = 1;
        b.start = 1;
        b.triggerZoneStart = 12;
        p.getDocument().replaceBank (b, 5);
    }

    /** Two seconds of the selected pattern from bar 1 at 120 bpm, with a live chord on top. */
    harness::Rendered playIt (StrandLockProcessor& p)
    {
        p.waitForSnapshot();
        harness::FakePlayHead head;
        head.info.setBpm (120.0);
        head.info.setIsPlaying (true);
        p.setPlayHead (&head);
        std::vector<harness::MidiEvent> events;
        for (const int note : { 48, 55, 64 })
        {
            events.push_back (harness::noteOn (4800, note, 100));
            events.push_back (harness::noteOff (72000, note));
        }
        auto out = harness::render (p, 48000.0, 96000, harness::fixedBlocks (512), events, 512,
                                    [&head] (juce::int64 start, int) { head.info.setPpqPosition ((double) start / 24000.0); });
        p.setPlayHead (nullptr);
        p.releaseResources();
        return out;
    }

    bool sameAudio (const harness::Rendered& a, const harness::Rendered& b)
    {
        return a.left.size() == b.left.size() && a.right.size() == b.right.size() && ! a.left.empty()
            && std::memcmp (a.left.data(), b.left.data(), a.left.size() * sizeof (float)) == 0
            && std::memcmp (a.right.data(), b.right.data(), a.right.size() * sizeof (float)) == 0;
    }

    double loudest (const harness::Rendered& r)
    {
        double most = 0.0;
        for (const float x : r.left)
            most = std::max (most, (double) std::abs (x));
        return most;
    }
}

//==================================================================================================
SL_TEST ("state", kitRoundTrip)
{
    section ("A kit saved, loaded in another StrandLock and saved again is the same file; loading it is one undo step and replaces the whole instrument");

    StrandLockProcessor p;
    p.waitForSounds();
    p.loadStarterSound (sounds::StarterId::pad);
    p.waitForSounds();
    moveEverything (p, 7);
    fillBank (p);
    p.setRegionStep (0.1234567890123, 0.7654321098765, "Region");
    auto s = p.getInstState();
    s.seed = 41;
    s.key = 9;
    s.scale = "Minor";
    s.scaleLock = 1;
    s.mod1Target = "formant";
    s.mod1Cc = 21;
    s.mod2Target = "off";
    s.liveTemplate = p.getDocument().current()->notes[1]->id;
    p.setInstState (s);
    p.takeSoundReports();
    check (saveKit (p, "round trip") && ! said (p, "Saved \"round trip\"").empty(), "the kit saves, and a toast says so");
    const auto saved = fileBytes (kitFile ("round trip"));
    const auto mine = stateOf (p);
    check (tagsOf (saved) == "PARM INST SMPL CLIP CLPS" && sameParts (saved, mine) == 5,
           fmt ("the file holds %s, each the same bytes as the project's own (%d bytes; a built-in sound needs no SAUD)", tagsOf (saved).c_str(), (int) saved.size()));

    StrandLockProcessor q;
    q.waitForSounds();
    q.loadStarterSound (sounds::StarterId::beat);
    q.waitForSounds();
    moveEverything (q, 99);
    q.pushUndoStep ("Setup", [] { std::vector<params::P> all; for (int i = 0; i < params::kNumParams; ++i) all.push_back (static_cast<params::P> (i)); return all; }());
    q.selectPattern (2);
    q.loadClipPreset ("backward-vowel");
    auto ui = q.getUiState();
    ui.tab = "macros";
    q.setUiState (ui);
    const auto before = stateOf (q);
    const auto steps = q.historySize();
    const bool asked = loadKit (q, kitFile ("round trip"));
    const auto after = stateOf (q);
    check (asked && sameParts (after, mine) == 5 && sameParts (before, mine) == 0 && q.getSelectedPattern() == 5 && q.getUiState().tab == "macros",
           fmt ("loaded: %d of 5 parts are the kit's, byte for byte (before: %d); slot 6 is selected, and the window stays as it was", sameParts (after, mine), sameParts (before, mine)));
    check (q.getCurrentSound() != nullptr && q.getCurrentSound()->starter == sounds::StarterId::pad && q.getLiveTemplate() != nullptr && q.isKitLoaded ("round trip"),
           "its sound plays, its live template is set, and the menu marks it");
    const auto toast = said (q, "round trip loaded");
    check (q.historySize() == steps + 1 && q.undoLabel().value_or ("") == "Kit: round trip" && ! toast.empty(), fmt ("one undo step, and the toast says \"%s\"", toast.c_str()));
    saveKit (q, "round trip");
    check (fileBytes (kitFile ("round trip")) == saved, "saved again from there it is the same file, byte for byte");
    saveKit (q, "round trip again");
    check (fileBytes (kitFile ("round trip again")) == saved, "and under another name too");

    q.undo();
    q.waitForSounds();
    check (sameParts (stateOf (q), before) == 5 && q.getSelectedPattern() == 2 && q.getCurrentSound()->starter == sounds::StarterId::beat,
           "one Undo brings the whole instrument back: parameters, INST, sound, patterns, and the slot that was selected");
    q.redo();
    q.waitForSounds();
    check (sameParts (stateOf (q), mine) == 5 && q.getSelectedPattern() == 5, "and Redo the kit, with its own slot selected");

    // a plain instrument's kit has CLPS too, so loading it empties the other slots
    StrandLockProcessor one;
    one.waitForSounds();
    saveKit (one, "one pattern");
    loadKit (q, kitFile ("one pattern"));
    int used = 0;
    const auto held = q.getDocument().bank();
    for (const auto& slot : held.slots)
        used += slot.used() ? 1 : 0;
    check (tagsOf (fileBytes (kitFile ("one pattern"))) == "PARM INST SMPL CLIP CLPS" && used == 1 && q.getSelectedPattern() == 0
               && q.getDocument().bank().playMode() == model::BankPlay::followSong,
           "a kit of one pattern leaves one pattern, on Follow song");

    // the newest load wins, as with presets
    const auto count = q.historySize();
    q.getSampleManager().setHeld (true);
    q.loadKitFile (kitFile ("round trip"));
    q.loadStarterSound (sounds::StarterId::saw);
    q.getSampleManager().setHeld (false);
    q.waitForSounds();
    check (q.historySize() == count + 1 && q.getSampleRef().starterId == "saw" && q.getSelectedPattern() == 0, "a kit overtaken by a sound picked after it leaves nothing behind");
}

//==================================================================================================
SL_TEST ("state", kitCarriesItsSample)
{
    section ("A kit carries its sample: with the original deleted and the library off it renders bit for bit as before, with no Locate banner; Link only holds no SAUD");

    const auto dir = songs::tempFolder ("kit-sample");
    const auto file = dir.getChildFile ("two voices.wav");
    const double sr = 44100.0;
    const auto left = signals::tone (110.0, 5.0, sr);
    const auto right = signals::tone (165.0, 5.0, sr);
    const bool written = songs::writeWav16 (file, 2, sr, (std::int64_t) left.size(), [&] (std::int64_t start, int count, float* const* o)
    {
        for (int i = 0; i < count; ++i)
        {
            o[0][i] = left[(std::size_t) (start + i)];
            o[1][i] = right[(std::size_t) (start + i)];
        }
    });
    const auto original = fileBytes (file);
    check (written && original.size() > 800000, fmt ("a TestSignals WAV of %d bytes, made now", (int) original.size()));

    StrandLockProcessor p;
    p.waitForSounds();
    p.loadSoundFile (file);
    p.waitForSounds (30000);
    songs::setPlain (p, params::P::rootNote, 45.0f);
    songs::setPlain (p, params::P::engine, 0.0f);
    songs::setPlain (p, params::P::heads, 2.0f);
    songs::setPlain (p, params::P::vibRate, 7.5f);
    p.setRegionStep (0.2, 0.7000001, "Region");
    fillBank (p);
    p.setBankPlay (model::BankPlay::followSong);   // the selected pattern plays with the song
    p.takeSoundReports();
    check (saveKit (p, "carries") && ! said (p, "Saved \"carries\" with its sound (0.9 MB)").empty(), "saved with no question; the toast says its sound is in it");
    const auto saved = fileBytes (kitFile ("carries"));
    const auto saud = payloadOf (saved, state::kTagSaud);
    state::SaudView v;
    const bool whole = state::decodeSaud (saud.data(), saud.size(), v) && v.header.encoding == state::kSaudOriginal && v.header.byteLength == original.size()
                    && std::memcmp (v.bytes, original.data(), original.size()) == 0;
    check (tagsOf (saved) == "PARM INST SMPL SAUD CLIP CLPS" && whole, fmt ("the file holds %s; SAUD is the WAV's own bytes", tagsOf (saved).c_str()));
    check (saveKit (p, "carries link", Keep::linkOnly) && ! said (p, "only names the sound file").empty(), "Link only saves too, and the toast says to keep the file");
    const auto link = fileBytes (kitFile ("carries link"));
    check (tagsOf (link) == "PARM INST SMPL CLIP CLPS" && link.size() + original.size() < saved.size() + 200, fmt ("with Link only it holds no SAUD (%s, %d bytes)", tagsOf (link).c_str(), (int) link.size()));

    const auto own = playIt (p);
    check (file.deleteFile() && ! file.existsAsFile(), "the original is deleted");

    StrandLockProcessor q;
    q.waitForSounds();
    loadKit (q, kitFile ("carries"));
    const auto sound = q.getCurrentSound();
    check (sound != nullptr && ! sound->missing && sound->source == doc::SoundSource::embedded && ! q.isLibraryOn() && q.getSoundNotice().kind == Notice::none
               && q.getSelectedPattern() == 5,
           "it loads from the kit's own copy, the library off, with no Locate banner");
    const auto after = playIt (q);
    check (loudest (own) > 0.01 && sameAudio (own, after), fmt ("two seconds of its pattern and a live chord are bit for bit what the StrandLock that saved it plays (peak %.3f)", loudest (own)));
    q.selectPattern (1);
    p.selectPattern (1);
    const auto second = playIt (p);
    check (sameAudio (second, playIt (q)) && ! sameAudio (second, own), "another of its patterns too, and that one sounds different (the control)");
    q.selectPattern (5);
    saveKit (q, "carries");
    check (fileBytes (kitFile ("carries")) == saved, "saved again with the original gone, the kit is the same file, byte for byte");

    // The project keeps the kit's copy, and Undo and Redo find it.
    q.waitForEmbed();
    const auto project = songs::saveOf (q);
    StrandLockProcessor r;
    r.waitForSounds();
    songs::loadInto (r, project);
    r.waitForSounds (30000);
    check (r.getCurrentSound() != nullptr && ! r.getCurrentSound()->missing && r.getSelectedPattern() == 5 && sameAudio (own, playIt (r)), "a project saved with it plays the same when it is opened again");
    q.undo();
    q.waitForSounds();
    const bool away = q.getCurrentSound()->builtIn;
    q.redo();
    q.waitForSounds (30000);
    check (away && ! q.getCurrentSound()->builtIn && ! q.getCurrentSound()->missing && sameAudio (own, playIt (q)), "Undo and Redo bring the sound back from its copy");

    // Link only, the original gone: everything loads but the sound, and Locate asks for it.
    StrandLockProcessor k;
    k.waitForSounds();
    loadKit (k, kitFile ("carries link"));
    check (k.getSoundNotice().kind == Notice::locate && k.getSelectedPattern() == 5 && juce::exactlyEqual (songs::plainOf (k, params::P::vibRate), 7.5f)
               && k.undoLabel().value_or ("") == "Kit: carries link",
           "with Link only the settings and patterns load and the Locate banner shows");
    check (file.replaceWithData (original.data(), original.size()), "the file comes back");
    k.locateSound (file);
    k.waitForSounds (30000);
    check (k.getSoundNotice().kind == Notice::none && sameAudio (own, playIt (k)), "Locate finds it, and it plays the same");

    // The control: a copy with one byte changed is not the sound.
    file.deleteFile();
    auto damaged = saved;
    const auto parsed = state::parseContainer (saved.data(), saved.size());
    damaged[(std::size_t) (parsed.chunks[3].payload - saved.data()) + 5000] ^= 0x40u;
    kitFile ("carries damaged").replaceWithData (damaged.data(), damaged.size());
    StrandLockProcessor d;
    d.waitForSounds();
    loadKit (d, kitFile ("carries damaged"));
    check (d.getSoundNotice().kind == Notice::locate && d.getSelectedPattern() == 5, "negative control: with one byte of the copy changed it is not played, and the banner shows");
}

//==================================================================================================
SL_TEST ("state", kitRefusesHalf)
{
    section ("A kit with a damaged or missing part is refused whole: nothing changes, and a toast says so");

    StrandLockProcessor p;
    p.waitForSounds();
    fillBank (p);
    saveKit (p, "whole");
    const auto good = fileBytes (kitFile ("whole"));
    const auto parsed = state::parseContainer (good.data(), good.size());

    StrandLockProcessor q;
    q.waitForSounds();
    q.loadClipPreset ("pluck-decay");
    q.takeSoundReports();
    const auto before = stateOf (q);
    const auto steps = q.historySize();
    int refused = 0, told = 0;
    for (std::size_t skip = 0; skip < parsed.chunks.size(); ++skip)
        for (const bool missing : { false, true })
        {
            auto bad = good;
            if (missing)
            {
                Bytes framed;
                for (std::size_t i = 0; i < parsed.chunks.size(); ++i)
                    if (i != skip)
                        state::appendChunk (framed, parsed.chunks[i].tag, 1, 0, payloadOf (good, parsed.chunks[i].tag));
                bad = state::makeContainer (framed);
            }
            else
            {
                bad[(std::size_t) (parsed.chunks[skip].payload - good.data()) + 2] ^= 0x10u;   // its CRC no longer fits
            }
            kitFile ("half").replaceWithData (bad.data(), bad.size());
            loadKit (q, kitFile ("half"));
            refused += stateOf (q) == before && q.historySize() == steps ? 1 : 0;
            told += said (q, "Could not read the kit \"half\"").empty() ? 0 : 1;
        }
    check (parsed.chunks.size() == 5 && refused == 10 && told == 10, fmt ("PARM, INST, SMPL, CLIP and CLPS, each damaged and each missing: %d of 10 refused, %d toasts", refused, told));

    int cut = 0;
    for (std::size_t n = 0; n < good.size(); ++n)
        cut += state::decodeKit (good.data(), n).has_value() ? 1 : 0;
    songs::Noise noise (5);
    int kept = 0, past = 0;
    for (int k = 0; k < 2000; ++k)
    {
        auto b = good;
        const auto at = (std::size_t) ((double) (noise.next() * 0.5f + 0.5f) * (double) (b.size() - 1));
        b[at] = (std::uint8_t) (b[at] ^ (1u << (unsigned) (k % 8)));
        if (const auto kit = state::decodeKit (b.data(), b.size()))
        {
            ++kept;
            past += model::bankLoad (kit->bank).withinCaps() ? 0 : 1;
        }
    }
    check (cut == 0 && kept < 200 && past == 0 && state::decodeKit (good.data(), good.size()).has_value(),
           fmt ("%d cut files are all refused; of 2000 with one bit changed %d still read (their padding and flags)", (int) good.size(), kept));

    // Patterns past the caps together.
    state::Kit big = *state::decodeKit (good.data(), good.size());
    model::Clip many = model::newClip (64.0);
    for (int i = 0; i < 2100; ++i)
        many.notes.push_back (std::make_shared<const model::Note> (model::mkNote (36 + i % 48, (i % 512) * 0.5, 0.25, "m" + std::to_string (i))));
    big.bank.slots[2].clip = std::make_shared<const model::Clip> (many);
    const auto fits = state::encodeKit (big);
    big.bank.slots[0].clip = big.bank.slots[2].clip;
    const auto over = state::encodeKit (big);
    check (state::decodeKit (fits.data(), fits.size()).has_value() && ! state::decodeKit (over.data(), over.size()).has_value(), "a kit with 4200 notes in two patterns is refused, with 2100 in one it reads");
}

//==================================================================================================
SL_TEST ("state", kitWaitsForADrag)
{
    section ("A kit that is ready while a drag is held on the roll waits until it ends; Rec goes on in the kit's pattern");

    StrandLockProcessor p;
    p.waitForSounds();
    fillBank (p);
    saveKit (p, "waits");

    StrandLockProcessor q;
    q.waitForSounds();
    const auto before = stateOf (q);
    const auto steps = q.historySize();
    bool held = true;
    q.setEditHeldCheck ([&held] { return held; });
    q.setRecArmed (true);
    loadKit (q, kitFile ("waits"));
    q.deliverSoundLoads();
    const bool waited = q.historySize() == steps && stateOf (q) == before;
    held = false;
    q.deliverSoundLoads();
    check (waited && q.historySize() == steps + 1 && q.getSelectedPattern() == 5 && q.undoLabel().value_or ("") == "Kit: waits", "it waits, whole, and loads when the drag has ended");
    check (q.isRecArmed(), "Rec is still on");
    // one that a newer sound overtakes while it waits is gone
    held = true;
    loadKit (q, kitFile ("waits"));
    q.loadStarterSound (sounds::StarterId::noise);
    q.waitForSounds();
    held = false;
    const auto count = q.historySize();
    q.deliverSoundLoads();
    check (q.historySize() == count && q.getSampleRef().starterId == "noise", "a newer sound overtakes a kit that is still waiting");
    q.setEditHeldCheck (nullptr);
    q.setRecArmed (false);
}
