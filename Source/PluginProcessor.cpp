#include "PluginProcessor.h"
#include "PluginEditor.h"

#include "core/JsCompat.h"
#include "core/Music.h"
#include "core/Seeds.h"
#include "host/MidiRouter.h"
#include "model/ClipCodec.h"
#include "model/Presets.h"
#include "ui/SampleTabRules.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <set>
#include <string_view>
#include <utility>

using namespace sl;

namespace
{
    const char* const kBanner = "This project was saved by a newer StrandLock (or could not be read): editing will replace it";

    /** Counts a state load in progress for as long as it lives (parameter changes it makes are not the host's). */
    struct LoadScope
    {
        explicit LoadScope (std::atomic<int>& c) noexcept : count (c) { ++count; }
        ~LoadScope() { --count; }
        LoadScope (const LoadScope&) = delete;
        LoadScope& operator= (const LoadScope&) = delete;
        std::atomic<int>& count;
    };

    /** The clip a new instance opens on (BLUEPRINT 5: "Strand Demo clip and the saw-that-opens-up sound load on
        first open"). */
    model::ClipPtr firstOpenClip()
    {
        if (auto demo = model::loadClipPreset ("strand-demo"))
            return std::make_shared<const model::Clip> (std::move (*demo));
        return std::make_shared<const model::Clip> (model::newClip (4.0));
    }

    /** The clip of a state that holds no readable CLIP chunk (an M0 project, a damaged chunk): an empty 4-bar clip,
        the clip's default, as a parameter the state does not mention gets its default. */
    model::ClipPtr defaultClip()
    {
        return std::make_shared<const model::Clip> (model::newClip (4.0));
    }

    /** The editor settings of a new instance: the tool tabs folded (see the constructor), the rest UIST's defaults. */
    state::UiState newUiState()
    {
        state::UiState ui;
        ui.folded = 1;
        return ui;
    }

    /** What stays the person's when Reset everything (T1) or its Undo sets the editor settings. */
    void keepPersonsUi (state::UiState& ui, const state::UiState& now)
    {
        ui.theme = now.theme;
        ui.uiScalePercent = now.uiScalePercent;
        ui.logicalWidth = now.logicalWidth;
        ui.logicalHeight = now.logicalHeight;
    }

    /** The prototype's engine names (sl-ui-sample.js ENGINE_NAME). */
    const char* engineName (core::Engine e) noexcept
    {
        return e == core::Engine::tape ? "Tape" : e == core::Engine::voice ? "Voice" : "Cloud";
    }

    /** sl-ui.js fmtCents for the root: "+12 cents", "-5 cents". */
    std::string centsText (int c)
    {
        return (c >= 0 ? "+" : "") + std::to_string (c) + " cents";
    }

    /** sl-ui.js rootText: "A2", or "A2 +12 cents". */
    std::string rootText (int root, int cents)
    {
        return core::noteName ((double) root) + (cents != 0 ? " " + centsText (cents) : std::string());
    }

    /** Two Regions within 1e-9 of each other at both edges (sl-ui.js sugFits, sl-ui-sample.js setRegionTo). */
    bool sameRegion (double a0, double b0, double a1, double b1) noexcept
    {
        return std::abs (a0 - a1) < 1e-9 && std::abs (b0 - b1) < 1e-9;
    }

    /** The frames of a sound a Region excerpt holds (plan 3): the Region's, with up to 1 s either side, inside the loaded
        sound. rs and re are the Region's own edges. */
    struct ExcerptRange
    {
        double rs = 0.0, re = 0.0;
        std::int64_t from = 0, count = 0;
    };

    ExcerptRange excerptRange (const doc::SoundView& view, std::pair<double, double> region)
    {
        ExcerptRange out;
        const double n = (double) view.frames;
        const double margin = std::floor (doc::SampleManager::kExcerptMarginSeconds * view.sampleRate);
        out.rs = std::floor (std::clamp (view.toSound (region.first), 0.0, 1.0) * n);
        out.re = std::ceil (std::clamp (view.toSound (region.second), 0.0, 1.0) * n);
        out.from = (std::int64_t) std::max (0.0, out.rs - margin);
        const auto to = (std::int64_t) std::min (n, out.re + margin);
        out.count = std::max<std::int64_t> (0, to - out.from);
        return out;
    }

    /** sl-ui-sample.js nice: a preset's name in the pickers' words ("Scatter 1/8T" reads "Scatter 1/8 triplet"). */
    std::string niceName (std::string name)
    {
        for (std::size_t i = 1; i < name.size(); ++i)
        {
            const bool ends = i + 1 == name.size() || name[i + 1] == ' ';
            const bool digitBefore = name[i - 1] >= '0' && name[i - 1] <= '9';
            if (ends && digitBefore && (name[i] == 'T' || name[i] == 'D'))
            {
                const std::string word = name[i] == 'T' ? " triplet" : " dotted";
                name = name.substr (0, i) + word + name.substr (i + 1);
            }
        }
        return name;
    }

    const char* const kStillLoading = "A sound is still loading. Save the preset once it plays";
    const char* const kStillLoadingKit = "A sound is still loading. Save the kit once it plays";

    /** How many sounds keep their own root (plan 2.4's SoundMeta) and their newest analysis cache, at most. */
    constexpr std::size_t kSoundsRemembered = 16;
}

StrandLockProcessor::StrandLockProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "StrandLock", params::createParameterLayout (&textContext))
{
    for (int i = 0; i < params::kNumParams; ++i)
    {
        paramList[(std::size_t) i] = apvts.getParameter (params::kParams[i].id);
        jassert (paramList[(std::size_t) i] != nullptr && paramList[(std::size_t) i]->getParameterIndex() == i);
    }
    paramRefs = params::makeParameterRefs (apvts);
    for (auto* p : paramList)
        p->addListener (this);

    hostInfo = host::detectHost();
    diag.setHostInfo (hostInfo);
    diag.setParameterDescriber ([this] (int i, float v)
    {
        if (i < 0 || i >= params::kNumParams)
            return juce::String ("#") + juce::String (i);
        return juce::String (params::kParams[i].name) + " (" + params::kParams[i].id + ") = "
             + juce::String::fromUTF8 (params::paramText (i, v, &textContext).c_str());
    });

    userSettings = state::UserSettings::shared();

    // The threads: the clip compiler and the sound worker (plan 1.3). Nothing makes a starter here.
    publisher = std::make_unique<doc::SnapshotPublisher> (snapshots);
    publisher->liveTemplate = [this] { return clipDoc.instState().liveTemplate; };   // M8 W4 (A4)
    sampleManager = std::make_unique<doc::SampleManager> (samples);
    sampleManager->setLibraryOn (userSettings->libraryOn());   // M7 V3: the person's library switch
    sampleManager->onPendingReady = [this] { triggerAsyncUpdate(); };
    sampleManager->onJobDone = [this] { triggerAsyncUpdate(); };
    sampleManager->onCommitted = [this] (const doc::SoundView& v) { textContext.soundSeconds.store (v.seconds()); };
    // the whole bank, as it is now: only the patterns that changed are compiled
    clipDoc.onClipChanged = [this] (const model::ClipPtr&, std::uint64_t) { publisher->submit (clipDoc.bankVersion()); };
    clipDoc.onBankChanged = [this] { publisher->submit (clipDoc.bankVersion()); };
    clipDoc.onLiveTemplateChanged = [this] { publisher->refresh(); };

    // Rec (M8 W3): the notes it builds join the clip as edits with no undo step; a pass is one step, which keeps everything
    // but the clip as the last step had it (a drag of the Region held meanwhile makes its own).
    doc::RecorderHost rec;
    rec.clip = [this] { return clipDoc.current(); };
    rec.add = [this] (model::EditResult r) { return clipDoc.apply (std::move (r)); };
    rec.commit = [this] (const std::string& label)
    {
        const std::lock_guard<std::mutex> hold (historyLock);
        const auto last = history.current();
        const auto now = clipDoc.state();
        history.push (label, now.bank, last ? last->np : clipDoc.nonParam(), {}, now.selected);
    };
    rec.grid = [this] { return (double) getUiState().gridBeats; };
    rec.bendRange = [this] { return readInst().bendRange; };
    rec.wheelTargets = [this]
    {
        return std::array<int, 2> { (int) nonParam.mod1Target.load (std::memory_order_relaxed), (int) nonParam.mod2Target.load (std::memory_order_relaxed) };
    };
    rec.toast = [this] (const std::string& text, int ms) { say (text, ms); };
    rec.liveTemplate = [this] { return getLiveTemplate(); };
    recorder = std::make_unique<doc::Recorder> (std::move (rec));
    clipDoc.onBeforeEdit = [this]
    {
        if (loadingState.load() == 0 && ! recorder->isAdding())
            recorder->endPass();
    };

    clipDoc.replace (firstOpenClip());
    resetHistory();
    sampleManager->loadStarter (sounds::kDefaultStarter, 1, doc::LoadOrigin::startup);

    // A new instance opens with the tool tabs folded, so the roll has the room (plan 7.7 decision 6: the prototype folds
    // them on a first open in a window under 900 px high, and a new window here is 680). A project keeps the fold it
    // was saved with (UIST).
    uiState = newUiState();

    // Frees the versions the audio thread no longer reads, 10 times a second (plan 1.3).
    startTimerHz (kCollectHz);
}

StrandLockProcessor::~StrandLockProcessor()
{
    stopTimer();
    clipDoc.onClipChanged = nullptr;
    clipDoc.onBankChanged = nullptr;
    clipDoc.onLiveTemplateChanged = nullptr;
    clipDoc.onBeforeEdit = nullptr;
    sampleManager.reset();   // stops the worker (it may be making a sound)
    publisher.reset();       // stops the compiler
    cancelPendingUpdate();
    for (auto* p : paramList)
        p->removeListener (this);
}

void StrandLockProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    // The audio thread is idle here (a host calls prepareToPlay between blocks, never during one).
    recTap->interrupted();   // keys Rec heard go down end here
    hearNext.waiting = false;   // T1: a note asked for before this is not heard after it
    engine->prepare (sampleRate);
    engine->setInst (params::readInst (paramRefs, nonParam));
    engine->setBypass (params::readBypass (paramRefs));
    engine->snapRamps();   // plan 2.3: the first block plays the parameters as they are, with no ramp from the defaults
    hostSync.prepare (engine->sampleRate());
    patternTriggers.reset();
    playingSlot.store (-1, std::memory_order_release);
    ringingMs.store (0.0f, std::memory_order_relaxed);
    displayInterval = engine::displayEvery (engine->sampleRate());
    samplesSinceDisplay = 0;
    clipSilenced = false;
    firstBlock = true;
    displayFramesWritten = 0;
    snapRampsPending.store (false);
    diag.prepare (sampleRate, samplesPerBlock);

    // The sound and the clip asked for before (a new instance's default, a state load still on its way) are
    // there for the first block. The worker never needs this thread, so the wait cannot deadlock. A sound the
    // user picked is not waited for: only this thread can publish it, after this returns (fix pass RT2-5).
    sampleManager->waitForSelfPublished (kLoadWaitMs);
    waitForSnapshot (kLoadWaitMs);

    // From here the audio thread may run: the first acquire () hands the engine the current versions again
    // (Engine::prepare dropped its pointers).
    for (auto& s : snapshots)
        s->setPrepared (true);
    samples.setPrepared (true);
}

void StrandLockProcessor::releaseResources()
{
    // The engine first lets go of every version (its voices stop), so the exchanges may free what they like.
    recTap->interrupted();
    engine->forgetVersions();
    ringingMs.store (0.0f, std::memory_order_relaxed);
    for (auto& s : snapshots)
        s->setPrepared (false);
    samples.setPrepared (false);
}

void StrandLockProcessor::reset()
{
    // The host clears the plugin's tails (VST3 setProcessing (false)); never during a block.
    recTap->interrupted();
    engine->reset();
    ringingMs.store (0.0f, std::memory_order_relaxed);
    hostSync.reset();
    patternTriggers.reset();
    hearNext.waiting = false;
    songRan = false;
}

bool StrandLockProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    // An instrument: no audio input at all, and one stereo output.
    return layouts.getMainInputChannelSet().isDisabled()
        && layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

juce::AudioProcessorParameter* StrandLockProcessor::getBypassParameter() const
{
    return paramList[(std::size_t) params::index (params::P::bypass)];
}

//==================================================================================================
// The audio path (PLUGIN-PLAN 1.3, 1.10): nothing here allocates, locks, waits, logs or touches a file.

void StrandLockProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;

    const int n = buffer.getNumSamples();
    for (int ch = 2; ch < buffer.getNumChannels(); ++ch)
        buffer.clear (ch, 0, n);

    // What the host says about this block, and its MIDI, for the Diagnostics page.
    const auto hostBlock = diag::readHostBlock (getPlayHead(), n, isNonRealtime());
    diag.audioBlock (hostBlock);
    for (const auto meta : midi)
        diag.audioMidi (meta.data, meta.numBytes, juce::jlimit (0, n, meta.samplePosition));

    // The newest versions (one atomic exchange each), the parameters and the editor's commands.
    auto& eng = *engine;
    auto& tap = *recTap;   // M8 W3: Rec's ear between the inputs and the engine

    // M8.5: how the bank plays, then every pattern's newest snapshot (the compiler publishes them in the other order).
    const std::uint64_t served = publisher->servedClipVersion();   // T1: before the settings and the snapshots it speaks of
    const auto play = publisher->playSettings();
    audioSelected = play.selected;
    std::uint32_t newSnapshots = 0;   // one bit per slot
    for (std::size_t s = 0; s < snapshots.size(); ++s)
        if (snapshots[s]->acquire())
            newSnapshots |= 1u << s;

    // Preview (U5, M6): Kalan's switch, read every block (a click may come at any time).
    const std::uint32_t previewWord = previewSwitch.read();
    hostSync.setPreview (host::PreviewSwitch::isOn (previewWord));
    const auto jumps = previewJumps.load (std::memory_order_acquire);   // T1: before the marker, which is set before the count
    hostSync.setStart (startMarker.load (std::memory_order_acquire), jumps);
    const bool hostRuns = hostBlock.hasPosition && hostBlock.playing;
    if (hostPlays.exchange (hostRuns, std::memory_order_acq_rel) != hostRuns)
        hostPlayChanges.fetch_add (1, std::memory_order_acq_rel);

    // The transport for this block: the host's, or Preview's own clock while Cubase is stopped.
    const bool plays = buffer.getNumChannels() >= 2 && n > 0;
    host::BlockTransport transport;
    if (plays)
    {
        const core::Snapshot* clip = snapshots[(std::size_t) audioSelected]->current();
        const double clipBeats = clip != nullptr ? (double) std::max (1, clip->bars) * (double) std::max (1, clip->beatsPerBar) : 0.0;
        transport = hostSync.plan (hostBlock, n, clip != nullptr ? clip->offsetBeats : 0.0, clip == nullptr || clip->loop, clipBeats);

        host::TriggerSettings zone;
        zone.on = play.triggered;
        zone.locked = play.locked;
        zone.zoneStart = play.zoneStart;
        for (std::size_t s = 0; s < snapshots.size(); ++s)
            if (const auto* pattern = snapshots[s]->current())
            {
                zone.offsets[s] = pattern->offsetBeats;
                zone.once[s] = pattern->loop ? 0.0 : (double) std::max (1, pattern->bars) * (double) std::max (1, pattern->beatsPerBar);
            }
        patternTriggers.set (zone);
        patternTriggers.beginBlock (transport, n, eng.sampleRate());
    }

    // Decision 3: while the sound a state load asked for is not there yet, clip notes are silent. Read after the
    // snapshot: a load names its sound before it hands its clip to the compiler, so a block that takes the new
    // clip also sees the wait (fix pass RT2-2).
    const bool waitingForSound = awaitedSound.load (std::memory_order_acquire) > sampleManager->finishedRequest();
    if (waitingForSound)
        diag.audioWaitingForSound();
    const bool silenceChanges = waitingForSound != clipSilenced;
    const bool soundArrived = clipSilenced && ! waitingForSound;
    clipSilenced = waitingForSound;
    for (std::size_t s = 0; s < snapshots.size(); ++s)
        if (silenceChanges || (newSnapshots & (1u << s)) != 0)
            eng.setPattern ((int) s, clipSilenced ? nullptr : snapshots[s]->current(), clipSilenced ? 0 : snapshots[s]->currentEpoch());
    // Preview plays the selected pattern, whatever Play says.
    const bool previewing = plays ? transport.previewing : hostSync.isPreviewing();
    tap.setBankPlay (play.triggered && ! previewing, audioSelected);
    // the clip notes under way come in where they are, not at their next start (fix pass HMS-3)
    if (soundArrived)
        eng.rechase();
    if (samples.acquire())
        eng.setSample (samples.current(), samples.currentEpoch());

    // M7 V3: on a Region excerpt kept in the project, the Region maps onto the excerpt (ParamBridge::readInst).
    eng.setInst (params::readInst (paramRefs, nonParam, samples.current()));
    eng.setBypass (params::readBypass (paramRefs));
    if (snapRampsPending.exchange (false, std::memory_order_acq_rel) || firstBlock)
        eng.snapRamps();   // plan 2.3: the first block and a state load play their values at once
    firstBlock = false;

    // T1 (7.14 decision 5): what is heard while editing ends when Cubase or Preview starts, with another pattern on screen, and
    // with a project load.
    const bool songRuns = plays ? transport.start.playing : songRan;
    const bool songStarts = songRuns && (! songRan || (transport.restart && ! transport.previewing));
    songRan = songRuns;
    if (hearForget.exchange (false, std::memory_order_acq_rel) || songStarts)
    {
        hearNext.waiting = false;
        eng.hearStop();
    }
    eng.hearOnly (audioSelected);

    tap.beginBlock();

    doc::UiCommand command;
    while (commands->pop (command))
        applyCommand (command);
    if (plays)
        playHearNext (served, transport.start.bpm, n);

    // The transport (split where a host cycle wraps inside the block) and the MIDI, each at its own sample.
    if (plays)
    {
        if (transport.previewEnded)
        {
            // Cubase plays (or a clip that does not loop ended): the switch goes off, unless a click changed it after
            // this block read it (the click count in the upper bits then differs, and the click stands). Cubase's Play
            // is counted, so the Sample tab can say why Preview stopped.
            const bool off = previewSwitch.turnOffIf (previewWord);
            if (off && transport.start.playing)
                previewStops.fetch_add (1, std::memory_order_acq_rel);
        }
        const host::MidiSettings settings { nonParam.mod1Cc.load (std::memory_order_relaxed), nonParam.mod2Cc.load (std::memory_order_relaxed), &midiLearn,
                                            &patternTriggers };
        host::MidiRouter::renderBlock (tap, transport, midi, settings, buffer.getWritePointer (0), buffer.getWritePointer (1), n);
    }
    else
    {
        buffer.clear();
    }
    for (int w = 0; w < 2; ++w)   // M8 W3: the Mod wheels tab shows them
        shownWheel[(std::size_t) w].store ((float) eng.wheelNow (w), std::memory_order_relaxed);
    shownBend.store ((float) eng.bendNow(), std::memory_order_relaxed);
    shownSustain.store (eng.isSustained(), std::memory_order_relaxed);
    previewPlaying.store (hostSync.isPreviewing(), std::memory_order_release);
    playingSlot.store (eng.playingPattern(), std::memory_order_release);
    ringingMs.store ((float) eng.longestTailMs(), std::memory_order_relaxed);
    // M7 V4 (plan 7.9 decision 7b): Preview's switch as this block read it, and its clock's beat, for the Diagnostics
    // page and Copy report.
    diag.audioPreview (hostSync.isPreviewOn(), hostSync.isPreviewing(), hostSync.previewBeat());

    // The versions the engine still reads (a releasing voice's old note, a stolen voice's old sample) stay;
    // the 10 Hz collect frees the rest.
    // (M8.6: every snapshot version by name, so a 20 s tail keeps its own and not every one made meanwhile.)
    engine::Engine::SnapshotReads reads;
    eng.snapshotReads (reads);
    for (std::size_t s = 0; s < snapshots.size(); ++s)
        snapshots[s]->setReads (reads.epochs[s].data(), reads.count[s]);
    samples.setInUse (eng.minEpochInUse (engine::VersionKind::sample));

    // About 30 display frames a second for the waveform strip (the worklet's rule), and the engine's figures for
    // the Diagnostics page.
    samplesSinceDisplay += n;
    if (samplesSinceDisplay >= displayInterval)
    {
        samplesSinceDisplay = 0;
        eng.fillDisplay (displaySlot->beginWrite());
        displaySlot->endWrite();
        ++displayFramesWritten;

        const auto st = eng.stats();
        diag::DiagModel::EngineFigures f;
        f.voices = st.voices;
        f.steals = st.steals;
        f.cuts = st.cuts;
        f.nonFinite = st.nonFinite;
        f.filterResets = st.filterResets;
        diag.audioEngine (f);
    }

    // One more block: the Sample tab's paused-host check counts them (M6, plan 7.8 decision 3).
    blocksProcessed.fetch_add (1, std::memory_order_acq_rel);
}

/** T1: Cubase asked for no sound for a while after this was pushed: it is no longer what the mouse does. */
static bool tooLate (std::uint32_t stamp, std::uint32_t limitMs = 1000u) noexcept
{
    return juce::Time::getMillisecondCounter() - stamp > limitMs;
}

void StrandLockProcessor::applyCommand (const doc::UiCommand& command) noexcept
{
    auto& eng = *engine;
    switch (command.kind)
    {
        case doc::UiCommandKind::auditionOn:
        {
            if (command.key)   // M8 W3: a key on the piano strip is played live, and Rec hears it
            {
                recTap->noteOn (static_cast<double> (command.note), command.velocity);
                break;
            }
            engine::NoteOnOpts opts;
            opts.startPos = command.startPos;
            opts.audition = true;   // it plays the sound or the note as it is, never the live template
            eng.noteOn (static_cast<double> (command.note), command.velocity, opts);
            break;
        }
        case doc::UiCommandKind::auditionOff:
            if (command.key)
                recTap->noteOff (static_cast<double> (command.note));
            else
                eng.noteOff (static_cast<double> (command.note));
            break;
        case doc::UiCommandKind::letGoWheel:
            recTap->releaseController (command.wheel == 1 ? engine::Ctrl::mod2 : engine::Ctrl::mod1);
            break;
        case doc::UiCommandKind::setController:   // M8 W3: the Mod wheels tab's wheels, Bend and Sustain
            recTap->setController (static_cast<engine::Ctrl> (command.wheel), command.velocity);
            break;
        case doc::UiCommandKind::midiLearnArm:
            midiLearn.arm (command.wheel);
            break;
        case doc::UiCommandKind::allNotesOff:
            hearNext.waiting = false;
            recTap->allNotesOff();
            patternTriggers.letGo();
            break;
        case doc::UiCommandKind::rawAuditionOn:   // M7 V4: the sound as recorded, held outside the Region
            eng.rawAuditionOn (command.startPos);
            break;
        case doc::UiCommandKind::rawAuditionOff:
            eng.rawAuditionOff();
            break;
        case doc::UiCommandKind::hearNote:   // T1
        case doc::UiCommandKind::hearChord:
            if (! tooLate (command.stamp))
            {
                hearNext = HearNext();   // a newer one replaces one that still waits
                hearNext.what = command;
                hearNext.waiting = true;
            }
            break;
        case doc::UiCommandKind::hearTone:
            hearNext.waiting = false;
            if (! tooLate (command.stamp))
                eng.hearTone (command.startPos, command.velocity, command.key);
            break;
        case doc::UiCommandKind::hearLetGo:
            hearNext.letGo = true;
            eng.hearLetGo();
            break;
        case doc::UiCommandKind::hearStop:
            hearNext.waiting = false;
            eng.hearStop();
            break;
        case doc::UiCommandKind::previewStart:   // Preview's switch is setPreview's atomic word, read every block (M6)
        case doc::UiCommandKind::previewStop:
            break;
    }
}

//==================================================================================================
// Hearing notes (T1, PLUGIN-PLAN 7.14 decisions 1 to 8). A request goes to the audio thread as plain data. It waits there until
// the engine has the clip version that holds the edit before it (playHearNext).

void StrandLockProcessor::hearNote (const std::string& noteId)
{
    commands->push (doc::UiCommand::hearNote (clipDoc.selectedSlot(), core::idHash (std::string_view (noteId)), clipDoc.version(), false,
                                              juce::Time::getMillisecondCounter()));
}

void StrandLockProcessor::hearChordAt (const std::string& noteId)
{
    commands->push (doc::UiCommand::hearNote (clipDoc.selectedSlot(), core::idHash (std::string_view (noteId)), clipDoc.version(), true,
                                              juce::Time::getMillisecondCounter()));
}

void StrandLockProcessor::hearTone (double pitch, double velocity, bool again)
{
    commands->push (doc::UiCommand::hearTone (pitch, velocity, again, juce::Time::getMillisecondCounter()));
}

void StrandLockProcessor::hearLetGo()
{
    commands->push (doc::UiCommand::hearLetGo());
}

void StrandLockProcessor::hearStop()
{
    commands->push (doc::UiCommand::hearStop());
}

void StrandLockProcessor::playHearNext (std::uint64_t served, double bpm, int numSamples) noexcept
{
    if (! hearNext.waiting)
        return;
    const auto& what = hearNext.what;
    // It may have waited here for its clip version while Cubase stood still: its samples do not count then, so the clock does. (Twice
    // the second of below, so a wait that Cubase's blocks went on through ends by the count and not by this.)
    if (tooLate (what.stamp, 2000u))
    {
        hearNext.waiting = false;
        return;
    }
    if (served >= what.clipVersion && ! clipSilenced)
    {
        hearNext.waiting = false;
        if (what.slot != audioSelected)
            return;   // another pattern came on screen meanwhile
        engine->hearNote (what.slot, what.idHash, bpm, what.kind == doc::UiCommandKind::hearChord);
        if (hearNext.letGo)
            engine->hearLetGo();
        return;
    }
    hearNext.waited += numSamples;
    if (static_cast<double> (hearNext.waited) >= engine->sampleRate())
        hearNext.waiting = false;   // its clip version never came: better silent than an older one
}

//==================================================================================================

void StrandLockProcessor::setPreview (bool on)
{
    // A new click count above the on bit: the audio thread turns the switch off only while it still holds the word it
    // read at the start of its block, so a click made after that block began always stands (host::PreviewSwitch).
    previewSwitch.set (on);
}

void StrandLockProcessor::setStartMarker (double beat)
{
    if (std::isfinite (beat))
        startMarker.store (std::max (0.0, beat), std::memory_order_release);
}

void StrandLockProcessor::clearStartMarker()
{
    startMarker.store (std::numeric_limits<double>::quiet_NaN(), std::memory_order_release);
}

std::optional<double> StrandLockProcessor::getStartMarker() const
{
    const double beat = startMarker.load (std::memory_order_acquire);
    return std::isnan (beat) ? std::nullopt : std::optional<double> (beat);
}

void StrandLockProcessor::playFromStart()
{
    previewJumps.fetch_add (1, std::memory_order_acq_rel);
    setPreview (true);
}

//==================================================================================================
// Rec, the mod wheels and MIDI Learn (M8 W3).

void StrandLockProcessor::setRecArmed (bool on)
{
    if (on == recTap->isArmed())
        return;
    if (on)
    {
        if (recForget.exchange (false))
            recorder->forget();
        const auto lostSoFar = recTap->droppedEvents();
        recorder->arm (recTap->arm(), lostSoFar);
        return;
    }
    recTap->disarm();
    recorder->take (recTap->getQueue());
    recorder->finish (recTap->lastBeat(), recTap->droppedEvents());
}

void StrandLockProcessor::hearAudioThread()
{
    if (recForget.exchange (false))
        recorder->forget();   // another project: nothing recorded so far belongs to this clip
    recorder->take (recTap->getQueue());
    if (editHeld && editHeld())
        return;   // a drag is held: the notes, and a CC learned (an undo step), wait until it ends
    recorder->play();

    if (const auto heard = midiLearn.takeHeard())
    {
        const auto [wheel, cc] = *heard;
        if (wheel != learning)
            return;   // learning was stopped meanwhile
        learning = -1;
        auto s = clipDoc.instState();
        (wheel == 1 ? s.mod2Cc : s.mod1Cc) = (std::uint8_t) cc;
        clipDoc.setInstState (s);
        pushUndoStep ("Learn CC", {});   // sl-ui.js: patchInst ({ mod1: { cc } }, 'Learn CC')
        say ("Mod " + std::to_string (wheel + 1) + " now follows CC " + std::to_string (cc), 2400);
    }
}

void StrandLockProcessor::finishRecPass()
{
    hearAudioThread();
    recorder->endPass();
}

void StrandLockProcessor::learnWheel (int wheel)
{
    (void) midiLearn.takeHeard();   // a CC heard for the wheel before this click no longer counts
    learning = wheel != learning && (wheel == 0 || wheel == 1) ? wheel : -1;
    commands->push (doc::UiCommand::midiLearnArm (learning));
}

void StrandLockProcessor::setWheelTarget (int wheel, int lane)
{
    auto s = clipDoc.instState();
    auto& target = wheel == 1 ? s.mod2Target : s.mod1Target;
    target = lane >= 0 && lane < core::kNumLanes ? core::kLanes[lane].code : "off";
    clipDoc.setInstState (s);
    pushUndoStep (wheel == 1 ? "Mod 2 target" : "Mod 1 target", {});   // sl-ui.js: patchInst ({ mod1: { target } }, 'Mod 1 target')
}

static model::NotePtr noteOfClip (const model::ClipPtr& clip, const std::string& id)
{
    if (clip != nullptr && ! id.empty())
        for (const auto& n : clip->notes)
            if (n->id == id)
                return n;
    return nullptr;
}

model::NotePtr StrandLockProcessor::getLiveTemplate() const
{
    return noteOfClip (clipDoc.current(), clipDoc.instState().liveTemplate);
}

bool StrandLockProcessor::setLiveTemplate (const std::string& noteId)
{
    finishRecPass();   // Rec's notes so far are built with the template they were played with
    auto s = clipDoc.instState();
    if (s.liveTemplate == noteId || (! noteId.empty() && noteOfClip (clipDoc.current(), noteId) == nullptr))
        return false;
    s.liveTemplate = noteId;
    clipDoc.setInstState (s);
    const bool pushed = pushUndoStep (noteId.empty() ? "Clear live template" : "Live template", {});
    say (noteId.empty() ? "Live template cleared: the keys you play use the lanes' normal values" : "The keys you play now follow this note's lanes", 3000);
    return pushed;
}

void StrandLockProcessor::timerCallback()
{
    collectVersions();
    hearAudioThread();   // M8 W3

    // M7: the suggestions follow the sound that plays; a root suggestion for a new Region is asked for once the Region
    // has stayed put for 250 ms (sl-ui.js suggestRoot); E3 ends once the engine changes by other means.
    syncSound();
    if (rootDueMs >= 0.0 && juce::Time::getMillisecondCounterHiRes() >= rootDueMs)
    {
        rootDueMs = -1.0;
        const auto r = currentRegion();
        sampleManager->suggestRoot (r.first, r.second);
    }
    updateEngineSuggestion();

    if (! waitingKits.empty())
        deliverSoundLoads();   // M8.5: the drag that held a kit back may have ended

    // M7 V3: the library switch is the person's (another StrandLock may have changed it); the sound kept in the project
    // follows the sound, the switch, the answer and the Region (an excerpt once the Region has settled).
    sampleManager->setLibraryOn (userSettings->libraryOn());
    deliverEmbed();
    syncEmbed (false);
}

juce::AudioProcessorEditor* StrandLockProcessor::createEditor()
{
    return new StrandLockEditor (*this);
}

//==================================================================================================
// Diagnostics: which parameter changes are the host's.

void StrandLockProcessor::parameterValueChanged (int parameterIndex, float newValue)
{
    // A change while StrandLock's own control holds a gesture is the user's; one during a state load is the
    // load's. Anything else came from the host (automation, Quick Controls, its generic editor).
    if (parameterIndex < 0 || parameterIndex >= params::kNumParams || loadingState.load() > 0
        || inGesture[(std::size_t) parameterIndex].load())
        return;
    diag.hostParameterChanged (parameterIndex, paramList[(std::size_t) parameterIndex]->convertFrom0to1 (newValue));
}

void StrandLockProcessor::parameterGestureChanged (int parameterIndex, bool gestureIsStarting)
{
    if (parameterIndex >= 0 && parameterIndex < params::kNumParams)
        inGesture[(std::size_t) parameterIndex].store (gestureIsStarting);
}

//==================================================================================================
// The document.

doc::ParamValues StrandLockProcessor::currentParamValues() const
{
    doc::ParamValues v {};
    for (int i = 0; i < params::kNumParams; ++i)
        v[(std::size_t) i] = params::plainValueOf (*paramList[(std::size_t) i]);
    return v;
}

void StrandLockProcessor::resetHistory()
{
    doc::DocState start;
    auto now = clipDoc.state();
    start.bank = std::move (now.bank);
    start.slot = start.undoSlot = now.selected;
    start.np = clipDoc.nonParam();
    start.pv = currentParamValues();
    const std::lock_guard<std::mutex> hold (historyLock);
    history.reset (std::move (start));
}

doc::EditOutcome StrandLockProcessor::editClip (const std::string& label, model::EditResult proposed)
{
    auto out = clipDoc.apply (std::move (proposed));
    if (out.accepted)
    {
        const auto now = clipDoc.state();
        const std::lock_guard<std::mutex> hold (historyLock);
        history.push (label, now.bank, clipDoc.nonParam(), {}, now.selected);
    }
    return out;
}

bool StrandLockProcessor::pushUndoStep (const std::string& label, const std::vector<params::P>& changed)
{
    std::vector<std::pair<int, float>> values;
    for (const auto p : changed)
    {
        const int i = params::index (p);
        if (i >= 0 && i < params::kNumParams && i != params::index (params::P::bypass))
            values.emplace_back (i, params::plainValueOf (*paramList[(std::size_t) i]));
    }
    recorder->endPass();   // M8 W3: a parameter's change reaches no document edit, so Rec's notes become their step here
    const auto now = clipDoc.state();
    const std::lock_guard<std::mutex> hold (historyLock);
    return history.push (label, now.bank, clipDoc.nonParam(), values, now.selected);
}

doc::EditOutcome StrandLockProcessor::editClip (const std::string& label, model::Clip proposed)
{
    model::EditResult r;
    r.clip = std::move (proposed);
    return editClip (label, std::move (r));
}

void StrandLockProcessor::writeParams (const std::vector<std::pair<int, float>>& values)
{
    for (const auto& [i, v] : values)
    {
        if (i < 0 || i >= params::kNumParams || i == params::index (params::P::bypass))
            continue;
        auto& p = *paramList[(std::size_t) i];
        p.beginChangeGesture();
        params::setPlainValue (p, i, v);
        p.endChangeGesture();
    }
}

void StrandLockProcessor::applyRest (const doc::EditHistory::Step& step)
{
    // T1: Undo of Reset everything puts back what the reset changed beside the document; Redo takes it away again. The theme,
    // the window's size and the UI Scale are the person's, as they are now.
    if (step.undoneReset == nullptr && step.redoneReset == nullptr)
        return;
    const auto& rest = step.undoneReset != nullptr ? *step.undoneReset : *step.redoneReset;
    const bool undo = step.undoneReset != nullptr;
    keepInProject.store (undo ? rest.keepInProjectBefore : true);
    const std::lock_guard<std::mutex> hold (stateLock);
    auto ui = undo ? rest.uiBefore : rest.uiAfter;
    keepPersonsUi (ui, uiState);
    uiState = std::move (ui);
    parmExtras = undo ? rest.parmExtras : std::vector<state::ParmEntry> {};
    parmTrailing = undo ? rest.parmTrailing : state::Bytes {};
    kept = undo ? rest.kept : state::KeptLayout {};
    ++uiStateChanges;
}

void StrandLockProcessor::applyStep (const doc::EditHistory::Step& step)
{
    applyRest (step);
    const auto soundBefore = clipDoc.soundRef();
    const bool soundChanges = ! state::sameSound (soundBefore, step.state.np.sound);
    const auto regionBefore = currentRegion();
    auto values = step.params;
    if (soundChanges)
    {
        // Plan 2.4 (sl-ui.js applyState): the root belongs to the sound. The sound leaving keeps the root and cents it
        // has now, and the sound coming back brings its own, whatever the steps' parameter values say.
        rememberRoot (soundBefore, currentRoot(), currentCents());
        if (const auto own = rootOf (step.state.np.sound))
        {
            const int rootIndex = params::index (params::P::rootNote), centsIndex = params::index (params::P::rootCents);
            values.erase (std::remove_if (values.begin(), values.end(),
                                          [rootIndex, centsIndex] (const std::pair<int, float>& v) { return v.first == rootIndex || v.first == centsIndex; }),
                          values.end());
            values.emplace_back (rootIndex, (float) own->first);
            values.emplace_back (centsIndex, own->second);
        }
    }
    writeParams (values);
    auto np = step.state.np;
    keepCacheOf (np.sound);    // the analysis cache is the file's (M7): the newest one known stays
    keepAnswerOf (np.sound);   // M7 V3: so is the answer to the 20-50 MB question, and the switch is the project's as it is now
    if (np.sound.kind == state::kSampleFile)
        np.sound.file.keepInProject = keepInProject.load() ? 1 : 0;
    clipDoc.setNonParam (np);
    // M8.5 (7.11 decision 10): the slot the step was made in is selected, with the bank as it was
    const bool otherSlot = step.slot != clipDoc.selectedSlot();
    clipDoc.replaceBank (step.state.bank, step.slot);
    if (otherSlot && recTap->isArmed())
    {
        // the keys still down were played over another pattern: Rec goes on here with the next key
        recTap->disarm();
        recorder->forget();
        setRecArmed (true);
    }
    if (soundChanges)
        sampleManager->loadRef (np.sound, doc::LoadOrigin::undo, saudFor (np.sound), keepInProject.load());

    wantsUsedFile.store (false);   // M8 W2: an import's word about its sound file goes with the import

    // A root suggestion belongs to the Region it was heard in (sl-ui.js applyState: if (regionMoved) suggestRoot ()).
    const auto regionAfter = currentRegion();
    if (! sameRegion (regionBefore.first, regionBefore.second, regionAfter.first, regionAfter.second))
        regionChanged();
}

bool StrandLockProcessor::undo()
{
    finishRecPass();
    std::optional<doc::EditHistory::Step> step;
    {
        const std::lock_guard<std::mutex> hold (historyLock);
        step = history.undo();
    }
    if (step)
        applyStep (*step);
    return step.has_value();
}

bool StrandLockProcessor::redo()
{
    finishRecPass();
    std::optional<doc::EditHistory::Step> step;
    {
        const std::lock_guard<std::mutex> hold (historyLock);
        step = history.redo();
    }
    if (step)
        applyStep (*step);
    return step.has_value();
}

bool StrandLockProcessor::canUndo() const
{
    if (recorder->passNotes() > 0)
        return true;   // M8 W3: Undo makes them a step, then takes it back
    const std::lock_guard<std::mutex> hold (historyLock);
    return history.canUndo();
}

bool StrandLockProcessor::canRedo() const
{
    const std::lock_guard<std::mutex> hold (historyLock);
    return history.canRedo();
}

std::optional<std::string> StrandLockProcessor::undoLabel() const
{
    if (recorder->passNotes() > 0)
        return recorder->passLabel();
    const std::lock_guard<std::mutex> hold (historyLock);
    return history.undoLabel();
}

std::optional<std::string> StrandLockProcessor::redoLabel() const
{
    const std::lock_guard<std::mutex> hold (historyLock);
    return history.redoLabel();
}

//==================================================================================================
// The pattern bank (M8.5).

bool StrandLockProcessor::selectPattern (int slot)
{
    if (model::bankSlot (slot) == clipDoc.selectedSlot() || (editHeld && editHeld()))
        return false;   // each step of a held drag starts from the clip it began with, which is another pattern's
    finishRecPass();
    const bool armed = recTap->isArmed();
    if (armed)
        setRecArmed (false);   // the keys still down end in the pattern they were played in
    clipDoc.select (slot);
    if (armed)
        setRecArmed (true);
    return true;
}

StrandLockProcessor::PatternOutcome StrandLockProcessor::changeBank (const std::string& label, const model::BankEdit& edit)
{
    PatternOutcome out;
    out.slot = edit.slot;
    if (edit.refused)
    {
        out.refused = true;
        out.message = edit.message;
        say (edit.message, 5000);
        return out;
    }
    if (! edit.changed)
        return out;
    clipDoc.changeBank (edit.bank);
    const std::lock_guard<std::mutex> hold (historyLock);
    out.done = history.push (label, clipDoc.bank(), clipDoc.nonParam(), {}, edit.slot);
    return out;
}

namespace
{
    std::string patternNumber (int slot) { return "pattern " + std::to_string (model::bankSlot (slot) + 1); }
}

StrandLockProcessor::PatternOutcome StrandLockProcessor::renamePattern (int slot, const std::string& name)
{
    finishRecPass();
    return changeBank ("Rename " + patternNumber (slot), model::renamePattern (clipDoc.bank(), slot, name));
}

StrandLockProcessor::PatternOutcome StrandLockProcessor::duplicatePattern (int slot)
{
    finishRecPass();
    return changeBank ("Duplicate " + patternNumber (slot), model::duplicatePattern (clipDoc.bank(), slot));
}

StrandLockProcessor::PatternOutcome StrandLockProcessor::pastePattern (int slot)
{
    finishRecPass();
    return changeBank ("Paste " + patternNumber (slot), model::pastePattern (clipDoc.bank(), slot, copiedPattern));
}

StrandLockProcessor::PatternOutcome StrandLockProcessor::clearPattern (int slot)
{
    finishRecPass();
    return changeBank ("Clear " + patternNumber (slot), model::clearPattern (clipDoc.bank(), slot));
}

bool StrandLockProcessor::copyPattern (int slot)
{
    const auto now = clipDoc.bank();
    const auto& pattern = now.slots[(std::size_t) model::bankSlot (slot)];
    if (! pattern.used())
        return false;
    copiedPattern = pattern;
    return true;
}

doc::EditOutcome StrandLockProcessor::setPatternBars (int bars)
{
    finishRecPass();
    model::Clip next = *clipDoc.current();
    next.bars = juce::jlimit (1, kMostBars, bars);
    return editClip ("Bars", std::move (next));
}

StrandLockProcessor::PatternOutcome StrandLockProcessor::setBankPlay (model::BankPlay play)
{
    finishRecPass();
    model::BankEdit edit;
    edit.bank = clipDoc.bank();
    edit.slot = clipDoc.selectedSlot();
    edit.changed = edit.bank.play != (std::uint8_t) play;
    edit.bank.play = (std::uint8_t) play;
    return changeBank (play == model::BankPlay::triggered ? "Play: Triggered" : "Play: Follow song", edit);
}

StrandLockProcessor::PatternOutcome StrandLockProcessor::setBankStart (model::BankStart start)
{
    finishRecPass();
    model::BankEdit edit;
    edit.bank = clipDoc.bank();
    edit.slot = clipDoc.selectedSlot();
    edit.changed = edit.bank.start != (std::uint8_t) start;
    edit.bank.start = (std::uint8_t) start;
    return changeBank (start == model::BankStart::lockedToTheSong ? "Start: Locked to the song" : "Start: From the note", edit);
}

StrandLockProcessor::PatternOutcome StrandLockProcessor::setTriggerZoneStart (int midiNote)
{
    finishRecPass();
    const auto zone = (std::uint8_t) juce::jlimit (0, model::kMaxTriggerZoneStart, midiNote);
    model::BankEdit edit;
    edit.bank = clipDoc.bank();
    edit.slot = clipDoc.selectedSlot();
    edit.changed = edit.bank.triggerZoneStart != zone;
    edit.bank.triggerZoneStart = zone;
    return changeBank ("Trigger notes from " + core::noteName ((double) zone), edit);
}

double StrandLockProcessor::getTailLengthSeconds() const
{
    const auto* plain = paramRefs.values[(std::size_t) params::index (params::P::ampRelease)];
    const double knob = plain != nullptr ? (double) plain->load (std::memory_order_relaxed) : 0.0;
    const double ms = juce::jmax (knob, (double) ringingMs.load (std::memory_order_relaxed));
    return ms > engine::kLongReleaseMs ? ms / 1000.0 : 0.0;
}

//==================================================================================================
bool StrandLockProcessor::waitForSnapshot (int timeoutMs)
{
    // the clip's newest version, and (M8 W4) the live template's newest change, which can come without one
    return publisher->waitForVersion (clipDoc.version(), timeoutMs) && publisher->waitForNewest (timeoutMs);
}

void StrandLockProcessor::collectVersions()
{
    for (auto& s : snapshots)
        s->collect();
    samples.collect();
}

//==================================================================================================
// Sounds.

std::uint64_t StrandLockProcessor::loadStarterSound (sounds::StarterId id, std::int32_t seed)
{
    return sampleManager->loadStarter (id, seed, doc::LoadOrigin::user);
}

std::uint64_t StrandLockProcessor::loadSoundFile (const juce::File& file)
{
    // M7 V3: with the project keeping its sound, a file of up to 20 MB is read into memory once, ready to keep.
    return sampleManager->loadFile (file, doc::LoadOrigin::user, std::nullopt, keepInProject.load());
}

std::uint64_t StrandLockProcessor::loadSoundClip (const juce::File& file, host::ClipPiece piece)
{
    return sampleManager->loadClip (file, std::move (piece), keepInProject.load());
}

void StrandLockProcessor::handleAsyncUpdate()
{
    deliverSoundLoads();
    deliverAnalysis();
    deliverEmbed();   // M7 V3
    deliverPresetSaves();   // M8 W2
}

int StrandLockProcessor::deliverSoundLoads()
{
    int published = 0;
    auto ready = std::move (waitingKits);
    waitingKits.clear();
    for (auto& p : sampleManager->takePending())
        ready.push_back (std::move (p));
    for (auto& p : ready)
    {
        // A load that a newer request overtook (a project or an Undo that came in meanwhile, another pick) changes
        // nothing: not the parameters, not the document. commit () would refuse it, but only after the patch
        // (fix pass RT2-1).
        if (p.view == nullptr || ! sampleManager->isNewest (p.request))
            continue;
        const bool isKit = p.kit != nullptr;
        if (isKit && editHeld && editHeld())
        {
            // M8.5: a drag held on the roll goes on from the clip it began with, so it would put the old pattern's notes into the
            // kit. The kit waits until it ends (timerCallback).
            waitingKits.push_back (std::move (p));
            continue;
        }
        const bool isReset = isKit && p.request == resetRequest;   // T1: Reset everything, an instrument that is no file
        const bool recWasOn = isKit && recTap->isArmed();
        const bool recGoesOn = recWasOn && ! isReset;
        if (recWasOn)
            setRecArmed (false);   // the keys still down belong to the pattern before
        const int slotBefore = clipDoc.selectedSlot();
        finishRecPass();   // M8 W3: Rec's notes are their own step before the sound (and an import's clip)
        const auto with = takeExtras (p.request);   // M8 W2: a built-in sound preset or an import
        if (with && with->save)
        {
            // An import's clip goes first: past a cap (4096 notes, 32 MiB) the whole import is refused and nothing changes.
            const auto edit = clipDoc.apply (with->save->clip);
            if (edit.refused)
            {
                say (edit.message, 5000);
                continue;
            }
        }
        // The sound leaving keeps its own root and cents (plan 2.4's SoundMeta), so Undo brings it back with them.
        rememberRoot (clipDoc.soundRef(), currentRoot(), currentCents());

        // The sound's own root and cents and its Region, as host-visible edits (plan 2.4), then the sound. A file Locate
        // found (M7 V3) has no patch: every setting stays as it was.
        // M8 W2: a preset's or an import's settings go in with it, in the same edits.
        auto patch = with ? with->patch : p.patch;
        if (with)
        {
            patch.root = p.patch.root;
            patch.cents = p.patch.cents;
        }
        const auto changed = p.preset != nullptr ? writeSoundPreset (*p.preset, isKit) : params::applyPatch (apvts, patch);
        auto np = clipDoc.nonParam();
        if (isKit)
        {
            np.inst = p.preset->inst;   // the whole instrument: the wheels, key, scale and live template too
        }
        else if (p.preset != nullptr)
        {
            np.inst.seed = p.preset->inst.seed;
            np.inst.regionStartExact = p.preset->inst.regionStartExact;
            np.inst.regionEndExact = p.preset->inst.regionEndExact;
        }
        else if (! p.locate)
        {
            np.inst.regionStartExact = patch.region.start.value_or (p.regionStartExact);
            np.inst.regionEndExact = patch.region.end.value_or (p.regionEndExact);
        }
        if (with)
            params::applyStateFields (np.inst, with->patch);
        np.sound = p.view->ref;
        if (np.sound.kind == state::kSampleFile)
        {
            // M7 V3: the project's switch, and the answer these bytes were given before (another file is asked again)
            np.sound.file.keepInProject = keepInProject.load() ? 1 : 0;
            // M8 W2: a preset that holds its 20-50 MB file brings the answer it was saved with (its copy may be the only one)
            if (p.preset == nullptr || np.sound.file.embedAnswer == 0)
                keepAnswerOf (np.sound);
            else
                rememberAnswer (np.sound);
        }
        std::string label = p.locate ? "Locate " + p.view->name : (p.view->builtIn ? "Sound: " : "Load ") + p.view->name;
        if (! p.locate && p.view->cut && p.view->ref.file.loadedStartFrame > 0 && p.view->ref.file.fileSampleRate > 0.0)
        {
            const auto from = (long long) std::floor ((double) p.view->ref.file.loadedStartFrame / p.view->ref.file.fileSampleRate);
            label += " (from " + std::to_string (from / 60) + ":" + (from % 60 < 10 ? "0" : "") + std::to_string (from % 60) + ")";
        }
        if (isReset)
        {
            label = "Reset everything";
            p.report.message = "Everything is back to how StrandLock starts. Undo brings it all back.";
            p.report.toastMs = 5000;
        }
        else if (p.preset != nullptr)
        {
            label = (isKit ? "Kit: " : "My preset: ") + p.presetName;
            if (p.report.message.empty())
            {
                p.report.message = p.presetName + (isKit ? " loaded: its sound, every setting and its patterns. Undo brings back what was here."
                                                         : " loaded. Your notes stay; Undo brings the previous sound back.");
                p.report.toastMs = isKit ? 4000 : 3000;
            }
        }
        else if (with)
        {
            label = with->label;
            p.report.message = with->toast;
            p.report.toastMs = 4000;
        }
        clipDoc.setNonParam (np);
        if (isKit)
            clipDoc.replaceBank (p.kit->bank, p.kit->selectedSlot);

        // What listening found (M7, decision 2): suggestions only, nothing applies itself.
        Suggestions next;
        next.soundRequest = p.request;
        next.analysis = p.view->analysis;
        const std::string presetId = isReset ? std::string()
                                   : p.preset != nullptr ? (isKit ? "kit:" : "mine:") + p.presetName
                                   : with ? with->presetId : std::string();
        if (! p.view->builtIn && p.preset == nullptr)   // a preset's sound brings its own root, engine and Region
        {
            const auto heard = p.rootHeard;
            if (heard.has_value() && std::abs ((double) (heard->root * 100 + heard->cents) - (double) (60 * 100)) >= 20.0)
                next.root = heard;   // the load set the root to C3 (60, 0); a root within 20 cents of it is no news
            const auto& k = p.view->analysis.key;
            if (k.has_value() && (k->key != (int) np.inst.key || np.inst.scale != sl::analysis::scaleName (k->scale)))
                next.key = k;
            // E3 (sl-ui-sample.js onParts): suggestEngine ({ pitch, seconds, parts }) against the engine playing now.
            ui::rules::SoundInfo info;
            info.pitch = p.view->analysis.pitch.has_value();
            info.seconds = p.view->seconds();
            for (const auto& part : p.view->analysis.parts)
            {
                ui::rules::Part q;
                q.kind = sl::analysis::partKindName (part.kind);
                q.label = part.label;
                q.start = part.start;
                q.end = part.end;
                q.tempoFound = part.tempoFound;
                q.bpm = part.bpm;
                info.parts.emplace_back (std::move (q));
            }
            const auto s = ui::rules::suggestEngine (&info);
            EngineSuggestion e;
            e.engine = s.engine;
            e.text = s.text;
            e.why = s.why;
            e.shownEngine = readInst().engine;
            e.match = e.engine == e.shownEngine;
            next.engine = e;
        }

        if (sampleManager->commit (std::move (p)))
        {
            ++published;
            suggestions = std::move (next);
            seenSound = sampleManager->current();
            rememberCache (np.sound);
            if (np.sound.kind == state::kSampleFile)
                sampleManager->copyToLibrary();   // M7 V3: when the library is on
            wantsUsedFile.store (with && with->save && with->save->soundFile);
            if (! presetId.empty())
            {
                presetLoaded = presetId;
                presetSound = np.sound;
                presetForgotten.store (false);
                if (! isKit)
                    userSettings->setLastSoundPreset (presetId);
            }
            if (with && with->save)
            {
                clipDoc.setSelection ({}, std::string());
                applyImportedUi (*with->save);
            }
            std::shared_ptr<doc::ResetRest> rest;
            if (isReset)
            {
                // T1: what is in no document goes back to a new instance's too; the step keeps what was there for its Undo.
                presetForgotten.store (true);
                rest = std::make_shared<doc::ResetRest>();
                rest->keepInProjectBefore = keepInProject.exchange (true);
                const std::lock_guard<std::mutex> hold (stateLock);
                rest->uiBefore = uiState;
                rest->uiAfter = newUiState();
                keepPersonsUi (rest->uiAfter, uiState);
                uiState = rest->uiAfter;
                rest->parmExtras = std::exchange (parmExtras, {});
                rest->parmTrailing = std::exchange (parmTrailing, {});
                rest->kept = std::exchange (kept, state::KeptLayout {});
                ++uiStateChanges;
            }
            const auto now = clipDoc.state();
            const std::lock_guard<std::mutex> hold (historyLock);
            // The step keeps the clip of the last finished edit, not the document's: a load can finish while a roll
            // drag is held, and the document then shows the drag's unfinished clip, which no undo step may keep. The
            // drag's own step comes on its release (fix pass R4T-2).
            const auto last = history.current();
            const bool ownClip = isKit || (with && with->save);   // an import brings its clip, a kit all its patterns
            history.push (label, last.has_value() && ! ownClip ? last->bank : now.bank, isKit ? clipDoc.nonParam() : np, changed, now.selected, slotBefore,
                          std::move (rest));
        }
        if (recGoesOn)
            setRecArmed (true);
    }
    syncSound();   // a project's or Undo's sound that the worker published itself
    if (published > 0)
        syncEmbed (false);   // M7 V3: what the project keeps of the new sound
    return published;
}

bool StrandLockProcessor::waitForSounds (int timeoutMs)
{
    const bool done = sampleManager->waitIdle (timeoutMs);
    deliverSoundLoads();
    return done;
}

std::vector<doc::LoadReport> StrandLockProcessor::takeSoundReports()
{
    dropOvertakenExtras();   // the newer sound may be one the worker publishes itself (a project's or an Undo's)
    auto out = sampleManager->takeReports();
    for (auto& r : ownReports)
        out.push_back (std::move (r));
    ownReports.clear();
    // M7 V3: what keeping the sound in the project has to say (a Region too long to keep).
    deliverEmbed();
    if (auto text = takeEmbedToast(); ! text.empty())
    {
        doc::LoadReport r;
        r.origin = doc::LoadOrigin::user;
        r.ok = true;
        r.message = std::move (text);
        r.toastMs = 6000;
        out.push_back (std::move (r));
    }
    return out;
}

//==================================================================================================
// Long songs and what listening suggests (M7, plan 7.9 decisions 1 and 2). Message thread.

std::uint64_t StrandLockProcessor::loadSoundFilePart (const juce::File& file, std::uint64_t startFrame)
{
    return sampleManager->loadFile (file, doc::LoadOrigin::user, startFrame, keepInProject.load());
}

int StrandLockProcessor::currentRoot() const
{
    return juce::roundToInt (params::plainValueOf (getParam (params::P::rootNote)));
}

float StrandLockProcessor::currentCents() const
{
    return params::plainValueOf (getParam (params::P::rootCents));
}

std::pair<double, double> StrandLockProcessor::currentRegion() const
{
    const auto s = clipDoc.instState();
    const float ps = params::plainValueOf (getParam (params::P::regionStart));
    const float pe = params::plainValueOf (getParam (params::P::regionEnd));
    const auto edge = [] (float param, double exact)
    {
        return std::isfinite (exact) && juce::exactlyEqual ((float) exact, param) ? exact : (double) param;
    };
    auto r = std::make_pair (edge (ps, s.regionStartExact), edge (pe, s.regionEndExact));
    if (r.second < r.first)
        std::swap (r.first, r.second);
    return r;
}

void StrandLockProcessor::say (const std::string& text, int ms)
{
    doc::LoadReport r;
    r.origin = doc::LoadOrigin::user;
    r.ok = true;
    r.message = text;
    r.toastMs = ms;
    ownReports.push_back (std::move (r));
    while (ownReports.size() > doc::SampleManager::kMaxReports)
        ownReports.erase (ownReports.begin());
}

void StrandLockProcessor::rememberRoot (const state::SampleRef& sound, int root, float cents)
{
    for (auto it = soundMeta.begin(); it != soundMeta.end(); ++it)
        if (state::sameSound (it->first, sound))
        {
            soundMeta.erase (it);
            break;
        }
    soundMeta.emplace_back (sound, std::make_pair (root, cents));
    while (soundMeta.size() > kSoundsRemembered)
        soundMeta.erase (soundMeta.begin());
}

std::optional<std::pair<int, float>> StrandLockProcessor::rootOf (const state::SampleRef& sound) const
{
    for (const auto& m : soundMeta)
        if (state::sameSound (m.first, sound))
            return m.second;
    return std::nullopt;
}

void StrandLockProcessor::rememberCache (const state::SampleRef& sound)
{
    if (sound.kind != state::kSampleFile || sound.file.cache.analysed != 1)
        return;
    for (auto it = knownCaches.begin(); it != knownCaches.end(); ++it)
        if (state::sameSound (*it, sound))
        {
            knownCaches.erase (it);
            break;
        }
    knownCaches.push_back (sound);
    while (knownCaches.size() > kSoundsRemembered)
        knownCaches.erase (knownCaches.begin());
}

void StrandLockProcessor::keepCacheOf (state::SampleRef& sound) const
{
    if (sound.kind != state::kSampleFile)
        return;
    for (const auto& k : knownCaches)
        if (state::sameSound (k, sound))
            sound.file.cache = k.file.cache;
}

void StrandLockProcessor::setRoot (int root, int cents)
{
    core::InstPatch p;
    p.root = (double) root;
    p.cents = (double) cents;
    params::applyPatch (apvts, p);
    rememberRoot (clipDoc.soundRef(), currentRoot(), currentCents());
}

void StrandLockProcessor::syncSound()
{
    const auto now = sampleManager->current();
    if (now == nullptr || now == seenSound)
        return;
    seenSound = now;
    if (suggestions.soundRequest != now->request)
    {
        // A sound the processor did not hand over itself (a project, Undo, a new instance's default): what was found
        // for it, and no suggestion (they belong to a load the user made).
        suggestions = {};
        suggestions.soundRequest = now->request;
        suggestions.analysis = now->analysis;
        // M7 V3: a project's file found at its path (or in the project's copy) goes into the library when it is on, and
        // the answer the project saved for it is remembered (Undo and a load of the same file keep it).
        if (now->ref.kind == state::kSampleFile && ! now->missing)
            sampleManager->copyToLibrary();
        rememberAnswer (clipDoc.soundRef());
    }
    // A project's file analysed after its load (its cache was empty or could not be read): the document's SMPL record
    // takes the cache, so the next save keeps it and a reload does not analyse again (decision 1).
    if (now->ref.kind == state::kSampleFile && ! now->missing && now->ref.file.cache.analysed == 1)
    {
        rememberCache (now->ref);
        auto np = clipDoc.nonParam();
        if (state::sameSound (np.sound, now->ref))
        {
            auto withCache = np.sound;
            withCache.file.cache = now->ref.file.cache;
            if (state::encodeSmpl (withCache) != state::encodeSmpl (np.sound))
            {
                np.sound = std::move (withCache);
                clipDoc.setNonParam (np);
            }
        }
    }
}

bool StrandLockProcessor::showsRootSuggestion() const
{
    const auto& g = suggestions.root;
    if (! g.has_value())
        return false;
    const auto r = currentRegion();
    return sameRegion (g->regionStart, g->regionEnd, r.first, r.second);
}

bool StrandLockProcessor::showsKeySuggestion() const
{
    const auto& k = suggestions.key;
    if (! k.has_value())
        return false;
    const auto s = clipDoc.instState();
    return k->key != (int) s.key || s.scale != analysis::scaleName (k->scale);
}

bool StrandLockProcessor::showsEngineSuggestion() const
{
    // renderChips: sugOn = !done && (engine !== I.engine || match)
    const auto& e = suggestions.engine;
    return e.has_value() && ! e->done && (e->engine != readInst().engine || e->match);
}

void StrandLockProcessor::updateEngineSuggestion()
{
    // syncAll: the suggestion goes once the engine is changed by any other means
    auto& e = suggestions.engine;
    if (e.has_value() && ! e->done && e->shownEngine != readInst().engine)
        e->done = true;
}

bool StrandLockProcessor::detectPitchAndKey()
{
    const auto sound = sampleManager->current();
    if (sound == nullptr)
        return false;
    if (sound->builtIn)
    {
        say ("Built-in sounds are tuned to C3 already", 2600);
        return false;
    }
    const auto r = currentRegion();
    if (sampleManager->detect (r.first, r.second) == 0)
        return false;
    suggestions.listening = true;
    say ("Listening...", 2600);
    return true;
}

void StrandLockProcessor::applyDetect (const doc::JobResult& res)
{
    // sl-ui.js runDetect 'button': the root at once (no undo step), the key as one undo step, and a toast.
    suggestions.listening = false;
    const auto now = sampleManager->current();
    if (now == nullptr || now->request != res.soundRequest)
        return;
    std::vector<std::string> said;
    const std::string from = res.whole ? "" : " (from the Region)";
    suggestions.root.reset();
    suggestions.key.reset();
    const int rootBefore = currentRoot();
    if (res.pitch.has_value())
    {
        const auto rc = doc::pitchToRoot (*res.pitch);
        setRoot (rc.root, rc.cents);
        said.push_back ("Root set to " + rootText (rc.root, rc.cents) + from + ".");
    }
    else if (res.longFile && res.whole)
        said.push_back ("This song has no single pitch, so pick a part and StrandLock suggests its root.");
    else if (res.noisy)
        said.push_back ("No clear pitch or key (it sounds like noise), so the root stays " + core::noteName ((double) rootBefore) + ".");
    else
        said.push_back ("No clear pitch (a texture or a chord), so the root stays " + core::noteName ((double) rootBefore) + ".");

    // What was heard is kept with the sound (S.pitch, S.key), in SMPL's cache too (decision 1).
    suggestions.analysis.analysed = true;
    suggestions.analysis.pitch = res.pitch;
    suggestions.analysis.key = res.key;
    auto np = clipDoc.nonParam();
    if (np.sound.kind == state::kSampleFile && state::sameSound (np.sound, now->ref))
    {
        np.sound.file.cache = doc::toCache (suggestions.analysis);
        clipDoc.setNonParam (np);
        rememberCache (np.sound);
    }

    if (res.key.has_value())
    {
        const auto name = doc::keyName (res.key->key, res.key->scale);
        auto s = clipDoc.instState();
        if (res.key->key != (int) s.key || s.scale != analysis::scaleName (res.key->scale))
        {
            s.key = (std::uint8_t) res.key->key;
            s.scale = analysis::scaleName (res.key->scale);
            clipDoc.setInstState (s);
            pushUndoStep ("Key from the sound: " + name, {});
            said.push_back ("Key set to " + name + ".");
        }
        else
        {
            said.push_back ("Key: " + name + ".");
        }
    }
    std::string text;
    for (const auto& s : said)
        text += (text.empty() ? "" : " ") + s;
    say (text, 5000);
}

bool StrandLockProcessor::acceptRootSuggestion()
{
    // sl-ui.js useRootSug: a tip heard in another Region is dropped; else the root and cents, no undo step.
    if (! showsRootSuggestion())
    {
        suggestions.root.reset();
        return false;
    }
    const auto g = *suggestions.root;
    suggestions.root.reset();
    setRoot (g.root, g.cents);
    say ("Root " + rootText (g.root, g.cents) + ": the notes now play this part in tune", 2600);
    return true;
}

bool StrandLockProcessor::acceptKeySuggestion()
{
    // sl-ui.js useKeySug: patchInst ({ key, scale }, 'Key from the sound: ' + keyName): one undo step.
    if (! suggestions.key.has_value())
        return false;
    const auto k = *suggestions.key;
    suggestions.key.reset();
    auto s = clipDoc.instState();
    s.key = (std::uint8_t) k.key;
    s.scale = analysis::scaleName (k.scale);
    clipDoc.setInstState (s);
    return pushUndoStep ("Key from the sound: " + doc::keyName (k.key, k.scale), {});
}

bool StrandLockProcessor::acceptEngineSuggestion()
{
    // sl-ui-sample.js acceptSuggestion: the engine as one undo step (when it is not on already), and why.
    if (! suggestions.engine.has_value())
        return false;
    auto& e = *suggestions.engine;
    e.done = true;
    bool pushed = false;
    if (readInst().engine != e.engine)
    {
        core::InstPatch p;
        p.engine = e.engine;
        params::applyPatch (apvts, p);
        pushed = pushUndoStep ("Engine: " + std::string (engineName (e.engine)) + " (suggested)", { params::P::engine });
    }
    say (std::string (engineName (e.engine)) + ": " + e.why, 4000);
    return pushed;
}

void StrandLockProcessor::dismissEngineSuggestion (bool explain)
{
    if (! suggestions.engine.has_value())
        return;
    suggestions.engine->done = true;
    if (explain)
        say (std::string (engineName (suggestions.engine->engine)) + ": " + suggestions.engine->why, 4000);
}

bool StrandLockProcessor::setRegionStep (double start, double end, const std::string& label)
{
    const auto r = currentRegion();
    if (sameRegion (r.first, r.second, start, end))
        return false;
    // The parameters as host-visible edits and the exact f64 edges StrandLock plays (plan 2.2), then one undo step.
    core::InstPatch p;
    p.region.start = start;
    p.region.end = end;
    params::applyPatch (apvts, p);
    auto s = clipDoc.instState();
    s.regionStartExact = start;
    s.regionEndExact = end;
    clipDoc.setInstState (s);
    const bool pushed = pushUndoStep (label, { params::P::regionStart, params::P::regionEnd });
    regionChanged();
    return pushed;
}

bool StrandLockProcessor::usePart (const analysis::Part& part)
{
    return setRegionStep (part.start, part.end, "Region: " + part.label);
}

bool StrandLockProcessor::useWholeFile()
{
    return setRegionStep (0.0, 1.0, "Region: whole file");
}

void StrandLockProcessor::regionChanged()
{
    // sl-ui.js suggestRoot: the old tip goes at once (it was heard in another Region); the new one follows a moment later.
    suggestions.root.reset();
    rootDueMs = juce::Time::getMillisecondCounterHiRes() + 250.0;
}

int StrandLockProcessor::deliverAnalysis()
{
    syncSound();
    int delivered = 0;
    for (const auto& res : sampleManager->takeResults())
    {
        if (res.soundRequest != suggestions.soundRequest)
            continue;   // heard in a sound that is no longer the one playing
        if (res.kind == doc::JobKind::detect)
        {
            applyDetect (res);
            ++delivered;
            continue;
        }
        if (res.kind == doc::JobKind::parts)
        {
            suggestions.analysis.analysed = true;   // a starter's parts, made right after it was handed on
            suggestions.analysis.parts = res.parts;
            ++delivered;
            continue;
        }
        // A root suggestion: only for the Region it was asked for (a newer Region asks again), and only when it says
        // something new (sl-ui.js suggestRoot: within 20 cents of the root is the same).
        const auto r = currentRegion();
        if (! sameRegion (res.regionStart, res.regionEnd, r.first, r.second))
            continue;
        suggestions.root.reset();
        if (res.pitch.has_value())
        {
            auto rc = doc::pitchToRoot (*res.pitch);
            rc.regionStart = res.regionStart;
            rc.regionEnd = res.regionEnd;
            const bool same = std::abs ((double) (rc.root * 100 + rc.cents) - ((double) currentRoot() * 100.0 + (double) currentCents())) < 20.0;
            if (! same)
                suggestions.root = rc;
        }
        ++delivered;
    }
    return delivered;
}

bool StrandLockProcessor::waitForAnalysis (int timeoutMs)
{
    if (rootDueMs >= 0.0)
    {
        rootDueMs = -1.0;
        const auto r = currentRegion();
        sampleManager->suggestRoot (r.first, r.second);
    }
    const bool done = sampleManager->waitJobs (timeoutMs);
    deliverAnalysis();
    return done;
}

std::uint64_t StrandLockProcessor::requestOverview()
{
    const auto have = sampleManager->overview();
    const auto now = sampleManager->current();
    if (have != nullptr && now != nullptr && have->path == now->ref.file.path && have->ok)
        return 0;
    return sampleManager->requestOverview();
}

std::shared_ptr<const doc::FileOverview> StrandLockProcessor::getOverview() const
{
    return sampleManager->overview();
}

std::size_t StrandLockProcessor::historySize() const
{
    const std::lock_guard<std::mutex> hold (historyLock);
    return history.size();
}

//==================================================================================================
// Keeping the sound with the project (M7 V3, PLUGIN-PLAN 3, 7.9 decision 5).

namespace
{
    /** "12.3 MB" (MB as the SAUD limit counts them: 1,000,000 bytes). */
    std::string megabytes (std::uint64_t bytes)
    {
        return juce::String ((double) bytes / 1.0e6, 1).toStdString() + " MB";
    }

    /** "1:05" for a time in seconds. */
    std::string mmss (double seconds)
    {
        const auto w = (long long) std::floor (std::max (0.0, seconds) + 1e-9);
        return std::to_string (w / 60) + ":" + (w % 60 < 10 ? "0" : "") + std::to_string (w % 60);
    }

    std::string fileNameOf (const state::SampleRef& r)
    {
        return r.file.displayName.empty() ? r.file.path : r.file.displayName;
    }
}

void StrandLockProcessor::setEmbedded (Embedded e)
{
    // The one before is remembered (the last two files' SAUDs), so an Undo back to a sound only its SAUD holds finds it.
    if (embedded.payload != nullptr && embedded.usable && embedded.sound.kind == state::kSampleFile
        && ! (e.payload != nullptr && state::sameBytes (e.sound, embedded.sound)))
    {
        otherSauds.erase (std::remove_if (otherSauds.begin(), otherSauds.end(),
                                          [this] (const Embedded& o) { return state::sameBytes (o.sound, embedded.sound); }),
                          otherSauds.end());
        otherSauds.push_back (embedded);
        while (otherSauds.size() > 2)
            otherSauds.erase (otherSauds.begin());
    }
    embedded = std::move (e);
}

state::PayloadPtr StrandLockProcessor::saudFor (const state::SampleRef& sound) const
{
    if (sound.kind != state::kSampleFile)
        return nullptr;
    const std::lock_guard<std::mutex> hold (embedLock);
    if (embedded.payload != nullptr && embedded.usable && state::sameBytes (embedded.sound, sound))
        return embedded.payload;
    for (const auto& o : otherSauds)
        if (o.payload != nullptr && o.usable && state::sameBytes (o.sound, sound))
            return o.payload;
    return nullptr;
}

void StrandLockProcessor::keepAnswerOf (state::SampleRef& sound) const
{
    if (sound.kind != state::kSampleFile)
        return;
    for (const auto& a : embedAnswers)
        if (state::sameBytes (a, sound))
            sound.file.embedAnswer = a.file.embedAnswer;
}

void StrandLockProcessor::rememberAnswer (const state::SampleRef& sound)
{
    if (sound.kind != state::kSampleFile || sound.file.embedAnswer == 0)
        return;
    embedAnswers.erase (std::remove_if (embedAnswers.begin(), embedAnswers.end(),
                                        [&sound] (const state::SampleRef& a) { return state::sameBytes (a, sound); }),
                        embedAnswers.end());
    embedAnswers.push_back (sound);
    while (embedAnswers.size() > kSoundsRemembered)
        embedAnswers.erase (embedAnswers.begin());
}

void StrandLockProcessor::askEmbed (bool original, std::int64_t from, std::int64_t frames, std::uint64_t soundRequest, const std::string& key)
{
    embedJob = original ? sampleManager->embedOriginal() : sampleManager->embedExcerpt (from, frames);
    embedJobSound = embedJob != 0 ? soundRequest : 0;
    embedJobKey = embedJob != 0 ? key : std::string();
}

void StrandLockProcessor::syncEmbed (bool now)
{
    const auto view = sampleManager->current();
    const auto np = clipDoc.nonParam();
    const auto region = currentRegion();
    const std::lock_guard<std::mutex> hold (embedLock);

    // A job for a sound that is no longer the one playing makes nothing that counts.
    if (embedJob != 0 && (view == nullptr || view->request != embedJobSound))
    {
        embedJob = 0;
        embedJobKey.clear();
    }

    const auto& f = np.sound.file;
    const bool isFile = np.sound.kind == state::kSampleFile;
    const bool keptForThis = embedded.payload != nullptr
                          && (isFile ? state::sameBytes (embedded.sound, np.sound) : state::sameSound (embedded.sound, np.sound));

    // A SAUD this version cannot play stays with its sound, as it was.
    if (embedded.payload != nullptr && ! embedded.usable && embedded.fromProject && keptForThis)
        return;
    if (! isFile)
    {
        if (embedded.payload != nullptr)
            setEmbedded ({});
        embedNote.clear();
        return;
    }
    if (f.keepInProject == 0)
    {
        if (embedded.payload != nullptr)
            setEmbedded ({});
        embedNote = "Keep the sound in the project is off: the project names the file, and the file must stay where it is.";
        return;
    }
    // The project's file is not playing (it is missing, or its load is still on its way): what is kept for its bytes stays
    // as it is.
    if (view == nullptr || view->missing || ! state::sameSound (view->ref, np.sound))
    {
        if (embedded.payload != nullptr && ! keptForThis)
            setEmbedded ({});
        return;
    }

    // The SAUD the sound itself was decoded from (fix pass M7R-SST-1): kept again when nothing is kept for these bytes, after
    // another sound and Undo, or the switch off and on. Without it a sound only that SAUD holds would play on, but the next
    // save would keep nothing of it.
    auto keepOwnSaud = [this, &view, &np]
    {
        Embedded e;
        e.payload = view->saud;
        e.sound = np.sound;
        state::SaudView sv;
        if (state::decodeSaud (view->saud->data(), view->saud->size(), sv))
            e.header = sv.header;
        // a whole copy of the samples (not the file's bytes) is the sound as it played when it was kept
        e.fromMemory = view->source == doc::SoundSource::embedded && e.header.encoding != state::kSaudOriginal;
        setEmbedded (std::move (e));
        embedNote.clear();
    };

    // Only a part of it plays (a Region excerpt kept in the project, all StrandLock has): that part is kept as it is.
    if (view->source == doc::SoundSource::excerpt)
    {
        if (! keptForThis)
        {
            if (view->saud != nullptr)
                keepOwnSaud();
            else if (embedded.payload != nullptr)
                setEmbedded ({});
        }
        return;
    }

    // What the project keeps (plan 3): the file up to 20 MB; from 20 to 50 MB as the person answered (until they answer,
    // the Region, as above 50 MB); above 50 MB the Region with up to 1 s either side.
    enum class Want { none, original, excerpt };
    Want want = Want::excerpt;
    if (f.fileSize <= doc::SampleManager::kEmbedWithoutAsking)
        want = Want::original;
    else if (f.fileSize <= doc::SampleManager::kEmbedMost)
        want = f.embedAnswer == (std::uint8_t) EmbedAnswer::yes ? Want::original
             : f.embedAnswer == (std::uint8_t) EmbedAnswer::no ? Want::none
                                                                 : Want::excerpt;

    if (want == Want::none)
    {
        if (embedded.payload != nullptr)
            setEmbedded ({});
        embedNote = "You chose No for this file, so the project keeps nothing of it: the file must stay where it is.";
        return;
    }

    if (want == Want::original)
    {
        // The file's bytes (or, when they could not be read again, the sound as it plays), described for the loaded range.
        const bool rangeOk = embedded.header.excerptStartFrame == f.loadedStartFrame && embedded.header.excerptFrames == f.loadedFrames;
        const bool haveIt = keptForThis && embedded.usable && rangeOk
                         && (embedded.header.encoding == state::kSaudOriginal || embedded.fromMemory);
        if (haveIt)
            return;
        if (view->original != nullptr)
        {
            Embedded e;
            e.payload = view->original;
            e.sound = np.sound;
            state::SaudView sv;
            if (state::decodeSaud (view->original->data(), view->original->size(), sv))
                e.header = sv.header;
            setEmbedded (std::move (e));
            embedNote.clear();
            return;
        }
        // A whole copy of the samples kept in the project (the file could not be read again when it was kept, and still
        // cannot be): kept as it is, never encoded again (fix pass M7R-SST-5).
        if (view->saud != nullptr && view->source == doc::SoundSource::embedded)
        {
            keepOwnSaud();
            return;
        }
        const std::string key = "original:" + std::to_string (view->request);
        if (embedJob == 0 || embedJobKey != key)
            askEmbed (true, 0, 0, view->request, key);
        return;
    }

    // A Region excerpt: the Region's frames with up to 1 s either side, inside the loaded sound.
    const auto range = excerptRange (*view, region);
    const auto from = range.from, count = range.count;
    const std::uint64_t fileFrom = view->fileFrameOf (from);
    const auto needFrom = view->fileFrameOf ((std::int64_t) range.rs), needTo = view->fileFrameOf ((std::int64_t) range.re);
    if (keptForThis && embedded.usable && embedded.header.encoding == state::kSaudFlac24)
    {
        const auto& h = embedded.header;
        const bool covers = h.excerptStartFrame <= needFrom && h.excerptStartFrame + h.excerptFrames >= needTo;
        const bool notTooBig = h.excerptFrames <= (std::uint64_t) std::max<std::int64_t> (2 * count, count + 1);
        if (covers && notTooBig)
            return;
    }
    const std::string key = "excerpt:" + std::to_string (view->request) + ":" + std::to_string (fileFrom) + ":" + std::to_string (count);
    if (key == embedTooLong)
        return;   // said already: the Region is too long to keep
    if (embedJob != 0 && embedJobKey == key)
        return;   // on its way
    if (! now)
    {
        // The Region has to settle for 300 ms first (a drag moves it many times).
        const double t = juce::Time::getMillisecondCounterHiRes();
        if (! (juce::exactlyEqual (embedRegion.first, region.first) && juce::exactlyEqual (embedRegion.second, region.second)))
        {
            embedRegion = region;
            embedRegionSince = t;
            return;
        }
        if (t - embedRegionSince < 300.0)
            return;
    }
    askEmbed (false, from, count, view->request, key);
}

void StrandLockProcessor::deliverEmbed()
{
    const auto results = sampleManager->takeEmbedResults();
    if (results.empty())
        return;
    const auto np = clipDoc.nonParam();
    const std::lock_guard<std::mutex> hold (embedLock);
    for (const auto& res : results)
    {
        if (res.job != embedJob)
            continue;   // asked for before a newer one
        const auto key = embedJobKey;
        embedJob = 0;
        embedJobKey.clear();
        if (res.stopped || ! state::sameSound (res.sound, np.sound))
            continue;   // nothing made, or for a sound that has gone
        if (res.saud != nullptr)
        {
            Embedded e;
            e.payload = res.saud;
            e.sound = np.sound;
            e.header = res.header;
            e.fromMemory = res.fromMemory;
            setEmbedded (std::move (e));
            embedTooLong.clear();
            embedNote = res.fromMemory ? "The file could not be read again, so the project keeps the sound as it plays (FLAC 24-bit)." : "";
            continue;
        }
        if (res.tooLong)
        {
            // Plan 3: the writer never writes an excerpt over 50 MB; the person is told.
            setEmbedded ({});
            embedTooLong = key;
            embedNote = "The Region is too long to keep in the project: with 1 s either side it would take more than 50 MB. "
                        "Make the Region shorter, or keep the file where it is.";
            embedToast = "This Region is too long to keep in the project (over 50 MB). The project names the file, so keep the file where it is, "
                         "or make the Region shorter.";
            continue;
        }
        embedNote = "StrandLock could not make a copy of this sound to keep in the project.";
    }
}

std::string StrandLockProcessor::takeEmbedToast()
{
    const std::lock_guard<std::mutex> hold (embedLock);
    std::string t;
    t.swap (embedToast);
    return t;
}

bool StrandLockProcessor::waitForEmbed (int timeoutMs)
{
    const double until = juce::Time::getMillisecondCounterHiRes() + (double) std::max (0, timeoutMs);
    for (int round = 0; round < 8; ++round)
    {
        deliverEmbed();
        syncEmbed (true);
        std::uint64_t pending = 0;
        {
            const std::lock_guard<std::mutex> hold (embedLock);
            pending = embedJob;
        }
        if (pending == 0)
            return true;
        const double left = until - juce::Time::getMillisecondCounterHiRes();
        if (left <= 0.0)
            return false;
        const bool idle = sampleManager->waitJobs ((int) std::ceil (left));
        deliverEmbed();
        if (idle)
        {
            // Every job is done: one that gave no result was dropped (a newer sound came), so nothing is on its way.
            const std::lock_guard<std::mutex> hold (embedLock);
            if (embedJob == pending)
            {
                embedJob = 0;
                embedJobKey.clear();
            }
        }
    }
    const std::lock_guard<std::mutex> hold (embedLock);
    return embedJob == 0;
}

state::PayloadPtr StrandLockProcessor::getEmbeddedPayload() const
{
    const std::lock_guard<std::mutex> hold (embedLock);
    return embedded.payload;
}

bool StrandLockProcessor::getKeepInProject() const
{
    return keepInProject.load();
}

void StrandLockProcessor::setKeepInProject (bool on)
{
    keepInProject.store (on);
    auto np = clipDoc.nonParam();
    if (np.sound.kind == state::kSampleFile && (np.sound.file.keepInProject != 0) != on)
    {
        np.sound.file.keepInProject = on ? 1 : 0;
        clipDoc.setNonParam (np);   // no undo step (sameNonParam leaves it out)
    }
    syncEmbed (true);
}

bool StrandLockProcessor::answerEmbedQuestion (EmbedAnswer answer)
{
    if (getSoundNotice().kind != SoundNotice::Kind::question || answer == EmbedAnswer::notAsked)
        return false;
    auto np = clipDoc.nonParam();
    np.sound.file.embedAnswer = (std::uint8_t) answer;
    clipDoc.setNonParam (np);   // saved in SMPL; no undo step (sameNonParam leaves it out)
    rememberAnswer (np.sound);
    syncEmbed (true);
    return true;
}

bool StrandLockProcessor::isLibraryOn() const
{
    return userSettings->libraryOn();
}

void StrandLockProcessor::measureLibrary()
{
    if (libraryMeasureAsked)
        return;
    libraryMeasureAsked = sampleManager->measureLibrary() != 0;
}

void StrandLockProcessor::setLibraryOn (bool on)
{
    userSettings->setLibraryOn (on);
    sampleManager->setLibraryOn (on);
    if (on)
        sampleManager->copyToLibrary();   // the file playing now (and the library measured)
}

std::uint64_t StrandLockProcessor::locateSound (const juce::File& file)
{
    const auto np = clipDoc.nonParam();
    if (np.sound.kind != state::kSampleFile || file == juce::File())
        return 0;
    return sampleManager->locate (file, np.sound, keepInProject.load());
}

StrandLockProcessor::SoundNotice StrandLockProcessor::getSoundNotice() const
{
    SoundNotice n;
    const auto view = sampleManager->current();
    const auto np = clipDoc.nonParam();
    if (wantsUsedFile.load() && np.sound.kind == state::kSampleStarter)
    {
        n.kind = SoundNotice::Kind::loadUsed;
        n.text = "Load the sound file you used: a prototype save does not hold it, so a built-in sound plays now.";
        return n;
    }
    if (view == nullptr || np.sound.kind != state::kSampleFile)
        return n;
    const auto& f = np.sound.file;
    const auto name = fileNameOf (np.sound);
    if (view->missing && view->ref.kind == state::kSampleFile)
    {
        n.kind = SoundNotice::Kind::locate;
        n.text = "StrandLock cannot find the sound file \"" + name + "\" this project uses (" + f.path
               + "). Every setting is kept until you choose the file.";
        return n;
    }
    if (! state::sameSound (view->ref, np.sound))
        return n;
    if (view->source == doc::SoundSource::excerpt && f.fileSampleRate > 0.0)
    {
        n.kind = SoundNotice::Kind::partKept;
        const double from = (double) view->excerptStartFrame / f.fileSampleRate;
        const double to = (double) (view->excerptStartFrame + view->excerptFrames) / f.fileSampleRate;
        n.text = "Part of this sound was not saved in the project: StrandLock plays the part kept with it (" + mmss (from) + " to "
               + mmss (to) + " of \"" + name + "\"). Choose the file to play all of it.";
        return n;
    }
    if (keepInProject.load() && f.embedAnswer == 0 && f.fileSize > doc::SampleManager::kEmbedWithoutAsking
        && f.fileSize <= doc::SampleManager::kEmbedMost)
    {
        n.kind = SoundNotice::Kind::question;
        n.text = "\"" + name + "\" is " + megabytes (f.fileSize) + ". Keep the whole file in the project, so the project still plays it if the file moves?";
    }
    return n;
}

std::string StrandLockProcessor::getEmbedStatus() const
{
    const auto np = clipDoc.nonParam();
    if (np.sound.kind != state::kSampleFile)
        return "A built-in sound is part of StrandLock: nothing needs keeping.";
    if (np.sound.file.keepInProject == 0)
        return "Off: the project names the file and keeps nothing of it, so the file must stay where it is.";
    const std::lock_guard<std::mutex> hold (embedLock);
    if (embedded.payload != nullptr && state::sameBytes (embedded.sound, np.sound))
    {
        const auto bytes = (std::uint64_t) embedded.payload->size();
        if (! embedded.usable)
            return "The project keeps a copy this StrandLock cannot play (" + megabytes (bytes) + "), as it was.";
        if (embedded.header.encoding == state::kSaudOriginal)
            return "Kept in the project: the whole file (" + megabytes (bytes) + ").";
        if (embedded.fromMemory)
            return "Kept in the project: the sound as it plays (" + megabytes (bytes) + ").";
        return "Kept in the project: the Region and up to 1 s either side (" + megabytes (bytes) + ").";
    }
    if (embedJob != 0)
        return "Making the copy to keep in the project...";
    if (! embedNote.empty())
        return embedNote;
    return "Nothing is kept in the project yet.";
}

//==================================================================================================
// Presets and prototype saves (M8 W2, PLUGIN-PLAN 3, 7.10 decisions 5 and 6). Message thread.

std::optional<StrandLockProcessor::LoadExtras> StrandLockProcessor::takeExtras (std::uint64_t request)
{
    std::optional<LoadExtras> out;
    for (auto& e : loadExtras)
        if (e.request == request)
            out = std::move (e);
    loadExtras.erase (std::remove_if (loadExtras.begin(), loadExtras.end(), [request] (const LoadExtras& e) { return e.request == request; }), loadExtras.end());
    dropOvertakenExtras();
    return out;
}

void StrandLockProcessor::dropOvertakenExtras()
{
    // What an older request brought goes with it: only the newest load is ever published. A sound preset gives way to the
    // sound picked after it, but notes must never be lost without a word.
    const auto overtaken = [this] (const LoadExtras& e) { return ! sampleManager->isNewest (e.request); };
    const bool save = std::any_of (loadExtras.begin(), loadExtras.end(), [&overtaken] (const LoadExtras& e) { return e.save.has_value() && overtaken (e); });
    loadExtras.erase (std::remove_if (loadExtras.begin(), loadExtras.end(), overtaken), loadExtras.end());
    if (save)
        say ("The prototype save was not imported, because another sound was loaded first. Paste it again.", 6000);
}

std::uint64_t StrandLockProcessor::loadSoundPreset (const std::string& idOrName)
{
    const auto made = model::applySoundPreset (readInst(), idOrName);
    if (! made)
        return 0;
    const auto id = sounds::parseStarter (made->sound);
    if (! id)
        return 0;
    LoadExtras e;
    for (const auto& p : model::soundPresets())
        if (idOrName == p.id || idOrName == p.name)
        {
            e.presetId = p.id;
            e.label = std::string ("Sound preset: ") + p.name;
            e.toast = std::string (p.name) + " loaded. Your notes stay; Undo brings the previous sound back.";
            break;
        }
    e.patch = state::soundFieldsPatch (made->inst);
    e.request = sampleManager->loadStarter (*id, 1, doc::LoadOrigin::user);
    loadExtras.push_back (std::move (e));
    return loadExtras.back().request;
}

doc::EditOutcome StrandLockProcessor::loadClipPreset (const std::string& idOrName)
{
    auto clip = model::loadClipPreset (idOrName);
    if (! clip)
    {
        doc::EditOutcome out;
        out.refused = true;
        out.message = "Could not load that clip";
        return out;
    }
    finishRecPass();
    std::string name = idOrName;
    for (const auto& p : model::clipPresets())
        if (idOrName == p.id)
            name = p.name;
    // A preset is bars and notes (U4): how this clip is played stays (the prototype's Loop button stays too).
    if (const auto now = clipDoc.current())
    {
        clip->loop = now->loop;
        clip->offsetBeats = now->offsetBeats;
        clip->tieAcrossLoop = now->tieAcrossLoop;
    }
    auto out = editClip ("Clip preset: " + niceName (name), std::move (*clip));
    if (out.accepted)
        clipDoc.setSelection ({}, std::string());
    return out;
}

std::uint64_t StrandLockProcessor::loadSoundPresetFile (const juce::File& file)
{
    return sampleManager->loadPreset (file, keepInProject.load());
}

doc::EditOutcome StrandLockProcessor::loadClipPresetFile (const juce::File& file)
{
    const std::string name = file.getFileNameWithoutExtension().toStdString();
    std::optional<model::Clip> clip;
    juce::MemoryBlock bytes;
    if (file.existsAsFile() && file.getSize() <= (juce::int64) state::kMaxTotalBytes && file.loadFileAsData (bytes))
        clip = state::decodeClipPreset (bytes.getData(), bytes.getSize());
    if (! clip)
    {
        doc::EditOutcome out;
        out.refused = true;
        out.message = "Could not read the preset \"" + name + "\"";
        return out;
    }
    finishRecPass();
    auto out = editClip ("My clip: " + name, std::move (*clip));
    if (out.accepted)
        clipDoc.setSelection ({}, std::string());
    return out;
}

std::uint64_t StrandLockProcessor::loadKitFile (const juce::File& file)
{
    return sampleManager->loadPreset (file, keepInProject.load(), state::PresetKind::kit);
}

std::uint64_t StrandLockProcessor::resetEverything()
{
    // What runs ends now, not only when the sound is there.
    if (recTap->isArmed())
        setRecArmed (false);
    if (learning >= 0)
        learnWheel (learning);
    setPreview (false);
    hearStop();
    clearStartMarker();   // Preview's own marker is in no project, and a new instance has none

    auto fresh = std::make_shared<state::Kit>();   // every parameter it does not name gets its default (writeSoundPreset)
    fresh->bank = model::bankOf (firstOpenClip());
    resetRequest = sampleManager->loadInstrument (std::move (fresh));
    return resetRequest;
}

std::vector<std::pair<int, float>> StrandLockProcessor::writeSoundPreset (const state::SoundPreset& preset, bool everyParameter)
{
    // Every parameter a preset holds (a kit: all but bypass): the file's value, or the default for one it does not have. Each
    // that differs is one host-visible edit, as applyPatch makes them.
    std::vector<std::pair<int, float>> changed;
    for (int i = 0; i < params::kNumParams; ++i)
    {
        if (everyParameter ? i == params::index (params::P::bypass) : ! state::soundPresetHolds (i))
            continue;
        float v = params::defaultPlain (i);
        for (const auto& e : preset.params)
            if (params::findParam (e.id) == i)
                v = params::legalPlain (i, e.value);
        auto& p = *paramList[(std::size_t) i];
        if (juce::exactlyEqual (params::plainValueOf (p), v))
            continue;
        p.beginChangeGesture();
        params::setPlainValue (p, i, v);
        p.endChangeGesture();
        changed.emplace_back (i, params::plainValueOf (p));
    }
    return changed;
}

StrandLockProcessor::PresetPlan StrandLockProcessor::getPresetPlan() const
{
    const auto view = sampleManager->current();
    const auto np = clipDoc.nonParam();
    PresetPlan plan;
    if (view == nullptr || ! state::sameSound (view->ref, np.sound))
    {
        plan.sound = PresetSound::loading;
        return plan;
    }
    if (np.sound.kind == state::kSampleStarter)
    {
        plan.name = view->name;
        return plan;
    }
    plan.name = fileNameOf (np.sound);
    plan.bytes = np.sound.file.fileSize;
    if (view->missing)
        plan.sound = PresetSound::missing;
    else if (view->saud != nullptr && view->original == nullptr)
        plan.sound = PresetSound::kept;   // a part of it, or its samples: all StrandLock has
    else if (plan.bytes <= doc::SampleManager::kEmbedWithoutAsking)
        plan.sound = PresetSound::whole;
    else if (plan.bytes <= doc::SampleManager::kEmbedMost)
        plan.sound = PresetSound::ask;
    else
        plan.sound = PresetSound::region;
    return plan;
}

bool StrandLockProcessor::saveSoundPreset (const juce::String& typed, PresetKeep keep)
{
    return saveWithSound (state::PresetKind::sound, typed, keep);
}

bool StrandLockProcessor::saveKit (const juce::String& typed, PresetKeep keep)
{
    finishRecPass();   // Rec's notes so far are in the kit, as a step of their own here
    return saveWithSound (state::PresetKind::kit, typed, keep);
}

bool StrandLockProcessor::saveWithSound (state::PresetKind kind, const juce::String& typed, PresetKeep keep)
{
    const bool kit = kind == state::PresetKind::kit;
    using Keep = doc::PresetSave::Keep;
    const auto name = state::legalPresetName (typed);
    const auto plan = getPresetPlan();
    if (plan.sound == PresetSound::loading)
        say (kit ? kStillLoadingKit : kStillLoading, 4000);
    if (name.isEmpty() || plan.sound == PresetSound::loading || (plan.sound == PresetSound::ask && keep == PresetKeep::automatic))
        return false;

    doc::PresetSave s;
    s.name = name.toStdString();
    s.file = state::presetFile (kind, name);
    s.view = sampleManager->current();
    const auto np = clipDoc.nonParam();
    for (int i = 0; i < params::kNumParams; ++i)
        if (kit ? i != params::index (params::P::bypass) : state::soundPresetHolds (i))
            s.preset.params.push_back ({ params::kParams[i].id, params::plainValueOf (*paramList[(std::size_t) i]) });
    if (kit)
    {
        s.preset.inst = np.inst;
        auto now = clipDoc.state();
        s.isKit = true;
        s.bank = std::move (now.bank);
        s.selectedSlot = now.selected;
    }
    s.preset.inst.seed = np.inst.seed;
    // The exact Region edges, while the parameters hold their floats (plan 2.2); an edge automation moved has none.
    const auto exact = [this] (params::P p, double edge)
    {
        return std::isfinite (edge) && juce::exactlyEqual ((float) edge, params::plainValueOf (getParam (p))) ? edge
                                                                                                              : std::numeric_limits<double>::quiet_NaN();
    };
    s.preset.inst.regionStartExact = exact (params::P::regionStart, np.inst.regionStartExact);
    s.preset.inst.regionEndExact = exact (params::P::regionEnd, np.inst.regionEndExact);
    s.preset.sound = np.sound;

    // Which of its audio goes in (plan 3): the project's rules, or the person's answer.
    std::uint8_t answer = 0;
    if (keep != PresetKeep::linkOnly)
    {
        switch (plan.sound)
        {
            case PresetSound::whole:
                s.keep = keep == PresetKeep::region ? Keep::excerpt : Keep::original;
                break;
            case PresetSound::ask:
                s.keep = keep == PresetKeep::region ? Keep::excerpt : Keep::original;
                answer = (std::uint8_t) (keep == PresetKeep::region ? EmbedAnswer::region : EmbedAnswer::yes);
                break;
            case PresetSound::region:
                s.keep = Keep::excerpt;
                break;
            case PresetSound::kept:
                s.keep = Keep::asKept;
                break;
            case PresetSound::builtIn:
            case PresetSound::missing:
            case PresetSound::loading:
                break;
        }
    }
    if (s.preset.sound.kind == state::kSampleFile)
    {
        // The record says how this preset holds its sound, not how the project does. A link asks again in the next project.
        s.preset.sound.file.keepInProject = s.keep != Keep::nothing ? 1 : 0;
        s.preset.sound.file.embedAnswer = answer;
    }
    if (s.keep == Keep::excerpt)
    {
        const auto range = excerptRange (*s.view, currentRegion());
        s.fromFrame = range.from;
        s.frames = range.count;
    }
    sampleManager->savePreset (std::move (s));
    presetLoaded = (kit ? "kit:" : "mine:") + name.toStdString();
    presetSound = np.sound;
    presetForgotten.store (false);
    return true;
}

int StrandLockProcessor::deliverPresetSaves()
{
    const auto done = sampleManager->takePresetsSaved();
    for (const auto& s : done)
    {
        const std::string name = "\"" + s.name + "\"";
        if (! s.ok)
        {
            say ("Could not write " + name + " to " + s.file.getParentDirectory().getFullPathName().toStdString(), 5000);
            continue;
        }
        std::string text = (s.replaced ? "Replaced " : "Saved ") + name;
        if (s.soundBytes > 0)
            text += (s.part ? " with the part of the sound around the Region (" : " with its sound (") + megabytes (s.soundBytes) + ")";
        else if (s.tooLong)
            text += " without its sound: this Region is too long to keep (over 50 MB). Make the Region shorter, or keep the file where it is";
        else if (s.wanted)
            text += " without its sound: StrandLock could not make a copy of it. Keep the file where it is";
        else if (! s.builtIn)
            text += ". It only names the sound file, so keep the file where it is";
        say (text, s.soundBytes > 0 || s.builtIn ? 3000 : 5000);
    }
    return (int) done.size();
}

bool StrandLockProcessor::waitForPresetSaves (int timeoutMs)
{
    const bool done = sampleManager->waitJobs (timeoutMs);
    deliverPresetSaves();
    return done;
}

bool StrandLockProcessor::saveClipPreset (const juce::String& typed)
{
    const auto name = state::legalPresetName (typed);
    const auto clip = clipDoc.current();
    if (name.isEmpty() || clip == nullptr)
        return false;
    const auto file = state::presetFile (state::PresetKind::clip, name);
    const bool replaced = file.existsAsFile();
    const auto bytes = state::encodeClipPreset (*clip);
    const bool ok = file.getParentDirectory().createDirectory().wasOk() && file.replaceWithData (bytes.data(), bytes.size());
    if (ok)
        say ((replaced ? "Replaced \"" : "Saved \"") + name.toStdString() + "\"", 3000);
    else
        say ("Could not write \"" + name.toStdString() + "\" to " + file.getParentDirectory().getFullPathName().toStdString(), 5000);
    return ok;
}

bool StrandLockProcessor::removePreset (const juce::File& file)
{
    const auto name = file.getFileNameWithoutExtension().toStdString();
    const bool ok = file.existsAsFile() && (file.moveToTrash() || file.deleteFile());
    say (ok ? "Removed \"" + name + "\"" : "Could not remove \"" + name + "\"", 2600);
    if ((presetLoaded == "mine:" + name && file.hasFileExtension ("slsound")) || (presetLoaded == "kit:" + name && file.hasFileExtension ("slkit")))
        presetLoaded.clear();
    return ok;
}

bool StrandLockProcessor::isSoundPresetLoaded (const std::string& id) const
{
    if (! presetLoaded.empty() && ! presetForgotten.load())
        return id == presetLoaded && state::sameSound (presetSound, clipDoc.soundRef());
    // sl-ui-sample.js presetIsLoaded: the one loaded last is remembered across visits, while its sound is the one playing.
    if (id != userSettings->lastSoundPreset())
        return false;
    const auto sound = clipDoc.soundRef();
    for (const auto& p : model::soundPresets())
        if (id == p.id)
            return sound.kind == state::kSampleStarter && sound.starterId == p.sound;
    return false;
}

void StrandLockProcessor::applyImportedUi (const state::PrototypeSave& save)
{
    {
        const std::lock_guard<std::mutex> hold (stateLock);
        if (save.gridBeats)
            uiState.gridBeats = *save.gridBeats;
        if (save.mode)
            uiState.mode = (std::uint8_t) *save.mode;
        if (save.subLane)
            uiState.subLane = *save.subLane;
        if (save.tab)
            uiState.tab = *save.tab;
        if (save.folded)
            uiState.folded = *save.folded ? 1 : 0;
        if (save.lightTheme)
            uiState.theme = *save.lightTheme ? 1 : 0;   // the project's copy: the person's own theme wins (getTheme)
    }
    ++uiStateChanges;
}

StrandLockProcessor::ImportOutcome StrandLockProcessor::importPrototypeSave (const std::string& text)
{
    ImportOutcome out;
    auto read = state::readPrototypeSave (text);
    if (! read.save)
    {
        out.message = read.error;
        out.notASave = true;
        return out;
    }
    auto& save = *read.save;
    const char* const label = "Import prototype save";
    const auto count = save.clip.notes.size();
    std::string toast = "Imported the prototype save: " + std::to_string (count) + (count == 1 ? " note, " : " notes, ")
                      + std::to_string (save.clip.bars) + (save.clip.bars == 1 ? " bar" : " bars") + ". Undo brings back what was here.";
    auto patch = state::wholeInstPatch (save.inst);

    if (clipDoc.soundRef().kind != state::kSampleFile)
    {
        // The save's starter loads, and everything else goes in with it (deliverSoundLoads).
        LoadExtras e;
        e.label = label;
        e.toast = std::move (toast);
        e.patch = std::move (patch);
        const auto starter = save.sound;
        e.save = std::move (save);
        e.request = sampleManager->loadStarter (starter, 1, doc::LoadOrigin::user);
        loadExtras.push_back (std::move (e));
        out.ok = true;
        return out;
    }

    // The person's own sound file is loaded: a save never holds one, so it stays, with its root and its Region (they belong
    // to that file; the save's are fractions of another sound).
    finishRecPass();
    const auto edit = clipDoc.apply (save.clip);
    if (edit.refused)
    {
        out.message = edit.message;
        return out;
    }
    patch.root.reset();
    patch.cents.reset();
    patch.region.start.reset();
    patch.region.end.reset();
    const auto changed = params::applyPatch (apvts, patch);
    auto s = clipDoc.instState();
    params::applyStateFields (s, patch);
    clipDoc.setInstState (s);
    clipDoc.setSelection ({}, std::string());
    {
        const auto now = clipDoc.state();
        const std::lock_guard<std::mutex> hold (historyLock);
        history.push (label, now.bank, clipDoc.nonParam(), changed, now.selected);
    }
    applyImportedUi (save);
    say (toast + " Your own sound stays.", 4000);
    out.ok = true;
    return out;
}

//==================================================================================================
// The state outside the parameters and the document.

state::UiState StrandLockProcessor::getUiState() const
{
    const std::lock_guard<std::mutex> hold (stateLock);
    return uiState;
}

void StrandLockProcessor::setUiState (const state::UiState& s)
{
    const std::lock_guard<std::mutex> hold (stateLock);
    uiState = s;
}

state::Theme StrandLockProcessor::getTheme() const
{
    if (const auto mine = userSettings->theme())
        return *mine;
    const std::lock_guard<std::mutex> hold (stateLock);
    return uiState.theme == 1 ? state::Theme::light : state::Theme::dark;
}

void StrandLockProcessor::setTheme (state::Theme theme)
{
    userSettings->setTheme (theme);
    const std::lock_guard<std::mutex> hold (stateLock);
    uiState.theme = theme == state::Theme::light ? 1 : 0;
}

juce::String StrandLockProcessor::getStateBanner() const
{
    const std::lock_guard<std::mutex> hold (stateLock);
    return kept.keepsUnreadable (currentPayloads()) ? juce::String (kBanner) : juce::String();
}

int StrandLockProcessor::getUnknownChunkCount() const
{
    const std::lock_guard<std::mutex> hold (stateLock);
    return kept.unknownChunkCount();
}

//==================================================================================================
// The binary state (PLUGIN-PLAN 3).

state::PayloadPtr StrandLockProcessor::clipPayload (const model::ClipPtr& first) const
{
    // Cubase saves (and auto-saves) often, and the banner check reads the payloads twice a second: the clip is
    // encoded once per version (up to 32 MiB), never on every call.
    // M8.5: CLIP is the first pattern, whichever slot is selected; an empty first slot is written as an empty clip.
    const auto& c = first != nullptr ? first : model::emptyPatternClip();
    if (c != encodedClip || encodedClipPayload == nullptr)
    {
        encodedClipPayload = state::payload (model::encodeClip (*c));
        encodedClip = c;
    }
    return encodedClipPayload;
}

state::PayloadPtr StrandLockProcessor::bankPayload (const doc::BankState& now) const
{
    // One pattern on Follow song needs no CLPS, so such a project is the same bytes as before M8.5.
    if (state::isPlainBank ({ now.bank, now.selected }))
        return nullptr;
    auto key = now;
    if (key.bank.slots[0].used())
        key.bank.slots[0].clip = model::emptyPatternClip();   // CLIP holds it: an edit there does not encode the others again
    if (encodedBankPayload == nullptr || key.selected != encodedBank.selected || ! model::sameBank (key.bank, encodedBank.bank))
    {
        encodedBankPayload = state::payload (state::encodeClps ({ key.bank, key.selected }));
        encodedBank = std::move (key);
    }
    return encodedBankPayload;
}

state::Payloads StrandLockProcessor::currentPayloads() const
{
    std::array<float, params::kNumParams> values {};
    for (int i = 0; i < params::kNumParams; ++i)
        values[(std::size_t) i] = params::plainValueOf (*paramList[(std::size_t) i]);

    const auto np = clipDoc.nonParam();
    const auto patterns = clipDoc.state();
    state::Payloads p;
    p[state::kTagParm] = state::payload (state::encodeParm (values, parmExtras, parmTrailing));
    p[state::kTagInst] = state::payload (state::encodeInst (np.inst));
    p[state::kTagClip] = clipPayload (patterns.bank.slots[0].clip);
    if (auto bank = bankPayload (patterns))
        p[state::kTagClps] = std::move (bank);
    p[state::kTagSmpl] = state::payload (state::encodeSmpl (np.sound));
    {
        // M7 V3: the sound kept in the project (shared, never copied here; none: no SAUD chunk is written).
        const std::lock_guard<std::mutex> hold (embedLock);
        if (embedded.payload != nullptr)
            p[state::kTagSaud] = embedded.payload;
    }
    p[state::kTagUist] = state::payload (state::encodeUist (uiState));
    return p;
}

void StrandLockProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    try
    {
        // M7 V3: what the project keeps of its sound is brought up to date first (a Region excerpt the worker is making
        // is waited for, at most 5 s).
        waitForEmbed (kSaveEmbedWaitMs);
        const std::lock_guard<std::mutex> hold (stateLock);
        const auto bytes = kept.write (currentPayloads());
        destData.replaceAll (bytes.data(), bytes.size());
        diag.stateSaved (bytes.size());
    }
    catch (...)
    {
        destData.reset();   // never let anything escape into the host
    }
}

void StrandLockProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    // An empty state (some hosts send one) holds nothing to keep or load.
    if (data == nullptr || sizeInBytes <= 0)
        return;
    try
    {
        loadState (data, (std::size_t) sizeInBytes);
    }
    catch (...)
    {
        // A load that fails half way leaves what it had set; nothing escapes into the host.
    }
}

void StrandLockProcessor::loadState (const void* data, std::size_t size)
{
    const LoadScope loading (loadingState);
    const auto parsed = state::parseContainer (data, size);
    diag.stateLoaded (size, parsed.status == state::HeaderStatus::ok);

    if (parsed.status != state::HeaderStatus::ok)
    {
        // Nothing can be read: keep everything as it is and write the blob back until something is edited.
        const std::lock_guard<std::mutex> hold (stateLock);
        kept = state::KeptLayout::unreadable (data, size, currentPayloads());
        return;
    }

    // The first chunk of each tag this version reads is the one that counts (KeptLayout keeps the rest).
    std::vector<bool> decoded (parsed.chunks.size(), false);
    std::optional<state::ParmChunk> parm;
    std::optional<state::InstState> inst;
    std::optional<model::Clip> clip;
    std::optional<state::SampleRef> smpl;
    std::optional<state::UiState> ui;
    std::optional<state::ClpsChunk> clps;   // M8.5
    std::size_t clpsAt = 0;
    state::PayloadPtr saud;       // M7 V3: the SAUD chunk's payload, kept as it was
    bool saudPlayable = false;    // and whether this version can play it
    state::SaudHeader saudHeader;
    std::set<std::uint32_t> seen;
    for (std::size_t i = 0; i < parsed.chunks.size(); ++i)
    {
        const auto& c = parsed.chunks[i];
        const bool readTag = std::find (std::begin (state::kWrittenTags), std::end (state::kWrittenTags), c.tag) != std::end (state::kWrittenTags);
        if (! readTag || ! seen.insert (c.tag).second)
            continue;
        if (c.tag == state::kTagSaud)
        {
            // M7 V3: the sound kept in the project. Its payload is kept whole (it is written back as it was while the
            // project's sound is the one it keeps); one this version can read also goes to the worker, the last place to
            // find the sound. A damaged one is kept too (the banner says so) and goes once the sound changes.
            if (! c.truncated && c.payload != nullptr && c.withinLimits)
            {
                saud = state::payload (state::Bytes (c.payload, c.payload + c.payloadLength));
                state::SaudView v;
                if (c.crcOk && state::decodeSaud (c.payload, c.payloadLength, v))
                {
                    decoded[i] = true;   // read: an encoding this version does not know is kept with no banner
                    saudPlayable = v.known();
                    saudHeader = v.header;
                }
            }
            continue;
        }
        if (c.truncated || ! c.crcOk || ! c.withinLimits)
            continue;

        if (c.tag == state::kTagParm)
        {
            state::ParmChunk v;
            if (state::decodeParm (c.payload, c.payloadLength, v))
            {
                parm = std::move (v);
                decoded[i] = true;
            }
        }
        else if (c.tag == state::kTagInst)
        {
            state::InstState v;
            if (state::decodeInst (c.payload, c.payloadLength, v))
            {
                inst = std::move (v);
                decoded[i] = true;
            }
        }
        else if (c.tag == state::kTagClip)
        {
            // model::decodeClip refuses what the limits table refuses, and rebuilds the notes through
            // normalizeClip, so any payload it accepts is a valid clip.
            auto d = model::decodeClip (c.payload, c.payloadLength);
            if (d.clip.has_value())
            {
                clip = std::move (d.clip);
                decoded[i] = true;
            }
        }
        else if (c.tag == state::kTagSmpl)
        {
            state::SampleRef v;
            const bool known = state::decodeSmpl (c.payload, c.payloadLength, v)
                            && (v.kind == state::kSampleFile || sounds::parseStarter (v.starterId).has_value());
            if (known)
            {
                smpl = std::move (v);
                decoded[i] = true;
            }
        }
        else if (c.tag == state::kTagUist)
        {
            state::UiState v;
            if (state::decodeUist (c.payload, c.payloadLength, v))
            {
                ui = std::move (v);
                decoded[i] = true;
            }
        }
        else if (c.tag == state::kTagClps)
        {
            state::ClpsChunk v;
            if (state::decodeClps (c.payload, c.payloadLength, v))
            {
                clps = std::move (v);
                clpsAt = i;
                decoded[i] = true;
            }
        }
    }

    // M8.5: the bank. CLIP is its first pattern; without CLPS it is the only one, on Follow song. Patterns past the caps together
    // (a hand-made state: no StrandLock writes one) are left out and kept as they were.
    const auto firstClip = clip ? std::make_shared<const model::Clip> (std::move (*clip)) : defaultClip();
    model::Bank bank;
    int selectedSlot = 0;
    if (clps)
    {
        bank = clps->bank;
        if (bank.slots[0].used() || ! firstClip->notes.empty())
            bank.slots[0].clip = firstClip;
        selectedSlot = clps->selectedSlot;
        if (! model::bankLoad (bank).withinCaps())
        {
            clps.reset();
            decoded[clpsAt] = false;
        }
    }
    if (! clps)
    {
        bank = model::bankOf (firstClip);
        selectedSlot = 0;
    }

    // Parameters: by id; one the state does not mention gets its default (never the current value). Bypass is
    // the host's and is never loaded.
    const int bypass = params::index (params::P::bypass);
    std::array<float, params::kNumParams> values {};
    for (int i = 0; i < params::kNumParams; ++i)
        values[(std::size_t) i] = params::defaultPlain (i);
    std::vector<state::ParmEntry> extras;
    if (parm)
    {
        for (const auto& e : parm->entries)
        {
            const int i = params::findParam (e.id);
            if (i < 0)
                extras.push_back (e);
            else if (i != bypass)
                values[(std::size_t) i] = params::legalPlain (i, e.value);
        }
    }
    for (int i = 0; i < params::kNumParams; ++i)
        if (i != bypass)
            params::setPlainValue (*paramList[(std::size_t) i], i, values[(std::size_t) i]);

    doc::NonParamState np;
    np.inst = inst ? *inst : state::InstState {};
    np.sound = smpl ? *smpl : state::SampleRef {};

    // M7 V3: the project's switch (a file's SMPL holds it; a built-in sound's project has the default, on), and the SAUD
    // the project kept, which stays with the project's sound until that sound changes.
    keepInProject.store (np.sound.kind != state::kSampleFile || np.sound.file.keepInProject != 0);
    const bool saudForWorker = saud != nullptr && saudPlayable && np.sound.kind == state::kSampleFile;
    {
        const std::lock_guard<std::mutex> hold (embedLock);
        embedded = {};
        otherSauds.clear();
        embedJob = 0;
        embedJobSound = 0;
        embedJobKey.clear();
        embedTooLong.clear();
        embedNote.clear();
        embedRegion = { -1.0, -1.0 };
        if (saud != nullptr)
        {
            embedded.payload = saud;
            embedded.sound = np.sound;
            embedded.header = saudHeader;
            embedded.fromProject = true;
            embedded.usable = saudForWorker;
            // A whole copy of the loaded range's samples (FLAC 24-bit or 16-bit PCM, kept when the file could not be read
            // again): the sound as it played, so it is not encoded again on every open (fix pass M7R-SST-5).
            embedded.fromMemory = saudForWorker && saudHeader.encoding != state::kSaudOriginal
                               && saudHeader.excerptStartFrame == np.sound.file.loadedStartFrame
                               && saudHeader.excerptFrames == np.sound.file.loadedFrames;
        }
    }

    // The sound (decision 3): handed to the worker, unless it is the one that plays already and nothing else
    // is on its way. A file that is missing keeps its record (np.sound) while the default starter plays; M7 V3: a file
    // not at its path is looked for in the library and then in the SAUD the project kept.
    std::uint64_t request = 0;
    {
        const auto playing = sampleManager->current();
        const bool same = playing != nullptr && ! playing->missing && state::sameSound (playing->ref, np.sound) && ! sampleManager->busy();
        if (! same)
            request = sampleManager->loadRef (np.sound, doc::LoadOrigin::project, saudForWorker ? saud : nullptr, keepInProject.load());
    }
    // Before the clip goes to the compiler: from here the audio thread keeps clip notes silent until the sound is
    // there, so the new clip never plays on the old sound (fix pass RT2-2).
    if (request != 0)
        awaitedSound.store (request, std::memory_order_release);

    // M8 W3: Rec goes off, and what it heard belonged to the clip before.
    recTap->disarm();
    recForget.store (true);
    hearForget.store (true);   // T1: nothing of the project before is heard any more, and its start marker goes
    clearStartMarker();
    clipDoc.setNonParam (np);
    clipDoc.replaceBank (bank, selectedSlot);
    wantsUsedFile.store (false);
    presetForgotten.store (true);   // another project's sound: only what the person loaded last is remembered (UserSettings)

    {
        const std::lock_guard<std::mutex> hold (stateLock);
        uiState = ui ? *ui : state::UiState {};
        parmExtras = std::move (extras);
        parmTrailing = parm ? parm->trailing : state::Bytes {};
        kept = state::KeptLayout::fromContainer (parsed, decoded, currentPayloads());
    }
    resetHistory();

    // Wait (on this thread; the worker and the compiler never need it) so the first block after the load, or an
    // offline export started right after it, plays the loaded sound and clip. If the sound is late the
    // diagnostics count the blocks that play without it.
    if (request != 0)
        sampleManager->waitFor (request, kLoadWaitMs);
    waitForSnapshot (kLoadWaitMs);

    // Plan 2.3: the loaded parameters play at once, with no ramp from the values before the load.
    snapRampsPending.store (true, std::memory_order_release);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new StrandLockProcessor();
}
