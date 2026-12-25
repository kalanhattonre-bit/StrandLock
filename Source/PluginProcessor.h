#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "core/Snapshot.h"
#include "diag/DiagModel.h"
#include "doc/BankDocument.h"
#include "doc/ClipDocument.h"
#include "doc/CommandQueue.h"
#include "doc/EditHistory.h"
#include "doc/Recorder.h"
#include "doc/SampleManager.h"
#include "doc/SnapshotPublisher.h"
#include "engine/DisplayFrame.h"
#include "engine/Engine.h"
#include "engine/RecTap.h"
#include "engine/SampleData.h"
#include "host/HostInfo.h"
#include "host/HostSync.h"
#include "host/MidiRouter.h"
#include "model/Bank.h"
#include "params/ParamBridge.h"
#include "params/ParameterLayout.h"
#include "rt/VersionExchange.h"
#include "state/PresetFiles.h"
#include "state/PrototypeImport.h"
#include "state/StateChunks.h"
#include "state/StateFormat.h"
#include "state/UserSettings.h"

#include <array>
#include <atomic>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

/** StrandLock's processor: a VST3 instrument with the 50 v1 parameters, the document (the bank of 16 patterns, one of them
    selected, and the INST state, with undo), the binary state (PARM, INST, CLIP through model::ClipCodec, SMPL starter and file
    records, UIST, CLPS; unknown chunks kept as they are), the sound loader, the engine and the diagnostics.

    Threads (PLUGIN-PLAN 1.3): processBlock is the audio thread and only reads atomics and takes versions with one
    atomic exchange. The SnapshotPublisher compiles clips on its thread, the SampleManager makes and decodes sounds
    on its worker. Everything named "message thread" below is for the editor and the host's state calls.

    The audio path (plan 1.3, 1.10), once per block: the snapshot and the sample the exchanges hold go to the
    engine, the parameters (ParamBridge::readInst), the editor's commands (CommandQueue), then HostSync's transport
    and the block's MIDI, each at its own sample (MidiRouter renders up to each one and splits at a cycle wrap
    inside the block), then the epochs the engine still reads go back to the exchanges (setInUse) and, about 30
    times a second, a display frame goes to the DisplaySlot. A 10 Hz timer on the message thread frees the versions
    nothing reads any more (collect). Since M3 part L every note plays the engine it asks for (Tape, Voice, Cloud or
    Lock). */
class StrandLockProcessor final : public juce::AudioProcessor,
                                  private juce::AudioProcessorParameter::Listener,
                                  private juce::AsyncUpdater,
                                  private juce::Timer
{
public:
    StrandLockProcessor();
    ~StrandLockProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    void reset() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;

    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "StrandLock"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    /** M8.6: how long a note rings on: the Release when it is a long tail (over 60 ms), else 0 as before. Never less than the
        Release of a tail that still rings, so turning the knob down does not make a host cut that tail. */
    double getTailLengthSeconds() const override;

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorParameter* getBypassParameter() const override;

    /** How long a state load (and prepareToPlay) waits for the sound and the clip it asked for (decision 3). */
    static constexpr int kLoadWaitMs = 10000;

    /** The message-thread timer that frees old versions (plan 1.3: collect () at 10 Hz). */
    static constexpr int kCollectHz = 10;

    /** Whether the exchanges poison what they free (rt::VersionExchange): in Debug and sanitizer builds, and
        always in the test runner, whose exchange test checks that no version a voice still reads was freed. */
   #if defined (STRANDLOCK_TESTS)
    static constexpr bool kPoisonFreedVersions = true;
   #else
    static constexpr bool kPoisonFreedVersions = sl::rt::kPoisonByDefault;
   #endif

    //==============================================================================================
    // For the editor and the tests (message thread unless it says otherwise).

    juce::AudioProcessorValueTreeState& getApvts() noexcept { return apvts; }

    /** Parameter i (the order of params/ParamIds.h). */
    juce::RangedAudioParameter& getParam (int index) const noexcept { return *paramList[(std::size_t) index]; }
    juce::RangedAudioParameter& getParam (sl::params::P p) const noexcept { return getParam (sl::params::index (p)); }

    /** The instrument the audio thread builds from the parameters now (any thread). */
    sl::core::Inst readInst() const noexcept { return sl::params::readInst (paramRefs, nonParam); }

    /** The same as the audio thread builds it for this sample (M7 V3: on a Region excerpt the Region maps onto it). */
    sl::core::Inst readInstFor (const sl::engine::SampleData* playing) const noexcept { return sl::params::readInst (paramRefs, nonParam, playing); }

    sl::diag::DiagModel& getDiag() noexcept { return diag; }
    const sl::host::HostInfo& getHostInfo() const noexcept { return hostInfo; }
    sl::state::UserSettings& getUserSettings() noexcept { return *userSettings; }

    //----------------------------------------------------------------------------------------------
    // The document.

    /** The selected pattern's clip and the INST state (any thread reads; edits through editClip), and the bank around it. */
    sl::doc::BankDocument& getDocument() noexcept { return clipDoc; }
    const sl::doc::BankDocument& getDocument() const noexcept { return clipDoc; }

    /** An edit of the clip as one undo step called label, through the document's caps (4096 notes and 32 MiB over the whole bank,
        the snapshot budget). A refused edit changes nothing and its outcome holds the toast. */
    sl::doc::EditOutcome editClip (const std::string& label, sl::model::EditResult proposed);
    sl::doc::EditOutcome editClip (const std::string& label, sl::model::Clip proposed);

    /** Undo and Redo of the document (the patterns, INST state, sound, and the parameters the steps changed). Each selects the slot
        its step was made in first (M8.5, 7.11 decision 10). */
    bool undo();
    bool redo();
    bool canUndo() const;
    bool canRedo() const;
    std::optional<std::string> undoLabel() const;
    std::optional<std::string> redoLabel() const;

    /** One undo step called label for an edit the editor made itself, outside editClip (the strip's Region, At
        the end): the clip and the INST state as they are now, and the values the named parameters have now
        (plan 2.4: every other parameter keeps the previous step's value). False when nothing changed. */
    bool pushUndoStep (const std::string& label, const std::vector<sl::params::P>& changed);

    //----------------------------------------------------------------------------------------------
    // The pattern bank (M8.5; PLUGIN-PLAN 4 "M8.5" deliverable 2, 7.11 decision 10; model/Bank.h, doc/BankDocument.h). Message
    // thread. Slots are 0 .. 15 here; the words Kalan reads count from 1.

    /** The slot the roll shows and every tool works on. */
    int getSelectedPattern() const { return clipDoc.selectedSlot(); }

    /** Selects a slot: no undo step. Rec's notes so far become their step first, and the keys still down end in the pattern they were
        played in. False when it is selected already, or while a drag is held on the roll. */
    bool selectPattern (int slot);

    /** What a slot command did. refused: nothing changed, and a toast (takeSoundReports) has said why; message has the same words. */
    struct PatternOutcome
    {
        bool done = false;
        bool refused = false;
        int slot = 0;          // the slot it changed (Duplicate: the copy's)
        std::string message;
    };

    /** One undo step each (none when nothing changes). The selected slot stays the selected one. */
    PatternOutcome renamePattern (int slot, const std::string& name);
    PatternOutcome duplicatePattern (int slot);   // into the next empty slot
    PatternOutcome pastePattern (int slot);       // the copied pattern over this one
    PatternOutcome clearPattern (int slot);

    /** Copy changes nothing, so it is no undo step. False for an empty slot. The copy stays with this StrandLock until another one. */
    bool copyPattern (int slot);
    bool canPastePattern() const noexcept { return copiedPattern.used(); }

    /** The slot that plays now (any thread; as of the last block), or -1: the one a trigger holds, and with Play on Follow song the
        selected one while the song (or Preview) runs. */
    int getPlayingPattern() const noexcept { return playingSlot.load (std::memory_order_acquire); }

    /** The length of the selected pattern in bars, 1 to 32 (M9 R5): one undo step, "Bars", that changes nothing else. Notes past a new,
        earlier end stay in the clip (model::pastTheEnd). A take ends first, as when a clip preset is chosen. */
    static constexpr int kMostBars = 32;
    sl::doc::EditOutcome setPatternBars (int bars);

    /** How Cubase plays the bank (CLPS). One undo step each. */
    PatternOutcome setBankPlay (sl::model::BankPlay play);
    PatternOutcome setBankStart (sl::model::BankStart start);
    PatternOutcome setTriggerZoneStart (int midiNote);   // 0 .. 112

    sl::state::InstState getInstState() const { return clipDoc.instState(); }
    void setInstState (const sl::state::InstState& s) { clipDoc.setInstState (s); }

    sl::state::UiState getUiState() const;
    void setUiState (const sl::state::UiState& s);

    /** The sound the project names (SMPL): a starter, or a file (kept as it was when the file is missing). */
    sl::state::SampleRef getSampleRef() const { return clipDoc.soundRef(); }

    //----------------------------------------------------------------------------------------------
    // Sounds (doc/SampleManager.h).

    /** The sound that plays now: what the waveform strip draws (its samples, name, whether the project's file
        is missing). Null only until the first sound is ready, a few tens of milliseconds after construction. */
    std::shared_ptr<const sl::doc::SoundView> getCurrentSound() const { return sampleManager->current(); }

    /** The user picked a starter (the menu) or a file (Browse, a drop). The worker makes or decodes it; when it
        is ready the processor sets the root, the cents and the Region (host-visible edits), records the sound,
        makes one undo step and publishes it, on the message thread (handleAsyncUpdate, or deliverSoundLoads). */
    std::uint64_t loadStarterSound (sl::sounds::StarterId id, std::int32_t seed = 1);
    std::uint64_t loadSoundFile (const juce::File& file);

    /** A clip dragged out of Cubase (T1, plan 7.14 decision 28): its file, with the Region exactly on the clip's piece, in the one
        undo step of the load. */
    std::uint64_t loadSoundClip (const juce::File& file, sl::host::ClipPiece piece);

    /** Message thread: applies the user loads that are ready (called by the processor's AsyncUpdater; the tests,
        which run no message loop, call it themselves). Returns how many were published. */
    int deliverSoundLoads();

    /** Waits until the sound loads asked for so far are made (at most timeoutMs), then delivers the user ones
        (message thread). For the tests and the editor snapshots. */
    bool waitForSounds (int timeoutMs = kLoadWaitMs);

    /** The load reports since the last call (the toasts: a missing file, a file cut to 10 minutes, a failure). */
    std::vector<sl::doc::LoadReport> takeSoundReports();

    sl::doc::SampleManager& getSampleManager() noexcept { return *sampleManager; }
    sl::doc::SnapshotPublisher& getSnapshotPublisher() noexcept { return *publisher; }

    //----------------------------------------------------------------------------------------------
    // Long songs and what listening suggests (M7, plan 7.9 decisions 1 and 2). Message thread.

    /** The part picker: the 10 minutes from startFrame (frames of the file) of a file longer than 10 minutes, loaded
        the way loadSoundFile loads a file (one undo step; SMPL's loaded range says which part). */
    std::uint64_t loadSoundFilePart (const juce::File& file, std::uint64_t startFrame);

    /** E3, the engine suggestion after a file loads (sl-ui-sample.js suggestion). */
    struct EngineSuggestion
    {
        sl::core::Engine engine = sl::core::Engine::cloud;
        std::string text, why;                                    // "Try Cloud", and the sentence that says why
        bool match = false;                                       // the engine that suits it is on already ("... (on)")
        sl::core::Engine shownEngine = sl::core::Engine::voice;   // the engine when it was made (another one ends it)
        bool done = false;                                        // used, hidden, or the engine changed since
    };

    /** What listening to the sound that plays now found, and what it suggests. None of it applies itself (decision 2):
        a root is one click and no undo step, a key one undo step, the engine a button. */
    struct Suggestions
    {
        std::uint64_t soundRequest = 0;            // the load of the sound they belong to
        sl::doc::SoundAnalysis analysis;           // the strip's words (key, no clear pitch) and the part chips
        std::optional<sl::doc::RootHeard> root;    // "Use A2 as the root": shown while the Region is the one it was heard in
        std::optional<sl::analysis::Key> key;      // "Use key A minor": shown while it differs from the Key and Scale
        std::optional<EngineSuggestion> engine;    // "Try Cloud"
        bool listening = false;                    // Detect pitch & key is on its way
    };
    const Suggestions& getSuggestions() const noexcept { return suggestions; }

    /** Whether each suggestion shows now (sl-ui.js updateStripText's and sl-ui-sample.js renderChips' rules). */
    bool showsRootSuggestion() const;
    bool showsKeySuggestion() const;
    bool showsEngineSuggestion() const;

    /** "Detect pitch & key" (sl-ui.js runDetect 'button'): the worker listens to the Region (a whole song has no single
        pitch) and to the sound's key; when it is done the root and cents are set with no undo step (plan 2.4) and the
        key and scale as one undo step "Key from the sound: ...", and a toast says what was found. False (and a toast)
        for a built-in sound, which is tuned to C3 already. */
    bool detectPitchAndKey();

    /** "Use A2 as the root": rootNote and rootCents as host-visible edits, no undo step (the root belongs to the
        sound, plan 2.4). False when no suggestion shows (it was heard in another Region). */
    bool acceptRootSuggestion();

    /** "Use key A minor": the Key and Scale as one undo step "Key from the sound: A minor". */
    bool acceptKeySuggestion();

    /** "Try Cloud": the engine as one undo step "Engine: Cloud (suggested)" (none when it is on already); the toast
        says why. The suggestion is done either way. */
    bool acceptEngineSuggestion();

    /** Hides the engine suggestion (its "(on)" chip says why once, in a toast, when explain is true). */
    void dismissEngineSuggestion (bool explain);

    /** A part chip (D10, decision 2): the Region set to the part, as one undo step "Region: <label>". False when the
        Region is that part already. */
    bool usePart (const sl::analysis::Part& part);

    /** "Use the whole file": the Region set to the whole file, one undo step "Region: whole file". */
    bool useWholeFile();

    /** Sets the Region (the parameters and the exact f64 edges, plan 2.2) as one undo step called label (sl-ui-sample.js
        setRegionTo: nothing when it is already within 1e-9 of that). */
    bool setRegionStep (double start, double end, const std::string& label);

    /** The editor changed the Region (a strip drag): the root suggestion for the old one goes now, and a moment later
        (250 ms, sl-ui.js suggestRoot) the worker listens to the new one. */
    void regionChanged();

    /** The Region StrandLock plays now: each exact f64 edge while its parameter still holds (float) of it, else the
        parameter's value (ParamBridge::readInst's rule, plan 2.2). */
    std::pair<double, double> currentRegion() const;

    /** Message thread: applies the worker's analysis results (Detect, root suggestions) and keeps the suggestions with
        the sound that plays (the processor's AsyncUpdater calls it; the tests, which run no message loop, too). */
    int deliverAnalysis();

    /** Asks now for a root suggestion that is due, waits for the worker's jobs (at most timeoutMs), then delivers
        them. For the tests and the snapshots. */
    bool waitForAnalysis (int timeoutMs = kLoadWaitMs);

    /** The part picker's overview of the playing file (a part of a longer file): asked for once, then kept. */
    std::uint64_t requestOverview();
    std::shared_ptr<const sl::doc::FileOverview> getOverview() const;

    /** How many states the undo history holds (the tests count steps with it). */
    std::size_t historySize() const;

    //----------------------------------------------------------------------------------------------
    // Keeping the sound with the project (M7 V3, PLUGIN-PLAN 3 "Embedding" and "Finding the sound on load", 7.9
    // decision 5). Message thread unless it says otherwise.

    /** "Keep the sound in the project": the project's switch (SMPL keepInProject, on by default). On, a file of up to
        20 MB is kept whole without asking; from 20 to 50 MB StrandLock asks once (Yes / No / Just the Region); above
        50 MB (or after Just the Region) the Region and up to 1 s either side are kept as FLAC 24-bit, never more than
        50 MB. Off, nothing is kept and nothing is asked. Not an undo step: it says how the project holds the sound, not
        what plays. */
    bool getKeepInProject() const;
    void setKeepInProject (bool on);

    /** The answers to the 20-50 MB question (SMPL embedAnswer). */
    enum class EmbedAnswer : std::uint8_t { notAsked = 0, yes = 1, no = 2, region = 3 };

    /** The person's answer for the file playing now: saved in SMPL, so later saves, auto-saves and reloads never ask
        again (loading another file asks again). Not an undo step. False when no question shows. */
    bool answerEmbedQuestion (EmbedAnswer answer);

    /** The library (Documents\StrandLock\Samples): per person (UserSettings), off unless turned on. Turned on, the file
        playing now is copied there (on the worker), and so is every file loaded after; a project's moved file is found
        there by its SHA-256. */
    bool isLibraryOn() const;
    void setLibraryOn (bool on);

    /** The bytes the library holds (-1 until the worker has measured it). Any thread. */
    std::int64_t getLibraryBytes() const noexcept { return sampleManager->libraryBytes(); }

    /** Asks the worker to measure the library, once (the Sound tab shows its size, the library on or off). */
    void measureLibrary();

    /** What the sound line under the top bar says now: the 20-50 MB question; the Locate banner (the project's file was
        found nowhere: every setting is kept until a file is chosen); or that only part of the sound was kept. */
    struct SoundNotice
    {
        // loadUsed (M8 W2): an imported prototype save ended on a sound file, which a save does not hold
        enum class Kind : std::uint8_t { none, question, locate, partKept, loadUsed };
        Kind kind = Kind::none;
        std::string text;
    };
    SoundNotice getSoundNotice() const;

    /** Locate sample...: the file the person chose for the project's missing sound (or for the whole of a sound only
        part of which was kept). It plays with every setting as it was (the Region, the root, the part loaded); one undo
        step "Locate <name>". */
    std::uint64_t locateSound (const juce::File& file);

    /** What the project keeps of its sound now, in words (the Sound tab's line). */
    std::string getEmbedStatus() const;

    /** The SAUD payload the next save writes (null: none). Any thread. */
    sl::state::PayloadPtr getEmbeddedPayload() const;

    /** Brings the SAUD the next save writes up to date with the sound, the switch, the answer and the Region (a Region
        excerpt at once, not after the Region has settled), waiting for the worker at most timeoutMs. True when nothing is
        left on its way. getStateInformation calls it (at most kSaveEmbedWaitMs). Any thread. */
    bool waitForEmbed (int timeoutMs = kLoadWaitMs);

    /** How long a save waits for a Region excerpt the worker is making. */
    static constexpr int kSaveEmbedWaitMs = 5000;

    /** Waits until the newest clip version (and live template) is compiled and handed to the audio thread (at most timeoutMs). */
    bool waitForSnapshot (int timeoutMs = kLoadWaitMs);

    //----------------------------------------------------------------------------------------------
    // Presets (M8 W2, PLUGIN-PLAN 3 "User presets", 7.10 decision 5; U4: sounds and clips stay apart). Message thread.

    /** One of the built-in sound presets (model::soundPresets, by id or name): its starter with its own root, SOUND_BASE
        and its settings, all when the starter is ready, as one undo step "Sound preset: <name>". The clip and every other
        setting stay. Returns the sound request, 0 for an unknown preset. */
    std::uint64_t loadSoundPreset (const std::string& idOrName);

    /** One of the built-in clip presets (model::clipPresets, by id or name): its bars and notes, as one undo step
        "Clip preset: <name>". How the clip is played (loop, offset, held over the loop end) stays as it is, and so does
        every parameter. */
    sl::doc::EditOutcome loadClipPreset (const std::string& idOrName);

    /** A .slsound: the worker reads it and finds its sound (its path by SHA-256, the library, the preset's own copy, else
        the Locate banner), then the settings and the sound load together, as one undo step "My preset: <name>". */
    std::uint64_t loadSoundPresetFile (const juce::File& file);

    /** A .slclip: the clip with its settings, one undo step "My clip: <name>". refused with a message when the file cannot
        be read. */
    sl::doc::EditOutcome loadClipPresetFile (const juce::File& file);

    /** A .slkit (M8.5): the whole instrument, every parameter, the wheels, key and scale, the sound with its audio, and all 16
        patterns. The worker reads it as a .slsound; then it all goes in together, as one undo step "Kit: <name>". The window
        stays as it is. */
    std::uint64_t loadKitFile (const juce::File& file);

    /** "Reset everything" (T1, plan 7.14 decision 26): everything the project saves goes back to a new StrandLock's: every
        parameter (bypass is the host's and stays, as with a kit and with Undo), the sound, all 16 patterns, key and scale, the
        wheels, Play, the live template, and the editor settings but the theme, the window's size and the UI Scale. Rec, Preview
        and a heard note end first. It goes in when its sound is ready, as a kit does, as one undo step; Undo brings all of it
        back. */
    std::uint64_t resetEverything();

    /** Which of the sound's audio a preset saved now would hold (plan 3: the project's embedding rules). */
    enum class PresetSound : std::uint8_t
    {
        builtIn,   // a built-in sound: nothing to keep
        whole,     // the whole file (up to 20 MB)
        ask,       // 20 to 50 MB: the person is asked (the whole file, just the Region, or Link only)
        region,    // above 50 MB: the Region and up to 1 s either side
        kept,      // the copy StrandLock plays from, as it is (its file is gone)
        missing,   // the sound file was found nowhere: the preset can only name it
        loading    // a sound is still on its way
    };
    struct PresetPlan
    {
        PresetSound sound = PresetSound::builtIn;
        std::string name;             // the sound's
        std::uint64_t bytes = 0;      // the file's size
    };
    PresetPlan getPresetPlan() const;

    /** What goes in: automatic follows the plan (it cannot answer ask), the others are the person's answer. */
    enum class PresetKeep : std::uint8_t { automatic, wholeFile, region, linkOnly };

    /** Saves the sound under this name (Documents\StrandLock\Presets\<name>.slsound, over one of the same name): the worker
        makes and writes it, and a toast says what became of it. False (nothing saved) when the name is not a legal one, the
        sound is still loading, or automatic was given where the person has to be asked. */
    bool saveSoundPreset (const juce::String& name, PresetKeep keep);

    /** Saves the whole instrument as <name>.slkit, by the same rules. */
    bool saveKit (const juce::String& name, PresetKeep keep);

    /** Saves the selected pattern as <name>.slclip. False when the name is not a legal one or the file could not be written. */
    bool saveClipPreset (const juce::String& name);

    /** Takes a preset file away (into the Recycle Bin where there is one). */
    bool removePreset (const juce::File& file);

    /** True while the preset loaded last is this one and its sound still plays (the menus mark it): a built-in preset's
        id, or "mine:<name>". */
    bool isSoundPresetLoaded (const std::string& id) const;

    /** The same for a kit's name. */
    bool isKitLoaded (const std::string& name) const { return isSoundPresetLoaded ("kit:" + name); }

    /** Tells what became of the presets being saved (the toasts); the processor's AsyncUpdater calls it. */
    int deliverPresetSaves();

    /** Waits until every preset asked for is written, then delivers the results. For the tests. */
    bool waitForPresetSaves (int timeoutMs = kLoadWaitMs);

    //----------------------------------------------------------------------------------------------
    // Prototype saves (M8 W2, PLUGIN-PLAN 3, 7.10 decision 6). Message thread.

    struct ImportOutcome
    {
        bool ok = false;
        std::string message;   // why not, in words for the person
        bool notASave = false; // the text is no prototype save (else a cap refused it)
    };

    /** A v3 or v4 prototype save's text (pasted, or a dropped file's): its clip, instrument and starter as one undo step
        "Import prototype save", and its editor settings. A sound file of the person's that plays now stays, with its own
        root and Region: an import never takes it away. */
    ImportOutcome importPrototypeSave (const std::string& text);

    /** Counts the imports that changed the editor's settings (UIST), so an open editor knows to follow them. */
    std::uint32_t getUiStateChanges() const noexcept { return uiStateChanges; }

    /** UI -> audio commands (doc/CommandQueue.h): processBlock drains it at the start of every block. Auditions,
        "Let go" of a wheel, MIDI Learn, the Mod wheels tab's controls and all notes off play now; the previewStart /
        previewStop commands are taken and ignored (Preview's switch is setPreview below). */
    sl::doc::CommandQueue& getCommandQueue() noexcept { return *commands; }

    //----------------------------------------------------------------------------------------------
    // Hearing notes while they are edited (T1, PLUGIN-PLAN 7.14 decisions 1 to 8). Message thread. What is asked for replaces what
    // sounds. Rec never records it, and it is no undo step.

    /** The note with this id in the pattern on screen, as the song plays it: its velocity, lanes, settings and slide, from its
        start. It waits for the clip version the document holds now, so an edit made just before is always in it. Like hearChordAt
        and hearTone it counts as asked for with the mouse button down, so when the button goes up: hearNote first (if one is to
        be heard then), hearLetGo last. */
    void hearNote (const std::string& noteId);

    /** Every note that sounds at the beat where this note starts (Ctrl while a note is moved), each from where it is there. */
    void hearChordAt (const std::string& noteId);

    /** A plain tone of the instrument at this pitch (60 = C3; parts of a semitone too): the end of a note, or a node of the
        Pitch lane, while it is dragged. again: a new start; else the tone that sounds moves to this pitch. */
    void hearTone (double pitch, double velocity, bool again);

    /** The mouse button went up: a tone ends, and a note plays on until 4 s after its start at most. */
    void hearLetGo();

    /** Silence now (a press on empty space, Escape, the window closes). */
    void hearStop();

    //----------------------------------------------------------------------------------------------
    // Rec (M8 W3, PLUGIN-PLAN 7.10 decisions 1 and 2; doc/Recorder.h). Message thread unless it says otherwise.

    /** The Rec button. On: the keys played while the clip plays (Cubase's Play or Preview) become notes of the clip. Off:
        the keys still down end here, and the pass is one undo step. Not saved with the project; loading a project turns it
        off. */
    void setRecArmed (bool on);
    bool isRecArmed() const noexcept { return recTap->isArmed(); }

    /** Takes what the audio thread heard: Rec's notes, and a CC MIDI Learn found. The processor's 10 Hz timer calls it (so
        Rec works with the window closed), the editor's timer 30 times a second. */
    void hearAudioThread();

    /** The notes Rec has added so far become one undo step now: "Record (n notes)". Undo, Redo, presets and imports call it
        first; every other edit does it through the document (ClipDocument::onBeforeEdit) and pushUndoStep. */
    void finishRecPass();

    /** Notes Rec has added that are no undo step yet. */
    int getRecPassNotes() const noexcept { return recorder->passNotes(); }

    /** The roll says while a drag or a slider is held (nullptr: never). Every step of one starts from the clip it began with,
        so a note recorded meanwhile would be lost: Rec's notes wait, and join the clip when it ends. */
    void setEditHeldCheck (std::function<bool()> isHeld) { editHeld = std::move (isHeld); }

    //----------------------------------------------------------------------------------------------
    // The mod wheels (M8 W3, 7.10 decision 3). They move only the keys played live. Message thread.

    /** MIDI Learn for a wheel (0 = Mod 1, 1 = Mod 2): the next CC that moves becomes its CC, one undo step "Learn CC". -1, or
        the wheel that is learning already: stops learning. */
    void learnWheel (int wheel);
    int getLearningWheel() const noexcept { return learning; }

    /** What a wheel moves: a lane's index, or -1 for nothing. One undo step "Mod 1 target". */
    void setWheelTarget (int wheel, int lane);

    //----------------------------------------------------------------------------------------------
    // The live template (M8 W4, A4, 7.10 decision 4). Message thread.

    /** The keys played live follow this note's lanes (an empty id: none), each curve timed from key-down in the note's own
        beats, its last value held on; the wheels and the bend act on top. One undo step "Live template" or "Clear live
        template", with a toast. False when nothing changed or the clip has no such note. Deleting the note clears it too, in
        that edit's own step. */
    bool setLiveTemplate (const std::string& noteId);

    /** The note live keys follow, or null. */
    sl::model::NotePtr getLiveTemplate() const;

    /** What the audio thread plays now (any thread): a wheel's value, NaN while the lanes rule; the bend; the pedal. */
    float getWheelValue (int wheel) const noexcept { return shownWheel[wheel == 1 ? 1 : 0].load (std::memory_order_relaxed); }
    float getBendValue() const noexcept { return shownBend.load (std::memory_order_relaxed); }
    bool isSustainDown() const noexcept { return shownSustain.load (std::memory_order_relaxed); }

    /** Rec's ear on the audio thread (for the tests). */
    sl::engine::RecTap& getRecTap() noexcept { return *recTap; }

    //----------------------------------------------------------------------------------------------
    // Preview (U5, plan 1.10, 7.8 decision 3).

    /** Kalan's Preview switch (message thread). While it is on and Cubase is stopped, the audio thread plays the clip
        at Cubase's tempo from Cubase's position (host/HostSync). The audio thread turns it off itself when Cubase
        plays: Preview never runs while the host plays. The switch is one atomic word, the on bit and a count of
        clicks, so that stop never undoes a click that came after the block that stopped it read the switch
        (host::PreviewSwitch). */
    void setPreview (bool on);
    bool isPreviewOn() const noexcept { return previewSwitch.isOn(); }

    /** How many times the audio thread turned Preview off because Cubase played; the Sample tab says why. (At the end
        of a clip that does not loop it turns off too, as the prototype's Play does, and is not counted.) Any thread. */
    std::uint32_t getPreviewStops() const noexcept { return previewStops.load (std::memory_order_acquire); }

    /** StrandLock's own start marker (T1, plan 7.14 decision 9): the beat of the pattern where Preview starts, in every pattern (one
        too short for it starts at bar 1). None: at Cubase's cursor. It is not saved and is no undo step; a project load takes it away.
        Setting it moves the marker only. Message thread. */
    void setStartMarker (double beat);
    void clearStartMarker();
    std::optional<double> getStartMarker() const;

    /** Preview plays from the marker (from Cubase's cursor without one), also when it is running already: then it jumps there. */
    void playFromStart();

    /** Cubase was playing in the last block it asked for. Any thread. */
    bool isHostPlaying() const noexcept { return hostPlays.load (std::memory_order_acquire); }

    /** How often Cubase has started or stopped, as its blocks said (whether a Space passed on to it did something). Any thread. */
    std::uint64_t getHostPlayChanges() const noexcept { return hostPlayChanges.load (std::memory_order_acquire); }

    /** The audio thread's last block played the Preview clock. Any thread. */
    bool isPreviewPlaying() const noexcept { return previewPlaying.load (std::memory_order_acquire); }

    /** Blocks processBlock has played since the processor was made (any thread): the Sample tab tells Kalan when
        none arrive while Preview is on (Cubase has paused StrandLock while it is stopped). */
    std::uint64_t getBlocksProcessed() const noexcept { return blocksProcessed.load (std::memory_order_acquire); }

    /** Frees every snapshot and sample version the audio thread no longer reads (plan 1.3's 10 Hz collect; the
        processor's own timer calls it, and the tests, which run no message loop, call it themselves). */
    void collectVersions();

    /** The engine's display frames for the editor (plan 1.5): the waveform strip draws the heads from them. The
        audio thread writes one after a block once engine::displayEvery (sr) samples have passed (about 30 a
        second); the editor's 30 Hz timer takes the newest. Never null. */
    sl::engine::DisplaySlot* getDisplaySlot() noexcept { return displaySlot.get(); }

    /** The engine (read it, and for the tests drive it, only from the audio thread or while it is not
        processing). */
    sl::engine::Engine& getEngine() noexcept { return *engine; }
    const sl::engine::Engine& getEngine() const noexcept { return *engine; }

    /** The engine's figures (read them while the audio thread is not processing). */
    sl::engine::Stats getEngineStats() const noexcept { return engine->stats(); }

    /** The two hand-offs to the audio thread (for the tests: the exchange test publishes into them directly). */
    sl::rt::VersionExchange<sl::core::Snapshot>& getSnapshotExchange (int slot = 0) noexcept { return *snapshots[(std::size_t) sl::model::bankSlot (slot)]; }
    sl::rt::VersionExchange<sl::engine::SampleData>& getSampleExchange() noexcept { return samples; }

    //----------------------------------------------------------------------------------------------
    // Theme, banner, diagnostics.

    /** The theme to draw: the per-user choice when there is one, else the project's UIST copy. */
    sl::state::Theme getTheme() const;

    /** Sets the theme for this person (UserSettings, every project) and in this project's UIST copy. */
    void setTheme (sl::state::Theme theme);

    /** Non-empty while a state this version could not read (all of it, or a chunk) is being written back
        unchanged: the banner text. */
    juce::String getStateBanner() const;

    /** The number of chunks of the loaded state this version does not know (they are written back as they were). */
    int getUnknownChunkCount() const;

    /** The display frames the audio thread wrote since prepareToPlay (read it while it is not processing). */
    std::uint64_t getDisplayFramesWritten() const noexcept { return displayFramesWritten; }

    /** The sample and the snapshot the audio thread took last (read them while it is not processing). */
    const sl::engine::SampleData* getAudioSample() const noexcept { return samples.current(); }
    const sl::core::Snapshot* getAudioSnapshot() const noexcept { return snapshots[(std::size_t) audioSelected]->current(); }

private:
    void parameterValueChanged (int parameterIndex, float newValue) override;
    void parameterGestureChanged (int parameterIndex, bool gestureIsStarting) override;
    void handleAsyncUpdate() override;
    void timerCallback() override;

    void applyCommand (const sl::doc::UiCommand& command) noexcept;   // audio thread

    sl::state::Payloads currentPayloads() const;   // under stateLock
    sl::state::PayloadPtr clipPayload (const sl::model::ClipPtr& first) const;   // under stateLock: the first pattern's CLIP payload, encoded once
    sl::state::PayloadPtr bankPayload (const sl::doc::BankState& bank) const;    // under stateLock: CLPS, encoded once; null for a plain bank
    void loadState (const void* data, std::size_t size);
    sl::doc::ParamValues currentParamValues() const;
    void resetHistory();
    void applyStep (const sl::doc::EditHistory::Step& step);
    PatternOutcome changeBank (const std::string& label, const sl::model::BankEdit& edit);
    void writeParams (const std::vector<std::pair<int, float>>& values);

    // M7 (message thread).
    void syncSound();                                       // the suggestions and the SMPL cache follow the sound that plays
    void applyDetect (const sl::doc::JobResult& result);    // runDetect 'button' once the worker heard it
    void setRoot (int root, int cents);                     // no undo step; the sound keeps it (SoundMeta, plan 2.4)
    void rememberRoot (const sl::state::SampleRef& sound, int root, float cents);
    std::optional<std::pair<int, float>> rootOf (const sl::state::SampleRef& sound) const;
    void rememberCache (const sl::state::SampleRef& sound);
    void keepCacheOf (sl::state::SampleRef& sound) const;   // the newest cache known for that file
    void say (const std::string& text, int ms);             // a toast of the processor's own
    void updateEngineSuggestion();                          // E3 ends once the engine changes by other means
    int currentRoot() const;
    float currentCents() const;

    // M8 W2 (message thread): what a sound load brings with it besides the sound, applied with it in one undo step.
    struct LoadExtras
    {
        std::uint64_t request = 0;
        std::string label, toast, presetId;
        sl::core::InstPatch patch;                    // the settings (the root and cents stay the sound's own)
        std::optional<sl::state::PrototypeSave> save; // an import: its clip and editor settings too
    };
    std::optional<LoadExtras> takeExtras (std::uint64_t request);
    void dropOvertakenExtras();
    std::vector<std::pair<int, float>> writeSoundPreset (const sl::state::SoundPreset& preset, bool everyParameter);
    bool saveWithSound (sl::state::PresetKind kind, const juce::String& typed, PresetKeep keep);   // a .slsound or a .slkit
    void applyImportedUi (const sl::state::PrototypeSave& save);
    std::vector<LoadExtras> loadExtras;
    std::uint64_t resetRequest = 0;   // the newest Reset everything (T1): the load that is one
    void applyRest (const sl::doc::EditHistory::Step& step);   // its Undo and Redo: what is in no document
    std::string presetLoaded;                         // the sound preset loaded last here, and the sound it loaded
    sl::state::SampleRef presetSound;
    std::atomic<bool> presetForgotten { false };      // a state load came since (it may run on another thread)
    std::atomic<bool> wantsUsedFile { false };        // SoundNotice::Kind::loadUsed
    std::vector<sl::doc::PendingSound> waitingKits;   // M8.5: a kit that came in while a drag was held on the roll
    sl::model::Pattern copiedPattern;                 // M8.5: Copy's pattern (its clip is a version, so it never changes)
    std::uint32_t uiStateChanges = 0;

    sl::params::TextContext textContext;
    juce::AudioProcessorValueTreeState apvts;
    std::array<juce::RangedAudioParameter*, sl::params::kNumParams> paramList {};
    sl::params::ParameterRefs paramRefs;
    sl::params::NonParamAtomics nonParam;

    sl::diag::DiagModel diag;
    sl::host::HostInfo hostInfo;
    std::shared_ptr<sl::state::UserSettings> userSettings;

    // The audio path (plan 1.3). The engine (tens of KB of fixed arrays, its voice pool made by the first
    // prepare) and the display slot (three 8.5 KB frames) are on the heap, so a processor stays small
    // (doc/processorFootprint).
    std::unique_ptr<sl::engine::Engine> engine = std::make_unique<sl::engine::Engine>();
    sl::host::HostSync hostSync;
    sl::host::PatternTriggers patternTriggers;                  // audio thread (M8.5): the trigger zone, and the held pattern's place in time
    int audioSelected = 0;                                      // audio thread: the selected slot as the last block read it
    std::atomic<int> playingSlot { -1 };                        // what getPlayingPattern shows
    std::atomic<float> ringingMs { 0.0f };                      // the longest Release still ringing after the last block (getTailLengthSeconds)
    std::unique_ptr<sl::engine::DisplaySlot> displaySlot = std::make_unique<sl::engine::DisplaySlot>();
    int displayInterval = sl::engine::displayEvery (48000.0);   // audio thread (set in prepareToPlay)
    int samplesSinceDisplay = 0;                                // audio thread
    bool clipSilenced = false;                                  // audio thread: decision 3's wait for a loaded sound
    bool firstBlock = true;                                     // audio thread: the first block after prepareToPlay
    std::uint64_t displayFramesWritten = 0;                     // audio thread
    std::atomic<bool> snapRampsPending { false };               // a state load asks the next block to snap the ramps (plan 2.3)

    // Preview (M6): the switch (bit 0 on, the bits above count the clicks), the audio thread's own stops, whether its
    // last block played the Preview clock, and the blocks played (the paused-host check).
    sl::host::PreviewSwitch previewSwitch;
    std::atomic<std::uint32_t> previewStops { 0 };
    std::atomic<bool> previewPlaying { false };
    std::atomic<std::uint64_t> blocksProcessed { 0 };
    std::atomic<double> startMarker { std::numeric_limits<double>::quiet_NaN() };   // T1: NaN = none
    std::atomic<std::uint32_t> previewJumps { 0 };                                  // T1: counts playFromStart
    std::atomic<bool> hostPlays { false };
    std::atomic<std::uint64_t> hostPlayChanges { 0 };

    // T1: hearing notes (audio thread): the newest note asked for, while it waits for its clip version.
    struct HearNext
    {
        sl::doc::UiCommand what;
        bool waiting = false;
        bool letGo = false;          // the mouse button went up meanwhile
        std::int64_t waited = 0;     // samples
    };
    HearNext hearNext;
    bool songRan = false;                    // the last block played Cubase's transport or Preview's clock
    std::atomic<bool> hearForget { false };  // a state load came (it may run on another thread)
    void playHearNext (std::uint64_t served, double bpm, int numSamples) noexcept;

    // Rec (M8 W3): the audio thread's ear with its queue (on the heap: about 800 KB), the message thread's note builder, MIDI
    // Learn, and what the audio thread shows of the wheels.
    std::unique_ptr<sl::engine::RecTap> recTap = std::make_unique<sl::engine::RecTap> (*engine);
    std::unique_ptr<sl::doc::Recorder> recorder;
    std::function<bool()> editHeld;
    std::atomic<bool> recForget { false };   // a state load came (it may run on another thread)
    sl::host::MidiLearn midiLearn;
    int learning = -1;                       // message thread: the wheel MIDI Learn is armed for
    std::array<std::atomic<float>, 2> shownWheel { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::quiet_NaN() };
    std::atomic<float> shownBend { 0.0f };
    std::atomic<bool> shownSustain { false };

    // The document and its hand-offs. Declared before the two threads below, so they outlive them.
    sl::doc::BankDocument clipDoc { nonParam };
    sl::doc::SnapshotExchanges snapshots = sl::doc::makeSnapshotExchanges (kPoisonFreedVersions);   // one per pattern (M8.5)
    sl::rt::VersionExchange<sl::engine::SampleData> samples { kPoisonFreedVersions };
    std::unique_ptr<sl::doc::CommandQueue> commands = std::make_unique<sl::doc::CommandQueue>();   // on the heap (6 KB)
    mutable std::mutex historyLock;
    sl::doc::EditHistory history;
    std::unique_ptr<sl::doc::SnapshotPublisher> publisher;
    std::unique_ptr<sl::doc::SampleManager> sampleManager;

    // The state outside the parameters and the document, and what the last load kept (under stateLock).
    mutable std::mutex stateLock;
    sl::state::UiState uiState;
    std::vector<sl::state::ParmEntry> parmExtras;   // PARM entries for parameters this version does not have
    sl::state::Bytes parmTrailing;
    sl::state::KeptLayout kept;
    mutable sl::model::ClipPtr encodedClip;          // the clip encodedClipPayload was made from
    mutable sl::state::PayloadPtr encodedClipPayload;
    mutable sl::doc::BankState encodedBank;          // the bank encodedBankPayload was made from (the first pattern's clip aside)
    mutable sl::state::PayloadPtr encodedBankPayload;

    // Diagnostics: which parameters a StrandLock control is changing now (a gesture), and loads in progress.
    std::array<std::atomic<bool>, sl::params::kNumParams> inGesture {};
    std::atomic<int> loadingState { 0 };
    std::atomic<std::uint64_t> awaitedSound { 0 };   // the sound request the last state load waits for

    // M7 (message thread): what listening suggests for the sound that plays, each sound's own root and cents (plan
    // 2.4's SoundMeta), the newest analysis cache of the last few files, and the processor's own toasts.
    Suggestions suggestions;
    std::shared_ptr<const sl::doc::SoundView> seenSound;
    std::vector<std::pair<sl::state::SampleRef, std::pair<int, float>>> soundMeta;
    std::vector<sl::state::SampleRef> knownCaches;
    std::vector<sl::doc::LoadReport> ownReports;
    double rootDueMs = -1.0;   // when the root suggestion for a new Region is asked for, or -1

    // M7 V3: keeping the sound with the project. Under embedLock (any thread: a save brings it up to date); stateLock is
    // never taken while it is held.
    struct Embedded
    {
        sl::state::PayloadPtr payload;     // the SAUD chunk the next save writes (null: none)
        sl::state::SampleRef sound;        // the SMPL record it keeps
        sl::state::SaudHeader header;      // what it holds
        bool fromProject = false;          // the loaded project's own SAUD, kept while its sound is the project's
        bool usable = true;                // false: a SAUD this version cannot play, kept as it was for its sound
        bool fromMemory = false;           // the file could not be read again: the sound as it played
    };
    void syncEmbed (bool now);                     // the SAUD follows the sound, the switch, the answer and the Region
    void deliverEmbed();                           // the worker's embed results
    void askEmbed (bool original, std::int64_t from, std::int64_t frames, std::uint64_t soundRequest, const std::string& key);   // under embedLock
    void setEmbedded (Embedded e);                 // under embedLock: the one before is remembered for Undo
    std::string takeEmbedToast();
    sl::state::PayloadPtr saudFor (const sl::state::SampleRef& sound) const;   // a SAUD this session holds for those bytes
    void keepAnswerOf (sl::state::SampleRef& sound) const;                       // the answer those bytes were given
    void rememberAnswer (const sl::state::SampleRef& sound);
    mutable std::mutex embedLock;
    Embedded embedded;
    std::vector<Embedded> otherSauds;              // the last sounds' SAUDs, so Undo can bring back a sound only they hold
    std::vector<sl::state::SampleRef> embedAnswers;   // message thread: the newest answer given for each file's bytes
    std::uint64_t embedJob = 0;                    // the embed job on its way (0: none)
    std::uint64_t embedJobSound = 0;               // the sound request it is for
    std::string embedJobKey;                       // what it makes
    std::string embedTooLong;                      // the excerpt found too long (not asked for again)
    std::string embedNote;                         // why nothing (or less) is kept now
    std::string embedToast;                        // a toast for the message thread
    std::pair<double, double> embedRegion { -1.0, -1.0 };   // a Region excerpt waits for the Region to settle
    double embedRegionSince = 0.0;
    std::atomic<bool> keepInProject { true };      // the project's switch (a file's SMPL holds it too)
    bool libraryMeasureAsked = false;              // message thread: measureLibrary asked the worker once

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StrandLockProcessor)
};
