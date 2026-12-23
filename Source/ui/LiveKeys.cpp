#include "LiveKeys.h"

#include "core/Music.h"

#include <algorithm>
#include <string>
#include <utility>

namespace sl::ui
{
    namespace
    {
        /** JUCE gives letters as capitals or not, by the system. */
        int upper (int code) noexcept { return code >= 'a' && code <= 'z' ? code - 'a' + 'A' : code; }
    }

    LiveKeys::LiveKeys()
        // (with no screen there is no keyboard to ask: the Linux test job)
        : isDown ([] (int code)
                  { return ! juce::Desktop::getInstance().getDisplays().displays.isEmpty() && juce::KeyPress::isKeyCurrentlyDown (code); })
    {
    }

    int LiveKeys::offsetOf (int keyCode) noexcept
    {
        // sl-ui.js KMAP: { a: 0, w: 1, s: 2, e: 3, d: 4, f: 5, t: 6, g: 7, y: 8, h: 9, u: 10, j: 11, k: 12, o: 13, l: 14, p: 15, ';': 16 }
        static constexpr char keys[] = "AWSEDFTGYHUJKOLP;";
        const int code = upper (keyCode);
        for (int i = 0; i < 17; ++i)
            if (code == keys[i])
                return i;
        return -1;
    }

    bool LiveKeys::press (const juce::KeyPress& key)
    {
        const auto mods = key.getModifiers();
        if (mods.isCommandDown() || mods.isCtrlDown() || mods.isAltDown())
            return false;
        const int code = upper (key.getKeyCode()), offset = offsetOf (code);
        if (offset < 0 && code != 'Z' && code != 'X')
            return false;
        checkHeld();   // a key let go while no message came (another window had the keyboard)
        if (std::any_of (held.begin(), held.end(), [code] (const Held& h) { return h.code == code; }))
            return true;   // the key repeats

        if (offset >= 0)
        {
            const int pitch = octave + offset;
            held.push_back ({ code, pitch });
            if (onKey)
                onKey (pitch, velocity);
            return true;
        }
        held.push_back ({ code, -1 });
        octave = code == 'Z' ? std::max (lowestOctave, octave - 12) : std::min (highestOctave, octave + 12);
        if (toast)
            toast ("Keys play from " + juce::String (core::noteName ((double) octave)));
        return true;
    }

    void LiveKeys::release (int pitch)
    {
        // sl-ui.js liveOff: two keys can hold one pitch after an octave change; it sounds until both are up
        if (pitch < 0 || std::any_of (held.begin(), held.end(), [pitch] (const Held& h) { return h.pitch == pitch; }))
            return;
        if (offKey)
            offKey (pitch);
    }

    void LiveKeys::checkHeld()
    {
        for (std::size_t i = 0; i < held.size();)
        {
            if (isDown && isDown (held[i].code))
            {
                ++i;
                continue;
            }
            const int pitch = held[i].pitch;
            held.erase (held.begin() + (std::ptrdiff_t) i);
            release (pitch);
        }
    }

    void LiveKeys::letGo()
    {
        while (! held.empty())
        {
            const int pitch = held.back().pitch;
            held.pop_back();
            release (pitch);
        }
    }

    int LiveKeys::getHeldCount() const noexcept
    {
        return (int) std::count_if (held.begin(), held.end(), [] (const Held& h) { return h.pitch >= 0; });
    }
}
