// M8 W2 "presets" (PLUGIN-PLAN 4 M8's preset rows; 3 "User presets"; 7.10 decision 5). Every sound file is made at test
// time (none is committed), and the presets go to a folder of the test run's own.
//   - presetParameterList (state): the parameters a sound preset touches are docs/parameters.json's, id for id.
//   - soundPresetsLeaveTheClip (state): each of the 20 built-in sound presets changes 0 clip bytes and no other parameter,
//     sets what SLModel.applySoundPreset sets, and is one undo step.
//   - clipPresetsLeaveTheSound (state): each of the 18 built-in clip presets changes 0 parameters, and is one undo step.
//   - userPresetRoundTrip (state): a .slclip and a .slsound saved, loaded into another StrandLock and saved again are the
//     same files, byte for byte.
//   - presetCarriesItsSample (state): a .slsound of a 2 MB TestSignals WAV holds SAUD; with the original deleted and the
//     library off it renders bit for bit as before, with no banner; with Link only it holds none and the Locate banner
//     shows; with the library on that preset plays from the library; a damaged copy is not played (the control); a
//     starter-sound preset holds no SAUD.
//   - presetFilesAndNames (state): names Windows refuses, the list, replacing, removing, a file that is no preset.
//   - presetLoadsInOrder (state): a newer sound overtakes a preset still loading; a preset saved just before StrandLock
//     closes is written.
//   - presetKeepsBigSounds (songs): the 20-50 MB question (the whole file, just the Region, a link) and the Region rule
//     above 50 MB, as the project's embedding has them; the Region preset sounds as before with its file gone.

#include "SongRig.h"

#include "core/JsonLite.h"
#include "model/ClipCodec.h"
#include "model/Presets.h"
#include "state/PresetFiles.h"
#include "state/StateChunks.h"
#include "state/StateFormat.h"
#include "support/Check.h"
#include "support/FixtureJson.h"
#include "support/Harness.h"
#include "support/TestRegistry.h"
#include "support/TestSignals.h"

#include <array>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using state::Bytes;
    using state::PresetKind;
    using Keep = StrandLockProcessor::PresetKeep;
    using Plan = StrandLockProcessor::PresetSound;
    using Notice = StrandLockProcessor::SoundNotice::Kind;
    using Values = std::array<float, params::kNumParams>;

    Bytes fileBytes (const juce::File& f)
    {
        juce::MemoryBlock m;
        f.loadFileAsData (m);
        const auto* d = static_cast<const std::uint8_t*> (m.getData());
        return Bytes (d, d + m.getSize());
    }

    Bytes clipBytes (StrandLockProcessor& p) { return model::encodeClip (*p.getDocument().current()); }

    Values valuesOf (StrandLockProcessor& p)
    {
        Values v {};
        for (int i = 0; i < params::kNumParams; ++i)
            v[(std::size_t) i] = params::plainValueOf (p.getParam (i));
        return v;
    }

    bool sameBits (float a, float b) noexcept { return std::memcmp (&a, &b, sizeof a) == 0; }

    int differences (const Values& a, const Values& b)
    {
        int n = 0;
        for (std::size_t i = 0; i < a.size(); ++i)
            n += sameBits (a[i], b[i]) ? 0 : 1;
        return n;
    }

    std::string tagsOf (const Bytes& b)
    {
        std::string s;
        for (const auto& c : state::parseContainer (b.data(), b.size()).chunks)
            s += (s.empty() ? "" : " ") + state::tagName (c.tag);
        return s;
    }

    std::optional<Bytes> saudOf (const Bytes& b)
    {
        for (const auto& c : state::parseContainer (b.data(), b.size()).chunks)
            if (c.tag == state::kTagSaud && c.payload != nullptr)
                return Bytes (c.payload, c.payload + c.payloadLength);
        return std::nullopt;
    }

    state::SaudHeader headerOf (const std::optional<Bytes>& saud)
    {
        state::SaudView v;
        if (saud.has_value() && state::decodeSaud (saud->data(), saud->size(), v))
            return v.header;
        state::SaudHeader none;
        none.encoding = 255;
        return none;
    }

    juce::File soundFile (const char* name) { return state::presetFile (PresetKind::sound, name); }
    juce::File clipFile (const char* name) { return state::presetFile (PresetKind::clip, name); }

    /** Saves the sound as a preset and waits for the file. */
    bool saveSound (StrandLockProcessor& p, const char* name, Keep keep)
    {
        return p.saveSoundPreset (name, keep) && p.waitForPresetSaves (60000) && soundFile (name).existsAsFile();
    }

    bool loadSound (StrandLockProcessor& p, const juce::File& file)
    {
        const bool asked = p.loadSoundPresetFile (file) != 0;
        p.waitForSounds (60000);
        return asked;
    }

    bool said (StrandLockProcessor& p, const char* words)
    {
        bool found = false;
        for (const auto& r : p.takeSoundReports())
            found = found || r.message.find (words) != std::string::npos;
        return found;
    }

    /** Two seconds of the clip from bar 1 at 120 bpm, with a live chord on top. */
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

    /** Settings a sound preset does not touch, moved away from their defaults. */
    void moveOtherSettings (StrandLockProcessor& p)
    {
        songs::setPlain (p, params::P::pitch, 5.0f);
        songs::setPlain (p, params::P::vibRate, 8.25f);
        songs::setPlain (p, params::P::vibSync, 10.0f);
        songs::setPlain (p, params::P::toneOffset, -0.25f);
        songs::setPlain (p, params::P::glideTime, 1.5f);
        songs::setPlain (p, params::P::outGain, -3.0f);
        songs::setPlain (p, params::P::polyphony, 9.0f);
    }

    /** Settings it does touch. */
    void moveSoundSettings (StrandLockProcessor& p)
    {
        songs::setPlain (p, params::P::macro3, 0.8f);
        songs::setPlain (p, params::P::engine, 2.0f);
        songs::setPlain (p, params::P::motion, 3.0f);
        songs::setPlain (p, params::P::heads, 2.5f);
        songs::setPlain (p, params::P::spread, 0.61f);
        songs::setPlain (p, params::P::grainCloud, 87.5f);
        songs::setPlain (p, params::P::refreshMode, 2.0f);
        songs::setPlain (p, params::P::atEnd, 1.0f);
        songs::setPlain (p, params::P::loopXfade, 33.0f);
    }

    void writeTone (const juce::File& file, double hz, std::int64_t frames)
    {
        songs::writeWav16 (file, 1, 44100.0, frames, [hz] (std::int64_t start, int count, float* const* o)
        {
            for (int i = 0; i < count; ++i)
                o[0][i] = 0.3f * (float) std::sin (2.0 * 3.141592653589793 * hz * (double) (start + i) / 44100.0);
        });
    }
}

//==================================================================================================
SL_TEST ("state", presetParameterList)
{
    section ("The parameters a sound preset touches are docs/parameters.json's (touchedBy has \"soundPreset\"); a preset file adds the sound's root and cents");

    std::string bytes;
    core::JsonValue doc;
    const bool read = fixture::readText (options().repoRoot + "/docs/parameters.json", bytes) && core::parseJson (bytes, doc);
    int touched = 0, agree = 0, extra = 0;
    for (std::size_t i = 0; i < doc.size(); ++i)
    {
        bool want = false;
        const auto& by = doc[i]["touchedBy"];
        for (std::size_t k = 0; k < by.size(); ++k)
            want = want || by[k].asString() == "soundPreset";
        touched += want ? 1 : 0;
        agree += want == state::soundPresetTouches ((int) i) ? 1 : 0;
        if (state::soundPresetHolds ((int) i) && ! want)
            extra += doc[i]["id"].asString() == "rootNote" || doc[i]["id"].asString() == "rootCents" ? 1 : 100;
    }
    // 32 of the prototype's, and every parameter after bypass (M8.6).
    const int shape = params::kNumParams - 1 - params::index (params::P::bypass);
    check (read && doc.size() == (std::size_t) params::kNumParams && agree == params::kNumParams && shape == 12 && touched == 32 + shape,
           fmt ("%d of %d parameters agree; %d are a sound preset's", agree, params::kNumParams, touched));
    check (extra == 2, "a preset file holds rootNote and rootCents besides, and nothing else");
}

//==================================================================================================
SL_TEST ("state", soundPresetsLeaveTheClip)
{
    section ("Each of the 20 sound presets changes 0 clip bytes and no parameter but its own, as one undo step (plan 4 M8, U4)");

    int ran = 0, clipSame = 0, othersSame = 0, asPrototype = 0, oneStep = 0, undone = 0, moved = 0;
    for (const auto& preset : model::soundPresets())
    {
        StrandLockProcessor p;
        p.waitForSounds();
        moveOtherSettings (p);
        moveSoundSettings (p);
        p.pushUndoStep ("Setup", { params::P::pitch, params::P::vibRate, params::P::vibSync, params::P::toneOffset, params::P::glideTime, params::P::outGain,
                                   params::P::polyphony, params::P::macro3, params::P::engine, params::P::motion, params::P::heads, params::P::spread,
                                   params::P::grainCloud, params::P::refreshMode, params::P::atEnd, params::P::loopXfade });
        const auto clip = clipBytes (p);
        const auto clipPtr = p.getDocument().current();
        const auto before = valuesOf (p);
        const auto soundBefore = p.getSampleRef();
        const auto steps = p.historySize();
        const auto want = model::applySoundPreset (p.readInst(), preset.id);

        const bool asked = p.loadSoundPreset (preset.id) != 0;
        p.waitForSounds();
        const auto after = valuesOf (p);
        const auto got = p.readInst();
        ++ran;
        clipSame += asked && clipBytes (p) == clip && p.getDocument().current() == clipPtr ? 1 : 0;
        bool others = true;
        for (int i = 0; i < params::kNumParams; ++i)
            others = others && (state::soundPresetHolds (i) || sameBits (before[(std::size_t) i], after[(std::size_t) i]));
        othersSame += others ? 1 : 0;
        moved += differences (before, after);

        // What SLModel.applySoundPreset gives, through the parameters' floats (1.6 #12: compared as (double)(float) x).
        const auto f = [] (double x) { return (double) (float) x; };
        // The prototype's eight to the bit. StrandLock's own may lose a float's last digit on the way through the host's 0 to 1.
        const double slack = (std::size_t) ran <= model::kPrototypeSoundPresets ? 0.0 : 1e-6;
        const auto isFloatOf = [&f, slack] (double a, double b) { return std::abs (a - f (b)) <= slack * std::max (1.0, std::abs (b)); };
        const auto& w = want->inst;
        bool same = got.engine == w.engine && got.lock == w.lock && got.motion == w.motion && isFloatOf (got.speed, w.speed) && isFloatOf (got.heads, w.heads)
                 && isFloatOf (got.spread, w.spread) && isFloatOf (got.grainVoice, w.grainVoice) && isFloatOf (got.grainCloud, w.grainCloud) && isFloatOf (got.grainLock, w.grainLock)
                 && isFloatOf (got.spray, w.spray) && isFloatOf (got.drift, w.drift) && got.tape == w.tape && got.rev == w.rev && got.headTune == w.headTune
                 && got.jump == w.jump && got.refresh.mode == w.refresh.mode && isFloatOf (got.refresh.ms, w.refresh.ms) && got.refresh.rate == w.refresh.rate
                 && got.refresh.lockToBeat == w.refresh.lockToBeat && isFloatOf (got.refresh.skip, w.refresh.skip) && isFloatOf (got.region.start, w.region.start)
                 && isFloatOf (got.region.end, w.region.end) && got.region.atEnd == w.region.atEnd && isFloatOf (got.region.xfadeMs, w.region.xfadeMs)
                 && isFloatOf (got.root, 60.0) && isFloatOf (got.cents, 0.0);
        for (std::size_t m = 0; m < got.macros.size(); ++m)
            same = same && isFloatOf (got.macros[m], w.macros[m]);
        const auto sound = p.getCurrentSound();
        same = same && sound != nullptr && sound->builtIn && ! sound->missing && p.getSampleRef().starterId == preset.sound
            && sound->ref.starterId == preset.sound && p.isSoundPresetLoaded (preset.id);
        asPrototype += same ? 1 : 0;

        oneStep += p.historySize() == steps + 1 && p.undoLabel().value_or ("") == std::string ("Sound preset: ") + preset.name ? 1 : 0;
        p.undo();
        p.waitForSounds();
        undone += differences (valuesOf (p), before) == 0 && state::sameSound (p.getSampleRef(), soundBefore) && clipBytes (p) == clip ? 1 : 0;
    }
    check (ran == 20 && model::soundPresets().size() == 20, fmt ("%d sound presets loaded", ran));
    check (clipSame == 20, fmt ("%d of 20 change 0 clip bytes (the same clip version)", clipSame));
    check (othersSame == 20 && moved >= 20 * 5, fmt ("%d of 20 leave every other parameter as it was, bit for bit; their own moved %d values in all", othersSame, moved));
    check (asPrototype == 20, fmt ("%d of 20 give SLModel.applySoundPreset's settings and play their own starter at C3", asPrototype));
    check (oneStep == 20 && undone == 20, fmt ("%d of 20 are one undo step, and Undo brings every value and the sound back in %d of 20", oneStep, undone));
}

SL_TEST ("state", clipPresetsLeaveTheSound)
{
    section ("Each of the 18 clip presets changes 0 parameters and leaves the sound, as one undo step (plan 4 M8, U4)");

    StrandLockProcessor p;
    p.waitForSounds();
    moveOtherSettings (p);
    moveSoundSettings (p);
    auto start = model::newClip (3.0);
    start.notes.push_back (std::make_shared<const model::Note> (model::mkNote (60, 0, 1, "mine")));
    start.tieAcrossLoop = false;   // how the clip is played is not the preset's
    p.editClip ("Start", start);
    const auto before = valuesOf (p);
    const auto sound = state::encodeSmpl (p.getSampleRef());
    const auto inst = state::encodeInst (p.getInstState());
    const auto startBytes = clipBytes (p);

    int ran = 0, zero = 0, right = 0, oneStep = 0;
    for (const auto& preset : model::clipPresets())
    {
        const auto out = p.loadClipPreset (preset.id);
        ++ran;
        zero += differences (valuesOf (p), before) == 0 && state::encodeSmpl (p.getSampleRef()) == sound && state::encodeInst (p.getInstState()) == inst ? 1 : 0;
        auto want = *model::loadClipPreset (preset.id);
        want.tieAcrossLoop = false;
        right += out.accepted && ! out.refused && clipBytes (p) == model::encodeClip (want) ? 1 : 0;
        const bool step = p.undoLabel().value_or ("").rfind ("Clip preset: ", 0) == 0;
        p.undo();
        oneStep += step && clipBytes (p) == startBytes && p.undoLabel().value_or ("") == "Start" ? 1 : 0;   // one Undo is back at the start
    }
    check (ran == 18 && zero == 18, fmt ("%d of %d clip presets change 0 parameters, no INST field and not the sound", zero, ran));
    check (right == 18, fmt ("%d of 18 give SLModel's bars and notes, with the clip's own \"held over the loop end\" kept", right));
    check (oneStep == 18, fmt ("%d of 18 are one undo step, and Undo brings the notes back", oneStep));
    const auto bad = p.loadClipPreset ("no such preset");
    check (bad.refused && clipBytes (p) == startBytes && p.loadSoundPreset ("no such preset") == 0, "an unknown preset changes nothing");
}

//==================================================================================================
SL_TEST ("state", userPresetRoundTrip)
{
    section ("My presets: a .slclip and a .slsound saved, loaded in another StrandLock and saved again are the same files, byte for byte");

    // The clip, with settings of its own.
    StrandLockProcessor p;
    p.waitForSounds();
    auto clip = *model::loadClipPreset ("vowel-morph");
    clip.beatsPerBar = 3;
    clip.offsetBeats = 1.5;
    clip.loop = false;
    clip.tieAcrossLoop = false;
    p.editClip ("Edit", clip);
    check (p.saveClipPreset ("round trip clip"), "the clip saves");
    const auto clipSaved = fileBytes (clipFile ("round trip clip"));
    StrandLockProcessor q;
    q.waitForSounds();
    moveOtherSettings (q);
    const auto valuesBefore = valuesOf (q);
    const auto out = q.loadClipPresetFile (clipFile ("round trip clip"));
    check (out.accepted && clipBytes (q) == clipBytes (p) && differences (valuesOf (q), valuesBefore) == 0
               && q.undoLabel().value_or ("") == "My clip: round trip clip" && tagsOf (clipSaved) == "CLIP",
           "another StrandLock loads it: the same clip, its settings too, 0 parameters changed, one undo step; the file is one CLIP chunk");
    q.saveClipPreset ("round trip clip");
    check (fileBytes (clipFile ("round trip clip")) == clipSaved && clipSaved.size() > 100, fmt ("saved again it is the same file (%d bytes)", (int) clipSaved.size()));

    // A sound: a starter with every kind of setting moved.
    moveSoundSettings (p);
    moveOtherSettings (p);
    p.setRegionStep (0.1234567890123, 0.7654321098765, "Region");
    auto s = p.getInstState();
    s.seed = 41;
    p.setInstState (s);
    const bool saved = saveSound (p, "round trip sound", Keep::automatic);
    const auto soundSaved = fileBytes (soundFile ("round trip sound"));
    check (saved && tagsOf (soundSaved) == "PARM INST SMPL", fmt ("a starter-sound preset holds no SAUD (%s, %d bytes)", tagsOf (soundSaved).c_str(), (int) soundSaved.size()));

    StrandLockProcessor r;
    r.waitForSounds();
    r.loadStarterSound (sounds::StarterId::pad);
    r.waitForSounds();
    songs::setPlain (r, params::P::pitch, -7.0f);
    const auto steps = r.historySize();
    const auto rClip = clipBytes (r);
    loadSound (r, soundFile ("round trip sound"));
    const auto got = valuesOf (r), want = valuesOf (p);
    int same = 0, held = 0;
    for (int i = 0; i < params::kNumParams; ++i)
        if (state::soundPresetHolds (i))
        {
            ++held;
            same += sameBits (got[(std::size_t) i], want[(std::size_t) i]) ? 1 : 0;
        }
    check (held == 34 + params::kNumParams - 1 - params::index (params::P::bypass) && same == held && r.getInstState().seed == 41 && std::abs (r.currentRegion().first - 0.1234567890123) <= 0.0
               && std::abs (r.currentRegion().second - 0.7654321098765) <= 0.0,
           fmt ("loaded: %d of %d settings the same bits, the seed and the exact Region edges", same, held));
    check (juce::exactlyEqual (songs::plainOf (r, params::P::pitch), -7.0f) && clipBytes (r) == rClip && r.historySize() == steps + 1
               && r.undoLabel().value_or ("") == "My preset: round trip sound" && r.getSampleRef().starterId == "sawopen",
           "Pitch and the clip stay, the starter is the preset's, one undo step");
    saveSound (r, "round trip sound", Keep::automatic);
    check (fileBytes (soundFile ("round trip sound")) == soundSaved, "saved again from there it is the same file");
}

//==================================================================================================
SL_TEST ("state", presetCarriesItsSample)
{
    section ("A preset carries its sample (Kalan 2026-12-12): with the original deleted and the library off it renders bit for bit as before");

    const auto dir = songs::tempFolder ("preset-sample");
    const auto file = dir.getChildFile ("two voices.wav");
    const double sr = 44100.0;
    const auto left = signals::tone (110.0, 11.9, sr);
    signals::ToneOpts opts;
    opts.seed = 9;
    const auto right = signals::tone (165.0, 11.9, sr, opts);
    const bool written = songs::writeWav16 (file, 2, sr, (std::int64_t) left.size(), [&] (std::int64_t start, int count, float* const* o)
    {
        for (int i = 0; i < count; ++i)
        {
            o[0][i] = left[(std::size_t) (start + i)];
            o[1][i] = right[(std::size_t) (start + i)];
        }
    });
    const auto original = fileBytes (file);
    check (written && original.size() > 2000000 && original.size() < 2200000, fmt ("a TestSignals WAV of %d bytes, made now", (int) original.size()));

    StrandLockProcessor p;
    p.waitForSounds();
    p.loadSoundFile (file);
    p.waitForSounds (30000);
    songs::setPlain (p, params::P::rootNote, 45.0f);
    songs::setPlain (p, params::P::rootCents, 12.0f);
    songs::setPlain (p, params::P::engine, 0.0f);
    songs::setPlain (p, params::P::heads, 2.0f);
    p.setRegionStep (0.2, 0.7000001, "Region");
    check (p.getPresetPlan().sound == Plan::whole && saveSound (p, "carries", Keep::automatic) && said (p, "Saved \"carries\" with its sound (2.1 MB)"),
           "saved with no question; the toast says its sound is in it");
    const auto saved = fileBytes (soundFile ("carries"));
    const auto saud = saudOf (saved);
    state::SaudView v;
    const bool whole = saud.has_value() && state::decodeSaud (saud->data(), saud->size(), v) && v.header.encoding == state::kSaudOriginal
                    && v.header.byteLength == original.size() && std::memcmp (v.bytes, original.data(), original.size()) == 0;
    check (tagsOf (saved) == "PARM INST SMPL SAUD" && whole, fmt ("the file holds SAUD (%s): the WAV's own bytes", tagsOf (saved).c_str()));
    check (saveSound (p, "carries link", Keep::linkOnly) && said (p, "only names the sound file"), "Link only saves too, and the toast says to keep the file");
    const auto link = fileBytes (soundFile ("carries link"));
    check (tagsOf (link) == "PARM INST SMPL" && link.size() < 4096, fmt ("with Link only it holds no SAUD (%s, %d bytes)", tagsOf (link).c_str(), (int) link.size()));

    // Before the delete.
    harness::Rendered before;
    {
        StrandLockProcessor q;
        q.waitForSounds();
        loadSound (q, soundFile ("carries"));
        const auto sound = q.getCurrentSound();
        check (sound != nullptr && sound->source == doc::SoundSource::file && ! q.isLibraryOn(), "with the file there, the preset plays it (the library is off)");
        before = playIt (q);
    }
    const auto own = playIt (p);
    check (file.deleteFile() && ! file.existsAsFile(), "the original is deleted");

    StrandLockProcessor q;
    q.waitForSounds();
    const auto qClip = clipBytes (q);
    loadSound (q, soundFile ("carries"));
    const auto sound = q.getCurrentSound();
    check (sound != nullptr && ! sound->missing && sound->source == doc::SoundSource::embedded && q.getSoundNotice().kind == Notice::none
               && clipBytes (q) == qClip,
           "it loads from the preset's own copy, with no Locate banner, and the clip stays");
    check (juce::exactlyEqual (songs::plainOf (q, params::P::rootNote), 45.0f) && juce::exactlyEqual (songs::plainOf (q, params::P::rootCents), 12.0f),
           "at the root it was saved with");
    const auto after = playIt (q);
    check (loudest (before) > 0.01 && sameAudio (before, after) && sameAudio (own, after),
           fmt ("two seconds of the clip and a live chord are bit for bit what played before the delete, and what the StrandLock that saved it plays (peak %.3f)",
                loudest (before)));
    // The control: another Region gives another sound, so the comparison can fail.
    q.setRegionStep (0.3, 0.7000001, "Region");
    check (! sameAudio (before, playIt (q)), "negative control: the same preset with its Region moved does not compare equal");
    q.undo();
    saveSound (q, "carries", Keep::automatic);
    check (fileBytes (soundFile ("carries")) == saved, "saved again with the original gone, the preset is the same file, byte for byte");
    // The project keeps the preset's copy too.
    q.waitForEmbed();
    const auto project = songs::saveOf (q);
    StrandLockProcessor q2;
    q2.waitForSounds();
    songs::loadInto (q2, project);
    q2.waitForSounds (30000);
    check (q2.getCurrentSound() != nullptr && ! q2.getCurrentSound()->missing && q2.getSoundNotice().kind == Notice::none,
           "a project saved with it still plays when it is opened again");
    q.undo();
    q.waitForSounds();
    q.redo();
    q.waitForSounds (30000);
    check (q.getCurrentSound() != nullptr && ! q.getCurrentSound()->builtIn && ! q.getCurrentSound()->missing, "Undo and Redo bring the sound back from its copy");

    // Link only, with the original gone: the settings load, the banner shows.
    StrandLockProcessor r;
    r.waitForSounds();
    loadSound (r, soundFile ("carries link"));
    check (r.getSoundNotice().kind == Notice::locate && r.getCurrentSound()->missing && juce::exactlyEqual (songs::plainOf (r, params::P::heads), 2.0f)
               && r.undoLabel().value_or ("") == "My preset: carries link",
           "with Link only and the original gone, the settings load and the Locate banner shows");
    check (file.replaceWithData (original.data(), original.size()), "the file comes back");
    r.locateSound (file);
    r.waitForSounds (30000);
    check (r.getSoundNotice().kind == Notice::none && ! r.getCurrentSound()->missing, "Locate finds it");
    // The library comes before Locate for a preset too (plan 3: the path, the library, the preset's own copy, Locate). The library
    // holds the sound's copy, the original goes, and the link-only preset plays from it with nothing asked.
    {
        StrandLockProcessor k;
        k.waitForSounds();
        const auto shelf = dir.getChildFile ("library");
        k.getSampleManager().setLibraryFolder (shelf);
        k.setLibraryOn (true);
        k.loadSoundFile (file);
        k.waitForSounds (30000);
        k.waitForAnalysis (60000);   // the library copy is a job on the worker
        const bool copied = k.getSampleManager().libraryFileFor (k.getSampleRef().file).existsAsFile();
        file.deleteFile();
        StrandLockProcessor l;
        l.waitForSounds();
        l.getSampleManager().setLibraryFolder (shelf);
        l.setLibraryOn (true);
        loadSound (l, soundFile ("carries link"));
        const auto got = l.getCurrentSound();
        const bool library = got != nullptr && ! got->missing && got->source == doc::SoundSource::library && l.getSoundNotice().kind == Notice::none;
        check (copied && library && sameAudio (before, playIt (l)), "Link only, the original gone, the library on: it loads from the library, sounds the same bit for bit, and no banner asks");
        l.setLibraryOn (false);
        k.setLibraryOn (false);
    }

    // The control: a copy with one byte changed is not the sound, so it is refused.
    auto damaged = saved;
    const auto parsed = state::parseContainer (saved.data(), saved.size());
    for (const auto& c : parsed.chunks)
        if (c.tag == state::kTagSaud)
            damaged[(std::size_t) (c.payload - saved.data()) + 6000] = (std::uint8_t) (c.payload[6000] ^ 0x01);
    const auto bad = soundFile ("carries damaged");
    bad.replaceWithData (damaged.data(), damaged.size());
    StrandLockProcessor t;
    t.waitForSounds();
    loadSound (t, bad);
    check (t.getSoundNotice().kind == Notice::locate, "negative control: a damaged copy is not played; the Locate banner shows");

    // A starter's preset holds none, whatever was asked.
    StrandLockProcessor u;
    u.waitForSounds();
    check (u.getPresetPlan().sound == Plan::builtIn && saveSound (u, "starter", Keep::wholeFile)
               && tagsOf (fileBytes (soundFile ("starter"))) == "PARM INST SMPL",
           "a starter-sound preset holds no SAUD");
    dir.deleteRecursively();
}

//==================================================================================================
SL_TEST ("state", presetFilesAndNames)
{
    section ("Preset files: legal names, the list, replacing, removing, and a file that is no preset");

    check (state::legalPresetName ("  a/b:c*?\"<>|\\ ") == "abc" && state::legalPresetName ("...hidden.. ") == "hidden" && state::legalPresetName (" . ").isEmpty()
               && state::legalPresetName ("con") == "My con" && state::legalPresetName ("Lpt1.x") == "My Lpt1.x" && state::legalPresetName ("Contra") == "Contra"
               && state::legalPresetName (juce::String::repeatedString ("x", 90)).length() == state::kMaxPresetName,
           "characters and names Windows refuses are taken out or changed; at most 40 characters");

    StrandLockProcessor p;
    p.waitForSounds();
    p.takeSoundReports();
    check (! p.saveSoundPreset (" ?? ", Keep::automatic) && ! p.saveClipPreset ("..."), "a name with nothing left saves nothing");
    check (saveSound (p, "listed 10", Keep::automatic) && saveSound (p, "listed 9", Keep::automatic) && p.saveClipPreset ("listed clip"), "three presets saved");
    const auto namesOf = [] (PresetKind k)
    {
        juce::StringArray names;
        for (const auto& e : state::listPresets (k))
            if (e.name.startsWith ("listed"))
                names.add (e.name);
        return names.joinIntoString (",");
    };
    check (namesOf (PresetKind::sound) == "listed 9,listed 10" && namesOf (PresetKind::clip) == "listed clip",
           fmt ("sounds and clips are listed apart, in reading order (%s; %s)", namesOf (PresetKind::sound).toRawUTF8(), namesOf (PresetKind::clip).toRawUTF8()));
    p.takeSoundReports();
    songs::setPlain (p, params::P::heads, 3.0f);
    const auto first = fileBytes (soundFile ("listed 9"));
    check (saveSound (p, "listed 9", Keep::automatic) && said (p, "Replaced \"listed 9\"") && fileBytes (soundFile ("listed 9")) != first,
           "the same name again replaces it, and the toast says so");
    check (p.removePreset (soundFile ("listed 9")) && ! soundFile ("listed 9").existsAsFile() && soundFile ("listed 10").existsAsFile(), "removing takes that one away");

    // Files that are no presets change nothing.
    const auto junk = soundFile ("listed junk");
    junk.replaceWithText ("this is not a preset");
    const auto junkClip = clipFile ("listed junk");
    junkClip.replaceWithText ("nor is this");
    const auto values = valuesOf (p);
    const auto clip = clipBytes (p);
    const auto steps = p.historySize();
    const auto sound = p.getCurrentSound();
    p.takeSoundReports();
    loadSound (p, junk);
    const auto out = p.loadClipPresetFile (junkClip);
    check (said (p, "Could not read the preset \"listed junk\"") && out.refused && ! out.message.empty() && differences (values, valuesOf (p)) == 0
               && clipBytes (p) == clip && p.historySize() == steps && p.getCurrentSound() == sound,
           "a file that is no preset changes nothing, and a toast says so");

    // Every cut of a good one, and seeded damage: no crash, and a load that gives settings gives legal ones.
    const auto good = fileBytes (soundFile ("listed 10"));
    int read = 0;
    for (std::size_t n = 0; n < good.size(); ++n)
    {
        const Bytes cut (good.begin(), good.begin() + (std::ptrdiff_t) n);
        read += state::decodeSoundPreset (cut.data(), cut.size()).has_value() ? 1 : 0;
    }
    check (good.size() > 300 && read == 0 && state::decodeSoundPreset (good.data(), good.size()).has_value(),
           fmt ("%d cut files are all refused, the whole one is read", (int) good.size()));
    songs::Noise noise (77);
    int kept = 0;
    for (int k = 0; k < 2000; ++k)
    {
        auto b = good;
        const auto at = (std::size_t) ((double) (noise.next() * 0.5f + 0.5f) * (double) (b.size() - 1));
        b[at] = (std::uint8_t) (b[at] ^ (1u << (unsigned) (k % 8)));
        kept += state::decodeSoundPreset (b.data(), b.size()).has_value() ? 1 : 0;
    }
    check (kept < 2000, fmt ("2000 files with one bit changed: read without a crash (%d still had a sound to name)", kept));
}

SL_TEST ("state", presetLoadsInOrder)
{
    section ("Presets and the other loads: the newest wins, and a preset saved just before StrandLock closes is written");

    StrandLockProcessor p;
    p.waitForSounds();
    songs::setPlain (p, params::P::heads, 4.0f);
    check (saveSound (p, "order", Keep::automatic), "a preset with 4 heads");
    songs::setPlain (p, params::P::heads, 1.0f);
    const auto steps = p.historySize();
    p.getSampleManager().setHeld (true);
    p.loadSoundPresetFile (soundFile ("order"));
    p.loadSoundPreset ("pad-drift");
    p.loadStarterSound (sounds::StarterId::beat);
    p.getSampleManager().setHeld (false);
    p.waitForSounds();
    check (p.getSampleRef().starterId == "beat" && juce::exactlyEqual (songs::plainOf (p, params::P::heads), 1.0f) && p.historySize() == steps + 1
               && p.undoLabel().value_or ("").rfind ("Sound: ", 0) == 0,
           "two presets overtaken by a starter picked after them leave nothing behind: its sound, no preset setting, one undo step");
    p.loadSoundPreset ("beat-scatter");
    p.loadSoundPresetFile (soundFile ("order"));
    p.waitForSounds();
    check (juce::exactlyEqual (songs::plainOf (p, params::P::heads), 4.0f) && p.isSoundPresetLoaded ("mine:order") && ! p.isSoundPresetLoaded ("beat-scatter"),
           "the person's preset, asked for last, is the one that loads");

    {
        StrandLockProcessor q;
        q.waitForSounds();
        q.getSampleManager().setHeld (true);   // the worker does not reach the save before the end
        q.saveSoundPreset ("saved at the end", Keep::automatic);
        check (! soundFile ("saved at the end").existsAsFile(), "the save is still waiting when StrandLock closes");
    }
    check (state::decodeSoundPreset (fileBytes (soundFile ("saved at the end")).data(), fileBytes (soundFile ("saved at the end")).size()).has_value(),
           "it is written all the same");
}

//==================================================================================================
SL_TEST ("songs", presetKeepsBigSounds)
{
    section ("A preset of a 20-50 MB file asks (the whole file, just the Region, a link); above 50 MB it holds the Region (plan 3)");

    const auto dir = songs::tempFolder ("preset-big");
    const auto big = dir.getChildFile ("big song.wav");
    writeTone (big, 110.0, 240 * 44100);   // 21.2 MB
    const auto bigBytes = big.getSize();
    StrandLockProcessor p;
    p.waitForSounds();
    p.loadSoundFile (big);
    p.waitForSounds (60000);
    p.setRegionStep (100.0 / 240.0, 104.0 / 240.0, "Region");
    const auto plan = p.getPresetPlan();
    check (plan.sound == Plan::ask && plan.bytes == (std::uint64_t) bigBytes, fmt ("a %.1f MB file: the box has to ask", (double) bigBytes / 1.0e6));
    check (! p.saveSoundPreset ("big whole", Keep::automatic) && p.waitForPresetSaves() && ! soundFile ("big whole").existsAsFile(),
           "without an answer nothing is saved");
    check (saveSound (p, "big whole", Keep::wholeFile) && saveSound (p, "big region", Keep::region) && saveSound (p, "big link", Keep::linkOnly), "each answer saves");

    const auto whole = saudOf (fileBytes (soundFile ("big whole")));
    const auto region = saudOf (fileBytes (soundFile ("big region")));
    const auto hw = headerOf (whole), hr = headerOf (region);
    check (hw.encoding == state::kSaudOriginal && hw.byteLength == (std::uint64_t) bigBytes, "Yes: the whole file's bytes");
    check (hr.encoding == state::kSaudFlac24 && hr.excerptStartFrame == 99u * 44100u && hr.excerptFrames == 6u * 44100u,
           fmt ("Just the Region: frames %llu + %llu, the Region (100 s to 104 s) and 1 s either side", (unsigned long long) hr.excerptStartFrame,
                (unsigned long long) hr.excerptFrames));
    check (! saudOf (fileBytes (soundFile ("big link"))).has_value(), "Link only: none");
    check (p.getSoundNotice().kind == Notice::question, "the project's own question is still its own: a preset's answer does not answer it");

    const auto regionSaved = fileBytes (soundFile ("big region"));
    // What another Region plays now, on Tape, to compare once the file is gone. (120 s to 124 s: its edges are the same frames as
    // fractions of the file and of the part kept. At 100 s to 104 s rounding makes the loop one frame, 0.02 ms, longer.)
    songs::setPlain (p, params::P::engine, 0.0f);
    p.setRegionStep (0.5, 124.0 / 240.0, "Region");
    const auto partBefore = playIt (p);
    check (saveSound (p, "big part", Keep::region), "a Region preset of 120 s to 124 s, on Tape");
    const auto wholeSaved = fileBytes (soundFile ("big whole"));
    big.deleteFile();
    {
        StrandLockProcessor q;
        q.waitForSounds();
        loadSound (q, soundFile ("big whole"));
        const auto s = q.getCurrentSound();
        check (s != nullptr && ! s->missing && s->frames == 240 * 44100 && q.getSoundNotice().kind == Notice::none,
               "the whole-file preset plays with the original gone, and its answer comes with it (no second question)");
        check (q.getPresetPlan().sound == Plan::ask && saveSound (q, "big whole", Keep::wholeFile) && fileBytes (soundFile ("big whole")) == wholeSaved,
               "saved again with the same answer it is the same file");
    }
    {
        StrandLockProcessor q;
        q.waitForSounds();
        loadSound (q, soundFile ("big region"));
        const auto s = q.getCurrentSound();
        check (s != nullptr && ! s->missing && s->source == doc::SoundSource::excerpt && q.getSoundNotice().kind == Notice::partKept
                   && std::abs (q.currentRegion().first - 100.0 / 240.0) <= 0.0,
               "the Region preset plays its part, the line says only part was kept, and the Region is where it was");
        check (q.getPresetPlan().sound == Plan::kept && saveSound (q, "big region", Keep::automatic), "saving it again keeps that part as it is, with no question");
        const auto again = saudOf (fileBytes (soundFile ("big region")));
        check (again.has_value() && again == saudOf (regionSaved), "the same part, byte for byte");
    }
    {
        StrandLockProcessor q;
        q.waitForSounds();
        loadSound (q, soundFile ("big part"));
        const auto s = q.getCurrentSound();
        // The file plays as 16-bit samples (it is over 3 minutes) and the part as floats, so notes far up, which read a filtered
        // copy of the sound (M7), may differ by its rounding.
        const double apart = harness::maxDifference (partBefore, playIt (q));
        q.setRegionStep (0.5 + 0.001 / 240.0, 124.0 / 240.0, "Region");
        const double moved = harness::maxDifference (partBefore, playIt (q));
        check (s != nullptr && s->source == doc::SoundSource::excerpt && loudest (partBefore) > 0.01 && apart <= 1e-4,
               fmt ("two seconds of a Region preset sound as they did before the file was deleted (largest difference %.2e, peak %.3f)", apart, loudest (partBefore)));
        check (moved > 1e-3, fmt ("negative control: its Region moved by 1 ms is %.3f apart", moved));
    }
    {
        StrandLockProcessor q;
        q.waitForSounds();
        loadSound (q, soundFile ("big link"));
        check (q.getSoundNotice().kind == Notice::locate, "the link's file is gone: the Locate banner");
    }

    // Above 50 MB: the Region, never over 50 MB, with no question.
    const auto huge = dir.getChildFile ("huge noise.wav");
    songs::Noise noise (5);
    songs::writeWav16 (huge, 2, 48000.0, 13'008'000, [&noise] (std::int64_t, int count, float* const* o)
    {
        for (int i = 0; i < count; ++i)
        {
            o[0][i] = 0.9f * noise.next();
            o[1][i] = 0.9f * noise.next();
        }
    });
    StrandLockProcessor h;
    h.waitForSounds();
    h.loadSoundFile (huge);
    h.waitForSounds (120000);
    h.useWholeFile();
    h.takeSoundReports();
    check (h.getPresetPlan().sound == Plan::region && saveSound (h, "huge", Keep::automatic) && ! saudOf (fileBytes (soundFile ("huge"))).has_value()
               && said (h, "without its sound: this Region is too long to keep"),
           fmt ("a %.1f MB file with the whole of it as the Region: too long, so the preset holds none and the toast says so", (double) huge.getSize() / 1.0e6));
    h.setRegionStep (0.5, 0.5 + 2.0 / 271.0, "Region");
    check (saveSound (h, "huge", Keep::automatic) && headerOf (saudOf (fileBytes (soundFile ("huge")))).encoding == state::kSaudFlac24,
           "a 2 s Region of it is kept (the control)");
    dir.deleteRecursively();
}
