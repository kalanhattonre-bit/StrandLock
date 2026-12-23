// The computer keys that play (PLUGIN-PLAN 7.11 decision 8; sl-ui.js KMAP, liveOn, liveOff, app.oct and the window's blur).
//
// - liveKeysAsThePrototype: LiveKeys alone: the 17 keys and their pitches, velocity 0.8, repeats, two keys on one pitch, Z and
//   X (24 to 96) with their toast, keys that went up, and letting everything go;
// - liveKeysInTheEditor: through a real editor: with Keys on a key press reaches the audio thread's queue as a key played
//   live (which Rec records), Z and X move the octave, a lost focus and Keys off let go, the shortcuts still work; with
//   Keys off every key goes to Cubase and nothing plays.

#include <juce_audio_processors/juce_audio_processors.h>

#include "PluginEditor.h"
#include "PluginProcessor.h"

#include "doc/CommandQueue.h"
#include "support/Check.h"
#include "support/TestRegistry.h"
#include "ui/LiveKeys.h"
#include "ui/MainView.h"

#include <cmath>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using ui::LiveKeys;

    juce::KeyPress key (int code, int mods = 0) { return juce::KeyPress (code, juce::ModifierKeys (mods), 0); }

    /** "on 60 0.8", "off 60" ... in order, and the keys that are down. */
    struct Heard
    {
        std::vector<std::string> events;
        std::vector<std::string> toasts;
        std::set<int> down;

        void listenTo (LiveKeys& k)
        {
            k.onKey = [this] (int p, double v) { events.push_back (fmt ("on %d %.3f", p, v)); };
            k.offKey = [this] (int p) { events.push_back (fmt ("off %d", p)); };
            k.toast = [this] (const juce::String& t) { toasts.push_back (t.toStdString()); };
            k.isDown = [this] (int code) { return down.count (code) != 0; };
        }

        std::vector<std::string> take() { return std::exchange (events, {}); }
    };

    using Events = std::vector<std::string>;
}

SL_TEST ("ui", liveKeysAsThePrototype)
{
    section ("The computer keys: sl-ui.js's 17 note keys, Z and X, held keys and their repeats");

    // KMAP, typed from sl-ui.js
    const std::pair<char, int> map[] = { { 'A', 0 }, { 'W', 1 }, { 'S', 2 }, { 'E', 3 }, { 'D', 4 }, { 'F', 5 }, { 'T', 6 }, { 'G', 7 }, { 'Y', 8 },
                                         { 'H', 9 }, { 'U', 10 }, { 'J', 11 }, { 'K', 12 }, { 'O', 13 }, { 'L', 14 }, { 'P', 15 }, { ';', 16 } };
    LiveKeys k;
    Heard h;
    h.listenTo (k);
    int right = 0;
    for (const auto& [c, offset] : map)
    {
        const int code = c;
        h.down = { code };
        const bool took = k.press (key (code));
        const auto on = h.take();
        h.down.clear();
        k.checkHeld();
        const auto off = h.take();
        const int lower = c == ';' ? code : code - 'A' + 'a';
        right += took && on == Events { fmt ("on %d 0.800", 60 + offset) } && off == Events { fmt ("off %d", 60 + offset) }
                         && LiveKeys::offsetOf (lower) == offset
                     ? 1
                     : 0;
    }
    int others = 0;
    for (int code = 33; code < 127; ++code)
        others += LiveKeys::offsetOf (code) >= 0 ? 1 : 0;
    check (right == 17 && others == 33, fmt ("A W S E D F T G Y H U J K O L P ; play C3 to E4 at 0.8 while they are down (%d of 17), and no other key does", right));

    // repeats, and Ctrl and Alt
    h.down = { 'A' };
    for (int i = 0; i < 6; ++i)
        k.press (key ('A'));
    const auto repeated = h.take();
    const bool mods = ! k.press (key ('S', juce::ModifierKeys::commandModifier)) && ! k.press (key ('S', juce::ModifierKeys::altModifier));
    k.letGo();
    check (repeated == Events { "on 60 0.800" } && mods && h.take() == Events { "off 60" } && k.getHeldCount() == 0,
           "a held key's repeats play nothing more; with Ctrl or Alt it is no note key; letting go stops it");

    // Z and X: the octave, its limits and its toast; a held key keeps its pitch, and a pitch two keys hold sounds until both are up
    h.down = { 'K' };
    k.press (key ('K'));                 // 72
    h.down = { 'K', 'X' };
    for (int i = 0; i < 4; ++i)
        k.press (key ('X'));             // one octave: the rest are repeats
    const bool once = k.getOctave() == 72 && h.toasts == Events { "Keys play from C4" };
    h.down = { 'K', 'A' };
    k.press (key ('A'));                 // 72 again
    h.down = { 'A' };
    k.checkHeld();                       // K up: A still holds 72
    const auto two = h.take();
    h.down.clear();
    k.checkHeld();
    check (once && two == Events { "on 72 0.800", "on 72 0.800" } && h.take() == Events { "off 72" },
           "X moves an octave up once however long it is held (\"Keys play from C4\"); a pitch held by two keys stops with the last of them");
    std::vector<int> octaves;
    for (const char c : std::string ("XXXZZZZZZZZX"))
    {
        k.press (key (c));
        k.checkHeld();   // up again
        octaves.push_back (k.getOctave());
    }
    check (octaves == std::vector<int> { 84, 96, 96, 84, 72, 60, 48, 36, 24, 24, 24, 36 } && h.toasts.back() == "Keys play from C1",
           "the octave goes from 24 to 96 (C0 to C6)");
}

SL_TEST ("ui", liveKeysInTheEditor)
{
    section ("The computer keys in the editor: played as live keys with Keys on; with Keys off every key goes to Cubase");

    StrandLockProcessor proc;
    proc.getUserSettings().setKeysDefault (false);
    {
        StrandLockEditor editor (proc);
        auto& view = editor.getView();
        std::set<int> down;
        view.getLiveKeys().isDown = [&down] (int code) { return down.count (code) != 0; };
        doc::UiCommand c;
        const auto drain = [&proc, &c]
        {
            Events out;
            while (proc.getCommandQueue().pop (c))
                out.push_back (std::string (c.kind == doc::UiCommandKind::auditionOn ? "on" : c.kind == doc::UiCommandKind::auditionOff ? "off" : "other")
                               + (c.key ? " key " : " ") + std::to_string ((int) c.note)
                               + (c.kind == doc::UiCommandKind::auditionOn ? fmt (" %.2f", c.velocity) : std::string()));
            return out;
        };
        (void) drain();

        int kept = 0;
        for (const int code : std::vector<int> { 'A', 'W', 'S', 'K', ';', 'Z', 'X', 'a' })
            kept += editor.keyPressed (key (code)) ? 1 : 0;
        check (kept == 0 && drain().empty() && view.getLiveKeys().getOctave() == 60, "Keys off: the note keys, Z and X go to Cubase and play nothing");

        editor.setKeysOn (true);
        down = { 'A' };
        const bool a = editor.keyPressed (key ('A')) && editor.keyPressed (key ('A'));
        down.insert ('E');
        const bool e = editor.keyPressed (key ('E'));
        const auto on = drain();
        down.erase ('A');
        (void) editor.keyStateChanged (false);
        const auto off = drain();
        check (a && e && on == Events { "on key 60 0.80", "on key 63 0.80" } && off == Events { "off key 60" },
               "Keys on: A and E play C3 and D#3 as keys played live at 0.8 (Rec records those), a repeat plays nothing, A let go stops C3 alone");

        editor.focusLost (juce::Component::focusChangedDirectly);
        check (drain() == Events { "off key 63" } && view.getLiveKeys().getHeldCount() == 0, "the window loses the keyboard: E is let go");
        down = { 'D' };
        editor.keyPressed (key ('D'));
        editor.setKeysOn (false);
        const auto keysOff = drain();
        editor.setKeysOn (true);
        check (keysOff == Events { "on key 64 0.80", "off key 64" }, "so does Keys off");

        down = { 'X' };
        editor.keyPressed (key ('X'));
        down.clear();
        (void) editor.keyStateChanged (false);
        const auto toast = view.getToastText();
        down = { 'A' };
        editor.keyPressed (key ('A'));
        const auto up = drain();
        down.clear();
        editor.refreshNow();   // the timer finds a key up that went to another window
        const auto found = drain();
        check (toast == "Keys play from C4" && up == Events { "on key 72 0.80" } && found == Events { "off key 72" },
               "X plays the next octave (\"Keys play from C4\"), and the editor's timer finds a key up it was never told of");

        // the other keys are what they were
        editor.keyPressed (key ('3'));
        const bool mode = view.getMode() == 3;
        editor.keyPressed (key ('1'));
        const bool space = editor.keyPressed (juce::KeyPress (juce::KeyPress::spaceKey, juce::ModifierKeys(), ' '));
        editor.keyPressed (key ('A', juce::ModifierKeys::commandModifier));
        check (mode && ! space && drain().empty() && view.getSelectionText().contains ("notes selected"),
               "3 still picks Volume, Ctrl+A selects every note and plays nothing, Space goes to Cubase");

        // a key held when the window closes stops
        down = { 'G' };
        editor.keyPressed (key ('G'));
        (void) drain();
    }
    doc::UiCommand last;
    bool stopped = false;
    while (proc.getCommandQueue().pop (last))
        stopped = stopped || (last.kind == doc::UiCommandKind::auditionOff && last.key && last.note == 79);
    check (stopped, "a key held while the window closes is let go");
    proc.getUserSettings().setKeysDefault (false);
}
