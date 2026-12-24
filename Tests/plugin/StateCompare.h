#pragma once

// M8.6 (PLUGIN-PLAN 7.12 decisions 18 to 20): an older project that was changed and saved again also holds the new parameters and lanes.
// What must hold is that it loads back to the same document, and that the rest of it is as it was. Shared by the tests of older states.

#include "PluginProcessor.h"
#include "SongRig.h"
#include "model/Bank.h"
#include "params/ParamIds.h"
#include "state/StateChunks.h"
#include "state/StateFormat.h"

#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace sl::test::states
{
    inline state::Bytes bytesOf (const juce::MemoryBlock& m)
    {
        const auto* d = static_cast<const std::uint8_t*> (m.getData());
        return state::Bytes (d, d + m.getSize());
    }

    /** What documentDifference looks at. */
    struct Compare
    {
        bool window = true;         // the window's settings too (a kit and a preset leave them alone)
        bool samePlace = true;      // false: the sound's file lay somewhere else, or was heard on another platform (M9: files that
                                    // CI's Windows run saved, compared on Linux), so its path and the last bits of its pitch may differ
    };

    /** b's sound record with a's path, and a's pitch where the two are the same but for rounding. */
    inline state::SampleRef withPlaceOf (const state::SampleRef& a, state::SampleRef b)
    {
        b.file.path = a.file.path;
        if (std::abs (a.file.cache.midi - b.file.cache.midi) < 1.0e-6)
            b.file.cache.midi = a.file.cache.midi;
        if (std::abs (a.file.cache.cents - b.file.cache.cents) < 1.0e-4)
            b.file.cache.cents = a.file.cache.cents;
        return b;
    }

    /** What two processors hold is the same: every parameter's bits, the bank and the selected slot, the INST state, the sound's
        record, the window's settings. Empty when it is, else the first thing that differs. */
    inline std::string documentDifference (StrandLockProcessor& a, StrandLockProcessor& b, Compare how = {})
    {
        for (int i = 0; i < params::kNumParams; ++i)
        {
            const float x = params::plainValueOf (a.getParam (i)), y = params::plainValueOf (b.getParam (i));
            if (std::memcmp (&x, &y, sizeof x) != 0)
                return std::string ("parameter ") + params::kParams[i].id;
        }
        const auto da = a.getDocument().state(), db = b.getDocument().state();
        if (! model::sameBank (da.bank, db.bank) || da.selected != db.selected)
            return "the patterns";
        if (state::encodeInst (a.getInstState()) != state::encodeInst (b.getInstState()))
            return "INST";
        if (state::encodeSmpl (a.getSampleRef()) != state::encodeSmpl (how.samePlace ? b.getSampleRef() : withPlaceOf (a.getSampleRef(), b.getSampleRef())))
            return "SMPL";
        if (how.window && state::encodeUist (a.getUiState()) != state::encodeUist (b.getUiState()))
            return "UIST";
        return {};
    }

    /** A state's or a preset file's container with the parameters after bypass (the Shape ones, M8.6) taken out of PARM: what an
        older StrandLock wrote. removed: how many there were. */
    inline state::Bytes withoutShape (const state::Bytes& blob, int* removed = nullptr)
    {
        const auto parsed = state::parseContainer (blob.data(), blob.size());
        state::Bytes framed;
        int out = 0;
        for (const auto& c : parsed.chunks)
        {
            state::Bytes payload (c.payload, c.payload + c.payloadLength);
            state::ParmChunk parm;
            if (c.tag == state::kTagParm && state::decodeParm (c.payload, c.payloadLength, parm))
            {
                payload.clear();
                std::vector<state::ParmEntry> kept;
                for (const auto& e : parm.entries)
                    if (params::findParam (e.id) <= params::index (params::P::bypass))
                        kept.push_back (e);
                out += (int) (parm.entries.size() - kept.size());
                state::ByteWriter w (payload);
                w.u16 ((std::uint32_t) kept.size());
                for (const auto& e : kept)
                {
                    w.str8 (e.id);
                    w.f32 (e.value);
                }
                w.bytes (parm.trailing);
            }
            state::appendChunk (framed, c.tag, c.version, c.flags, payload);
        }
        if (removed != nullptr)
            *removed = out;
        return state::makeContainer (framed);
    }
}
