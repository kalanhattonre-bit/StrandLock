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
#include "support/Harness.h"
#include "ui/MainView.h"
#include "ui/MessagePanel.h"
#include "ui/bank/PatternStrip.h"
#include "ui/roll/RollGeometry.h"
#include "ui/roll/RollView.h"

#include <juce_gui_basics/native/juce_WindowsHooks_windows.h>

#include <algorithm>
#include <functional>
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

    /** What Cubase does with a key that reaches one of its windows (nothing, unless a test says so). */
    std::function<void (WPARAM)>& hostHears()
    {
        static std::function<void (WPARAM)> fn;
        return fn;
    }

    LRESULT CALLBACK hostProc (HWND w, UINT message, WPARAM wParam, LPARAM lParam)
    {
        if (message == WM_KEYDOWN && hostHears())
            hostHears() (wParam);
        if (message == WM_SYSCHAR)
            return 0;   // no menu of the test's window opens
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
            pressAt (editor->getView().getHintBar().getBounds().getCentre());
        }

        /** The same on the middle of a note's line. */
        void pressNote (const char* id)
        {
            auto& roll = editor->getView().getRoll();
            const auto clip = proc.getDocument().current();
            const auto n = std::find_if (clip->notes.begin(), clip->notes.end(), [id] (const model::NotePtr& one) { return one->id == id; });
            if (n == clip->notes.end())
                return;
            const auto& geo = roll.getGeometry();
            const auto at = geo.toView (((*n)->s + (*n)->l * 0.5) * geo.beatWidth(), geo.baseYAt (**n, 0.5));
            pressAt (editor->getLocalPoint (&roll.getCanvas(), juce::Point<int> (juce::roundToInt (at.x), juce::roundToInt (at.y))));
        }

        void pressAt (juce::Point<int> at)
        {
            const auto lParam = MAKELPARAM (at.x, at.y);
            SendMessageW (window(), WM_LBUTTONDOWN, MK_LBUTTON, lParam);
            SendMessageW (window(), WM_LBUTTONUP, 0, lParam);
            editor->refreshNow();
        }

        /** The roll scrolled so that both notes show. */
        void showNotes()
        {
            auto& roll = editor->getView().getRoll();
            editor->getView().setFolded (true);
            editor->refreshNow();
            roll.setScroll (0.0, roll.getGeometry().cy (62.0) - roll.getGeometry().viewHeight() / 2.0);
            editor->refreshNow();
        }

        std::size_t notes() const { return proc.getDocument().current()->notes.size(); }
        void select (const char* id) { proc.getDocument().setSelection ({ id }, std::string (id)); }
    };

    /** Cubase's transport: it asks StrandLock for blocks, and says in them whether it plays. */
    struct Transport
    {
        StrandLockProcessor& proc;
        harness::FakePlayHead head;
        juce::AudioBuffer<float> buffer { 2, 256 };
        juce::MidiBuffer midi;
        bool playing = false;
        int toggles = 0;

        explicit Transport (StrandLockProcessor& p) : proc (p)
        {
            proc.setPlayHead (&head);
            proc.setPlayConfigDetails (0, 2, 48000.0, 256);
            proc.prepareToPlay (48000.0, 256);
            block();
        }

        ~Transport()
        {
            hostHears() = nullptr;
            proc.setPlayHead (nullptr);
            proc.releaseResources();
        }

        void block()
        {
            head.info.setIsPlaying (playing);
            head.info.setBpm (120.0);
            head.info.setPpqPosition (0.0);
            proc.processBlock (buffer, midi);
        }

        /** From now on Space starts and stops it. */
        void hearSpace()
        {
            hostHears() = [this] (WPARAM key)
            {
                if (key != VK_SPACE)
                    return;
                playing = ! playing;
                ++toggles;
                block();
            };
        }

        JUCE_DECLARE_NON_COPYABLE (Transport)
    };

    /** Time goes by: StrandLock's timer runs, and Cubase asks for blocks (or for none). */
    void goOn (Plugin& p, Transport* cubase, int ms)
    {
        const auto from = juce::Time::getMillisecondCounter();
        do
        {
            juce::Thread::sleep (20);
            if (cubase != nullptr)
                cubase->block();
            p.editor->refreshNow();
        } while (juce::Time::getMillisecondCounter() - from < (juce::uint32) ms);
    }

    /** StrandLock has given Cubase the keyboard because of the space bar, and says so. */
    bool saidSo (Plugin& p)
    {
        const auto& view = p.editor->getView();
        return view.isToastShown()
               && view.getToastText() == "Cubase did not answer the space bar from here, so it has the keyboard now. Press Space again. Click StrandLock before you use Backspace here.";
    }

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
            hostHears() = nullptr;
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
    section ("The keyboard, Keys off: a press on StrandLock takes it; A, 1, F2 and other keys reach Cubase once, and Cubase has the keyboard after each of them");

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
            for (const int key : { (int) 'A', (int) '1', (int) '0', (int) 'S', (int) VK_F2, (int) VK_LEFT, (int) VK_HOME, (int) VK_TAB })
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

SL_TEST ("ui", keyboardStaysForTheTransport)
{
    section ("The keyboard, Keys off: after Space, the number pad's keys, Enter and Ctrl+S StrandLock keeps it, so Space, Space, Backspace takes the note here and "
             "nothing in Cubase, however slow Cubase is; only a Space that finds that the one before it did nothing gives the keyboard to Cubase, and says so");

    for (const bool withHook : { false, true })
    {
        const char* const how = hookName (withHook);
        {
            Session s (withHook);
            Plugin p (s.project, Frame::owned, 100);
            Transport cubase (p.proc);
            cubase.hearSpace();
            p.press();
            p.select ("a");
            seen().clear();
            Session::type (VK_SPACE);
            const bool plays = cubase.playing && p.hasKeyboard();
            p.editor->refreshNow();
            Session::type (VK_SPACE);
            const bool stops = ! cubase.playing && p.hasKeyboard();
            Session::type (VK_BACK);
            check (plays && stops && p.hasKeyboard() && Session::heard (VK_SPACE) == 2 && cubase.toggles == 2 && Session::heard (VK_BACK) == 0 && p.notes() == 1,
                   fmt ("%s: a note chosen, Space (plays %d), Space (stops %d), Backspace: Cubase heard %d Spaces and %d Backspaces, and the note is gone (%d left)", how, (int) plays,
                        (int) stops, Session::heard (VK_SPACE), Session::heard (VK_BACK), (int) p.notes()));

            int right = 0, keys = 0;
            std::string first;
            for (const int key : { (int) VK_NUMPAD0, (int) VK_NUMPAD1, (int) VK_NUMPAD2, (int) VK_NUMPAD5, (int) VK_NUMPAD9, (int) VK_RETURN, (int) VK_MULTIPLY, (int) VK_ADD, (int) VK_SUBTRACT, (int) VK_DECIMAL,
                                   (int) VK_DIVIDE })
            {
                seen().clear();
                Session::type (key);
                ++keys;
                const bool ok = Session::heard (key) == 1 && Session::downs() == 1 && p.hasKeyboard();
                right += ok ? 1 : 0;
                if (! ok && first.empty())
                    first = fmt ("; key %d: heard %d, keyboard %d", key, Session::heard (key), (int) p.hasKeyboard());
            }
            // JUCE reads Ctrl from the real keyboard, which a test cannot press: so Ctrl+S goes in where JUCE brings it
            const bool goesOn = ! p.editor->keyPressed (juce::KeyPress ('S', juce::ModifierKeys::ctrlModifier, 0));
            check (right == keys && goesOn && p.hasKeyboard(), fmt ("%s: %d of %d keys of the number pad reach Cubase once and leave the keyboard here, and so does Ctrl+S%s", how, right, keys, first.c_str()));
        }
        {
            // a big project: Cubase starts 1.2 s after the Space, and meanwhile a note is clicked and deleted in StrandLock
            Session s (withHook);
            Plugin p (s.project, Frame::owned, 100);
            Transport cubase (p.proc);
            p.showNotes();
            p.press();
            seen().clear();
            Session::type (VK_SPACE);
            goOn (p, &cubase, 400);
            p.pressNote ("a");
            const auto chosen = p.proc.getDocument().rollState().primary;
            goOn (p, &cubase, 400);
            const bool here = p.hasKeyboard();
            Session::type (VK_BACK);
            const bool gone = p.notes() == 1 && Session::heard (VK_BACK) == 0;
            goOn (p, &cubase, 400);
            cubase.playing = true;
            goOn (p, &cubase, 40);
            const bool still = p.hasKeyboard();
            Session::type (VK_SPACE);
            cubase.playing = false;
            goOn (p, &cubase, 40);
            check (chosen == "a" && here && gone && still && p.hasKeyboard() && Session::heard (VK_SPACE) == 2 && ! saidSo (p),
                   fmt ("%s: Cubase starts 1.2 s after the Space: a note clicked meanwhile (\"%s\") goes with Backspace (%d), Cubase hears no Backspace (%d), and the keyboard stays, "
                        "after the Space that stops Cubase too (%d %d %d)", how, chosen.c_str(), (int) gone, Session::heard (VK_BACK), (int) here, (int) still, (int) p.hasKeyboard()));
        }
        {
            // a Cubase that never answers
            Session s (withHook);
            Plugin p (s.project, Frame::owned, 100);
            Transport cubase (p.proc);
            p.press();
            Session::down (VK_SPACE);
            goOn (p, &cubase, 1100);
            Session::down (VK_SPACE, true);
            const bool held = p.hasKeyboard() && ! saidSo (p);
            Session::up (VK_SPACE);
            check (held, fmt ("%s: a Space held for more than a second is one press: nothing is handed over", how));

            seen().clear();
            Session::type (VK_SPACE);
            const bool over = GetFocus() == s.pane && Session::heard (VK_SPACE) == 1 && Session::downs() == 1;
            const bool said = saidSo (p);
            Session::type (VK_SPACE);
            const bool itself = Session::heard (VK_SPACE) == 2 && Session::downs() == 2 && seen().back().window == s.pane;
            check (over && said && itself, fmt ("%s: nothing starts: the next Space gives Cubase the keyboard (%d) and says so (%d); the one after it Cubase hears itself (%d)", how, (int) over, (int) said, (int) itself));

            p.press();
            Session::type (VK_SPACE);
            check (p.hasKeyboard(), fmt ("%s: after a press on StrandLock a Space keeps the keyboard again", how));
        }
        {
            // Cubase asks for no block: nobody can tell
            Session s (withHook);
            Plugin p (s.project, Frame::owned, 100);
            p.press();
            seen().clear();
            Session::type (VK_SPACE);
            goOn (p, nullptr, 1100);
            Session::type (VK_SPACE);
            check (p.hasKeyboard() && Session::heard (VK_SPACE) == 2 && ! saidSo (p), fmt ("%s: without a block from Cubase the keyboard stays", how));
        }
        {
            // what starts no watch, and what ends one: a Space more than a second later has nothing to compare with
            Session s (withHook);
            Plugin p (s.project, Frame::owned, 100);
            Transport cubase (p.proc);
            p.press();
            const auto spaceStays = [&]
            {
                goOn (p, &cubase, 1100);
                Session::type (VK_SPACE);
                return p.hasKeyboard();
            };
            // JUCE reads Shift and Ctrl from the real keyboard, so these go in where JUCE brings them
            const bool theirs = ! p.editor->keyPressed (juce::KeyPress (juce::KeyPress::spaceKey, juce::ModifierKeys::shiftModifier, 0))
                           && ! p.editor->keyPressed (juce::KeyPress (juce::KeyPress::spaceKey, juce::ModifierKeys::ctrlModifier, 0));
            const bool others = spaceStays();
            check (theirs && others, fmt ("%s: Shift+Space and Ctrl+Space are not looked at (%d, %d)", how, (int) theirs, (int) others));

            p.editor->setKeysOn (true);
            p.editor->setKeysOn (false);
            const bool afterKeys = spaceStays();
            SetFocus (s.pane);
            p.press();
            const bool afterLeaving = spaceStays();
            check (afterKeys && afterLeaving, fmt ("%s: a Space is forgotten when Keys changes (%d) and when the keyboard has been in Cubase (%d)", how, (int) afterKeys, (int) afterLeaving));
        }
    }
}

SL_TEST ("ui", keyboardNumberPadIsKnown)
{
    section ("The number pad's keys are told from the digits above the letters: its 0 is Cubase's Stop with Keys on, and an open list passes on the key that was pressed");

    for (const bool withHook : { false, true })
    {
        const char* const how = hookName (withHook);
        Session s (withHook);
        Plugin p (s.project, Frame::owned, 100);
        auto& view = p.editor->getView();
        p.press();
        p.editor->setKeysOn (true);
        view.setMode (3);
        seen().clear();
        Session::type (VK_NUMPAD0);
        const bool stop = Session::heard (VK_NUMPAD0) == 1 && view.getMode() == 3 && p.hasKeyboard();
        const int modeThen = view.getMode();
        Session::type (VK_NUMPAD4);
        const bool four = view.getMode() == 4;
        Session::type ('0');
        const bool pan = view.getMode() == 10;
        p.editor->setKeysOn (false);
        check (stop && four && pan, fmt ("%s, Keys on: the number pad's 0 reaches Cubase once (%d) and the mode stays 3 (%d); its 4 is mode 4, and the 0 above the letters is Pan (%d)", how,
                                         Session::heard (VK_NUMPAD0), modeThen, view.getMode()));

        view.setMode (1);
        int right = 0, keys = 0;
        std::string first;
        for (const int key : { (int) VK_NUMPAD0, (int) VK_NUMPAD7, (int) VK_MULTIPLY, (int) VK_ADD, (int) VK_DIVIDE })
        {
            p.press();
            view.getGridBox().showPopup();
            seen().clear();
            Session::type (key);
            ++keys;
            const bool ok = Session::heard (key) == 1 && Session::downs() == 1 && p.hasKeyboard();
            right += ok ? 1 : 0;
            if (! ok && first.empty())
                first = fmt ("; key %d: heard %d of %d, keyboard %d", key, Session::heard (key), Session::downs(), (int) p.hasKeyboard());
            Session::pumpAll();
        }
        check (right == keys, fmt ("%s, a list open: %d of %d keys close it and reach Cubase as the key that was pressed, and the keyboard stays%s", how, right, keys, first.c_str()));

        // a key with Alt is a message of its own
        p.press();
        seen().clear();
        const bool taken = host::KeyboardHandover::offerListKey (juce::KeyPress ('X', juce::ModifierKeys (juce::ModifierKeys::altModifier), 0));
        Session::pump();
        const auto alts = std::count_if (seen().begin(), seen().end(), [] (const Seen& k) { return k.message == WM_SYSKEYDOWN && k.key == (WPARAM) 'X'; });
        check (taken && alts == 1 && Session::downs() == 1 && GetFocus() == s.pane, fmt ("%s: Alt+X from an open list arrives as a key with Alt (%d), and the keyboard goes back", how, (int) alts));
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
        const auto undoIsOurs = [&p]
        {
            Session::setDown (VK_CONTROL, true);
            Session::setDown ('Z', true);
            const bool kept = p.editor->keyStateChanged (true);
            Session::setDown ('Z', false);
            Session::setDown (VK_CONTROL, false);
            return kept;
        };
        Session::type (VK_SPACE);
        const bool afterSpace = undoIsOurs();
        Session::type ('G');
        const bool cubases = ! undoIsOurs();
        check (ours && both && afterSpace && cubases && Session::heard (VK_SPACE) == 1 && Session::heard ('G') == 1 && GetFocus() == s.pane,
               fmt ("%s: Ctrl+Z after a Backspace is StrandLock's, after Space too, after another key it is Cubase's; Delete deletes too", hookName (withHook)));

        // Delete typed when Cubase has the keyboard is Cubase's
        seen().clear();
        Session::type (VK_DELETE);
        check (Session::heard (VK_DELETE) == 1, "and once Cubase has the keyboard, Delete is Cubase's");
    }
}

SL_TEST ("ui", keyboardOddMoments)
{
    section ("The keyboard, Keys off: a held key, a window that is gone, typing a name, an open list, an open question, two StrandLocks, a closed window");

    for (const bool withHook : { false, true })
    {
        const char* const how = hookName (withHook);
        {
            Session s (withHook);
            Plugin p (s.project, Frame::owned, 100);
            seen().clear();
            p.press();
            const auto hold = [] (int key)
            {
                Session::down (key);
                for (int i = 0; i < 4; ++i)
                    Session::down (key, true);
                Session::up (key);
            };
            hold (VK_SPACE);
            const int held = Session::heard (VK_SPACE);
            const bool here = held == 5 && Session::ups (VK_SPACE) == 1 && p.hasKeyboard();
            seen().clear();
            hold ('G');
            const int fresh = Session::downs();
            check (here && fresh == 5 && Session::ups ('G') == 1 && seen().back().message == WM_KEYUP && GetFocus() == s.pane,
                   fmt ("%s: Space held: Cubase hears its %d downs and its up; a key held while the keyboard changes hands: its %d downs, and its up", how, held, fresh));

            // the pane that had it is gone
            p.press();
            DestroyWindow (s.pane);
            seen().clear();
            Session::type ('G');
            const bool toFrame = GetFocus() == p.frame && Session::heard ('G') == 1;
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
            const bool space = Session::heard (VK_SPACE) == 1 && p.hasKeyboard();
            Session::type ('G');
            check (box && closed && space && Session::heard ('G') == 1 && GetFocus() == s.pane,
                   fmt ("%s: a name is typed in its box (Cubase hears nothing: %d); after Return (%d) the next Space is Cubase's (%d), and the next letter, with the keyboard", how, (int) box, (int) closed, (int) space));

            p.press();
            view.getResetButton().onClick();
            seen().clear();
            Session::type (VK_BACK);
            Session::type (VK_ESCAPE);
            const bool shut = ! view.getMessagePanel().isOpen() && Session::downs() == 0 && p.hasKeyboard();
            view.getResetButton().onClick();
            Session::type (VK_RETURN);
            const bool silent = Session::downs() == 0 && view.getMessagePanel().isOpen() && p.hasKeyboard();
            Session::type (VK_SPACE);
            check (shut && silent && view.getMessagePanel().isOpen() && Session::heard (VK_SPACE) == 1 && p.hasKeyboard(),
                   fmt ("%s: Escape closes the question and stays here; Return does nothing, here or in Cubase (%d); Space plays Cubase while it is open", how, (int) silent));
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
            const bool here = p.hasKeyboard();
            Session::type (VK_SPACE);
            check (open && kept && once == 1 && here && Session::heard (VK_SPACE) == 2,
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
            Session::type ('G');
            const bool home = GetFocus() == s.pane && Session::heard ('G') == 1;
            check (first && second && home, fmt ("%s: two StrandLock windows: a press on one after the other, and a letter takes the keyboard to Cubase, not to the first", how));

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
