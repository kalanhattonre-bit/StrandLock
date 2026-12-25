// Who has the computer keyboard, with Windows' own windows and messages (PLUGIN-PLAN 7.14, decisions 22 and 23). A window that
// stands for Cubase's project window, with a pane in it that has the keyboard; a frame around StrandLock as Cubase makes it; and
// StrandLock's editor in that frame. Keys are posted to the window that has the keyboard, as Windows does, and pass through a
// message loop: once as a plain host pumps it, and once with the hook that JUCE's VST3 wrapper puts in front of it.
//
// On Linux StrandLock leaves the keyboard alone (host/KeyboardHandover), so there is nothing here to test.

#if defined (_WIN32)
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "support/Check.h"
#include "support/TestRegistry.h"

#if JUCE_WINDOWS

#include "model/Clip.h"
#include "model/ClipEdit.h"
#include "ui/MainView.h"
#include "ui/MessagePanel.h"
#include "ui/bank/PatternStrip.h"

#include <juce_gui_basics/native/juce_WindowsHooks_windows.h>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;

    struct Seen
    {
        HWND window;
        UINT message;
        WPARAM key;
    };

    std::vector<Seen>& seen()
    {
        static std::vector<Seen> list;
        return list;
    }

    LRESULT CALLBACK hostProc (HWND w, UINT message, WPARAM wParam, LPARAM lParam)
    {
        if (message == WM_KEYDOWN || message == WM_SYSKEYDOWN || message == WM_KEYUP || message == WM_SYSKEYUP)
        {
            seen().push_back ({ w, message, wParam });
            return 0;
        }
        return DefWindowProcW (w, message, wParam, lParam);
    }

    HWND makeWindow (DWORD style, DWORD exStyle, HWND parentOrOwner, int x, int y, int width, int height)
    {
        static const ATOM windowClass = []
        {
            WNDCLASSW c {};
            c.lpfnWndProc = hostProc;
            c.hInstance = GetModuleHandleW (nullptr);
            c.lpszClassName = L"StrandLockTestHost";
            return RegisterClassW (&c);
        }();
        return windowClass == 0 ? nullptr
                                : CreateWindowExW (exStyle, L"StrandLockTestHost", L"host", style, x, y, width, height, parentOrOwner, nullptr, GetModuleHandleW (nullptr), nullptr);
    }

    /** How Cubase could put StrandLock's window beside its own. */
    enum class Frame
    {
        owned,     // a window of its own, owned by the project window: Windows keeps it in front
        alone,     // a window of its own that nobody owns
        onTop,     // the same, always on top
        inside     // a pane of the project window
    };

    const char* nameOf (Frame f)
    {
        return f == Frame::owned ? "owned by the project window" : f == Frame::alone ? "on its own" : f == Frame::onTop ? "always on top" : "inside the project window";
    }

    /** One StrandLock in a frame. */
    struct Plugin
    {
        /** What JUCE's VST3 wrapper puts between the frame and the editor. */
        struct Holder final : public juce::Component
        {
            Holder() { setOpaque (true); }
            void paint (juce::Graphics& g) override { g.fillAll (juce::Colours::black); }
        };

        StrandLockProcessor proc;
        std::unique_ptr<Holder> holder;
        std::unique_ptr<StrandLockEditor> editor;
        HWND frame = nullptr;

        Plugin (HWND project, Frame how, int x)
        {
            proc.waitForSounds();
            proc.getUserSettings().setKeysDefault (false);
            proc.getUserSettings().setUiScalePercent (100);
            model::Clip clip = model::newClip (4);
            clip.notes.push_back (std::make_shared<const model::Note> (model::mkNote (60, 0.0, 2.0, "a")));
            clip.notes.push_back (std::make_shared<const model::Note> (model::mkNote (64, 4.0, 2.0, "b")));
            proc.editClip ("Start", clip);

            const DWORD own = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
            frame = how == Frame::inside ? makeWindow (WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, project, 0, 40, 1000, 640)
                                         : makeWindow (own, WS_EX_TOPMOST, how == Frame::owned ? project : nullptr, x, 60, 1000, 640);

            ShowWindow (frame, SW_SHOWNOACTIVATE);

            editor = std::make_unique<StrandLockEditor> (proc);
            editor->setLogicalSize (900, 560);
            holder = std::make_unique<Holder>();
            holder->setSize (editor->getWidth(), editor->getHeight());
            holder->addAndMakeVisible (*editor);
            holder->setVisible (true);
            holder->addToDesktop (0, frame);
            editor->refreshNow();
        }

        ~Plugin()
        {
            closeEditor();
            if (IsWindow (frame) != FALSE)
                DestroyWindow (frame);
        }

        void closeEditor()
        {
            if (holder != nullptr)
            {
                holder->removeChildComponent (editor.get());
                editor.reset();
                holder->removeFromDesktop();
                holder.reset();
            }
        }

        HWND window() const
        {
            auto* peer = holder != nullptr ? holder->getPeer() : nullptr;
            return peer != nullptr ? (HWND) peer->getNativeHandle() : nullptr;
        }

        bool hasKeyboard() const
        {
            const HWND w = GetFocus(), mine = window();
            return mine != nullptr && w != nullptr && (w == mine || IsChild (mine, w) != FALSE);
        }

        /** A press of the mouse on the hint bar, as Windows sends it, and its release. */
        void press()
        {
            SetWindowPos (GetAncestor (frame, GA_ROOT), HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);   // as a real press does
            const auto hint = editor->getView().getHintBar().getBounds().getCentre();
            const auto lParam = MAKELPARAM (hint.x, hint.y);
            SendMessageW (window(), WM_LBUTTONDOWN, MK_LBUTTON, lParam);
            SendMessageW (window(), WM_LBUTTONUP, 0, lParam);
            editor->refreshNow();
        }

        std::size_t notes() const { return proc.getDocument().current()->notes.size(); }
        void select (const char* id) { proc.getDocument().setSelection ({ id }, std::string (id)); }
    };

    struct Session
    {
        HWND project = nullptr, pane = nullptr;
        std::unique_ptr<juce::detail::WindowsHooks> hook;

        /** JUCE gives a press only to the window that is really at that place of the screen. So the test's windows are all always on
            top, in front of whatever else is there; but for Frame::onTop, where the project window is not. */
        explicit Session (bool withHook, Frame how = Frame::owned)
        {
            project = makeWindow (WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, how == Frame::onTop ? 0 : WS_EX_TOPMOST, nullptr, 20, 20, 1200, 760);
            pane = makeWindow (WS_CHILD | WS_VISIBLE, 0, project, 0, 0, 400, 30);
            ShowWindow (project, SW_SHOWNOACTIVATE);
            SetFocus (pane);
            if (withHook)
                hook = std::make_unique<juce::detail::WindowsHooks>();
        }

        ~Session()
        {
            hook.reset();
            if (IsWindow (project) != FALSE)
                DestroyWindow (project);
            BYTE none[256] {};
            SetKeyboardState (none);
            seen().clear();
        }

        /** The keys that wait, through a host's message loop. Only the keys: no timer and no paint comes between them. */
        static void pump()
        {
            MSG m {};
            for (int i = 0; i < 200 && PeekMessageW (&m, nullptr, WM_KEYFIRST, WM_KEYLAST, PM_REMOVE) != FALSE; ++i)
            {
                TranslateMessage (&m);
                DispatchMessageW (&m);
            }
        }

        /** Everything that waits: JUCE closes a box in a message of its own. */
        static void pumpAll()
        {
            MSG m {};
            for (int i = 0; i < 500 && PeekMessageW (&m, nullptr, 0, 0, PM_REMOVE) != FALSE; ++i)
            {
                TranslateMessage (&m);
                DispatchMessageW (&m);
            }
        }

        static void setDown (int key, bool isDown)
        {
            BYTE all[256] {};
            (void) GetKeyboardState (all);
            all[key] = isDown ? 0x80 : 0;
            SetKeyboardState (all);
        }

        static LPARAM bits (int key, bool extended)
        {
            return (LPARAM) 1 | ((LPARAM) MapVirtualKeyW ((UINT) key, MAPVK_VK_TO_VSC) << 16) | (extended ? (LPARAM) 1 << 24 : (LPARAM) 0);
        }

        static void down (int key, bool repeats = false)
        {
            setDown (key, true);
            PostMessageW (GetFocus(), WM_KEYDOWN, (WPARAM) key, bits (key, key == VK_DELETE) | (repeats ? (LPARAM) 1 << 30 : (LPARAM) 0));
            pump();
        }

        static void up (int key)
        {
            setDown (key, false);
            PostMessageW (GetFocus(), WM_KEYUP, (WPARAM) key, bits (key, key == VK_DELETE) | ((LPARAM) 3 << 30));
            pump();
        }

        static void type (int key)
        {
            down (key);
            up (key);
        }

        /** How often Cubase's windows heard this key go down. */
        static int heard (int key)
        {
            return (int) std::count_if (seen().begin(), seen().end(), [key] (const Seen& s) { return s.message == WM_KEYDOWN && s.key == (WPARAM) key; });
        }

        /** How many keys went down in Cubase's windows. (The way up of a key typed in a box goes there too, as before: it does
            nothing.) */
        static int downs()
        {
            return (int) std::count_if (seen().begin(), seen().end(), [] (const Seen& s) { return s.message == WM_KEYDOWN || s.message == WM_SYSKEYDOWN; });
        }

        static int ups (int key)
        {
            return (int) std::count_if (seen().begin(), seen().end(), [key] (const Seen& s) { return s.message == WM_KEYUP && s.key == (WPARAM) key; });
        }

        /** Whether a's window stands in front of b's. */
        static bool inFront (HWND a, HWND b)
        {
            a = GetAncestor (a, GA_ROOT);
            b = GetAncestor (b, GA_ROOT);
            if (a == b)
                return true;
            for (HWND w = GetTopWindow (nullptr); w != nullptr; w = GetWindow (w, GW_HWNDNEXT))
                if (w == a || w == b)
                    return w == a;
            return false;
        }
    };

    const char* hookName (bool withHook) { return withHook ? "with the VST3 wrapper's hook" : "in a plain message loop"; }
}

//==================================================================================================
SL_TEST ("ui", keyboardGoesBackToCubase)
{
    section ("The keyboard, Keys off: a press on StrandLock takes it; Space, A, 1, F2 reach Cubase once, and Cubase has the keyboard after each of them");

    for (const bool withHook : { false, true })
        for (const auto how : { Frame::owned, Frame::alone, Frame::onTop, Frame::inside })
        {
            Session s (withHook, how);
            const bool paneHadIt = GetFocus() == s.pane;
            Plugin p (s.project, how, 100);
            // where the keyboard goes: to the pane that had it, or to the frame when the project window would come in front
            const HWND home = how == Frame::alone ? p.frame : s.pane;

            int right = 0, keys = 0, taken = 0;
            std::string first;
            for (const int key : { (int) VK_SPACE, (int) 'A', (int) '1', (int) VK_F2, (int) VK_RETURN, (int) VK_LEFT, (int) VK_NUMPAD0, (int) VK_TAB })
            {
                seen().clear();
                p.press();
                const bool took = p.hasKeyboard();
                taken += took ? 1 : 0;
                Session::type (key);
                const int once = Session::heard (key);
                const bool back = GetFocus() == home && Session::inFront (p.frame, s.project);
                Session::type (key);   // and every time after it
                const int twice = Session::heard (key);
                const bool straight = ! seen().empty() && seen().back().window == home;
                ++keys;
                const bool ok = took && once == 1 && back && twice == 2 && straight;
                right += ok ? 1 : 0;
                if (! ok && first.empty())
                    first = fmt ("; key %d: taken %d, heard %d then %d, back %d, straight %d", key, (int) took, once, twice, (int) back, (int) straight);
            }
            check (paneHadIt && right == keys, fmt ("%s, StrandLock's window %s: %d of %d keys (the press took the keyboard %d times)%s", hookName (withHook), nameOf (how), right, keys, taken, first.c_str()));

            // a modifier alone changes nothing
            seen().clear();
            p.press();
            for (const int key : { (int) VK_CONTROL, (int) VK_SHIFT, (int) VK_MENU })
                Session::type (key);
            check (p.hasKeyboard(), fmt ("%s, %s: Ctrl, Shift or Alt alone leaves the keyboard with StrandLock", hookName (withHook), nameOf (how)));
        }
}

SL_TEST ("ui", keyboardBackspaceStays)
{
    section ("The keyboard, Keys off: Backspace and Delete are StrandLock's and never reach Cubase, held or not, also with nothing selected; Ctrl+Z after them");

    for (const bool withHook : { false, true })
    {
        Session s (withHook);
        Plugin p (s.project, Frame::owned, 100);
        seen().clear();
        p.press();
        Session::type (VK_BACK);
        Session::type (VK_DELETE);
        const bool nothing = p.notes() == 2 && seen().empty() && p.hasKeyboard();
        p.select ("a");
        Session::down (VK_BACK);
        const bool one = p.notes() == 1;
        p.select ("b");
        for (int i = 0; i < 6; ++i)
            Session::down (VK_BACK, true);
        const bool held = p.notes() == 1;
        Session::up (VK_BACK);
        check (nothing && one && held && seen().empty() && p.hasKeyboard(),
               fmt ("%s: with nothing selected nothing goes; a note goes, a held Backspace takes no second one (%d left); Cubase heard %d messages", hookName (withHook), (int) p.notes(), (int) seen().size()));

        // Ctrl+Z right after it: the key itself must not slip past StrandLock before its character comes
        Session::setDown (VK_CONTROL, true);
        Session::setDown ('Z', true);
        const bool ours = p.editor->keyStateChanged (true);
        Session::setDown ('Z', false);
        Session::setDown (VK_CONTROL, false);
        Session::type (VK_DELETE);   // b
        const bool both = p.notes() == 0 && seen().empty();
        Session::type (VK_SPACE);
        Session::setDown (VK_CONTROL, true);
        Session::setDown ('Z', true);
        const bool cubases = ! p.editor->keyStateChanged (true);
        Session::setDown ('Z', false);
        Session::setDown (VK_CONTROL, false);
        check (ours && both && cubases && Session::heard (VK_SPACE) == 1 && GetFocus() == s.pane,
               fmt ("%s: Ctrl+Z after a Backspace is StrandLock's, after Space it is Cubase's; Delete deletes too", hookName (withHook)));

        // Delete typed when Cubase has the keyboard is Cubase's
        seen().clear();
        Session::type (VK_DELETE);
        check (Session::heard (VK_DELETE) == 1, "and once Cubase has the keyboard, Delete is Cubase's");
    }
}

SL_TEST ("ui", keyboardOddMoments)
{
    section ("The keyboard, Keys off: a held Space, a window that is gone, typing a name, an open list, an open question, two StrandLocks, a closed window");

    for (const bool withHook : { false, true })
    {
        const char* const how = hookName (withHook);
        {
            Session s (withHook);
            Plugin p (s.project, Frame::owned, 100);
            seen().clear();
            p.press();
            Session::down (VK_SPACE);
            for (int i = 0; i < 4; ++i)
                Session::down (VK_SPACE, true);
            Session::up (VK_SPACE);
            const int fresh = Session::downs();
            check (fresh == 5 && Session::ups (VK_SPACE) == 1 && seen().back().message == WM_KEYUP && GetFocus() == s.pane,
                   fmt ("%s: Space held while the keyboard changes hands: Cubase hears its %d downs, and its up", how, fresh));

            // the pane that had it is gone
            p.press();
            DestroyWindow (s.pane);
            seen().clear();
            Session::type (VK_SPACE);
            const bool toFrame = GetFocus() == p.frame && Session::heard (VK_SPACE) == 1;
            check (toFrame && Session::inFront (p.frame, s.project), fmt ("%s: the pane that had it is gone: the frame around StrandLock gets it", how));
        }
        {
            Session s (withHook);
            Plugin p (s.project, Frame::owned, 100);
            auto& view = p.editor->getView();
            seen().clear();
            p.press();
            view.getPatternStrip().beginRename (0);
            const bool typing = view.isTyping();
            Session::type ('A');
            Session::type (VK_SPACE);
            Session::type (VK_BACK);
            const bool box = typing && view.isTyping() && Session::downs() == 0 && p.notes() == 2;
            Session::type (VK_RETURN);
            Session::pumpAll();
            p.editor->refreshNow();
            const bool closed = ! view.isTyping() && p.hasKeyboard();
            seen().clear();
            Session::type (VK_SPACE);
            check (box && closed && Session::heard (VK_SPACE) == 1 && GetFocus() == s.pane,
                   fmt ("%s: a name is typed in its box (Cubase hears nothing: %d); after Return (%d) the next Space is Cubase's (%d), with the keyboard", how, (int) box, (int) closed, Session::heard (VK_SPACE)));

            p.press();
            view.getResetButton().onClick();
            seen().clear();
            Session::type (VK_BACK);
            Session::type (VK_ESCAPE);
            const bool shut = ! view.getMessagePanel().isOpen() && Session::downs() == 0 && p.hasKeyboard();
            view.getResetButton().onClick();
            Session::type (VK_SPACE);
            check (shut && view.getMessagePanel().isOpen() && Session::heard (VK_SPACE) == 1 && GetFocus() == s.pane, fmt ("%s: Escape closes the question and stays here; Space plays Cubase while it is open", how));
            view.getMessagePanel().close();
        }
        {
            Session s (withHook);
            Plugin p (s.project, Frame::owned, 100);
            auto& view = p.editor->getView();
            p.press();
            view.getGridBox().showPopup();
            const bool open = juce::PopupMenu::dismissAllActiveMenus() || view.getGridBox().isPopupActive();
            view.getGridBox().hidePopup();
            view.getGridBox().showPopup();
            seen().clear();
            Session::type (VK_BACK);
            const bool kept = Session::downs() == 0 && p.notes() == 2;
            Session::type (VK_SPACE);
            const int once = Session::heard (VK_SPACE);
            const HWND now = GetFocus();
            Session::type (VK_SPACE);
            check (open && kept && once == 1 && now == s.pane && Session::heard (VK_SPACE) == 2,
                   fmt ("%s: with a list open Backspace does nothing, and Space closes it and plays Cubase (heard %d times, then %d)", how, once, Session::heard (VK_SPACE)));
        }
        {
            Session s (withHook);
            Plugin one (s.project, Frame::owned, 60), two (s.project, Frame::owned, 200);
            one.press();
            const bool first = one.hasKeyboard();
            two.press();
            const bool second = two.hasKeyboard() && ! one.hasKeyboard();
            seen().clear();
            Session::type (VK_SPACE);
            const bool home = GetFocus() == s.pane && Session::heard (VK_SPACE) == 1;
            check (first && second && home, fmt ("%s: two StrandLock windows: a press on one after the other, and Space takes the keyboard to Cubase, not to the first", how));

            // Cubase closes a window that has the keyboard
            two.press();
            const bool had = two.hasKeyboard();
            two.closeEditor();
            const bool taken = had && GetFocus() == s.pane;
            {
                // and when the host destroys StrandLock's window before it takes the editor out
                Plugin three (s.project, Frame::owned, 150);
                three.press();
                const bool third = three.hasKeyboard();
                three.holder->removeFromDesktop();
                three.holder->removeChildComponent (three.editor.get());
                three.editor.reset();
                three.holder.reset();
                check (taken && third && GetFocus() == s.pane, fmt ("%s: a window that is closed with the keyboard gives it back, in whatever order (%d, %d)", how, (int) taken, (int) third));
            }

            // Keys on is as it was: the keys stay
            one.press();
            one.editor->setKeysOn (true);
            seen().clear();
            Session::type ('Q');
            const bool stays = one.hasKeyboard();
            Session::type (VK_SPACE);
            const bool space = Session::heard (VK_SPACE) == 1 && one.hasKeyboard();
            one.editor->setKeysOn (false);
            check (stays && space && (! withHook || Session::heard ('Q') == 0), fmt ("%s: Keys on: a key leaves the keyboard here, and Space still reaches Cubase once", how));
        }
    }
}

#endif
