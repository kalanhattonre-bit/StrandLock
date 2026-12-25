// Key routing (PLUGIN-PLAN 4 M4 "keys", 7.6 decision 3, 7.14 decisions 21 to 23): with Keys off every key event but Backspace and
// Delete returns false (it goes on to Cubase) and runs nothing; with Keys on Space is never consumed, and the shortcuts (Undo, Redo, Delete, Select all,
// Duplicate, the mode numbers 1 to 8, and the rest of the prototype's list) run only then.

#include <juce_gui_basics/juce_gui_basics.h>

#include "RollRig.h"

#include "model/ModelFixture.h"
#include "model/Presets.h"
#include "support/Check.h"
#include "support/TestRegistry.h"
#include "ui/KeyRouter.h"

#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using ui::KeyRouter;

    /** Counts every action a router runs. */
    struct Counter
    {
        std::map<std::string, int> runs;
        std::vector<int> modes;
        bool deletes = true;   // what deleteChosen answers: something went away

        ui::KeyActions actions()
        {
            ui::KeyActions a;
            auto count = [this] (const char* name) { return [this, name] { ++runs[name]; }; };
            a.undo = count ("undo");
            a.redo = count ("redo");
            a.deleteChosen = [this] { ++runs["delete"]; return deletes; };
            a.selectAll = count ("select all");
            a.duplicate = count ("duplicate");
            a.copyLanes = count ("copy lanes");
            a.pasteLanes = count ("paste lanes");
            a.clearSelection = count ("clear");
            a.armLink = count ("slide into");
            a.toggleNodes = count ("nodes");
            a.setMode = [this] (int m) { modes.push_back (m); ++runs["mode"]; };
            return a;
        }

        int total() const
        {
            int n = 0;
            for (const auto& [name, count] : runs)
                n += count;
            return n;
        }
    };

    /** Every key a test presses, once each: the printable ASCII keys (both cases of the letters) and the special keys
        (Space is ASCII 32, so it is in the list once). */
    std::vector<int> allKeyCodes()
    {
        std::vector<int> codes;
        for (int c = 32; c < 127; ++c)
            codes.push_back (c);
        for (const int c : { juce::KeyPress::spaceKey, juce::KeyPress::escapeKey, juce::KeyPress::returnKey, juce::KeyPress::tabKey,
                             juce::KeyPress::deleteKey, juce::KeyPress::backspaceKey, juce::KeyPress::insertKey, juce::KeyPress::upKey,
                             juce::KeyPress::downKey, juce::KeyPress::leftKey, juce::KeyPress::rightKey, juce::KeyPress::pageUpKey,
                             juce::KeyPress::pageDownKey, juce::KeyPress::homeKey, juce::KeyPress::endKey, juce::KeyPress::F1Key,
                             juce::KeyPress::F2Key, juce::KeyPress::F5Key, juce::KeyPress::F12Key, juce::KeyPress::numberPad0,
                             juce::KeyPress::numberPad1, juce::KeyPress::numberPad2, juce::KeyPress::numberPad3, juce::KeyPress::numberPad4,
                             juce::KeyPress::numberPad5, juce::KeyPress::numberPad6, juce::KeyPress::numberPad7, juce::KeyPress::numberPad8,
                             juce::KeyPress::numberPad9, juce::KeyPress::numberPadAdd, juce::KeyPress::numberPadSubtract,
                             juce::KeyPress::numberPadDelete, juce::KeyPress::playKey, juce::KeyPress::stopKey })
            codes.push_back (c);
        std::sort (codes.begin(), codes.end());
        codes.erase (std::unique (codes.begin(), codes.end()), codes.end());
        return codes;
    }

    std::vector<juce::ModifierKeys> allMods()
    {
        using M = juce::ModifierKeys;
        return { M(), M (M::shiftModifier), M (M::commandModifier), M (M::ctrlModifier), M (M::altModifier),
                 M (M::commandModifier | M::shiftModifier), M (M::ctrlModifier | M::altModifier), M (M::shiftModifier | M::altModifier) };
    }

    juce::KeyPress key (int code, int mods = 0)
    {
        return juce::KeyPress (code, juce::ModifierKeys (mods), 0);
    }
}

SL_TEST ("ui", keysOffPassAllButDelete)
{
    section ("Keys: with Keys off every key event but Backspace and Delete returns false (it goes on to Cubase) and runs nothing");

    Counter counter;
    const KeyRouter router (counter.actions());
    int events = 0, kept = 0, deletesKept = 0;
    for (const int code : allKeyCodes())
        for (const auto& mods : allMods())
        {
            ++events;
            const bool isDelete = code == juce::KeyPress::deleteKey || code == juce::KeyPress::backspaceKey;
            (isDelete ? deletesKept : kept) += router.route (juce::KeyPress (code, mods, 0), false) ? 1 : 0;
        }
    note (fmt ("%d key events (%zu keys x %zu modifier sets)", events, allKeyCodes().size(), allMods().size()));
    check (events > 900 && kept == 0 && deletesKept == 2 * (int) allMods().size(),
           fmt ("Keys off: %d of the other key events kept (0 expected), and Backspace and Delete always (%d of %d)", kept, deletesKept, 2 * (int) allMods().size()));
    check (counter.total() == 2 && counter.runs["delete"] == 2, fmt ("Keys off: each of the two deleted once, nothing else ran (%d ran)", counter.total()));
}

SL_TEST ("ui", keysOffUndoAfterDelete)
{
    section ("Keys off: after a Backspace that took something away Ctrl+Z, Ctrl+Shift+Z and Ctrl+Y are StrandLock's, until another key or a press "
             "of the mouse (the transport's keys and Ctrl+S do not end it, for the keyboard stays after them); a held Backspace deletes once; the Divide badge has its Backspace first (7.14 decisions 21 and 23)");

    using M = juce::ModifierKeys;
    const auto back = key (juce::KeyPress::backspaceKey), undo = key ('Z', M::commandModifier), redo = key ('Y', M::commandModifier),
               shiftRedo = key ('Z', M::commandModifier | M::shiftModifier);
    Counter c;
    const KeyRouter r (c.actions());
    const bool before = r.route (undo, false);
    (void) r.route (back, false);
    for (int i = 0; i < 9; ++i)   // its repeats
        (void) r.route (back, false);
    check (! before && c.runs["delete"] == 1 && c.runs["undo"] == 0, fmt ("Ctrl+Z before it is Cubase's; ten presses of a held Backspace delete %d time", c.runs["delete"]));
    const bool ours = r.route (undo, false) && r.route (redo, false) && r.route (shiftRedo, false) && r.route (undo, false);
    check (ours && c.runs["undo"] == 2 && c.runs["redo"] == 2 && r.keepsUndo (false), "after it Ctrl+Z, Ctrl+Y, Ctrl+Shift+Z and Ctrl+Z again run here");
    int passed = 0;
    for (const auto& k : { key (juce::KeyPress::spaceKey), key (juce::KeyPress::spaceKey), key (juce::KeyPress::numberPad0), key ('S', M::commandModifier) })
        passed += r.route (k, false) ? 0 : 1;
    const bool still = r.keepsUndo (false) && r.route (undo, false);
    check (passed == 4 && still && c.runs["undo"] == 3, "Space, Space, the number pad's 0 and Ctrl+S go on to Cubase, and Ctrl+Z still brings the note back here");
    const bool letter = r.route (key ('A'), false), after = r.route (undo, false);
    check (! letter && ! after && c.runs["undo"] == 3 && ! r.keepsUndo (false), "A goes on to Cubase, and Ctrl+Z after it too");

    r.keyReleased();
    (void) r.route (back, false);
    r.mousePressed();
    check (c.runs["delete"] == 2 && ! r.route (undo, false), "let go, the next Backspace deletes again; after a press of the mouse Ctrl+Z is Cubase's");

    Counter none;
    none.deletes = false;
    const KeyRouter r2 (none.actions());
    check (r2.route (back, false) && none.runs["delete"] == 1 && ! r2.route (undo, false), "a Backspace that found nothing is kept all the same, and Ctrl+Z stays Cubase's");

    Counter on;
    const KeyRouter r3 (on.actions());
    for (int i = 0; i < 5; ++i)
        (void) r3.route (back, true);
    check (on.runs["delete"] == 1, fmt ("Keys on: five presses of a held Backspace delete %d time", on.runs["delete"]));

    Counter badgeCount;
    auto withBadge = badgeCount.actions();
    int badge = 0;
    withBadge.divideKey = [&badge] (const juce::KeyPress& k) { badge += k.getKeyCode() == juce::KeyPress::backspaceKey ? 1 : 0; return k.getKeyCode() == juce::KeyPress::backspaceKey; };
    const KeyRouter r4 (withBadge);
    const bool both = r4.route (back, false) && r4.route (back, true) && ! r4.route (key ('4'), false);
    check (both && badge == 2 && badgeCount.runs["delete"] == 0, "an open Divide badge takes Backspace with Keys off and on, and nothing is deleted; its digits are Cubase's with Keys off");
}

SL_TEST ("ui", keysOfTheTransport)
{
    section ("Keys: which keys work Cubase's transport or save the project (with Keys off the keyboard stays with StrandLock after them)");

    using M = juce::ModifierKeys;
    using K = juce::KeyPress;
    int yes = 0, no = 0;
    const std::vector<int> transport { K::spaceKey, K::returnKey, K::numberPad0, K::numberPad1, K::numberPad2, K::numberPad3, K::numberPad4, K::numberPad5,
                                       K::numberPad6, K::numberPad7, K::numberPad8, K::numberPad9, K::numberPadAdd, K::numberPadSubtract,
                                       K::numberPadMultiply, K::numberPadDivide, K::numberPadDecimalPoint };
    for (const int code : transport)
        yes += KeyRouter::isTransport (key (code)) && KeyRouter::isTransport (key (code, M::shiftModifier)) && ! KeyRouter::isTransport (key (code, M::altModifier)) ? 1 : 0;
    const bool save = KeyRouter::isTransport (key ('S', M::commandModifier)) && KeyRouter::isTransport (key ('s', M::ctrlModifier));
    std::vector<juce::KeyPress> others { key ('S'), key ('S', M::commandModifier | M::shiftModifier), key ('S', M::commandModifier | M::altModifier), key ('Z', M::commandModifier) };
    for (const int code : allKeyCodes())
        if (std::find (transport.begin(), transport.end(), code) == transport.end())
            others.push_back (key (code));
    for (const auto& k : others)
        no += KeyRouter::isTransport (k) ? 0 : 1;
    check (yes == (int) transport.size() && save && no == (int) others.size(),
           fmt ("%d of %d transport keys, Ctrl+S (%d), and %d of %d others are none (the digits above the letters, S, Ctrl+Shift+S)", yes, (int) transport.size(), (int) save, no, (int) others.size()));
}

SL_TEST ("ui", keysOnNeverTakeSpace)
{
    section ("Keys: with Keys on Space and the number pad's 0 (Cubase's Stop) are never consumed, with any modifier; every other key is kept");

    Counter counter;
    const KeyRouter router (counter.actions());
    int spaces = 0, spaceKept = 0, zeros = 0, zeroKept = 0, others = 0, otherKept = 0;
    for (const int code : allKeyCodes())
        for (const auto& mods : allMods())
        {
            const bool space = code == juce::KeyPress::spaceKey;
            const bool k = router.route (juce::KeyPress (code, mods, space ? (juce::juce_wchar) ' ' : 0), true);
            const bool zero = code == juce::KeyPress::numberPad0;
            (space ? spaces : zero ? zeros : others) += 1;
            (space ? spaceKept : zero ? zeroKept : otherKept) += k ? 1 : 0;
        }
    const int ranBeforeSpace = counter.total();
    for (const auto& mods : allMods())
    {
        (void) router.route (juce::KeyPress (juce::KeyPress::spaceKey, mods, ' '), true);
        (void) router.route (juce::KeyPress (juce::KeyPress::numberPad0, mods, '0'), true);
    }
    check (spaces == (int) allMods().size() && spaceKept == 0, fmt ("Space with %d modifier sets: kept %d times (0 expected)", spaces, spaceKept));
    check (zeros == (int) allMods().size() && zeroKept == 0, fmt ("the number pad's 0 with %d modifier sets: kept %d times (0 expected)", zeros, zeroKept));
    check (counter.total() == ranBeforeSpace, "neither runs a shortcut");

    // an open Divide badge has its digit first
    int taken = 0;
    ui::KeyActions badgeOpen;
    badgeOpen.divideKey = [&taken] (const juce::KeyPress& k) { ++taken; return k.getKeyCode() == juce::KeyPress::numberPad0; };
    const KeyRouter badge (badgeOpen);
    check (badge.route (key (juce::KeyPress::numberPad0), true) && taken == 1 && ! badge.route (key (juce::KeyPress::numberPad0), false)
               && ! badge.route (key (juce::KeyPress::spaceKey), true) && taken == 1,
           "while the Divide badge is open the number pad's 0 is its digit (with Keys on); Space still goes to Cubase");
    check (otherKept == others, fmt ("every other key is kept with Keys on, as M0's rule says (%d of %d)", otherKept, others));
}

SL_TEST ("ui", keysShortcutsOnlyWithKeysOn)
{
    section ("Keys: each shortcut runs its action once with Keys on, and never with Keys off, but for Backspace and Delete");

    struct Row
    {
        int code;
        int mods;
        const char* action;   // the Counter's name, or "mode N", or "" for none
        const char* what;
    };
    using M = juce::ModifierKeys;
    const Row rows[] = {
        { 'Z', M::commandModifier, "undo", "Ctrl+Z" },
        { 'z', M::commandModifier, "undo", "Ctrl+z (lower-case key code)" },
        { 'Z', M::commandModifier | M::shiftModifier, "redo", "Ctrl+Shift+Z" },
        { 'Y', M::commandModifier, "redo", "Ctrl+Y" },
        { juce::KeyPress::deleteKey, 0, "delete", "Delete" },
        { juce::KeyPress::backspaceKey, 0, "delete", "Backspace" },
        { 'A', M::commandModifier, "select all", "Ctrl+A" },
        { 'D', M::commandModifier, "duplicate", "Ctrl+D" },
        { 'C', M::commandModifier, "copy lanes", "Ctrl+C" },
        { 'V', M::commandModifier, "paste lanes", "Ctrl+V" },
        { juce::KeyPress::escapeKey, 0, "clear", "Escape" },
        { 'B', 0, "slide into", "B" },
        { 'N', 0, "nodes", "N (the Nodes switch, M5)" }, { 'n', 0, "nodes", "n (lower-case key code)" },
        { 'N', M::commandModifier, "", "Ctrl+N" },
        { '1', 0, "mode 1", "1" }, { '2', 0, "mode 2", "2" }, { '3', 0, "mode 3", "3" }, { '4', 0, "mode 4", "4" },
        { '5', 0, "mode 5", "5" }, { '6', 0, "mode 6", "6" }, { '7', 0, "mode 7", "7" }, { '8', 0, "mode 8", "8" },
        { juce::KeyPress::numberPad1, 0, "mode 1", "number pad 1" }, { juce::KeyPress::numberPad8, 0, "mode 8", "number pad 8" },
        { '9', 0, "mode 9", "9 (Drive, M8.6)" }, { '0', 0, "mode 10", "0 (Pan, M8.6)" }, { '3', M::shiftModifier, "", "Shift+3 (types a sign)" },
        { '9', M::shiftModifier, "", "Shift+9" }, { '0', M::shiftModifier, "", "Shift+0" }, { '0', M::altModifier, "", "Alt+0" },
        { juce::KeyPress::numberPad9, 0, "", "number pad 9 (not a mode)" }, { juce::KeyPress::numberPad0, 0, "", "number pad 0 (Cubase's Stop)" },
        { '3', M::altModifier, "", "Alt+3" }, { 'Z', 0, "", "Z alone (the live keyboard's octave key, M8)" },
        { 'Q', M::commandModifier, "", "Ctrl+Q" }, { 'A', 0, "", "A alone (a live note key, M8)" },
    };

    int right = 0;
    std::string firstBad;
    for (const auto& r : rows)
    {
        Counter on, off;
        const KeyRouter routerOn (on.actions()), routerOff (off.actions());
        const bool keptOn = routerOn.route (key (r.code, r.mods), true);
        const bool keptOff = routerOff.route (key (r.code, r.mods), false);
        const std::string want = r.action;
        const bool goesOn = r.code == juce::KeyPress::numberPad0;   // Cubase's Stop
        const bool deletes = want == "delete";                      // with Keys off too (T1)
        bool ok = keptOn == ! goesOn && keptOff == deletes && off.total() == (deletes ? 1 : 0);
        if (want.empty())
            ok = ok && on.total() == 0;
        else if (want.rfind ("mode ", 0) == 0)
            ok = ok && on.total() == 1 && on.modes.size() == 1 && on.modes[0] == std::stoi (want.substr (5));
        else
            ok = ok && on.total() == 1 && on.runs[want] == 1;
        if (ok)
            ++right;
        else if (firstBad.empty())
            firstBad = fmt ("%s: kept on %d, off %d; %d actions on, %d off", r.what, (int) keptOn, (int) keptOff, on.total(), off.total());
    }
    const int rowCount = (int) (sizeof (rows) / sizeof (rows[0]));
    note (fmt ("%d of %d keys as listed%s%s", right, rowCount, firstBad.empty() ? "" : "; first other: ", firstBad.c_str()));
    check (right == rowCount, "Undo, Redo, Delete, Select all, Duplicate, Copy and Paste lanes, Escape, Slide into, Nodes and the modes 1 to 9 and 0 each "
                              "run once with Keys on, and with Keys off only Delete and Backspace; other keys run nothing");
}

SL_TEST ("ui", keysDriveTheRoll)
{
    section ("Keys: the shortcuts wired to the roll change the document only with Keys on (Delete with Keys off finds nothing selected here)");

    RollRig rig (*model::loadClipPreset ("strand-demo"));
    auto& g = rig.gestures();
    ui::KeyActions a;
    a.undo = [&rig] { rig.undo(); };
    a.deleteChosen = [&g] { return g.deleteChosen().any(); };
    a.selectAll = [&g] { g.selectAll(); };
    a.duplicate = [&g] { g.duplicateSelection(); };
    a.setMode = [&g] (int m) { g.setMode (m); };
    const KeyRouter router (a);
    using M = juce::ModifierKeys;
    const auto clip0 = rig.doc.current();

    for (const auto& k : { key ('3'), key ('A', M::commandModifier), key ('D', M::commandModifier), key (juce::KeyPress::deleteKey),
                           key ('Z', M::commandModifier) })
        (void) router.route (k, false);
    const auto stOff = rig.doc.rollState();
    check (stOff.mode == 1 && stOff.selected.empty() && rig.doc.current() == clip0 && rig.steps == 0,
           "Keys off: 3, Ctrl+A, Ctrl+D, Delete and Ctrl+Z leave the mode, the selection, the clip and the undo history alone");

    (void) router.route (key ('3'), true);
    const bool mode3 = rig.doc.rollState().mode == 3;
    (void) router.route (key ('1'), true);
    (void) router.route (key ('A', M::commandModifier), true);
    const bool all = rig.doc.rollState().selected.size() == clip0->notes.size();
    rig.doc.setSelection ({ "sd-1", "sd-2" }, std::string ("sd-1"));
    (void) router.route (key ('D', M::commandModifier), true);
    const bool duplicated = rig.doc.current()->notes.size() == clip0->notes.size() + 2 && rig.steps == 1 && rig.labels.back() == "Duplicate";
    (void) router.route (key (juce::KeyPress::deleteKey), true);
    const bool deleted = rig.doc.current()->notes.size() == clip0->notes.size() && rig.steps == 2 && rig.labels.back() == "Delete notes";
    (void) router.route (key ('Z', M::commandModifier), true);
    (void) router.route (key ('Z', M::commandModifier), true);
    const bool undone = model::sameClip (*rig.doc.current(), *clip0);
    check (mode3 && all && duplicated && deleted && undone,
           "Keys on: 3 picks Volume, Ctrl+A selects all 26 notes, Ctrl+D duplicates the two selected (1 undo step), Delete removes the copies "
           "(1 step), and Ctrl+Z twice is back to the start");
}

SL_TEST ("ui", keysHeldBTogglesOnce)
{
    section ("Keys: a held B toggles Slide into once, however often its key repeats; let go, the next B toggles again (fix pass F4)");

    // JUCE hands over every repeat of a held key as one more key press and does not say it is a repeat. sl-ui.js
    // ignores repeated keys (e.repeat); B is the one shortcut a repeat would change (it toggles).
    Counter counter;
    const KeyRouter router (counter.actions());
    bool allKept = true;
    for (int i = 0; i < 12; ++i)   // one press and 11 repeats
        allKept = router.route (key ('B'), true) && allKept;
    const int held = counter.runs["slide into"];
    router.keyReleased();
    allKept = router.route (key ('B'), true) && allKept;
    allKept = router.route (key ('B'), true) && allKept;
    const int again = counter.runs["slide into"];
    (void) router.route (key ('3'), true);   // another key goes down: B is no longer repeating
    allKept = router.route (key ('b'), true) && allKept;
    const int afterOther = counter.runs["slide into"];
    const bool off = ! router.route (key ('B'), false);
    check (held == 1 && again == 2 && afterOther == 3 && allKept && off && counter.runs["mode"] == 1,
           fmt ("B held through 11 repeats toggles once (%d); let go and pressed again, once more (%d); after another key, once more (%d); "
                "every B is kept with Keys on and none with Keys off", held, again, afterOther));
}
