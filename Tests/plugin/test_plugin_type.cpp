// The plugin is an instrument: no audio input, one stereo output, MIDI in, no latency.
// (Moved from the skeleton's inline TestMain; M0 owns this file.)

#include <juce_audio_processors/juce_audio_processors.h>

#include "PluginProcessor.h"
#include "support/Check.h"
#include "support/TestRegistry.h"

namespace
{
    using namespace sl::test;
    namespace params = sl::params;
    using Set = juce::AudioChannelSet;

    juce::AudioProcessor::BusesLayout layout (std::initializer_list<Set> inputs, std::initializer_list<Set> outputs)
    {
        juce::AudioProcessor::BusesLayout l;
        for (const auto& s : inputs)
            l.inputBuses.add (s);
        for (const auto& s : outputs)
            l.outputBuses.add (s);
        return l;
    }
}

SL_TEST ("plugin", pluginType)
{
    section ("An instrument: no audio input, one stereo output, MIDI in");

    StrandLockProcessor proc;
    check (proc.getBusCount (true) == 0 && proc.getTotalNumInputChannels() == 0,
           fmt ("no input bus (%d input buses, %d input channels)", proc.getBusCount (true), proc.getTotalNumInputChannels()));
    check (proc.getBusCount (false) == 1 && proc.getTotalNumOutputChannels() == 2
               && proc.getChannelLayoutOfBus (false, 0) == Set::stereo(),
           fmt ("one stereo output bus (%d output buses, %d output channels)", proc.getBusCount (false), proc.getTotalNumOutputChannels()));
    check (proc.acceptsMidi() && ! proc.producesMidi() && ! proc.isMidiEffect(),
           "accepts MIDI, sends none, and is not a MIDI effect");
    check (proc.getName() == "StrandLock", fmt ("named \"%s\"", proc.getName().toRawUTF8()));
    check (proc.getLatencySamples() == 0 && juce::exactlyEqual (proc.getTailLengthSeconds(), 0.0),
           fmt ("zero latency (%d samples), no tail (%.1f s)", proc.getLatencySamples(), proc.getTailLengthSeconds()));

    // M8.6 (E11): the tail is the Release once it is a long one, and exactly 0 up to 60 ms
    const auto tailAt = [&proc] (float ms)
    {
        params::setPlainValue (proc.getParam (params::P::ampRelease), params::index (params::P::ampRelease), ms);
        return proc.getTailLengthSeconds();
    };
    const double at60 = tailAt (60.0f), at2000 = tailAt (2000.0f), at20000 = tailAt (20000.0f), short30 = tailAt (30.0f), back = tailAt (60.0f);
    check (juce::exactlyEqual (at60, 0.0) && juce::exactlyEqual (short30, 0.0) && juce::exactlyEqual (back, 0.0) && std::abs (at2000 - 2.0) < 1e-3
               && juce::exactlyEqual (at20000, 20.0),
           fmt ("the tail: %g s at 30 ms, %g s at 60 ms, %.6f s at 2 s, %.6f s at 20 s of Release", short30, at60, at2000, at20000));

    // a tail that still rings counts, whatever the knob says since
    {
        proc.waitForSounds();
        proc.setPlayConfigDetails (0, 2, 48000.0, 480);
        proc.prepareToPlay (48000.0, 480);
        juce::AudioBuffer<float> buffer (2, 480);
        const auto run = [&proc, &buffer] (int blocks, const juce::MidiMessage* message = nullptr)
        {
            for (int b = 0; b < blocks; ++b)
            {
                juce::MidiBuffer midi;
                if (b == 0 && message != nullptr)
                    midi.addEvent (*message, 0);
                buffer.clear();
                proc.processBlock (buffer, midi);
            }
        };
        const auto on = juce::MidiMessage::noteOn (1, 60, 0.8f), off = juce::MidiMessage::noteOff (1, 60);
        tailAt (20000.0f);
        run (20, &on);
        const double keyDown = tailAt (60.0f);   // held, and the knob down: no tail yet
        tailAt (20000.0f);
        run (10);
        run (10, &off);
        const double ringing = tailAt (60.0f);
        run (1800);
        const double later = proc.getTailLengthSeconds();   // 18.1 s after key-up
        run (220);
        const double over = proc.getTailLengthSeconds();    // 20.3 s after key-up
        check (juce::exactlyEqual (keyDown, 0.0) && std::abs (ringing - 20.0) < 1e-6 && std::abs (later - 20.0) < 1e-6 && juce::exactlyEqual (over, 0.0),
               fmt ("E11: let go at 20 s, then the knob at 60 ms: the tail is %g s while it rings (%g after 18 s), %g once it is over", ringing, later, over));
        proc.releaseResources();
    }

    check (proc.checkBusesLayoutSupported (layout ({}, { Set::stereo() })), "no input / stereo out supported");
    check (! proc.checkBusesLayoutSupported (layout ({}, { Set::mono() })), "no input / mono out rejected");
    check (! proc.checkBusesLayoutSupported (layout ({ Set::stereo() }, { Set::stereo() })), "stereo in / stereo out rejected");
}
