#pragma once

// Prototype saves (M8 W2; PLUGIN-PLAN 3 "Prototype saves", 7.10 decision 6): the JSON text the v3 and v4 prototypes keep
// in the browser's storage, read the way the prototype reopens them. "Paste prototype save" and a dropped .json or .txt
// file both come here. Reading changes nothing: StrandLockProcessor::importPrototypeSave applies the result as one undo
// step. A save never carries audio. tools/fixtures/state.js makes the expected results (state/import.json).
//
// - v4: { v: 4, clip, inst, bpm, snap, loop, mode, subLane, tab, folded, sound, soundFile }.
// - v3: { dark, notes, bpm, bars, glideMode, glideTime, m1Lane, m2Lane, cc1, cc2, key, scale, lock, engine }, a bare
//   array of notes, or { bars, notes }.
//
// What the prototypes never had gets the plugin's defaults: 4 beats per bar, no offset, notes held over the loop end, and
// Vibrato sync Free. The tempo is Cubase's, so bpm is not read.

#include "core/Inst.h"
#include "model/Clip.h"
#include "sounds/StarterSounds.h"

#include <optional>
#include <string>
#include <string_view>

namespace sl::state
{
    struct PrototypeSave
    {
        int version = 4;               // 3 or 4
        model::Clip clip;              // its settings too
        core::Inst inst;               // as the prototype plays it once its starter has loaded (root C3, the starter's Region)
        sounds::StarterId sound = sounds::kDefaultStarter;
        bool soundFile = false;        // the session ended on a sound file of the person's, which a save does not hold

        // The editor's settings (UIST) the save names; nothing where it has none.
        std::optional<float> gridBeats;
        std::optional<int> mode;                // 1 .. 8
        std::optional<std::string> subLane;     // "travel", "heads", "grain" or "refresh"
        std::optional<std::string> tab;         // "sample", "macros", "note", "glide", "copy", "mods" or "sound"
        std::optional<bool> folded;
        std::optional<bool> lightTheme;         // v3's dark: this project's copy only, the person's own theme wins
    };

    struct PrototypeRead
    {
        std::optional<PrototypeSave> save;
        std::string error;   // why not, in words for the person
    };

    PrototypeRead readPrototypeSave (std::string_view text);

    /** Every setting of inst as a patch (ParamBridge::applyPatch for the parameters, applyStateFields for the rest). */
    core::InstPatch wholeInstPatch (const core::Inst& inst);

    /** The settings a sound preset sets, from inst (sl-ui-sample.js SOUND_FIELDS). */
    core::InstPatch soundFieldsPatch (const core::Inst& inst);
}
