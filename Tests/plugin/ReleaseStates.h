#pragma once

// What version 1.0 saves (PLUGIN-PLAN 7.13 decision 6): six files, how each is made, and what each one plays. The writers
// (--write-state-fixtures) and the test (test_release_states.cpp) share it.
//
//   v1_0_defaults    a project as a new StrandLock saves it
//   v1_0_everything  every parameter off its default (but Bypass, which no project holds), an own sound kept inside, 16 patterns
//                    on Triggered, every lane and generator drawn, both wheels, key, scale, live template, the window
//   v1_0_linked      a project that only names its sound file
//   v1_0_sound, v1_0_clip, v1_0_kit   a .slsound, a .slclip and a .slkit
//
// These recipes are frozen with the release: they say what the committed files hold. A version that adds parameters or lanes
// leaves kRecipeParams and kRecipeLanes at 1.0's numbers (write the numbers in then): what it adds must load at its default.

#include "PluginProcessor.h"
#include "SongRig.h"
#include "core/Lanes.h"
#include "core/Rates.h"
#include "model/Bank.h"
#include "model/Clip.h"
#include "model/Normalize.h"
#include "params/ParamIds.h"
#include "params/ParameterLayout.h"
#include "state/PresetFiles.h"
#include "support/Harness.h"
#include "support/TestSignals.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace sl::test::v1_0
{
    inline constexpr int kRecipeParams = params::kNumParams;   // after 1.0: 1.0's number
    inline constexpr int kRecipeLanes = core::kNumLanes;       // after 1.0: 1.0's number
    static_assert (kRecipeParams <= params::kNumParams && kRecipeLanes <= core::kNumLanes);

    enum class File : int { defaults, everything, linked, sound, clip, kit };
    inline constexpr int kNumFiles = 6;
    inline constexpr const char* kNames[kNumFiles] = { "v1_0_defaults", "v1_0_everything", "v1_0_linked", "v1_0_sound", "v1_0_clip", "v1_0_kit" };

    /** What each file plays (hashOf (play (...))), for Windows and for Linux: the two maths libraries round differently. The test
        prints them. */
    inline constexpr const char* kPlayed[kNumFiles][2] = {
        { "af43a242", "85b56391" },   // defaults
        { "b7dc53f3", "b7dc53f3" },   // everything
        { "fdec441a", "fdec441a" },   // linked
        { "eeaaa354", "eeaaa354" },   // sound
        { "cbb6eddb", "0e529f1a" },   // clip
        { "b7dc53f3", "b7dc53f3" },   // kit
    };

    constexpr const char* nameOf (File f) noexcept { return kNames[static_cast<int> (f)]; }

    //==============================================================================================
    /** The sound: half a second of 16-bit stereo at 44.1 kHz, two falling saws. Whole numbers only, so every platform writes
        the same bytes (a project finds its file again by its SHA-256). */
    inline std::vector<std::uint8_t> soundBytes()
    {
        constexpr std::int64_t frames = 22050;
        std::vector<std::uint8_t> b;
        const auto text = [&b] (const char* s) { for (; *s != 0; ++s) b.push_back ((std::uint8_t) *s); };
        const auto number = [&b] (std::uint32_t v, int bytes) { for (int i = 0; i < bytes; ++i) b.push_back ((std::uint8_t) ((v >> (8 * i)) & 0xffu)); };
        text ("RIFF");
        number ((std::uint32_t) (36 + frames * 4), 4);
        text ("WAVEfmt ");
        number (16, 4);
        number (1, 2);
        number (2, 2);
        number (44100, 4);
        number (44100 * 4, 4);
        number (4, 2);
        number (16, 2);
        text ("data");
        number ((std::uint32_t) (frames * 4), 4);
        for (std::int64_t i = 0; i < frames; ++i)
            for (const std::int64_t period : { (std::int64_t) 200, (std::int64_t) 150 })
            {
                const std::int64_t saw = (i % period) * 24000 / period - 12000;      // -12000 .. 11999
                const std::int64_t v = saw * (2 * frames - i) / (2 * frames);         // down to half its level
                number ((std::uint32_t) (std::uint16_t) (std::int16_t) v, 2);
            }
        return b;
    }

    /** Writes the sound into a folder of its own. */
    inline juce::File makeSoundFile (const char* folder)
    {
        const auto file = songs::tempFolder (folder).getChildFile ("release sound.wav");
        const auto bytes = soundBytes();
        file.replaceWithData (bytes.data(), bytes.size());
        return file;
    }

    /** The value a parameter has in "everything": a quarter of the way to its farther end, the other position of a switch, the
        next choice of a list. Never the default. */
    inline float movedValue (int i)
    {
        const auto& s = params::kParams[i];
        switch (s.kind)
        {
            case params::Kind::toggle: return 1.0f - s.def;
            case params::Kind::choice: return (float) (((int) s.def + 1) % s.numChoices);
            case params::Kind::whole:
            case params::Kind::real: break;
        }
        const float up = s.max - s.def, down = s.def - s.min;
        const float to = up >= down ? s.def + 0.25f * up : s.def - 0.25f * down;
        return s.kind == params::Kind::whole ? (float) std::lround (to) : to;
    }

    /** Four notes with every lane drawn, every node shape, a generator, own sample settings, and a slide. pattern: 0 .. 15. */
    inline model::Clip drawnClip (int pattern)
    {
        model::Clip c;
        c.bars = 1 + pattern % 4;
        c.beatsPerBar = pattern % 3 == 2 ? 3 : 4;
        c.offsetBeats = 0.5 * (pattern % 5);
        c.loop = pattern % 7 != 6;
        c.tieAcrossLoop = pattern % 2 == 0;
        const auto idOf = [pattern] (int i) { return "v1-" + std::to_string (pattern) + "-" + std::to_string (i); };
        for (int i = 0; i < 4; ++i)
        {
            const int mix = pattern + i;
            auto n = model::mkNote (41.0 + (pattern * 5 + i * 7) % 24, 0.75 * i, i == 3 ? 0.5 : 1.25, idOf (i));
            n.vel = 0.5 + 0.1 * i;
            if (i == 0)
                n.glideTo = idOf (1);
            if (i == 1)
                n.glide = 0.375;
            n.gc = 0.25 * (i - 1);
            for (int lane = 0; lane < kRecipeLanes; ++lane)
            {
                const auto value = [&] (int node) { return 0.2 + 0.05 * ((pattern * 3 + i * 5 + lane * 7 + node * 4) % 13); };   // 0.2 .. 0.8
                const auto shape = static_cast<model::NodeShape> ((lane + mix) % model::kNumNodeShapes);
                const double bend = shape == model::NodeShape::bend ? 0.5 : 0.0;
                n.c[(std::size_t) lane] = { model::mkNode (0.0, value (0), shape, bend), model::mkNode (0.375, value (1), shape, bend), model::mkNode (1.0, value (2)) };
            }
            model::Gen g;
            g.kind = mix % 3 == 2 ? model::GenKind::random : model::GenKind::pattern;
            g.shape = static_cast<model::GenShape> (mix % 7);
            g.rate = static_cast<core::RateId> ((pattern * 2 + i) % core::kNumRates);
            g.d0 = 0.125;
            g.d1 = 0.375;
            g.warp = mix % 2 == 0 ? 0.5 : 0.0;
            g.lockToBeat = mix % 2 != 0;
            g.amount = 0.75;
            g.smooth = 0.25;
            g.perNote = i % 2 == 0 ? model::PerNote::different : model::PerNote::same;
            g.seed = 100 + pattern;
            g.invert = i == 2;
            g.key = i == 1 ? "shared" : "";
            n.gen[(std::size_t) ((pattern + i * 5) % kRecipeLanes)] = g;
            if (i > 0)
            {
                n.sample.motion = static_cast<core::Motion> (mix % 6);
                n.sample.travel = i == 2 ? model::TravelKind::path : model::TravelKind::speed;
                n.sample.start.mode = static_cast<model::StartMode> (mix % 4);
                n.sample.start.pos = 0.25;
                n.sample.start.range = 0.5;
                n.sample.start.seed = 3 + pattern;
                n.sample.tape = mix % 2 == 0;
                n.sample.rev = mix % 3 == 0;
                n.sample.jump = static_cast<core::RateId> (mix % core::kNumRates);
                n.sample.engine = static_cast<core::Engine> (mix % 3);
                n.sample.lock = mix % 4 == 1;
                n.sample.restart = i == 3;
            }
            c.notes.push_back (std::make_shared<const model::Note> (std::move (n)));
        }
        return model::normalizeClip (c);
    }

    inline constexpr int kSelected = 4, kZone = 12;
    inline constexpr double kRegionStart = 0.2500000001234, kRegionEnd = 0.7500000004321;   // movedValue's quarters, and a little that only a double holds

    /** All 16 patterns, named, on Triggered and Locked to the song, from C-1 up. */
    inline model::Bank fullBank()
    {
        model::Bank b;
        for (int i = 0; i < model::kBankSlots; ++i)
            b.slots[(std::size_t) i] = { i == 7 ? std::string ("Pr\xc3\xa9lude") : "Pattern of 1.0, " + std::to_string (i + 1),
                                         std::make_shared<const model::Clip> (drawnClip (i)) };
        b.play = 1;
        b.start = 1;
        b.triggerZoneStart = (std::uint8_t) kZone;
        return b;
    }

    /** Makes p what file f holds. sound: a file from makeSoundFile (defaults and clip do not use it). */
    inline void make (File f, StrandLockProcessor& p, const juce::File& sound)
    {
        p.waitForSounds();
        if (f == File::defaults)
            return;
        if (f == File::clip)
        {
            p.getDocument().replaceBank (model::bankOf (std::make_shared<const model::Clip> (drawnClip (kSelected))), 0);
            return;
        }

        if (f == File::linked)
            p.setKeepInProject (false);
        p.loadSoundFile (sound);
        p.waitForSounds (30000);
        p.waitForAnalysis();
        const bool all = f == File::everything || f == File::kit;
        // The Region comes after them, by its own step: that one keeps the exact edges, which a parameter cannot hold.
        const auto isRegion = [] (int i) { return i == params::index (params::P::regionStart) || i == params::index (params::P::regionEnd); };
        for (int i = 0; i < kRecipeParams; ++i)
            if (i != params::index (params::P::bypass) && ! isRegion (i) && (all || (f == File::sound && state::soundPresetHolds (i)) || i == params::index (params::P::rootNote)))
                songs::setPlain (p, static_cast<params::P> (i), movedValue (i));
        if (f != File::linked)
            p.setRegionStep (kRegionStart, kRegionEnd, "Region");
        if (all)
        {
            p.getDocument().replaceBank (fullBank(), kSelected);
            auto s = p.getInstState();
            s.seed = 41;
            s.key = 9;
            s.scale = "Minor";
            s.scaleLock = 1;
            s.mod1Target = "formant";
            s.mod1Cc = 21;
            s.mod2Target = "hollow";
            s.mod2Cc = 22;
            s.liveTemplate = p.getDocument().current()->notes[2]->id;
            p.setInstState (s);
        }
        if (f == File::everything)
        {
            auto u = p.getUiState();
            u.theme = 1;
            u.uiScalePercent = 125;
            u.logicalWidth = 1300;
            u.logicalHeight = 800;
            u.mode = 5;
            u.subLane = "grain";
            u.tab = "macros";
            u.folded = 1;
            u.zoomH = 2.0f;
            u.zoomV = 1.5f;
            u.scrollBeat = 1.25;
            u.scrollRow = 40.0f;
            u.gridBeats = 0.5f;
            u.scope = 1;
            u.copyMask = 0x555;   // every other lane; Drive's bit says the opposite of the first ten
            u.stripViewA = 0.125;
            u.stripViewB = 0.875;
            p.setUiState (u);
        }
        p.waitForEmbed (30000);
    }

    inline state::PresetKind presetKindOf (File f) noexcept
    {
        return f == File::sound ? state::PresetKind::sound : f == File::clip ? state::PresetKind::clip : state::PresetKind::kit;
    }

    constexpr bool isProject (File f) noexcept { return f == File::defaults || f == File::everything || f == File::linked; }

    /** Saves p as file f's kind, the way a person does (a preset goes through its file). Empty when it could not. */
    inline juce::MemoryBlock save (File f, StrandLockProcessor& p, const char* presetName)
    {
        juce::MemoryBlock m;
        if (isProject (f))
        {
            p.getStateInformation (m);
            return m;
        }
        using Keep = StrandLockProcessor::PresetKeep;
        const bool asked = f == File::sound ? p.saveSoundPreset (presetName, Keep::automatic)
                         : f == File::kit   ? p.saveKit (presetName, Keep::automatic)
                                            : p.saveClipPreset (presetName);
        if (asked && p.waitForPresetSaves (60000))
            state::presetFile (presetKindOf (f), presetName).loadFileAsData (m);
        return m;
    }

    /** Loads a file's bytes into a new StrandLock, the way Cubase or a person does. */
    inline bool load (File f, StrandLockProcessor& p, const juce::MemoryBlock& bytes)
    {
        p.waitForSounds();
        if (isProject (f))
        {
            p.setStateInformation (bytes.getData(), (int) bytes.getSize());
            return p.waitForSounds (30000);
        }
        const auto file = songs::tempFolder ("release-preset").getChildFile (juce::String (nameOf (f)) + state::presetExtension (presetKindOf (f)));
        if (! file.replaceWithData (bytes.getData(), bytes.getSize()))
            return false;
        const bool asked = f == File::sound ? p.loadSoundPresetFile (file) != 0
                         : f == File::kit   ? p.loadKitFile (file) != 0
                                            : ! p.loadClipPresetFile (file).refused;
        return p.waitForSounds (30000) && asked;
    }

    /** Four seconds at 126 bpm with Cubase playing: two patterns by their trigger notes (keys, where the patterns follow the song),
        a live chord on the pedal, both wheels and the bend, and the last second let go. chord false: the patterns alone. */
    inline harness::Rendered play (StrandLockProcessor& p, bool chord = true)
    {
        p.waitForSounds();
        p.waitForSnapshot();
        harness::FakePlayHead head;
        head.info.setBpm (126.0);
        head.info.setIsPlaying (true);
        p.setPlayHead (&head);
        constexpr double rate = 48000.0;
        const auto at = [] (double seconds) { return (juce::int64) (seconds * rate); };
        std::vector<harness::MidiEvent> events { harness::noteOn (at (0.1), kZone + kSelected, 100), harness::noteOff (at (1.5), kZone + kSelected),
                                                 harness::noteOn (at (1.5) + 7, kZone + 9, 90), harness::noteOff (at (3.0), kZone + 9),
                                                 harness::controller (at (0.6), 21, 90), harness::controller (at (0.6), 1, 90),
                                                 harness::controller (at (0.9), 64, 127), harness::controller (at (1.2), 22, 60),
                                                 harness::pitchBend (at (1.4), 12000), harness::controller (at (2.8), 64, 0) };
        for (const int note : { 60, 67, 76 })
        {
            if (! chord)
                break;
            events.push_back (harness::noteOn (at (0.2) + note, note, 100));
            events.push_back (harness::noteOff (at (2.5), note));
        }
        auto out = harness::render (p, rate, at (4.0), harness::cycledBlocks ({ 512, 256, 480, 33, 512 }), events, 512,
                                    [&] (juce::int64 start, int) { head.info.setPpqPosition ((double) start / rate * 2.1); });
        p.setPlayHead (nullptr);
        p.releaseResources();
        return out;
    }

    inline std::string hashOf (const harness::Rendered& r) { return signals::hex8 (signals::fnvF32 ({ r.left, r.right })); }

    /** What the writer puts into the file: made and saved now. */
    inline juce::MemoryBlock write (File f)
    {
        const auto sound = makeSoundFile ("release-writer");
        juce::MemoryBlock bytes;
        {
            StrandLockProcessor p;
            make (f, p, sound);
            bytes = save (f, p, nameOf (f));
        }
        sound.getParentDirectory().deleteRecursively();
        return bytes;
    }
}
