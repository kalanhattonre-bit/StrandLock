#include "PluginEditor.h"

#include "ui/bank/PatternStrip.h"
#include "ui/bank/TriggerClip.h"
#include "ui/KeyRouter.h"

#include <cmath>
#include <functional>

using sl::ui::Theme;
using sl::ui::ThemeId;

namespace
{
    int scaledBy (int logical, int percent)
    {
        return juce::roundToInt ((double) logical * (double) percent / 100.0);
    }

    void stopWantingFocus (juce::Component& parent)
    {
        for (auto* child : parent.getChildren())
        {
            child->setWantsKeyboardFocus (false);
            stopWantingFocus (*child);
        }
    }
}

StrandLockEditor::StrandLockEditor (StrandLockProcessor& p)
    : AudioProcessorEditor (&p), proc (p), theme (p.getTheme()), lookAndFeel (theme), view (theme, p)
{
    setLookAndFeel (&lookAndFeel);
    addAndMakeVisible (view);
    view.addMouseListener (this, true);   // every press in the window (mouseDown)
    keyboard.onListKey = [this] (const juce::KeyPress& key) { return takeListKey (key); };

    // The person's own UI Scale wins; else this project's copy (UIST); else 100 %.
    auto& settings = proc.getUserSettings();
    const auto ui = proc.getUiState();
    uiScalePercent = juce::jlimit (Theme::minScalePercent, Theme::maxScalePercent,
                                   settings.uiScalePercent().value_or ((int) ui.uiScalePercent));
    keysOn = settings.keysDefault();
    logicalSize = { juce::jlimit (Theme::minWidth, Theme::maxWidth, (int) ui.logicalWidth),
                    juce::jlimit (Theme::minHeight, Theme::maxHeight, (int) ui.logicalHeight) };

    view.onThemeToggle = [this] { setThemeId (theme.isDark() ? ThemeId::light : ThemeId::dark); };
    view.onKeysToggle = [this] { setKeysOn (! keysOn); };
    view.onThemeFollow = [this] { if (theme.isDark() != (proc.getTheme() == ThemeId::dark)) showTheme (proc.getTheme()); };
    view.onUiScale = [this] (int percent) { setUiScalePercent (percent); };
    view.setKeysOn (keysOn);
    view.setUiScalePercent (uiScalePercent);

    // Size first: setResizeLimits clamps the current size, and a 0 x 0 editor would become the minimum.
    setSize (scaledBy (logicalSize.x, uiScalePercent), scaledBy (logicalSize.y, uiScalePercent));
    setResizable (true, true);
    applyLimits();
    applyFocusRules();

    constructed = true;
    refreshNow();
    startTimerHz (timerHz);
}

StrandLockEditor::~StrandLockEditor()
{
    stopTimer();
    keyboard.onListKey = nullptr;
    view.removeMouseListener (this);
    setLookAndFeel (nullptr);
}

void StrandLockEditor::paint (juce::Graphics& g)
{
    g.fillAll (theme (sl::ui::Tok::bg));
}

void StrandLockEditor::resized()
{
    // The view is laid out in logical pixels and drawn scaled; ceil so it always covers the whole window.
    const double s = (double) uiScalePercent / 100.0;
    const int w = (int) std::ceil ((double) getWidth() / s - 1.0e-6);
    const int h = (int) std::ceil ((double) getHeight() / s - 1.0e-6);
    view.setTransform (juce::AffineTransform::scale ((float) s));
    view.setBounds (0, 0, juce::jmax (1, w), juce::jmax (1, h));

    if (constructed && ! rescaling)
    {
        logicalSize = { juce::jlimit (Theme::minWidth, Theme::maxWidth, juce::roundToInt ((double) getWidth() / s)),
                        juce::jlimit (Theme::minHeight, Theme::maxHeight, juce::roundToInt ((double) getHeight() / s)) };
        auto ui = proc.getUiState();
        ui.logicalWidth = (std::uint16_t) logicalSize.x;
        ui.logicalHeight = (std::uint16_t) logicalSize.y;
        proc.setUiState (ui);
    }
}

void StrandLockEditor::applyLimits()
{
    setResizeLimits (scaledBy (Theme::minWidth, uiScalePercent), scaledBy (Theme::minHeight, uiScalePercent),
                     scaledBy (Theme::maxWidth, uiScalePercent), scaledBy (Theme::maxHeight, uiScalePercent));
}

void StrandLockEditor::setLogicalSize (int width, int height)
{
    setSize (scaledBy (juce::jlimit (Theme::minWidth, Theme::maxWidth, width), uiScalePercent),
             scaledBy (juce::jlimit (Theme::minHeight, Theme::maxHeight, height), uiScalePercent));
}

void StrandLockEditor::setUiScalePercent (int percent)
{
    percent = juce::jlimit (Theme::minScalePercent, Theme::maxScalePercent, percent);
    view.setUiScalePercent (percent);
    if (percent == uiScalePercent)
        return;

    uiScalePercent = percent;
    proc.getUserSettings().setUiScalePercent (percent);
    auto ui = proc.getUiState();
    ui.uiScalePercent = (std::uint16_t) percent;
    proc.setUiState (ui);

    // The window keeps its logical size: new limits first (they may clamp it on the way), then the size.
    {
        const juce::ScopedValueSetter<bool> hold (rescaling, true);
        applyLimits();
        setSize (scaledBy (logicalSize.x, percent), scaledBy (logicalSize.y, percent));
    }
    resized();
    proc.getDiag().setDisplayScale (desktopScale(), uiScalePercent);
}

void StrandLockEditor::setThemeId (ThemeId t)
{
    proc.setTheme (t);   // this person's choice (every project) and this project's copy
    showTheme (t);
}

void StrandLockEditor::showTheme (ThemeId t)
{
    theme.set (t);
    lookAndFeel.refreshColours();
    sendLookAndFeelChange();
    view.themeChanged();
    applyFocusRules();   // a look-and-feel change rebuilds the drop-downs' labels
    repaint();
}

void StrandLockEditor::setKeysOn (bool on)
{
    keysOn = on;
    space.on = false;
    proc.getUserSettings().setKeysDefault (on);
    view.setKeysOn (on);
    applyFocusRules();
}

void StrandLockEditor::applyFocusRules()
{
    // No control ever holds the keyboard; the editor itself does, after a press anywhere in the window, with Keys on and off
    // (T1). With Keys off it goes back to Cubase at the first key that neither is StrandLock's nor works the transport (keyWentOn).
    stopWantingFocus (*this);
    setWantsKeyboardFocus (true);
    setMouseClickGrabsKeyboardFocus (true);
}

void StrandLockEditor::keepKeyboard()
{
    // Who had the keyboard before StrandLock is remembered here, 30 times a second. And while Windows gives StrandLock's window
    // the keyboard, the editor must be the one that hears it: after a text box closed nobody might, and then a Backspace would go
    // past StrandLock to Cubase.
    keyboard.look();
    if (juce::Component::getCurrentlyFocusedComponent() == nullptr && juce::Component::getCurrentlyModalComponent() == nullptr
        && isShowing() && keyboard.isOurs())
        grabKeyboardFocus();
    space.held = space.held && sl::host::KeyboardHandover::isSpaceDown();   // (its key up may have gone elsewhere)
}

void StrandLockEditor::keyWentOn (const juce::KeyPress& key)
{
    // Keys off, and the key went on to Cubase. After Space, the number pad's transport keys and Ctrl+S the keyboard stays: a node
    // chosen, Space, Space, Backspace is how a sound is worked on, and that Backspace must not delete a part in Cubase. At any
    // other key the keyboard goes along, and so do the keys after it.
    if (! sl::ui::KeyRouter::isTransport (key))
    {
        space.on = false;
        keyboard.handBack();
        return;
    }
    // JUCE brings one press up to three times, and the later ones may come when the keyboard has gone already.
    if (! key.isKeyCode (juce::KeyPress::spaceKey) || ! keyboard.isOurs())
        return;
    const bool samePress = space.held && sl::host::KeyboardHandover::isSpaceDown();   // (a held key repeats, too)
    space.held = true;
    if (samePress || key.getModifiers().isAnyModifierKeyDown())
        return;

    // The safety net: does Space work Cubase from here? Only the next Space asks, for a big project may take seconds to start, and
    // until then somebody clicks and deletes in StrandLock. Without a block from Cubase nobody can tell.
    const auto now = juce::Time::getMillisecondCounter();
    const auto changes = proc.getHostPlayChanges(), blocks = proc.getBlocksProcessed();
    if (space.on && changes == space.changes)
    {
        if (now - space.since < 1000u)
            return;   // the one before it still counts
        if (blocks != space.blocks)
        {
            // This Space goes on as well, as every other key does. The next one Cubase hears itself.
            space.on = false;
            if (keyboard.handBack())
            {
                proc.getDiag().keyReceived ("(Cubase did not start or stop at Space, so it has the keyboard now)", false);
                view.showToast ("Cubase did not answer the space bar from here, so it has the keyboard now. Press Space again. "
                                "Click StrandLock before you use Backspace here.", 8000);
            }
            return;
        }
    }
    space.on = true;
    space.since = now;
    space.changes = changes;
    space.blocks = blocks;
}

bool StrandLockEditor::takeListKey (const juce::KeyPress& pressed)
{
    const auto key = sl::host::KeyboardHandover::asPressed (pressed);
    // A drop-down list is open, and JUCE keeps every key for it. With Keys off the arrows, Return and Escape work in the list,
    // as in any; Backspace and Delete do nothing; every other key closes it and goes on to Cubase.
    if (keysOn)
        return false;
    using K = juce::KeyPress;
    for (const int code : { K::upKey, K::downKey, K::leftKey, K::rightKey, K::returnKey, K::escapeKey })
        if (key.isKeyCode (code))
            return false;
    if (key.isKeyCode (K::backspaceKey) || key.isKeyCode (K::deleteKey))
        return true;
    juce::PopupMenu::dismissAllActiveMenus();
    keyboard.passOn (key);
    keyWentOn (key);
    return true;
}

void StrandLockEditor::parentHierarchyChanged()
{
    applyFocusRules();
    keyboard.look();
}

void StrandLockEditor::mouseDown (const juce::MouseEvent&)
{
    view.mousePressed();
}

bool StrandLockEditor::keyPressed (const juce::KeyPress& pressed)
{
    const auto key = sl::host::KeyboardHandover::asPressed (pressed);   // the number pad's keys by their own names
    proc.getDiag().keyReceived (key.getTextDescription(), keysOn);

    // The KeyRouter (M4, T1): with Keys off only Backspace and Delete are StrandLock's (and Ctrl+Z right after them); with Keys
    // on StrandLock keeps the keys it receives and runs its shortcuts on the roll (Ctrl+Z, Delete, 1 to 9 ...), except Space
    // (play and stop) and the number pad's 0 (stop), which go on to Cubase.
    const bool kept = view.handleKey (key, keysOn);

    // Keys off: JUCE passes this key on to Cubase (decision 22). A modifier alone never comes here.
    if (! kept && ! keysOn)
        keyWentOn (key);
    return kept;
}

bool StrandLockEditor::keyStateChanged (bool isKeyDown)
{
    using Keyboard = sl::host::KeyboardHandover;
    if (isKeyDown)
    {
        // Windows sends a key twice: as the key, and then as the character it types. JUCE runs keyPressed on the character, so it
        // would pass the key itself on to Cubase before StrandLock has said that it keeps it. Backspace and Delete would delete a
        // part of the project, and Ctrl+Z would undo something there (decision 23).
        if (view.isTyping())
            return false;
        const bool deletes = Keyboard::isBackspaceOrDeleteDown();
        deleteKeyKept = deleteKeyKept || deletes;
        return deletes || (view.keepsUndo() && Keyboard::isUndoOrRedoDown()) || (view.getMessagePanel().isOpen() && (Keyboard::isEscapeDown() || Keyboard::isReturnDown()));
    }

    // A key went up: a B that was held may toggle Slide into again (its repeats do not; fix pass F4). The key itself goes on as
    // before (false), but for a Backspace or Delete that went down here.
    view.keyReleased();
    space.held = space.held && Keyboard::isSpaceDown();
    if (deleteKeyKept && ! Keyboard::isBackspaceOrDeleteDown())
    {
        deleteKeyKept = false;
        return true;
    }
    return false;
}

void StrandLockEditor::focusLost (juce::Component::FocusChangeType)
{
    // sl-ui.js's window blur: the computer keys held down are let go (their key up goes elsewhere now)
    view.letGoKeys();
    view.keyReleased();
    deleteKeyKept = false;
    space.held = false;
    space.on = false;
}

//==================================================================================================
// Drops: a sound file loads as the sound (sl-ui.js: the first file dropped, rooted at C3), a .json or .txt file as a
// prototype save, a .slsound or .slclip as that preset (M8 W2), a .slkit as that kit (M8.5); the Diagnostics page records every drop (checklist step 6).
// T1 (plan 7.14 decisions 27 to 30): what Cubase hands over, as files or as text, is read by host/CubaseDrop.

namespace
{
    constexpr const char* kLockedOverlay = "This sound is locked inside Cubase's library: drop it to see how to bring it in";
}

bool StrandLockEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    // a pattern's own MIDI clip, dragged off its handle and let go over this window again, is for Cubase (M8.5)
    return ! sl::ui::bank::isTriggerDrag (files);
}

void StrandLockEditor::fileDragEnter (const juce::StringArray& files, int, int)
{
    const auto first = files.isEmpty() ? juce::String() : files[0].toLowerCase();
    if (sl::host::isLockedSound (first))
        view.showDropOverlay (true, kLockedOverlay);
    else if (first.endsWith (".slsound") || first.endsWith (".slclip"))
        view.showDropOverlay (true, "Drop the preset to load it");
    else if (first.endsWith (".slkit"))
        view.showDropOverlay (true, "Drop the kit to load it: it replaces the whole instrument");
    else if (first.endsWith (".json") || first.endsWith (".txt"))
        view.showDropOverlay (true, "Drop a prototype save to bring it in");
    else
        view.showDropOverlay (true, "Drop a sound file to load it");
}

void StrandLockEditor::fileDragExit (const juce::StringArray&)
{
    view.showDropOverlay (false);
}

void StrandLockEditor::filesDropped (const juce::StringArray& files, int, int)
{
    view.showDropOverlay (false);
    proc.getDiag().filesDropped (files);
    if (! files.isEmpty())
    {
        sl::host::CubaseDrop drop;
        drop.kind = sl::host::isLockedSound (files[0]) ? sl::host::CubaseDrop::Kind::locked : sl::host::CubaseDrop::Kind::file;
        drop.path = files[0];
        takeDrop (drop);
    }
    refreshNow();
}

void StrandLockEditor::loadDropped (const juce::File& file)
{
    // M8 W2: a preset or a prototype save by its extension, else a sound file.
    if (! view.takeDroppedFile (file))
        view.getStrip().loadFile (file);
}

void StrandLockEditor::takeDrop (const sl::host::CubaseDrop& drop)
{
    using Kind = sl::host::CubaseDrop::Kind;
    view.getMessagePanel().close();   // what it said was about something else
    switch (drop.kind)
    {
        case Kind::locked:
            view.showLockedSoundHelp();
            break;

        case Kind::noFile:
            view.showToast ("Cubase sent a clip without a file" + (drop.name.isNotEmpty() ? ": " + drop.name : juce::String()), 5000);
            break;

        case Kind::file:
        {
            // juce::File asserts on a relative path; a host could drop one, and it cannot be loaded anyway.
            const bool whole = sl::host::isWholePath (drop.path) && juce::File::isAbsolutePath (drop.path);
            if (! whole || ! juce::File (drop.path).existsAsFile())
                view.showToast ("Cubase named a file that is not there: " + sl::host::fileNameOf (drop.path), 5000);
            else if (! drop.isClip)
                loadDropped (juce::File (drop.path));
            else
                (void) proc.loadSoundClip (juce::File (drop.path), sl::host::clipPieceOf (drop));
            break;
        }

        case Kind::unknown:
            view.openTab (sl::ui::MainView::diagTab);
            view.showToast ("Got text that names no sound: the Diagnostics page shows it", 4000);
            break;
    }
}

bool StrandLockEditor::isInterestedInTextDrag (const juce::String&) { return true; }

void StrandLockEditor::textDragEnter (const juce::String& text, int, int)
{
    using Kind = sl::host::CubaseDrop::Kind;
    const auto kind = sl::host::readDroppedText (text).kind;
    view.showDropOverlay (true, kind == Kind::locked ? juce::String (kLockedOverlay)
                              : kind == Kind::unknown ? juce::String ("Drop it: the Diagnostics page shows the text that arrived")
                                                      : juce::String ("Drop it to load the sound"));
}

void StrandLockEditor::textDragExit (const juce::String&)
{
    view.showDropOverlay (false);
}

void StrandLockEditor::textDropped (const juce::String& text, int, int)
{
    view.showDropOverlay (false);
    proc.getDiag().textDropped (text);
    takeDrop (sl::host::readDroppedText (text));
    refreshNow();
}

//==================================================================================================

double StrandLockEditor::desktopScale() const
{
    // Windows display scaling: the host's scale of this editor times the window's own (per-monitor) scale.
    double s = (double) juce::Component::getApproximateScaleFactorForComponent (this);
    if (auto* peer = getPeer())
        s *= peer->getPlatformScaleFactor();
    return s;
}

void StrandLockEditor::refreshNow()
{
    keepKeyboard();
    proc.getDiag().setDisplayScale (desktopScale(), uiScalePercent);
    const auto snap = proc.getDiag().snapshot();
    view.tick (snap, keysOn);
    view.syncControls();
    takeDisplayFrame();
    showSoundReports();
}

void StrandLockEditor::showSoundReports()
{
    // The loader's results (doc::LoadReport): what went wrong or needs saying, else "Loaded ..." for a sound the
    // person asked for. A project's or Undo's sound that loaded as it should says nothing.
    for (const auto& r : proc.takeSoundReports())
    {
        juce::String text;
        if (! r.message.empty())
            text = juce::String::fromUTF8 (r.message.c_str());
        else if (r.ok && r.origin == sl::doc::LoadOrigin::user)
            text = "Loaded " + juce::String::fromUTF8 (r.name.c_str());
        if (text.isNotEmpty())
            view.showToast (text, r.toastMs > 0 ? r.toastMs : (r.ok ? 2600 : 5000));
    }
}

void StrandLockEditor::takeDisplayFrame()
{
    // The engine's newest frame: the strip's heads, the roll's playhead and the keys played live (plan 7.6
    // decision 5: the playhead is the display slot's).
    if (auto* slot = proc.getDisplaySlot(); slot != nullptr && slot->takeLatest())
    {
        view.getStrip().setDisplayFrame (&slot->latest());
        view.getRoll().setDisplayFrame (&slot->latest());
    }
    view.getPatternStrip().setPlaying (proc.getPlayingPattern());   // M8.5: the light, as of the last block
}

void StrandLockEditor::timerCallback()
{
    // 30 Hz: the controls and the heads, and what Rec and MIDI Learn heard (M8 W3); 15 Hz: the rest of the page; 10 Hz: free
    // old versions (plan 1.3).
    ++ticks;
    proc.hearAudioThread();
    if (ticks % 2 == 0)
    {
        refreshNow();
    }
    else
    {
        keepKeyboard();
        view.syncControls();
        takeDisplayFrame();
    }
    if (ticks % 3 == 0)
        proc.collectVersions();
}
