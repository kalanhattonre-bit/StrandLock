#include "PatternTriggers.h"

#include <cmath>

namespace sl::host
{
    void PatternTriggers::set (const TriggerSettings& now) noexcept
    {
        settings = now;
        if (! settings.on)
            letGo();
    }

    void PatternTriggers::letGo() noexcept
    {
        down.fill (0);
        held = heldNote = -1;
    }

    void PatternTriggers::reset() noexcept
    {
        letGo();
        previewing = rolling = onHost = false;
        startsAt = endsAt = 0.0;
    }

    double PatternTriggers::lockedOrigin (int slot, double time) const noexcept
    {
        const auto i = static_cast<std::size_t> (slot);
        const double offset = std::isfinite (settings.offsets[i]) ? settings.offsets[i] : 0.0, length = settings.once[i];
        if (! (length > 0.0))
            return offset;
        // Whole lengths before this time. A trigger a hair before the pattern's bar 1 means that bar 1, not the end of the time
        // before it: hosts round a note to a sample.
        const double passes = std::floor ((time - offset + kJumpBeats) / length);
        return passes > 0.0 ? offset + passes * length : offset;
    }

    void PatternTriggers::beginBlock (const BlockTransport& block, int n, double sampleRate) noexcept
    {
        previewing = block.previewing;
        const bool nowRolling = block.start.playing && ! previewing;
        const bool nowOnHost = nowRolling && std::isfinite (block.songBeat);
        if (previewing || (rolling && ! nowRolling))
            letGo();   // the engine lets the pattern go at the same moment

        startsAt = nowOnHost ? block.songBeat : endsAt;
        if (held >= 0 && nowOnHost)
        {
            const bool jumped = ! onHost || std::abs (startsAt - endsAt) > kJumpBeats;
            if (settings.locked)
            {
                // a pattern that plays once stays in the pass it started in, or it would never end
                if (jumped || ! (settings.once[static_cast<std::size_t> (held)] > 0.0))
                    patternOrigin = lockedOrigin (held, startsAt);
            }
            else if (jumped)
            {
                patternOrigin += startsAt - endsAt;   // the pattern goes on over the jump
            }
        }
        rolling = nowRolling;
        onHost = nowOnHost;
        cursor = block.songBeat;
        beatsPerSample = sampleRate > 0.0 ? block.start.bpm / 60.0 / sampleRate : 0.0;
        wrapAt = onHost && block.wrapAt > 0 && block.wrapAt < n ? block.wrapAt : -1;
        wrapsTo = block.wrapSongBeat;
        wrapped = false;
        endsAt = wrapAt > 0 ? wrapsTo + (n - wrapAt) * beatsPerSample : startsAt + n * beatsPerSample;
    }

    double PatternTriggers::timeAt (int at) const noexcept
    {
        return wrapped ? wrapsTo + (at - wrapAt) * beatsPerSample : startsAt + at * beatsPerSample;
    }

    std::optional<PatternTriggers::Start> PatternTriggers::press (int note, int at) noexcept
    {
        if (previewing || ! takes (note))
            return std::nullopt;
        auto& times = down[static_cast<std::size_t> (note)];
        if (times < 255)
            ++times;
        held = note - settings.zoneStart;
        heldNote = note;
        const double now = timeAt (at);
        double beat = 0.0;
        if (settings.locked)
            if (const double place = onHost ? now : cursor; std::isfinite (place))
                beat = place - lockedOrigin (held, place);
        patternOrigin = now - beat;
        return Start { held, beat };
    }

    int PatternTriggers::lift (int note) noexcept
    {
        if (! isDown (note))
            return -1;
        auto& times = down[static_cast<std::size_t> (note)];
        if (--times > 0 || note != heldNote)
            return -1;
        const int slot = held;
        held = heldNote = -1;
        return slot;
    }

    double PatternTriggers::beatAtStart() const noexcept
    {
        return held < 0 ? std::numeric_limits<double>::quiet_NaN() : startsAt - patternOrigin;
    }

    double PatternTriggers::beatAtWrap() noexcept
    {
        if (held >= 0)
            patternOrigin = settings.locked ? lockedOrigin (held, wrapsTo) : patternOrigin + wrapsTo - (startsAt + wrapAt * beatsPerSample);
        wrapped = true;
        return held < 0 ? std::numeric_limits<double>::quiet_NaN() : wrapsTo - patternOrigin;
    }
}
