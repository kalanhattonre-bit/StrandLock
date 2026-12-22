#include "PresetFiles.h"

#include "model/ClipCodec.h"
#include "params/ParamIds.h"

#include <algorithm>
#include <utility>

namespace sl::state
{
    bool soundPresetTouches (int paramIndex) noexcept
    {
        using params::P;
        using params::index;
        const auto within = [paramIndex] (P first, P last) { return paramIndex >= index (first) && paramIndex <= index (last); };
        // Between them only pitch (25) is not a sound preset's.
        return within (P::macro1, P::macro8) || within (P::engine, P::drift) || within (P::tape, P::loopXfade);
    }

    bool soundPresetHolds (int paramIndex) noexcept
    {
        return soundPresetTouches (paramIndex) || paramIndex == params::index (params::P::rootNote)
            || paramIndex == params::index (params::P::rootCents);
    }

    //==============================================================================================
    Bytes encodeSoundPreset (const SoundPreset& preset)
    {
        Bytes parm;
        {
            ByteWriter w (parm);
            w.u16 (static_cast<std::uint32_t> (preset.params.size()));
            for (const auto& e : preset.params)
            {
                w.str8 (e.id);
                w.f32 (e.value);
            }
        }
        Bytes chunks;
        chunks.reserve (4096 + (preset.saud != nullptr ? preset.saud->size() : 0));
        appendChunk (chunks, kTagParm, writtenVersion (kTagParm), 0, parm);
        appendChunk (chunks, kTagInst, writtenVersion (kTagInst), 0, encodeInst (preset.inst));
        appendChunk (chunks, kTagSmpl, writtenVersion (kTagSmpl), 0, encodeSmpl (preset.sound));
        if (preset.saud != nullptr)
            appendChunk (chunks, kTagSaud, writtenVersion (kTagSaud), 0, *preset.saud);
        return makeContainer (chunks);
    }

    namespace
    {
        /** The first whole, undamaged chunk of that tag, or null. */
        const FoundChunk* goodChunk (const ParsedContainer& parsed, std::uint32_t tag) noexcept
        {
            for (const auto& c : parsed.chunks)
                if (c.tag == tag && ! c.truncated && c.crcOk && c.withinLimits && c.payload != nullptr)
                    return &c;
            return nullptr;
        }
    }

    std::optional<SoundPreset> decodeSoundPreset (const void* data, std::size_t size)
    {
        const auto parsed = parseContainer (data, size);
        if (parsed.status != HeaderStatus::ok)
            return std::nullopt;
        SoundPreset out;
        const auto* smpl = goodChunk (parsed, kTagSmpl);
        if (smpl == nullptr || ! decodeSmpl (smpl->payload, smpl->payloadLength, out.sound))
            return std::nullopt;
        if (const auto* c = goodChunk (parsed, kTagParm))
        {
            ParmChunk p;
            if (decodeParm (c->payload, c->payloadLength, p))
                out.params = std::move (p.entries);
        }
        if (const auto* c = goodChunk (parsed, kTagInst))
        {
            InstState s;
            if (decodeInst (c->payload, c->payloadLength, s))
                out.inst = std::move (s);
        }
        if (const auto* c = goodChunk (parsed, kTagSaud))
        {
            SaudView v;
            if (out.sound.kind == kSampleFile && decodeSaud (c->payload, c->payloadLength, v) && v.known())
                out.saud = payload (Bytes (c->payload, c->payload + c->payloadLength));
        }
        return out;
    }

    Bytes encodeClipPreset (const model::Clip& clip)
    {
        Bytes chunks;
        appendChunk (chunks, kTagClip, writtenVersion (kTagClip), 0, model::encodeClip (clip));
        return makeContainer (chunks);
    }

    std::optional<model::Clip> decodeClipPreset (const void* data, std::size_t size)
    {
        const auto parsed = parseContainer (data, size);
        if (parsed.status != HeaderStatus::ok)
            return std::nullopt;
        const auto* c = goodChunk (parsed, kTagClip);
        if (c == nullptr)
            return std::nullopt;
        return model::decodeClip (c->payload, c->payloadLength).clip;
    }

    //==============================================================================================
    juce::File presetFolder()
    {
       #if STRANDLOCK_TESTS
        // One folder per test run, chosen once, so no run sees another's (or Kalan's) presets.
        static const juce::File runFolder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                                .getChildFile ("StrandLockTests")
                                                .getNonexistentChildFile ("presets", "", false);
        return runFolder;
       #else
        return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("StrandLock").getChildFile ("Presets");
       #endif
    }

    juce::String presetExtension (PresetKind kind)
    {
        return kind == PresetKind::sound ? ".slsound" : ".slclip";
    }

    juce::String legalPresetName (const juce::String& typed)
    {
        juce::String kept;
        for (auto p = typed.getCharPointer(); ! p.isEmpty();)
        {
            const juce::juce_wchar c = p.getAndAdvance();
            if (c >= 0x20 && c != 0x7f && ! juce::String ("\"<>:/\\|?*").containsChar (c))
                kept += c;
        }
        // A name cannot end with a dot or a space on Windows; one that starts with a dot would be a hidden file.
        kept = kept.trimCharactersAtStart (" .").substring (0, kMaxPresetName).trimCharactersAtEnd (" .");
        // The device names Windows keeps for itself (CON, NUL, COM1 ...), also before a dot.
        const auto stem = kept.upToFirstOccurrenceOf (".", false, false).trim().toUpperCase();
        const bool numbered = stem.length() == 4 && (stem.startsWith ("COM") || stem.startsWith ("LPT")) && juce::CharacterFunctions::isDigit (stem[3]);
        if (numbered || stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL")
            kept = "My " + kept;
        return kept;
    }

    juce::File presetFile (PresetKind kind, const juce::String& name)
    {
        return presetFolder().getChildFile (name + presetExtension (kind));
    }

    std::vector<PresetEntry> listPresets (PresetKind kind)
    {
        std::vector<PresetEntry> out;
        const auto folder = presetFolder();
        if (! folder.isDirectory())
            return out;
        for (const auto& entry : juce::RangedDirectoryIterator (folder, false, "*" + presetExtension (kind), juce::File::findFiles))
        {
            const auto file = entry.getFile();
            if (! file.getFileName().startsWithChar ('.'))   // a file still being written
                out.push_back ({ file.getFileNameWithoutExtension(), file });
        }
        std::sort (out.begin(), out.end(), [] (const PresetEntry& a, const PresetEntry& b) { return a.name.compareNatural (b.name) < 0; });
        return out;
    }

    juce::String freePresetName (PresetKind kind)
    {
        const juce::String stem = kind == PresetKind::sound ? "My sound " : "My clip ";
        for (int i = 1; i < 10000; ++i)
            if (! presetFile (kind, stem + juce::String (i)).existsAsFile())
                return stem + juce::String (i);
        return stem + "10000";
    }
}
