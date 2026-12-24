#include "PluginEditor.h"

#include "ui/bank/PatternStrip.h"
#include "ui/bank/TriggerClip.h"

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
    proc.getUserSettings().setKeysDefault (on);
    view.setKeysOn (on);
    applyFocusRules();
}

void StrandLockEditor::applyFocusRules()
{
    // No control ever holds the keyboard; the editor itself does, and only while Keys is on.
    stopWantingFocus (*this);
    setWantsKeyboardFocus (keysOn);
    setMouseClickGrabsKeyboardFocus (keysOn);

    // Keys off: a click on StrandLock should not take the keyboard from Cubase at all. The host's window for
    // the editor is the top-level component; when it does not grab focus on a click, Windows does not
    // activate it (WM_MOUSEACTIVATE answers MA_NOACTIVATE), so Space, 1-8 and the rest stay with Cubase.
    if (auto* top = getTopLevelComponent(); top != nullptr && top != this)
        top->setMouseClickGrabsKeyboardFocus (keysOn);

    if (! keysOn && hasKeyboardFocus (true))
        giveAwayKeyboardFocus();
}

void StrandLockEditor::parentHierarchyChanged()
{
    applyFocusRules();
}

bool StrandLockEditor::keyPressed (const juce::KeyPress& key)
{
    proc.getDiag().keyReceived (key.getTextDescription(), keysOn);

    // The KeyRouter (M4): with Keys off every key goes on to Cubase and nothing runs; with Keys on StrandLock keeps
    // the keys it receives and runs its shortcuts on the roll (Ctrl+Z, Delete, 1 to 9 ...), except Space (play
    // and stop) and the number pad's 0 (stop), which go on to Cubase.
    return view.handleKey (key, keysOn);
}

bool StrandLockEditor::keyStateChanged (bool isKeyDown)
{
    // A key went up: a B that was held may toggle Slide into again (its repeats do not; fix pass F4). The key itself
    // goes on as before (false: StrandLock keeps no key going up).
    if (! isKeyDown)
        view.keyReleased();
    return false;
}

void StrandLockEditor::focusLost (juce::Component::FocusChangeType)
{
    // sl-ui.js's window blur: the computer keys held down are let go (their key up goes elsewhere now)
    view.letGoKeys();
}

//==================================================================================================
// Drops: a sound file loads as the sound (sl-ui.js: the first file dropped, rooted at C3), a .json or .txt file as a
// prototype save, a .slsound or .slclip as that preset (M8 W2), a .slkit as that kit (M8.5); the Diagnostics page records every drop (checklist step 6).

bool StrandLockEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    // a pattern's own MIDI clip, dragged off its handle and let go over this window again, is for Cubase (M8.5)
    return ! sl::ui::bank::isTriggerDrag (files);
}

void StrandLockEditor::fileDragEnter (const juce::StringArray& files, int, int)
{
    const auto first = files.isEmpty() ? juce::String() : files[0].toLowerCase();
    if (first.endsWith (".slsound") || first.endsWith (".slclip"))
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
        // juce::File asserts on a relative path; a host could drop one, and it cannot be loaded anyway.
        if (juce::File::isAbsolutePath (files[0]))
        {
            // M8 W2: a preset or a prototype save by its extension, else a sound file.
            const juce::File file (files[0]);
            if (! view.takeDroppedFile (file))
                view.getStrip().loadFile (file);
        }
        else
            view.showToast ("Could not read that file as sound");
    }
    refreshNow();
}

bool StrandLockEditor::isInterestedInTextDrag (const juce::String&) { return true; }

void StrandLockEditor::textDragEnter (const juce::String&, int, int)
{
    view.showDropOverlay (true, "Drop it: the Diagnostics page shows the text that arrived");
}

void StrandLockEditor::textDragExit (const juce::String&)
{
    view.showDropOverlay (false);
}

void StrandLockEditor::textDropped (const juce::String& text, int, int)
{
    view.showDropOverlay (false);
    proc.getDiag().textDropped (text);
    view.openTab (sl::ui::MainView::diagTab);
    view.showToast ("Got text, not a file: see the Diagnostics page");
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
        view.syncControls();
        takeDisplayFrame();
    }
    if (ticks % 3 == 0)
        proc.collectVersions();
}
