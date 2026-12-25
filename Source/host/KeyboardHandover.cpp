// windows.h comes first, before any JUCE header, as in JUCE's own Windows sources.
#if defined (_WIN32)
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

#include "KeyboardHandover.h"

#include <algorithm>
#include <vector>

namespace sl::host
{
    namespace
    {
        /** Every open StrandLock window. */
        std::vector<KeyboardHandover*>& openOnes()
        {
            static std::vector<KeyboardHandover*> list;
            return list;
        }

       #if JUCE_WINDOWS
        /** Cubase's window that had the keyboard last. One for all StrandLock windows: with two of them open, a press on the
            second must not give the keyboard to the first. */
        HWND& lastOutside()
        {
            static HWND window = nullptr;
            return window;
        }

        bool isIn (HWND outer, HWND w)
        {
            return outer != nullptr && w != nullptr && (outer == w || IsChild (outer, w) != FALSE);
        }

        /** The window is still there and can take the keyboard: Windows gives it only to a window of the same thread. */
        bool canTakeKeys (HWND w)
        {
            if (w == nullptr || IsWindow (w) == FALSE || IsWindowVisible (w) == FALSE)
                return false;
            const HWND root = GetAncestor (w, GA_ROOT);
            return IsWindowEnabled (w) != FALSE && IsWindowEnabled (root) != FALSE && IsIconic (root) == FALSE
                   && GetWindowThreadProcessId (w, nullptr) == GetCurrentThreadId();
        }

        bool isTopmost (HWND root)
        {
            return (GetWindowLongPtrW (root, GWL_EXSTYLE) & (LONG_PTR) WS_EX_TOPMOST) != 0;
        }

        /** Whether other's window would come in front of ours when it gets the keyboard (Windows activates it, and raises it).
            Not when they are the same window, when ours is always on top and the other is not, or when ours is owned by the other: an
            owned window always stays in front of its owner. */
        bool wouldCoverOurs (HWND ours, HWND other)
        {
            const HWND a = GetAncestor (ours, GA_ROOT), b = GetAncestor (other, GA_ROOT);
            if (a == b || (isTopmost (a) && ! isTopmost (b)))
                return false;
            HWND owner = GetWindow (a, GW_OWNER);
            for (int i = 0; owner != nullptr && i < 32; ++i)
            {
                if (owner == b)
                    return false;
                owner = GetWindow (owner, GW_OWNER);
            }
            return true;
        }

        bool isDown (int virtualKey)
        {
            return (GetKeyState (virtualKey) & 0x8000) != 0;
        }

        HWND handleOf (const juce::Component& c)
        {
            auto* peer = c.getPeer();
            return peer != nullptr ? (HWND) peer->getNativeHandle() : nullptr;
        }
       #endif
    }

    KeyboardHandover::KeyboardHandover (juce::Component& e)
        : editor (e)
    {
        openOnes().push_back (this);
    }

   #if JUCE_WINDOWS
    KeyboardHandover::~KeyboardHandover()
    {
        auto& list = openOnes();
        list.erase (std::remove (list.begin(), list.end(), this), list.end());

        leave();
    }

    void KeyboardHandover::leave()
    {
        // The host may take the editor out of its window first, or destroy that window first (then nobody has the keyboard now).
        const HWND ours = IsWindow ((HWND) window) != FALSE ? (HWND) window : nullptr, around = IsWindow ((HWND) frame) != FALSE ? (HWND) frame : nullptr;
        const HWND now = GetFocus(), last = lastOutside();
        const bool mine = isIn (ours, now) || isIn (around, now) || (now == nullptr && hadIt);
        window = nullptr;
        frame = nullptr;
        hadIt = false;
        if (mine && canTakeKeys (last) && ((ours == nullptr && around == nullptr) || ! wouldCoverOurs (ours != nullptr ? ours : around, last)))
            SetFocus (last);
    }

    void KeyboardHandover::look()
    {
        const HWND mine = handleOf (editor);
        if (mine == nullptr)
        {
            if (window != nullptr)
                leave();
            return;
        }
        window = mine;
        frame = GetParent (mine);
        const HWND now = GetFocus();
        hadIt = isIn (mine, now);
        if (now == nullptr)
            return;   // another program has it: Cubase's window that had it last still counts
        for (const auto* one : openOnes())
        {
            const HWND ours = (HWND) one->window;
            if (ours == nullptr || IsWindow (ours) == FALSE)
                continue;
            // StrandLock's own window, the frame around it, or a window the frame is in
            if (isIn (ours, now) || isIn (now, ours))
                return;
        }
        lastOutside() = now;
    }

    bool KeyboardHandover::isOurs() const
    {
        return isIn (handleOf (editor), GetFocus());
    }

    bool KeyboardHandover::handBack()
    {
        const HWND ours = handleOf (editor);
        if (! isIn (ours, GetFocus()))
            return false;
        const HWND last = lastOutside();
        const HWND to = canTakeKeys (last) && ! wouldCoverOurs (ours, last) ? last : GetParent (ours);
        if (to == nullptr)
            return false;   // StrandLock's window stands alone: there is nobody to give it to
        SetFocus (to);
        return ! isIn (ours, GetFocus());
    }

    bool KeyboardHandover::isBackspaceOrDeleteDown()
    {
        return isDown (VK_BACK) || isDown (VK_DELETE);
    }

    bool KeyboardHandover::isUndoOrRedoDown()
    {
        return isDown (VK_CONTROL) && (isDown ('Z') || isDown ('Y'));
    }

    bool KeyboardHandover::isEscapeDown() { return isDown (VK_ESCAPE); }
    bool KeyboardHandover::isReturnDown() { return isDown (VK_RETURN); }
    bool KeyboardHandover::isSpaceDown() { return isDown (VK_SPACE); }

    juce::KeyPress KeyboardHandover::asPressed (const juce::KeyPress& key)
    {
        using K = juce::KeyPress;
        const int code = key.getKeyCode();
        const auto pad = [&key] (int padCode) { return K (padCode, key.getModifiers(), key.getTextCharacter()); };
        if (code >= '0' && code <= '9' && isDown (VK_NUMPAD0 + (code - '0')))
            return pad (K::numberPad0 + (code - '0'));
        if (code == '*' && isDown (VK_MULTIPLY))
            return pad (K::numberPadMultiply);
        if (code == '+' && isDown (VK_ADD))
            return pad (K::numberPadAdd);
        if (code == '-' && isDown (VK_SUBTRACT))
            return pad (K::numberPadSubtract);
        if (code == '/' && isDown (VK_DIVIDE))
            return pad (K::numberPadDivide);
        if ((code == '.' || code == ',') && isDown (VK_DECIMAL))
            return pad (K::numberPadDecimalPoint);
        return key;
    }

    void KeyboardHandover::passOn (const juce::KeyPress& key)
    {
        const HWND ours = handleOf (editor);
        const HWND frame = ours != nullptr ? GetParent (ours) : nullptr;
        if (frame == nullptr)
            return;
        // JUCE's code of a key is Windows' own with a mark, or the character the key types without Shift
        const int code = key.getKeyCode();
        constexpr int mark = 0x10000;   // juce_Windowing_windows.cpp's extendedKeyModifier
        UINT vk = 0;
        bool extended = false;
        if ((code & mark) != 0)
        {
            vk = (UINT) (code & (mark - 1));
            extended = (vk >= VK_PRIOR && vk <= VK_DOWN) || vk == VK_INSERT || vk == VK_DELETE || vk == VK_DIVIDE;
        }
        else
        {
            const SHORT found = VkKeyScanW ((WCHAR) code);
            vk = found == -1 ? (UINT) code : (UINT) (found & 0xff);
        }
        // a key with Alt is a message of its own, and so is F10
        const auto mods = key.getModifiers();
        const bool alt = mods.isAltDown() && ! mods.isCtrlDown();
        const bool system = alt || (vk == VK_F10 && ! mods.isCtrlDown());
        const LPARAM lParam = (LPARAM) 1 | ((LPARAM) MapVirtualKeyW (vk, MAPVK_VK_TO_VSC) << 16) | (extended ? (LPARAM) 1 << 24 : (LPARAM) 0)
                            | (alt ? (LPARAM) 1 << 29 : (LPARAM) 0);
        PostMessageW (frame, system ? WM_SYSKEYDOWN : WM_KEYDOWN, (WPARAM) vk, lParam);
    }
   #else
    KeyboardHandover::~KeyboardHandover()
    {
        auto& list = openOnes();
        list.erase (std::remove (list.begin(), list.end(), this), list.end());
    }

    void KeyboardHandover::look() {}
    bool KeyboardHandover::isOurs() const { return false; }
    bool KeyboardHandover::handBack() { return false; }
    bool KeyboardHandover::isBackspaceOrDeleteDown() { return false; }
    bool KeyboardHandover::isUndoOrRedoDown() { return false; }
    bool KeyboardHandover::isEscapeDown() { return false; }
    bool KeyboardHandover::isReturnDown() { return false; }
    bool KeyboardHandover::isSpaceDown() { return false; }
    juce::KeyPress KeyboardHandover::asPressed (const juce::KeyPress& key) { return key; }
    void KeyboardHandover::passOn (const juce::KeyPress&) {}
   #endif

    bool KeyboardHandover::offerListKey (const juce::KeyPress& key)
    {
        for (const auto* one : openOnes())
            if (one->isOurs() && one->onListKey)
                return one->onListKey (key);
        return false;
    }
}
