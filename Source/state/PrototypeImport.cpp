#include "PrototypeImport.h"

#include "core/JsCompat.h"
#include "core/JsonLite.h"
#include "core/Lanes.h"
#include "model/Normalize.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace sl::state
{
    using core::JsonValue;

    namespace
    {
        constexpr const char* kNotASave = "That is not a StrandLock prototype save";

        /** sl-ui.js num (x, d): a finite number, else d. */
        double numOr (const JsonValue& v, double d) noexcept
        {
            const double x = v.isNumber() ? v.asNumber() : d;
            return std::isfinite (x) ? x : d;
        }

        /** `x === false` and `x === true`. */
        bool isFalse (const JsonValue& v) noexcept { return v.isBool() && ! v.asBool(); }
        bool isTrue (const JsonValue& v) noexcept { return v.isBool() && v.asBool(); }

        /** The clip as the prototype's loader makes it, with the plugin's own settings: loop as given, the rest the
            defaults (newClip's: 4 beats per bar, no offset, held over the loop end). */
        model::Clip clipOf (const JsonValue& v, bool loop)
        {
            model::Clip clip = model::clipFromJson (v);
            const model::Clip fresh = model::newClip (4.0);
            clip.beatsPerBar = fresh.beatsPerBar;
            clip.offsetBeats = fresh.offsetBeats;
            clip.tieAcrossLoop = fresh.tieAcrossLoop;
            clip.loop = loop;
            return clip;
        }

        /** The starter's own root (sl-ui.js switchSound: every starter is rooted at C3), and the whole sound as the Region
            unless this starter is the one the saved Region was drawn on. */
        core::Inst afterSound (core::Inst inst, bool keepRegion)
        {
            inst.root = 60.0;
            inst.cents = 0.0;
            if (! keepRegion)
            {
                inst.region.start = 0.0;
                inst.region.end = 1.0;
            }
            inst.vibSync = core::kVibSyncFree;
            return core::normalizeInst (inst);
        }

        PrototypeSave readV4 (const JsonValue& s)
        {
            PrototypeSave out;
            out.version = 4;
            out.clip = clipOf (s["clip"], ! isFalse (s["loop"]));   // app.loop = saved.loop !== false
            if (s["sound"].isString())
                if (const auto id = sounds::parseStarter (s["sound"].asString()))
                    out.sound = *id;
            // soundFile is any true value for the Region (keepRegion: !(saved && saved.soundFile)), as init () has it
            out.soundFile = model::jsTruthy (s["soundFile"]);
            out.inst = afterSound (core::instFromJson (s["inst"]), ! out.soundFile);

            // app.snap: one of the Grid menu's values, else 1/16
            static constexpr double kSnaps[] = { 1.0, 0.5, 0.25, 0.125, 0.0 };
            out.gridBeats = 0.25f;
            if (s["snap"].isNumber())
                for (const double g : kSnaps)
                    if (std::abs (s["snap"].asNumber() - g) <= 0.0)
                        out.gridBeats = static_cast<float> (g);
            // app.mode = clamp (num (saved.mode, 1) | 0, 1, 8)
            out.mode = std::clamp (static_cast<int> (core::toInt32 (numOr (s["mode"], 1.0))), 1, 8);
            out.subLane = "travel";
            for (const auto lane : core::kSampleLanes)
                if (s["subLane"].asString() == core::laneInfo (lane).code)
                    out.subLane = core::laneInfo (lane).code;
            // shell.html's tabs
            static constexpr const char* kTabs[] = { "sample", "macros", "note", "glide", "copy", "mods", "sound" };
            out.tab = "sample";
            for (const char* t : kTabs)
                if (s["tab"].asString() == t)
                    out.tab = t;
            out.folded = isTrue (s["folded"]);
            return out;
        }

        PrototypeSave readV3 (const JsonValue& s)
        {
            PrototypeSave out;
            out.version = 3;
            out.clip = clipOf (s, true);

            // The instrument (plan 3): v3's engines, its scale lock, its wheels, the rest as they are; then SLModel's rules.
            JsonValue inst = JsonValue::object();
            const std::string& engine = s["engine"].asString();
            if (engine == "formant")
                inst.set ("engine", "voice");
            else if (engine == "classic")
                inst.set ("engine", "tape");
            for (const char* k : { "glideMode", "glideTime", "key", "scale" })
                if (const auto* v = s.find (k))
                    inst.set (k, *v);
            if (const auto* lock = s.find ("lock"))
                inst.set ("scaleLock", JsonValue (model::jsTruthy (*lock)));   // v4's lock is Cloud's Lock: it stays off
            struct Wheel { const char* name; const char* lane; const char* cc; };
            for (const auto& w : { Wheel { "mod1", "m1Lane", "cc1" }, Wheel { "mod2", "m2Lane", "cc2" } })
            {
                const auto* lane = s.find (w.lane);
                const auto* cc = s.find (w.cc);
                if (lane == nullptr && cc == nullptr)
                    continue;
                JsonValue m = JsonValue::object();
                if (lane != nullptr)
                    m.set ("target", lane->asString() == "none" ? JsonValue ("off") : *lane);
                if (cc != nullptr)
                    m.set ("cc", *cc);
                inst.set (w.name, std::move (m));
            }
            out.inst = afterSound (core::instFromJson (inst), false);
            if (s.isObject() && s.contains ("dark"))
                out.lightTheme = isFalse (s["dark"]);
            return out;
        }
    }

    PrototypeRead readPrototypeSave (std::string_view text)
    {
        PrototypeRead out;
        // a byte order mark, as Notepad writes one at the start of a file
        if (text.size() >= 3 && text.substr (0, 3) == "\xef\xbb\xbf")
            text.remove_prefix (3);
        if (text.find_first_not_of (" \t\r\n") == std::string_view::npos)
        {
            out.error = "There is no text to read";
            return out;
        }
        JsonValue v;
        if (! core::parseJson (text, v))
        {
            out.error = kNotASave;
            return out;
        }
        if (v.isString())
        {
            // copied with its quotes, as the Console prints a string: the save is the text inside
            const std::string inner = v.asString();
            JsonValue again;
            if (! core::parseJson (inner, again))
            {
                out.error = kNotASave;
                return out;
            }
            v = std::move (again);
        }

        if (v.isObject() && v["v"].isNumber() && std::abs (v["v"].asNumber() - 4.0) <= 0.0 && v["clip"].isObject())
            out.save = readV4 (v);
        else if (v.isObject() && v.contains ("v") && ! v["notes"].isArray())
            out.error = std::string (kNotASave) + " this StrandLock knows";
        else if ((v.isObject() && v["notes"].isArray()) || (v.isArray() && v.size() > 0 && v[0].isObject()))
            out.save = readV3 (v);
        else
            out.error = kNotASave;
        return out;
    }

    //==============================================================================================
    core::InstPatch soundFieldsPatch (const core::Inst& i)
    {
        core::InstPatch p;
        p.engine = i.engine;
        p.lock = i.lock;
        p.motion = i.motion;
        p.speed = i.speed;
        p.heads = i.heads;
        p.spread = i.spread;
        p.grainVoice = i.grainVoice;
        p.grainCloud = i.grainCloud;
        p.grainLock = i.grainLock;
        p.refresh.mode = i.refresh.mode;
        p.refresh.ms = i.refresh.ms;
        p.refresh.rate = i.refresh.rate;
        p.refresh.lockToBeat = i.refresh.lockToBeat;
        p.refresh.skip = i.refresh.skip;
        p.spray = i.spray;
        p.tape = i.tape;
        p.rev = i.rev;
        p.drift = i.drift;
        p.headTune = i.headTune;
        p.jump = i.jump;
        p.region.start = i.region.start;
        p.region.end = i.region.end;
        p.region.atEnd = i.region.atEnd;
        p.region.xfadeMs = i.region.xfadeMs;
        p.macros = i.macros;
        p.shape = i.shape;   // a prototype save has none, so its Inst holds the defaults
        return p;
    }

    core::InstPatch wholeInstPatch (const core::Inst& i)
    {
        core::InstPatch p = soundFieldsPatch (i);
        p.pitch = i.pitch;
        p.offsets.amp = i.offsets.amp;
        p.offsets.vib = i.offsets.vib;
        p.offsets.tone = i.offsets.tone;
        p.offsets.formant = i.offsets.formant;
        p.offsets.hollow = i.offsets.hollow;
        p.glideMode = i.glideMode;
        p.glideTime = i.glideTime;
        p.vibRate = i.vibRate;
        p.vibSync = i.vibSync;
        p.root = i.root;
        p.cents = i.cents;
        p.key = i.key;
        p.scale = i.scale;
        p.scaleLock = i.scaleLock;
        p.velSens = i.velSens;
        p.polyphony = i.polyphony;
        p.outGain = i.outGain;
        p.bendRange = i.bendRange;
        p.mod1.target = i.mod1.target;
        p.mod1.cc = i.mod1.cc;
        p.mod2.target = i.mod2.target;
        p.mod2.cc = i.mod2.cc;
        p.liveLegato = i.liveLegato;
        p.seed = i.seed;
        return p;
    }
}
