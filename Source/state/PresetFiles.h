#pragma once

// The person's own presets (M8 W2; PLUGIN-PLAN 3 "User presets", 7.10 decision 5): files in
// Documents\StrandLock\Presets, listed under "My presets" in the two preset menus (U4: sounds and clips stay apart).
//
//   <name>.slsound   a StrandLock container (state/StateFormat) with PARM (only the parameters a sound preset touches,
//                    and the sound's own root and cents), INST (the seed and the exact Region edges; its other fields
//                    are the defaults and are not read), SMPL (the sound) and SAUD (the sound's audio, when it is kept).
//   <name>.slclip    a container with one CLIP chunk (from M8.5 a pattern, and a pattern is a clip).
//   <name>.slkit     (M8.5) the whole instrument: PARM (every parameter but bypass), INST, SMPL, SAUD as a .slsound has it, CLIP
//                    and CLPS (always there: every pattern, and how Cubase plays them).
//
// A preset holds no clip in a .slsound and no sound in a .slclip. What a newer version adds (more chunks, more fields)
// is skipped. Nothing here runs on the audio thread. The worker (doc/SampleManager) writes and reads a .slsound, as it
// can hold 50 MB of sound; a .slclip is small.

#include "StateChunks.h"
#include "StateFormat.h"

#include "model/Bank.h"
#include "model/Clip.h"

#include <juce_core/juce_core.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace sl::state
{
    enum class PresetKind : std::uint8_t { sound, clip, kit };

    /** True for the parameters a sound preset sets (docs/parameters.json: touchedBy has "soundPreset"): the macros, the
        engine and Sample settings, Refresh, the Region and the Shape settings (M8.6). */
    bool soundPresetTouches (int paramIndex) noexcept;

    /** The parameters a .slsound holds: those, and the root and cents. The root belongs to the sound (plan 2.4): loading a
        sound sets it, so a preset that carries a tuned sound has to carry its root too, or it would play out of tune. */
    bool soundPresetHolds (int paramIndex) noexcept;

    /** What a .slsound holds. */
    struct SoundPreset
    {
        std::vector<ParmEntry> params;
        InstState inst;
        SampleRef sound;
        PayloadPtr saud;   // null: the preset only names its sound
    };

    Bytes encodeSoundPreset (const SoundPreset& preset);

    /** Nothing when the bytes are not a readable StrandLock container with a readable SMPL. A damaged or unknown SAUD is
        left out (the sound is then looked for at its path and in the library). */
    std::optional<SoundPreset> decodeSoundPreset (const void* data, std::size_t size);

    /** What a .slkit holds: the whole instrument. */
    struct Kit
    {
        SoundPreset sound;      // every parameter but bypass, the whole INST, the sound and its audio
        model::Bank bank;
        int selectedSlot = 0;
    };

    Bytes encodeKit (const Kit& kit);

    /** Nothing when a part of it is missing or damaged: a kit replaces the whole instrument, so half of one is never loaded. Only
        the sound's audio may be damaged: it is left out, as a .slsound's is. */
    std::optional<Kit> decodeKit (const void* data, std::size_t size);

    Bytes encodeClipPreset (const model::Clip& clip);
    std::optional<model::Clip> decodeClipPreset (const void* data, std::size_t size);

    //==============================================================================================
    // The files.

    inline constexpr int kMaxPresetName = 40;   // sl-ui-sample.js: slice (0, 40)

    /** Documents\StrandLock\Presets (in the test runner, a fresh folder of its own per run). Not made until a save. */
    juce::File presetFolder();

    /** ".slsound", ".slclip" or ".slkit". */
    juce::String presetExtension (PresetKind kind);

    /** The name as a file can have it: at most 40 characters, without the characters Windows refuses and without dots or
        spaces at its ends. Empty when nothing is left. */
    juce::String legalPresetName (const juce::String& typed);

    /** Where a preset of that name (a legal one) is kept. */
    juce::File presetFile (PresetKind kind, const juce::String& name);

    struct PresetEntry
    {
        juce::String name;
        juce::File file;
    };

    /** The person's presets of one kind, by name. */
    std::vector<PresetEntry> listPresets (PresetKind kind);

    /** "My sound 1", "My clip 3", "My kit 2": the first name of that kind that is free (sl-ui-sample.js saveForm). */
    juce::String freePresetName (PresetKind kind);
}
