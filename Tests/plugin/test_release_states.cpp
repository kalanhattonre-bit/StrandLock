// What version 1.0 saves loads for ever (PLUGIN-PLAN 7.13 decision 6). ReleaseStates.h makes the six files; the writers below put
// them into CI's StrandLock-State-Fixtures artifact, and the release candidate commits them as Tests/fixtures/state/v1_0_*.bin.
//   - releaseStatesLoad: each file holds what its recipe says (parameters, patterns, wheels, key, sound, window), saves again byte
//     for byte, and plays the same samples as the StrandLock that made it. Until the files are committed they are made, loaded
//     and compared in memory; from then on the committed ones are used, on both platforms, and their hashes are checked too.
//   - releaseEverythingIsAll: the file "everything" really has every parameter off its default, all 16 patterns and every lane.
//   - releaseStatesDiffer: the comparisons see one parameter, one node, one byte (the control).

#include "ReleaseStates.h"
#include "StateCompare.h"
#include "support/Check.h"
#include "support/FixtureJson.h"
#include "support/Release.h"
#include "support/TestRegistry.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using v1_0::File;
    using Notice = StrandLockProcessor::SoundNotice::Kind;

    std::string tagsOf (const juce::MemoryBlock& b)
    {
        std::string s;
        const auto parsed = state::parseContainer (static_cast<const std::uint8_t*> (b.getData()), b.getSize());
        for (const auto& c : parsed.chunks)
            s += (s.empty() ? "" : " ") + state::tagName (c.tag);
        return s;
    }

    /** The committed file; false when there is none. */
    bool committedFile (File f, juce::MemoryBlock& out)
    {
        std::string bytes;
        if (! fixture::readFile (fixture::dir() + "/state/" + v1_0::nameOf (f) + ".bin", bytes) || bytes.empty())
            return false;
        out.replaceAll (bytes.data(), bytes.size());
        return true;
    }

    double loudest (const harness::Rendered& r)
    {
        double most = 0.0;
        for (const auto* side : { &r.left, &r.right })
            for (const float x : *side)
                most = std::max (most, (double) std::abs (x));
        return most;
    }

    constexpr const char* kTags[v1_0::kNumFiles] = { "PARM INST CLIP SMPL UIST", "PARM INST CLIP SMPL SAUD UIST CLPS", "PARM INST CLIP SMPL UIST",
                                                     "PARM INST SMPL SAUD", "CLIP", "PARM INST SMPL SAUD CLIP CLPS" };
}

SL_STATE_FIXTURE (v1_0_defaults)   { return v1_0::write (File::defaults); }
SL_STATE_FIXTURE (v1_0_everything) { return v1_0::write (File::everything); }
SL_STATE_FIXTURE (v1_0_linked)     { return v1_0::write (File::linked); }
SL_STATE_FIXTURE (v1_0_sound)      { return v1_0::write (File::sound); }
SL_STATE_FIXTURE (v1_0_clip)       { return v1_0::write (File::clip); }
SL_STATE_FIXTURE (v1_0_kit)        { return v1_0::write (File::kit); }

SL_TEST ("state", releaseGatesSwitchOn)
{
    section ("The gates of a release: on once the parameters are frozen, on a v* tag, and in a rehearsal of one (7.13 decision 12 (f))");

    check (! release::isCandidate (false, "refs/heads/main", "") && ! release::isCandidate (false, "refs/heads/v1", "0"), "a branch with nothing frozen is no candidate");
    check (release::isCandidate (false, "refs/tags/v1.0.0", ""), "a v* tag is one");
    check (release::isCandidate (false, "refs/heads/m9-fixes", "1"), "a rehearsal on a branch is one (the workflow's STRANDLOCK_REHEARSAL)");
    check (release::isCandidate (true, "", "") && release::isCandidate(), "docs/parameters-v1.json makes one, and it is there");
}

SL_TEST ("state", releaseStatesLoad)
{
    section ("Version 1.0's files: each loads as it was made, saves again byte for byte, and plays the same samples");

    juce::MemoryBlock unused;
    int committed = 0;
    for (int i = 0; i < v1_0::kNumFiles; ++i)
        committed += committedFile (static_cast<File> (i), unused) ? 1 : 0;
    const bool must = release::isCandidate();
    check (committed == v1_0::kNumFiles || (committed == 0 && ! must),
           fmt ("%d of %d files are committed (%s)", committed, v1_0::kNumFiles, must ? "a release candidate has them all" : "all or none; none before the release candidate"));
    if (committed == 0)
        note ("no v1_0 files yet: made, loaded and compared in memory");

    constexpr int platform =
       #if JUCE_WINDOWS
        0;
       #else
        1;
       #endif

    for (int i = 0; i < v1_0::kNumFiles; ++i)
    {
        const auto f = static_cast<File> (i);
        const char* name = v1_0::kNames[i];

        // the StrandLock that made it; its sound file goes away, as on another computer
        const auto sound = v1_0::makeSoundFile ("release-made");
        StrandLockProcessor made;
        v1_0::make (f, made, sound);
        const auto fresh = v1_0::save (f, made, name);
        sound.getParentDirectory().deleteRecursively();
        auto bytes = fresh;
        if (committed > 0 && ! committedFile (f, bytes))
        {
            check (false, fmt ("state/%s.bin can be read", name));
            continue;
        }
        check (tagsOf (bytes) == kTags[i], fmt ("%s: %d bytes, %s", name, (int) bytes.getSize(), tagsOf (bytes).c_str()));

        StrandLockProcessor loaded;
        const bool did = v1_0::load (f, loaded, bytes);
        states::Compare how;
        how.window = f == File::everything || f == File::linked || f == File::defaults;
        how.samePlace = committed == 0;
        const auto differs = states::documentDifference (made, loaded, how);
        const bool same = did && differs.empty();
        check (same, fmt ("%s loads as it was made (%s)", name, differs.empty() ? "nothing differs" : differs.c_str()));

        // what it does with its sound: kept inside it plays, a link whose file is gone asks for it
        const auto notice = loaded.getSoundNotice().kind;
        check (notice == (f == File::linked ? Notice::locate : Notice::none) && loaded.getStateBanner().isEmpty(),
               fmt ("%s: %s", name, f == File::linked ? "its file is not here, so StrandLock asks for it" : "it finds its sound and has nothing to ask"));

        loaded.waitForEmbed (30000);
        const auto again = v1_0::save (f, loaded, (juce::String (name) + " again").toRawUTF8());
        check (again == bytes, fmt ("%s saved again is the same file, byte for byte (%d bytes)", name, (int) again.getSize()));

        if (f == File::linked)
        {
            const auto found = v1_0::makeSoundFile ("release-found");
            loaded.locateSound (found);
            loaded.waitForSounds (30000);
            check (loaded.getSoundNotice().kind == Notice::none, fmt ("%s: Locate finds the file by its contents in another folder", name));
        }

        const auto own = v1_0::play (made), theirs = v1_0::play (loaded);
        const auto ownHash = v1_0::hashOf (own), hash = v1_0::hashOf (theirs);
        check (hash == ownHash && loudest (theirs) > 0.001, fmt ("%s plays what the one that made it plays (%s and %s, peak %.3f)", name, hash.c_str(), ownHash.c_str(), loudest (theirs)));
        if (committed > 0)
            check (hash == v1_0::kPlayed[i][platform], fmt ("%s plays what version 1.0 played (%s, committed \"%s\")", name, hash.c_str(), v1_0::kPlayed[i][platform]));
        else
            note (fmt ("%s on %s: \"%s\"", name, platform == 0 ? "Windows" : "Linux", hash.c_str()));
    }
}

SL_TEST ("state", releaseEverythingIsAll)
{
    section ("Version 1.0's \"everything\" has everything: no parameter at its default, 16 patterns, every lane drawn in every one of them");

    juce::MemoryBlock bytes;
    if (! committedFile (File::everything, bytes))
        bytes = v1_0::write (File::everything);
    StrandLockProcessor p;
    v1_0::load (File::everything, p, bytes);

    int moved = 0, right = 0, later = 0;
    std::string wrong;
    for (int i = 0; i < params::kNumParams; ++i)
    {
        const float x = params::plainValueOf (p.getParam (i));
        if (i >= v1_0::kRecipeParams)
        {
            later += juce::exactlyEqual (x, params::kParams[i].def) ? 0 : 1;
            continue;
        }
        if (i == params::index (params::P::bypass))
            continue;
        moved += juce::exactlyEqual (x, params::kParams[i].def) ? 0 : 1;
        const bool ok = juce::exactlyEqual (x, v1_0::movedValue (i));
        right += ok ? 1 : 0;
        if (! ok && wrong.empty())
            wrong = fmt ("%s is %.9g instead of %.9g", params::kParams[i].id, (double) x, (double) v1_0::movedValue (i));
    }
    check (moved == v1_0::kRecipeParams - 1 && right == moved && later == 0,
           fmt ("%d of %d parameters are off their defaults and %d are what was set; Bypass is in no project (%s); %d newer ones off their defaults", moved,
                v1_0::kRecipeParams - 1, right, wrong.empty() ? "none is wrong" : wrong.c_str(), later));

    const auto bank = p.getDocument().bank();
    int used = 0, named = 0, lanesDrawn = 0, notes = 0;
    std::vector<int> generators ((std::size_t) core::kNumLanes, 0);
    for (const auto& slot : bank.slots)
    {
        used += slot.used() ? 1 : 0;
        named += slot.name.empty() ? 0 : 1;
        if (! slot.used())
            continue;
        for (const auto& n : slot.clip->notes)
        {
            ++notes;
            for (int lane = 0; lane < v1_0::kRecipeLanes; ++lane)
            {
                const auto& nodes = n->c[(std::size_t) lane];
                lanesDrawn += nodes.size() == 3 && ! juce::exactlyEqual (nodes[0].v, nodes[1].v) ? 1 : 0;
                generators[(std::size_t) lane] += n->gen[(std::size_t) lane].has_value() ? 1 : 0;
            }
        }
    }
    const auto without = std::count (generators.begin(), generators.begin() + v1_0::kRecipeLanes, 0);
    check (used == model::kBankSlots && named == model::kBankSlots && notes == 4 * model::kBankSlots && lanesDrawn == notes * v1_0::kRecipeLanes && without == 0,
           fmt ("%d patterns with %d names and %d notes; %d of %d lanes drawn, %d lanes without a generator", used, named, notes, lanesDrawn, notes * v1_0::kRecipeLanes, (int) without));
    check (bank.playMode() == model::BankPlay::triggered && bank.startMode() == model::BankStart::lockedToTheSong && bank.triggerZoneStart == v1_0::kZone
               && p.getSelectedPattern() == v1_0::kSelected && p.getLiveTemplate() != nullptr,
           "Triggered, Locked to the song, its zone, its selected pattern and its live template");
    const auto inst = p.getInstState();
    check (juce::exactlyEqual (inst.regionStartExact, v1_0::kRegionStart) && juce::exactlyEqual (inst.regionEndExact, v1_0::kRegionEnd), "the exact Region edges");
    const auto sound = p.getCurrentSound();
    check (sound != nullptr && ! sound->builtIn && ! sound->missing && sound->source == doc::SoundSource::embedded, "its own sound plays from the copy inside the project");

    // The hash is worth something only when the patterns are in it, and not the live chord alone.
    const auto patterns = v1_0::play (p, false);
    StrandLockProcessor bare;
    v1_0::load (File::everything, bare, bytes);
    auto emptied = bare.getDocument().bank();
    for (int i = 0; i < model::kBankSlots; ++i)
        emptied = model::clearPattern (emptied, i).bank;
    bare.getDocument().replaceBank (emptied, v1_0::kSelected);
    const auto nothing = v1_0::play (bare, false);
    check (loudest (patterns) > 0.001 && loudest (nothing) < 1.0e-6,
           fmt ("its patterns sound by their trigger notes alone (peak %.4f; with the patterns emptied %.6f)", loudest (patterns), loudest (nothing)));
}

SL_TEST ("state", releaseStatesDiffer)
{
    section ("The comparisons of the release files see one small change (the control)");

    const auto bytes = v1_0::write (File::everything);
    StrandLockProcessor a, b;
    v1_0::load (File::everything, a, bytes);
    v1_0::load (File::everything, b, bytes);
    check (states::documentDifference (a, b).empty(), "the same file twice: nothing differs");

    songs::setPlain (b, params::P::pitch, v1_0::movedValue (params::index (params::P::pitch)) * 1.001f);
    check (states::documentDifference (a, b) == "parameter pitch", "one parameter 0.1 % off is found");
    check (v1_0::hashOf (v1_0::play (a)) != v1_0::hashOf (v1_0::play (b)), "and it plays something else");

    StrandLockProcessor c;
    v1_0::load (File::everything, c, bytes);
    auto bank = c.getDocument().bank();
    auto clip = *bank.slots[15].clip;
    auto edited = *clip.notes[3];
    edited.c[(std::size_t) (v1_0::kRecipeLanes - 1)][1].v += 1.0e-4;
    clip.notes[3] = std::make_shared<const model::Note> (edited);
    bank.slots[15].clip = std::make_shared<const model::Clip> (clip);
    c.getDocument().replaceBank (bank, v1_0::kSelected);
    StrandLockProcessor d;
    v1_0::load (File::everything, d, bytes);
    states::Compare elsewhere;
    elsewhere.samePlace = false;
    check (states::documentDifference (d, c) == "the patterns" && states::documentDifference (d, c, elsewhere) == "the patterns"
               && states::documentDifference (d, a, elsewhere).empty(),
           "one node of the last lane in the last pattern a ten-thousandth off is found, by the comparison with another platform's files too");
    c.waitForEmbed (30000);
    d.waitForEmbed (30000);
    check (v1_0::save (File::everything, c, "") != bytes && v1_0::save (File::everything, d, "") == bytes, "and its bytes differ, where the untouched one saves the same");
}
