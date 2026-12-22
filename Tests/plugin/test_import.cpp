// M8 W2 "import" (PLUGIN-PLAN 4 M8's import row; 3 "Prototype saves"; 7.10 decision 6): prototype saves through the
// processor, against state/import.json, which tools/fixtures/state.js makes along the prototype's own reopening path.
//   - prototypeSavesImport (state): each of the 5 saves gives the fixture's clip exactly (node values within 1e-12), its
//     clip settings, INST and UIST fields exactly, its parameters as floats, its starter; one undo step. The case count is
//     gated.
//   - pastedSavesImportTheSame (ui): the text of each of the 5 through "Paste prototype save" gives the same project. (In
//     the ui group: an editor finds fonts through fontconfig, which the sanitizer's leak check reports on.)
//   - importShapes (state): the other shapes a save can have, and text that is none.
//   - importKeepsYourSound (state): a sound file of the person's that plays stays, with its root and Region.
//   - importIsNeverLostInSilence (state): an import that waits for its sound and is overtaken says so.
//   - importRefusesPastTheCap (state): more than 4096 notes: refused whole.
//   - importPasteAndDrop (ui): the clipboard's button and dropped .json, .txt, .slsound and .slclip files; a dropped sound
//     still loads as a sound.

#include "SongRig.h"

#include "PluginEditor.h"
#include "core/JsonLite.h"
#include "model/ClipCodec.h"
#include "model/ModelFixture.h"
#include "model/Presets.h"
#include "state/PresetFiles.h"
#include "state/PrototypeImport.h"
#include "state/StateChunks.h"
#include "state/StateFormat.h"
#include "support/Check.h"
#include "support/FixtureJson.h"
#include "support/TestRegistry.h"
#include "ui/MainView.h"
#include "ui/SoundBanner.h"
#include "ui/tabs/SoundTab.h"

#include <cmath>
#include <string>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using core::JsonValue;
    using Notice = StrandLockProcessor::SoundNotice::Kind;

    std::vector<std::uint8_t> clipBytes (StrandLockProcessor& p) { return model::encodeClip (*p.getDocument().current()); }

    std::vector<std::uint8_t> saveOf (StrandLockProcessor& p)
    {
        const auto m = songs::saveOf (p);
        const auto* d = static_cast<const std::uint8_t*> (m.getData());
        return { d, d + m.getSize() };
    }

    /** The project without the window's own state (an open editor writes its zoom and scroll there), then the editor
        settings an import may set. */
    std::vector<std::uint8_t> projectOf (StrandLockProcessor& p)
    {
        const auto all = saveOf (p);
        state::Bytes out;
        for (const auto& c : state::parseContainer (all.data(), all.size()).chunks)
            if (c.tag != state::kTagUist)
                out.insert (out.end(), c.raw, c.raw + c.rawLength);
        const auto ui = p.getUiState();
        const auto words = fmt ("%g %d %s %s %d %d", (double) ui.gridBeats, (int) ui.mode, ui.subLane.c_str(), ui.tab.c_str(), (int) ui.folded, (int) ui.theme);
        out.insert (out.end(), words.begin(), words.end());
        return out;
    }

    /** Moves the processor away from a new instance, so an import that does nothing cannot pass. */
    void moveAway (StrandLockProcessor& p)
    {
        for (const auto id : { params::P::macro2, params::P::vibOffset, params::P::spread, params::P::regionStart, params::P::velSens })
            songs::setPlain (p, id, 0.123f);
        songs::setPlain (p, params::P::vibSync, 7.0f);
        songs::setPlain (p, params::P::pitch, 11.0f);
        songs::setPlain (p, params::P::outGain, -20.0f);
        auto s = p.getInstState();
        s.seed = 99;
        s.mod1Target = "grain";
        s.mod2Cc = 77;
        s.key = 6;
        s.scale = "Blues";
        s.scaleLock = 1;
        p.setInstState (s);
        auto ui = p.getUiState();
        ui.gridBeats = 1.0f;
        ui.mode = 3;
        ui.subLane = "heads";
        ui.tab = "sound";
        ui.folded = 1;
        ui.theme = 0;
        p.setUiState (ui);
        auto clip = *model::loadClipPreset ("bloom");
        clip.beatsPerBar = 3;
        clip.offsetBeats = 2.0;
        clip.tieAcrossLoop = false;
        p.editClip ("Away", clip);
    }

    /** Where got differs from the fixture's result; empty when it does not. */
    std::string compare (StrandLockProcessor& p, const state::UiState& uiBefore, const JsonValue& want, bool& exact)
    {
        std::string why;
        const auto clip = p.getDocument().current();
        if (clip->bars != (int) want["clip"]["bars"].asNumber())
            return "bars " + std::to_string (clip->bars);
        if (clip->notes.size() != want["clip"]["notes"].size() || ! modelfx::clipNotesClose (clip->notes, want["clip"]["notes"], 1e-12, 0.0, exact, why))
            return "notes: " + why;
        const auto& cs = want["clipSettings"];
        if (clip->beatsPerBar != (int) cs["beatsPerBar"].asNumber() || std::abs (clip->offsetBeats - cs["offsetBeats"].asNumber()) > 0.0
            || clip->loop != cs["loop"].asBool() || clip->tieAcrossLoop != cs["tieAcrossLoop"].asBool())
            return "the clip settings";

        // Every inst field the fixture lists as a parameter, as (double)(float) of its value (plan 1.6 #12); the INST ones exactly.
        const auto& inst = want["inst"];
        const auto got = core::instToJson (p.readInst());
        std::size_t compared = 0;
        const auto floatsSame = [&] (const JsonValue& a, const JsonValue& b, const auto& self) -> bool
        {
            if (b.isNumber())
                return a.isNumber() && std::abs (a.asNumber() - (double) (float) b.asNumber()) <= 0.0;
            if (b.isArray() || b.isObject())
            {
                if (a.size() != b.size())
                    return false;
                for (std::size_t i = 0; i < b.size(); ++i)
                    if (! (b.isArray() ? self (a[i], b[i], self) : self (a[b.keyAt (i)], b.valueAt (i), self)))
                        return false;
                return true;
            }
            return modelfx::jsonSame (a, b, "", why);
        };
        const auto& names = want["where"]["params"];
        for (std::size_t i = 0; i < names.size(); ++i)
        {
            const auto& k = names[i].asString();
            // The Region's exact edges are kept as doubles (plan 2.2), so its two edges may be either.
            const auto& a = got[k];
            const auto& b = inst[k];
            if (k == "region")
            {
                if (! modelfx::jsonSame (a, b, k, why))
                    return why;
            }
            else if (! floatsSame (a, b, floatsSame))
                return k + ": " + core::toJson (a) + ", want " + core::toJson (b);
            ++compared;
        }
        const auto s = p.getInstState();
        const auto& w = want["where"]["INST"];
        if (s.seed != (std::int32_t) w["seed"].asNumber() || s.key != (std::uint8_t) w["key"].asNumber() || s.scale != w["scale"].asString()
            || (s.scaleLock != 0) != w["scaleLock"].asBool() || s.mod1Target != w["mod1"]["target"].asString() || s.mod1Cc != (std::uint8_t) w["mod1"]["cc"].asNumber()
            || s.mod2Target != w["mod2"]["target"].asString() || s.mod2Cc != (std::uint8_t) w["mod2"]["cc"].asNumber())
            return "an INST field";
        if (compared < 28 || compared + w.size() != inst.size())
            return fmt ("only %d parameter fields and %d INST fields compared, of %d", (int) compared, (int) w.size(), (int) inst.size());
        if (! juce::exactlyEqual (songs::plainOf (p, params::P::vibSync), 0.0f))
            return "Vibrato sync is not Free";

        // UIST: the fields the save names, exactly; every other as it was.
        auto ui = uiBefore;
        const auto& u = want["ui"];
        for (std::size_t i = 0; i < u.size(); ++i)
        {
            const auto& k = u.keyAt (i);
            const auto& v = u.valueAt (i);
            if (k == "gridBeats")      ui.gridBeats = (float) v.asNumber();
            else if (k == "mode")      ui.mode = (std::uint8_t) v.asNumber();
            else if (k == "subLane")   ui.subLane = v.asString();
            else if (k == "tab")       ui.tab = v.asString();
            else if (k == "folded")    ui.folded = v.asBool() ? 1 : 0;
            else if (k == "theme")     ui.theme = v.asString() == "light" ? 1 : 0;
            else                       return "an editor setting this test does not know: " + k;
        }
        if (state::encodeUist (ui) != state::encodeUist (p.getUiState()))
            return "the editor settings";

        if (p.getSampleRef().starterId != want["sound"].asString() || p.getCurrentSound() == nullptr || p.getCurrentSound()->ref.starterId != want["sound"].asString())
            return "the starter";
        if ((p.getSoundNotice().kind == Notice::loadUsed) != want["soundFileBanner"].asBool())
            return "the line about the sound file";
        return {};
    }

    /** A user's sound file: half a second of a tone. */
    juce::File writeTone (const juce::File& file)
    {
        songs::writeWav16 (file, 1, 44100.0, 22050, [] (std::int64_t start, int count, float* const* o)
        {
            for (int i = 0; i < count; ++i)
                o[0][i] = 0.3f * (float) std::sin (2.0 * 3.141592653589793 * 220.0 * (double) (start + i) / 44100.0);
        });
        return file;
    }

    bool readSave (const char* name, std::string& text)
    {
        return fixture::readText (fixture::dir() + "/state/" + name, text);
    }
}

//==================================================================================================
SL_TEST ("state", prototypeSavesImport)
{
    section ("Each prototype save imports to state/import.json: the clip exactly, its settings, INST and UIST exactly, the parameters as floats, one undo step");

    JsonValue doc;
    if (! fixture::load ("state/import.json", doc))
        return;
    const auto& cases = doc["cases"];
    modelfx::FileTally tally ("state/import.json", cases.size());
    check (cases.size() == 5, fmt ("the file holds the 5 saves (%d)", (int) cases.size()));
    int steps = 0, undone = 0;
    for (std::size_t c = 0; c < cases.size(); ++c)
    {
        const auto name = cases[c]["inputFile"].asString();
        std::string text;
        if (! fixture::readText (fixture::dir() + "/" + name, text))
        {
            tally.fail (name + " cannot be read");
            continue;
        }
        StrandLockProcessor p;
        p.waitForSounds();
        moveAway (p);
        p.pushUndoStep ("Moved", { params::P::macro2, params::P::vibOffset, params::P::spread, params::P::regionStart, params::P::velSens, params::P::vibSync,
                                   params::P::pitch, params::P::outGain });
        const auto ui = p.getUiState();
        const auto clipBefore = clipBytes (p);
        const auto instBefore = state::encodeInst (p.getInstState());
        const auto before = p.readInst();
        const auto size = p.historySize();
        const auto out = p.importPrototypeSave (text);
        p.waitForSounds();
        bool exact = true;
        const auto why = out.ok ? compare (p, ui, cases[c]["result"], exact) : out.message;
        if (why.empty())
            tally.pass (exact);
        else
            tally.fail (name + ": " + why);
        steps += p.historySize() == size + 1 && p.undoLabel().value_or ("") == "Import prototype save" ? 1 : 0;

        p.undo();
        p.waitForSounds();
        undone += clipBytes (p) == clipBefore && state::encodeInst (p.getInstState()) == instBefore
                       && core::toJson (core::instToJson (p.readInst())) == core::toJson (core::instToJson (before)) && p.getSoundNotice().kind == Notice::none
                     ? 1
                     : 0;
    }
    tally.finish();
    check (steps == 5 && undone == 5, fmt ("%d of 5 imports are one undo step \"Import prototype save\", and Undo brings everything back in %d of 5", steps, undone));
}

SL_TEST ("ui", pastedSavesImportTheSame)
{
    section ("\"Paste prototype save\" with a save's text gives the project that importing it gives, byte for byte, for each of the 5 saves");

    JsonValue doc;
    if (! fixture::load ("state/import.json", doc))
        return;
    int ran = 0, same = 0, moved = 0;
    for (std::size_t c = 0; c < doc["cases"].size(); ++c)
    {
        std::string text;
        if (! fixture::readText (fixture::dir() + "/" + doc["cases"][c]["inputFile"].asString(), text))
            continue;
        ++ran;
        StrandLockProcessor p, q;
        for (auto* one : { &p, &q })
        {
            one->waitForSounds();
            moveAway (*one);
        }
        const auto before = projectOf (p);
        p.importPrototypeSave (text);
        p.waitForSounds();
        const auto imported = projectOf (p);
        moved += imported != before ? 1 : 0;
        StrandLockEditor editor (q);
        const bool ok = editor.getView().importPrototype (juce::String::fromUTF8 (text.c_str()));
        q.waitForSounds();
        same += ok && projectOf (q) == imported ? 1 : 0;
    }
    check (ran == 5 && moved == 5 && same == 5, fmt ("%d saves pasted, %d the same project (and %d of them changed it)", ran, same, moved));
}

SL_TEST ("state", importShapes)
{
    section ("The other shapes of a save: a bare notes array, { bars, notes }, a copy in quotes, a byte order mark, long ids; and text that is no save");

    const std::string note = R"({"p":64,"s":1,"l":2,"c":{"tone":[{"t":0,"v":0.2,"lin":true},{"t":1,"v":0.9}]}})";
    const auto bare = state::readPrototypeSave ("[" + note + "]");
    check (bare.save && bare.save->version == 3 && bare.save->clip.bars == 4 && bare.save->clip.notes.size() == 1 && ! bare.save->clip.notes[0]->id.empty()
               && bare.save->clip.notes[0]->lane (core::LaneId::tone)[0].shape == model::NodeShape::linear && bare.save->clip.tieAcrossLoop && bare.save->clip.loop
               && ! bare.save->lightTheme && ! bare.save->mode,
           "a bare v3 array: 4 bars, an id made for the note, v3's lin as linear, and no editor setting");
    const auto small = state::readPrototypeSave (R"({"bars":2,"notes":[)" + note + "]}");
    check (small.save && small.save->clip.bars == 2 && small.save->clip.notes.size() == 1, "{ bars, notes }: 2 bars");

    std::string text;
    readSave ("prototype-v4-demo.json", text);
    const auto plain = state::readPrototypeSave (text);
    const auto quoted = state::readPrototypeSave (core::toJson (JsonValue (std::string (text.substr (0, text.find_last_of ('}') + 1)))));
    const auto marked = state::readPrototypeSave ("\xef\xbb\xbf" + text);
    check (plain.save && quoted.save && marked.save && model::encodeClip (plain.save->clip) == model::encodeClip (quoted.save->clip)
               && model::encodeClip (plain.save->clip) == model::encodeClip (marked.save->clip) && plain.save->clip.notes.size() == 26,
           "the same save copied in quotes, or with Notepad's byte order mark, reads the same");

    // Section 3: an id longer than 255 UTF-8 bytes is made again from the note; links to it go with it.
    const std::string longId (300, 'x');
    const auto ids = state::readPrototypeSave (R"([{"id":")" + longId + R"(","p":60,"s":0,"l":1},{"id":"short","p":62,"s":1,"l":1,"glideTo":")" + longId + R"("}])");
    const auto without = state::readPrototypeSave (R"([{"p":60,"s":0,"l":1}])");
    check (ids.save && without.save && ids.save->clip.notes.size() == 2 && ids.save->clip.notes[0]->id == without.save->clip.notes[0]->id
               && ids.save->clip.notes[1]->id == "short" && ids.save->clip.notes[1]->glideTo.empty(),
           "an id of 300 bytes gets the id a note without one gets, and a link to it is dropped");

    int refused = 0, said = 0;
    for (const char* t : { "", "   ", "hello", "{", "[]", "{}", "42", "null", "\"text\"", "[1,2]", R"({"v":5,"clip":{}})", R"({"v":4})", R"({"notes":3})" })
    {
        const auto r = state::readPrototypeSave (t);
        refused += r.save ? 0 : 1;
        said += r.error.empty() ? 0 : 1;
    }
    check (refused == 13 && said == 13, fmt ("%d of 13 texts that are no save are refused, each with a reason", refused));

    StrandLockProcessor p;
    p.waitForSounds();
    const auto before = saveOf (p);
    const auto steps = p.historySize();
    const auto out = p.importPrototypeSave ("not a save");
    p.waitForSounds();
    check (! out.ok && ! out.message.empty() && saveOf (p) == before && p.historySize() == steps, "text that is no save changes nothing");
}

SL_TEST ("state", importKeepsYourSound)
{
    section ("An import never takes the person's sound file away: it stays, with its root and its Region; a built-in sound gives way to the save's");

    const auto dir = songs::tempFolder ("import-sound");
    const auto file = writeTone (dir.getChildFile ("mine.wav"));
    std::string text;
    readSave ("prototype-v4-session.json", text);

    StrandLockProcessor p;
    p.waitForSounds();
    p.loadSoundFile (file);
    p.waitForSounds (30000);
    songs::setPlain (p, params::P::rootNote, 57.0f);
    p.setRegionStep (0.25, 0.75, "Region");
    const auto sound = p.getCurrentSound();
    const auto steps = p.historySize();
    const auto out = p.importPrototypeSave (text);
    p.waitForSounds (30000);
    const auto want = state::readPrototypeSave (text);
    check (out.ok && p.getCurrentSound() == sound && p.getSampleRef().file.path == file.getFullPathName().toStdString(), "the same sound plays on, the very same samples");
    check (juce::exactlyEqual (songs::plainOf (p, params::P::rootNote), 57.0f) && std::abs (p.currentRegion().first - 0.25) <= 0.0 && std::abs (p.currentRegion().second - 0.75) <= 0.0,
           "with its own root and Region");
    check (clipBytes (p) == model::encodeClip (want.save->clip) && p.readInst().engine == want.save->inst.engine && p.getInstState().seed == 7
               && p.readInst().region.atEnd == core::AtEnd::hold && p.historySize() == steps + 1 && p.getSoundNotice().kind == Notice::none,
           "the notes and every other setting are the save's, one undo step, and nothing asks for the sound file");
    p.undo();
    p.waitForSounds();
    check (p.getCurrentSound() == sound && clipBytes (p) != model::encodeClip (want.save->clip), "Undo brings the notes back, the sound still there");

    // A built-in sound: the save's starter loads.
    std::string pad;
    readSave ("prototype-v4-demo.json", pad);
    const auto at = pad.find ("\"sound\":\"sawopen\"");
    if (at != std::string::npos)
        pad.replace (at, 17, "\"sound\":\"pad\"");
    StrandLockProcessor q;
    q.waitForSounds();
    const auto oldSteps = q.historySize();
    q.importPrototypeSave (pad);
    q.waitForSounds();
    check (at != std::string::npos && q.getCurrentSound()->starter == sounds::StarterId::pad && q.getSampleRef().starterId == "pad" && q.historySize() == oldSteps + 1,
           "a save that played the Evolving pad loads it, in the same one step");
    q.undo();
    q.waitForSounds();
    check (q.getCurrentSound()->starter == sounds::kDefaultStarter, "Undo brings the old one back");
    dir.deleteRecursively();
}

SL_TEST ("state", importIsNeverLostInSilence)
{
    section ("An import waiting for its built-in sound that another sound overtakes is not done, and a toast says so once; one that arrives says nothing of the kind");

    std::string text;
    readSave ("prototype-v4-region.json", text);
    const auto told = [] (StrandLockProcessor& p)
    {
        int n = 0;
        for (const auto& r : p.takeSoundReports())
            n += r.message.find ("The prototype save was not imported") != std::string::npos ? 1 : 0;
        return n;
    };
    enum class Next { sound, undo, preset, nothing };
    int said = 0, saidAgain = 0, untouched = 0, runs = 0;
    for (const auto next : { Next::sound, Next::undo, Next::preset, Next::nothing })
    {
        StrandLockProcessor p;
        p.waitForSounds();
        p.loadStarterSound (sounds::StarterId::pluck);
        p.waitForSounds();
        told (p);
        const auto clip = clipBytes (p);
        p.getSampleManager().setHeld (true);   // the worker has not made the import's sound yet
        const bool ok = p.importPrototypeSave (text).ok;
        if (next == Next::sound)
            p.loadStarterSound (sounds::StarterId::beat);
        if (next == Next::undo)
            p.undo();
        if (next == Next::preset)
            p.loadSoundPreset ("pad-drift");
        p.getSampleManager().setHeld (false);
        p.waitForSounds();
        const int now = told (p), later = told (p);
        if (next == Next::nothing)
        {
            const auto want = state::readPrototypeSave (text);
            check (ok && now == 0 && later == 0 && clipBytes (p) == model::encodeClip (want.save->clip), "control: with nothing after it the save is imported, and no toast says otherwise");
            continue;
        }
        ++runs;
        said += ok && now == 1 ? 1 : 0;
        saidAgain += later;
        untouched += clipBytes (p) == clip ? 1 : 0;
    }
    check (runs == 3 && untouched == 3, fmt ("overtaken by another sound, an Undo or a sound preset: the notes stay as they were (%d of 3)", untouched));
    check (said == 3 && saidAgain == 0, fmt ("and each says once that the save was not imported (%d of 3, %d repeats)", said, saidAgain));
}

SL_TEST ("state", importRefusesPastTheCap)
{
    section ("A save with more than 4096 notes is refused whole (plan 3's limits)");

    const auto saveOfNotes = [] (int count)
    {
        std::string t = R"({"bars":64,"bpm":120,"engine":"classic","notes":[)";
        for (int i = 0; i < count; ++i)
            t += std::string (i == 0 ? "" : ",") + R"({"p":)" + std::to_string (36 + i % 48) + R"(,"s":)" + std::to_string (i / 16) + R"(,"l":0.5})";
        return t + "]}";
    };
    StrandLockProcessor p;
    p.waitForSounds();
    const auto before = saveOf (p);
    const auto steps = p.historySize();
    p.takeSoundReports();
    p.importPrototypeSave (saveOfNotes (4097));
    p.waitForSounds();
    bool said = false;
    for (const auto& r : p.takeSoundReports())
        said = said || r.message.find ("4096") != std::string::npos;
    check (said && saveOf (p) == before && p.historySize() == steps, "4097 notes: nothing changes (no parameter, no sound), and the toast names the limit");
    p.importPrototypeSave (saveOfNotes (4096));
    p.waitForSounds();
    check (p.getDocument().current()->notes.size() == 4096 && p.readInst().engine == core::Engine::tape && p.historySize() == steps + 1, "4096 notes: imported (the control)");
}

//==================================================================================================
SL_TEST ("ui", importPasteAndDrop)
{
    section ("Paste prototype save, and dropped files: a .json or .txt save, a .slsound, a .slclip; a dropped sound still loads as a sound");

    const auto dir = songs::tempFolder ("import-drop");
    StrandLockProcessor p;
    p.waitForSounds();
    auto& settings = p.getUserSettings();
    settings.setTheme (state::Theme::dark);
    settings.setUiScalePercent (100);
    settings.setKeysDefault (false);
    std::string text;
    readSave ("prototype-v4-session.json", text);
    const auto want = state::readPrototypeSave (text);
    const auto wantClip = model::encodeClip (want.save->clip);
    {
        StrandLockEditor editor (p);
        auto& view = editor.getView();
        editor.refreshNow();
        const auto drop = [&] (const juce::File& f)
        {
            const juce::StringArray files (f.getFullPathName());
            editor.fileDragEnter (files, 10, 10);
            editor.filesDropped (files, 10, 10);
            p.waitForSounds (30000);
            editor.refreshNow();
            editor.refreshNow();
        };

        for (const char* name : { "a save.json", "a save.txt" })
        {
            p.editClip ("Other", *model::loadClipPreset ("bloom"));
            view.setMode (2);
            editor.refreshNow();
            const auto f = dir.getChildFile (name);
            f.replaceWithText (juce::String::fromUTF8 (text.c_str()));
            drop (f);
            // the session was left in mode 8, on Grain, the Mod wheels tab open but folded, the grid 1/16
            const auto st = p.getDocument().rollState();
            check (clipBytes (p) == wantClip && view.getMode() == 8 && view.getSubLane() == 2 && view.getOpenTab() == ui::MainView::modsTab && view.isFolded()
                       && juce::exactlyEqual (view.getRoll().getGrid(), 0.25) && st.mode == 8 && st.selected.empty(),
                   fmt ("%s dropped: the save's notes, and the page as the session left it (mode %d, sub-lane %d, tab %d)", name, view.getMode(), view.getSubLane(),
                        view.getOpenTab()));
            check (view.getToastText().contains ("Imported the prototype save") && view.getSoundBanner().isVisible() && view.getSoundBanner().isLoadUsed()
                       && view.getSoundBanner().getBrowseButton().isVisible() && view.getSoundBanner().getText().contains ("Load the sound file you used"),
                   fmt ("\"%s\"; the line asks for the sound file", view.getToastText().toRawUTF8()));
            p.undo();
            p.waitForSounds();
        }

        // The button hands over what the clipboard holds; the same words go straight to importPrototype here, as a test
        // runner may have no clipboard.
        auto& tab = view.getSoundTab();
        check (tab.getPastePrototypeButton().getButtonText() == "Paste prototype save" && tab.onPastePrototype != nullptr, "the Sound tab has \"Paste prototype save\"");
        p.editClip ("Other", *model::loadClipPreset ("bloom"));
        const bool ok = view.importPrototype (juce::String::fromUTF8 (text.c_str()));
        p.waitForSounds();
        editor.refreshNow();
        check (ok && clipBytes (p) == wantClip, "pasted text gives the same clip");
        const auto now = clipBytes (p);
        check (! view.importPrototype ("some other text") && view.getToastText().startsWith ("That is not a StrandLock prototype save") && clipBytes (p) == now,
               fmt ("other text: \"%s\", nothing changes", view.getToastText().toRawUTF8()));

        const auto notes = dir.getChildFile ("shopping.txt");
        notes.replaceWithText ("milk, eggs");
        drop (notes);
        check (view.getToastText().contains ("shopping.txt") && view.getToastText().contains ("not a StrandLock prototype save") && clipBytes (p) == now
                   && p.getCurrentSound()->builtIn,
               "a text file that is no save says so and changes nothing");

        // A dropped sound file still loads as a sound, and the line about the old one goes.
        drop (writeTone (dir.getChildFile ("mine.wav")));
        check (! p.getCurrentSound()->builtIn && p.getCurrentSound()->name == "mine.wav" && ! view.getSoundBanner().isLoadUsed(), "a dropped .wav loads as the sound");

        // Presets dropped on the window load too (one copied from another computer).
        p.saveClipPreset ("dropped clip");
        p.saveSoundPreset ("dropped sound", StrandLockProcessor::PresetKeep::automatic);
        p.waitForPresetSaves();
        p.editClip ("Other", *model::loadClipPreset ("bloom"));
        p.loadStarterSound (sounds::StarterId::pluck);
        p.waitForSounds();
        drop (state::presetFile (state::PresetKind::clip, "dropped clip"));
        const bool clipBack = clipBytes (p) == now && p.getCurrentSound()->builtIn;
        drop (state::presetFile (state::PresetKind::sound, "dropped sound"));
        check (clipBack && p.getCurrentSound()->name == "mine.wav" && view.getToastText().startsWith ("dropped sound loaded"), "dropped .slclip and .slsound files load as presets");
    }
    settings.setTheme (state::Theme::dark);
    dir.deleteRecursively();
}
