#pragma once

// M8.6 (PLUGIN-PLAN 7.12 decisions 18 to 20): an older project that was changed and saved again also holds the new parameters and lanes.
// What must hold is that it loads back to the same document, and that the rest of it is as it was. Shared by the tests of older states.

#include "PluginProcessor.h"
#include "SongRig.h"
#include "model/Bank.h"
#include "params/ParamIds.h"
#include "state/StateChunks.h"
#include "state/StateFormat.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <memory>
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
        bool samePlace = true;      // false: the one was made on another computer, perhaps on another platform (M9: files that CI's
                                    // Windows run saved, compared on Linux). The path of its sound file may differ then, and the last
                                    // bits of what a maths library worked out: the sound's pitch, the curves of the built-in clip
    };

    /** a, or b's own value where the two are the same but for rounding. */
    inline double rounded (double a, double b) noexcept { return std::abs (a - b) < 1.0e-9 ? b : a; }

    /** The same patterns and settings, but for the last bits of the notes' numbers and nodes. */
    inline bool nearlySameBank (model::Bank a, const model::Bank& b)
    {
        for (std::size_t i = 0; i < a.slots.size(); ++i)
        {
            const auto &from = a.slots[i].clip, &to = b.slots[i].clip;
            if (from == nullptr || to == nullptr || from->notes.size() != to->notes.size())
                continue;   // sameBank tells
            auto clip = *from;
            for (std::size_t k = 0; k < clip.notes.size(); ++k)
            {
                auto n = *clip.notes[k];
                const auto& m = *to->notes[k];
                n.p = rounded (n.p, m.p);
                n.s = rounded (n.s, m.s);
                n.l = rounded (n.l, m.l);
                n.vel = rounded (n.vel, m.vel);
                n.gc = rounded (n.gc, m.gc);
                for (std::size_t lane = 0; lane < n.c.size(); ++lane)
                    for (std::size_t j = 0; j < std::min (n.c[lane].size(), m.c[lane].size()); ++j)
                    {
                        n.c[lane][j].t = rounded (n.c[lane][j].t, m.c[lane][j].t);
                        n.c[lane][j].v = rounded (n.c[lane][j].v, m.c[lane][j].v);
                        n.c[lane][j].bend = rounded (n.c[lane][j].bend, m.c[lane][j].bend);
                    }
                clip.notes[k] = std::make_shared<const model::Note> (n);
            }
            a.slots[i].clip = std::make_shared<const model::Clip> (clip);
        }
        return model::sameBank (a, b);
    }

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
        if (! (how.samePlace ? model::sameBank (da.bank, db.bank) : nearlySameBank (da.bank, db.bank)) || da.selected != db.selected)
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
