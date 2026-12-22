#pragma once

// Live MIDI to the engine (PLUGIN-PLAN 1.10, 8.2 #20), and a whole block played sample-accurately: the block is
// rendered up to each event's sample offset before the event is applied, so every event lands on its exact
// sample at any block size, and a host cycle wrap (HostSync) is applied at its own sample the same way.
//
//   note on, velocity v > 0   noteOn (p, v / 127)            (the engine reads > 1 as 0..127; send v / 127)
//   note on, velocity 0       noteOff (p)
//   note off                  noteOff (p)
//   CC mod1.cc / mod2.cc      setController (mod1 | mod2, value / 127)   (both, when both wheels use that CC)
//   CC64                      setController (sustain, value >= 64 ? 1 : 0)
//   CC120, CC123              allNotesOff ()
//   pitch wheel               setController (bend, (v - 8192) / 8192 below centre, / 8191 above: full up is +1)
//
// Everything else is ignored. While MIDI Learn is armed (M8) the first CC that has no fixed use is learned instead of
// played (MidiLearn below). JUCE's VST3 wrapper turns Cubase's controller parameters back into 7-bit MIDI, so a CC is one
// byte of value (risks 6.4).
//
// Written against the engine's public API as a template, so the tests pass a recording fake: Sink needs
// setTransport (const engine::Transport&), noteOn (double, double), noteOff (double), allNotesOff (),
// setController (engine::Ctrl, double) and process (float*, float*, int). Audio thread: no allocation.

#include "HostSync.h"

#include "engine/Engine.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <atomic>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>

namespace sl::host
{
    inline constexpr int kSustainCc = 64;
    inline constexpr int kAllSoundOffCc = 120;
    inline constexpr int kAllNotesOffCc = 123;

    /** MIDI Learn (M8, PLUGIN-PLAN 1.10, 7.10 decision 3). Armed for a wheel, it takes the first CC that has no fixed use
        here: not the sustain pedal (64) and not the channel messages (120 to 127). Taken, that CC message plays nothing (as
        in the prototype), and the message thread hears which it was. */
    class MidiLearn
    {
    public:
        /** Audio thread (the midiLearnArm command): 0 = Mod 1, 1 = Mod 2, -1 lets go. */
        void arm (int wheel) noexcept { armed = wheel == 0 || wheel == 1 ? wheel : -1; }

        /** Audio thread: a CC arrived. True when it was learned. */
        bool take (int cc) noexcept
        {
            if (armed < 0 || cc < 0 || cc == kSustainCc || cc >= kAllSoundOffCc)
                return false;
            heard.store (armed * 128 + cc, std::memory_order_release);
            armed = -1;
            return true;
        }

        /** Message thread: the wheel and the CC learned since the last call, once. */
        std::optional<std::pair<int, int>> takeHeard() noexcept
        {
            const int h = heard.exchange (-1, std::memory_order_acq_rel);
            if (h < 0)
                return std::nullopt;
            return std::make_pair (h / 128, h % 128);
        }

    private:
        int armed = -1;   // audio thread
        std::atomic<int> heard { -1 };
    };

    /** The CCs the two mod wheels listen to (the INST state, ParamBridge's NonParamAtomics), and MIDI Learn. */
    struct MidiSettings
    {
        int mod1Cc = 1;
        int mod2Cc = 2;
        MidiLearn* learn = nullptr;
    };

    /** The pitch wheel's 14-bit value as the engine's bend: -1 at 0, 0 at 8192, exactly +1 at 16383. */
    constexpr double bendOf (int value14) noexcept
    {
        const int v = (value14 < 0 ? 0 : value14 > 16383 ? 16383 : value14) - 8192;
        return v < 0 ? v / 8192.0 : v / 8191.0;
    }

    class MidiRouter
    {
    public:
        /** One MIDI message (status byte first). */
        template <class Sink>
        static void route (Sink& engine, const std::uint8_t* data, int size, const MidiSettings& settings) noexcept
        {
            if (data == nullptr || size < 3)
                return;
            const int type = data[0] & 0xf0;
            const int d1 = data[1] & 0x7f, d2 = data[2] & 0x7f;
            switch (type)
            {
                case 0x90:
                    if (d2 > 0)
                        engine.noteOn (static_cast<double> (d1), d2 / 127.0);
                    else
                        engine.noteOff (static_cast<double> (d1));
                    break;

                case 0x80:
                    engine.noteOff (static_cast<double> (d1));
                    break;

                case 0xb0:
                    if (settings.learn != nullptr && settings.learn->take (d1))
                        break;
                    if (d1 == settings.mod1Cc)
                        engine.setController (engine::Ctrl::mod1, d2 / 127.0);
                    if (d1 == settings.mod2Cc)
                        engine.setController (engine::Ctrl::mod2, d2 / 127.0);
                    if (d1 == kSustainCc)
                        engine.setController (engine::Ctrl::sustain, d2 >= 64 ? 1.0 : 0.0);
                    if (d1 == kAllSoundOffCc || d1 == kAllNotesOffCc)
                        engine.allNotesOff();
                    break;

                case 0xe0:
                    engine.setController (engine::Ctrl::bend, bendOf (d1 | (d2 << 7)));
                    break;

                default:
                    break;
            }
        }

        /** One block of n samples into L and R: setTransport (transport.start) at sample 0, then each event in
            the buffer's order, rendering up to its sample first; the cycle wrap's setTransport at its sample
            (events at that sample come after it); then the rest of the block. When the block restarts the clock
            (HostSync: the host plays after a Preview, or its position moved while Preview plays), a stopped
            transport goes first, so the start anchors the engine's clock at its beat and chases there, as a Play
            from stopped does (fix pass F1). */
        template <class Sink>
        static void renderBlock (Sink& engine, const BlockTransport& transport, const juce::MidiBuffer& midi,
                                 const MidiSettings& settings, float* L, float* R, int n) noexcept
        {
            int pos = 0;
            auto renderTo = [&] (int at)
            {
                if (at > pos)
                {
                    engine.process (L + pos, R + pos, at - pos);
                    pos = at;
                }
            };

            if (transport.restart && transport.start.playing)
            {
                engine::Transport stop = transport.start;
                stop.playing = false;
                stop.beat = std::numeric_limits<double>::quiet_NaN();
                engine.setTransport (stop);
            }
            engine.setTransport (transport.start);
            bool wrapped = transport.wrapAt < 0 || transport.wrapAt >= n;
            for (const auto meta : midi)
            {
                const int at = meta.samplePosition < 0 ? 0 : meta.samplePosition > n ? n : meta.samplePosition;
                if (! wrapped && transport.wrapAt <= at)
                {
                    renderTo (transport.wrapAt);
                    engine.setTransport (transport.wrap);
                    wrapped = true;
                }
                renderTo (at);
                route (engine, meta.data, meta.numBytes, settings);
            }
            if (! wrapped)
            {
                renderTo (transport.wrapAt);
                engine.setTransport (transport.wrap);
            }
            renderTo (n);
        }
    };
}
