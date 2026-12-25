#include "KeyRouter.h"

namespace sl::ui
{
    namespace
    {
        int lowerKey (int code) noexcept
        {
            return code >= 'A' && code <= 'Z' ? code - 'A' + 'a' : code;
        }

        /** The mode a digit key picks, else 0: 1 .. 9 and 0 (Pan, mode 10) in the top row, 1 .. 8 on the number pad. The
            pad's 9 and 0 stay out of it: its 0 is Cubase's Stop (PLUGIN-PLAN 7.12 decision 21). */
        int modeDigit (int code) noexcept
        {
            if (code >= '1' && code <= '9')
                return code - '0';
            if (code == '0')
                return 10;
            const int pad[] = { juce::KeyPress::numberPad1, juce::KeyPress::numberPad2, juce::KeyPress::numberPad3, juce::KeyPress::numberPad4,
                                juce::KeyPress::numberPad5, juce::KeyPress::numberPad6, juce::KeyPress::numberPad7, juce::KeyPress::numberPad8 };
            for (int i = 0; i < 8; ++i)
                if (code == pad[i])
                    return i + 1;
            return 0;
        }
    }

    namespace
    {
        bool isDeleteKey (const juce::KeyPress& key) noexcept
        {
            return key.getKeyCode() == juce::KeyPress::deleteKey || key.getKeyCode() == juce::KeyPress::backspaceKey;
        }
    }

    KeyRouter::Hit KeyRouter::shortcutFor (const juce::KeyPress& key)
    {
        const int code = key.getKeyCode();
        if (code == juce::KeyPress::spaceKey)
            return {};
        const auto mods = key.getModifiers();
        const int k = lowerKey (code);
        if (mods.isCommandDown() || mods.isCtrlDown())
        {
            if (k == 'z')
                return { mods.isShiftDown() ? Shortcut::redo : Shortcut::undo, 0 };
            if (k == 'y')
                return { Shortcut::redo, 0 };
            if (k == 'c')
                return { Shortcut::copyLanes, 0 };
            if (k == 'v')
                return { Shortcut::pasteLanes, 0 };
            if (k == 'd')
                return { Shortcut::duplicate, 0 };
            if (k == 'a')
                return { Shortcut::selectAll, 0 };
            return {};
        }
        if (mods.isAltDown())
            return {};
        if (code == juce::KeyPress::deleteKey || code == juce::KeyPress::backspaceKey)
            return { Shortcut::deleteSelection, 0 };
        if (code == juce::KeyPress::escapeKey)
            return { Shortcut::clearSelection, 0 };
        if (! mods.isShiftDown())   // Shift with a digit types a sign ('!'), which the prototype does not read as a mode
            if (const int m = modeDigit (code))
                return { Shortcut::mode, m };
        if (k == 'b')
            return { Shortcut::armLink, 0 };
        if (k == 'n')
            return { Shortcut::toggleNodes, 0 };
        return {};
    }

    bool KeyRouter::isTransport (const juce::KeyPress& key) noexcept
    {
        using K = juce::KeyPress;
        const int code = key.getKeyCode();
        const auto mods = key.getModifiers();
        if (mods.isAltDown())
            return false;
        if (lowerKey (code) == 's')
            return (mods.isCtrlDown() || mods.isCommandDown()) && ! mods.isShiftDown();
        for (const int one : { K::spaceKey, K::returnKey, K::numberPad0, K::numberPad1, K::numberPad2, K::numberPad3, K::numberPad4, K::numberPad5,
                               K::numberPad6, K::numberPad7, K::numberPad8, K::numberPad9, K::numberPadAdd, K::numberPadSubtract, K::numberPadMultiply,
                               K::numberPadDivide, K::numberPadDecimalPoint, K::numberPadSeparator })
            if (code == one)
                return true;
        return false;
    }

    bool KeyRouter::keeps (const juce::KeyPress& key, bool keysOn) noexcept
    {
        // Keys off: everything but Backspace and Delete goes to Cubase. Space (play and stop) and the number pad's 0 (stop)
        // always do.
        return isDeleteKey (key) || (keysOn && key.getKeyCode() != juce::KeyPress::spaceKey && key.getKeyCode() != juce::KeyPress::numberPad0);
    }

    bool KeyRouter::runDelete() const
    {
        // A held key repeats its press: it must not take the node and then the note (7.14 decision 21).
        if (keyHeld == Shortcut::deleteSelection)
            return false;
        keyHeld = Shortcut::deleteSelection;
        return actions.deleteChosen && actions.deleteChosen();
    }

    bool KeyRouter::route (const juce::KeyPress& key, bool keysOn) const
    {
        // the number pad's 0 is a digit while the Divide badge is open, and Cubase's Stop at every other time
        const bool padZero = keysOn && key.getKeyCode() == juce::KeyPress::numberPad0;
        if (! keysOn)
        {
            const Hit hit = shortcutFor (key);
            if (isDeleteKey (key))
            {
                // an open Divide badge keeps its Backspace, with Keys on and off
                if (actions.divideKey && actions.divideKey (key))
                    return true;
                if (hit.what == Shortcut::deleteSelection && runDelete())
                    undoIsOurs = true;
                return true;
            }
            keyHeld = Shortcut::none;
            if (undoIsOurs && (hit.what == Shortcut::undo || hit.what == Shortcut::redo))
            {
                const auto& fn = hit.what == Shortcut::undo ? actions.undo : actions.redo;
                if (fn)
                    fn();
                return true;
            }
            undoIsOurs = undoIsOurs && isTransport (key);   // Cubase plays or saves, and the keyboard stays: what was deleted can still come back
            return false;
        }
        undoIsOurs = false;
        if (! keeps (key, keysOn) && ! padZero)
            return false;

        if (actions.divideKey && actions.divideKey (key))
        {
            keyHeld = Shortcut::none;
            return true;
        }
        if (padZero)
            return false;

        const auto run = [] (const std::function<void()>& fn)
        {
            if (fn)
                fn();
        };
        const Hit hit = shortcutFor (key);
        // A held key repeats its press, and JUCE does not say which presses are repeats. Only B and N change
        // something when they repeat (they toggle), so a B or N that is still held does nothing (fix pass F4). Another
        // key's press ends the repeats, as Windows stops repeating a key when another one goes down.
        if (hit.what == Shortcut::armLink || hit.what == Shortcut::toggleNodes)
        {
            if (keyHeld != hit.what)
                run (hit.what == Shortcut::armLink ? actions.armLink : actions.toggleNodes);
            keyHeld = hit.what;
            return true;
        }
        if (hit.what == Shortcut::deleteSelection)
        {
            (void) runDelete();
            return true;
        }
        keyHeld = Shortcut::none;
        switch (hit.what)
        {
            case Shortcut::undo:            run (actions.undo); break;
            case Shortcut::redo:            run (actions.redo); break;
            case Shortcut::deleteSelection: break;   // above
            case Shortcut::selectAll:       run (actions.selectAll); break;
            case Shortcut::duplicate:       run (actions.duplicate); break;
            case Shortcut::copyLanes:       run (actions.copyLanes); break;
            case Shortcut::pasteLanes:      run (actions.pasteLanes); break;
            case Shortcut::clearSelection:  run (actions.clearSelection); break;
            case Shortcut::armLink:         break;   // above
            case Shortcut::toggleNodes:     break;   // above
            case Shortcut::mode:
                if (actions.setMode)
                    actions.setMode (hit.mode);
                break;
            case Shortcut::none:
                if (actions.noteKey)
                    (void) actions.noteKey (key);
                break;
        }
        // Keys on: StrandLock keeps every key it gets but Space and the number pad's 0, shortcut or not.
        return true;
    }
}
