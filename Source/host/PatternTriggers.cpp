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

    double PatternTriggers::offsetOf (int slot) const noexcept
    {
        const double offset = settings.offsets[static_cast<std::size_t> (slot)];
        return std::isfinite (offset) ? offset : 0.0;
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
            if (settings.locked)
                patternOrigin = offsetOf (held);
            else if (! onHost || std::abs (startsAt - endsAt) > kJumpBeats)
                patternOrigin += startsAt - endsAt;   // the pattern goes on over the jump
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
            beat = onHost ? now - offsetOf (held) : std::isfinite (cursor) ? cursor - offsetOf (held) : 0.0;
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
        if (held >= 0 && ! settings.locked)
            patternOrigin += wrapsTo - (startsAt + wrapAt * beatsPerSample);
        wrapped = true;
        return held < 0 ? std::numeric_limits<double>::quiet_NaN() : wrapsTo - patternOrigin;
    }
}
