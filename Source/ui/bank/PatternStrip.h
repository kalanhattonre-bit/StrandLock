#pragma once

// The pattern strip above the roll (M8.5; PLUGIN-PLAN 4 "M8.5" deliverable 2, 7.11 decisions 10 to 12). Its first row is the 16
// slots of the bank: each shows its name (its number while it has none), the Cubase note that plays it, a light while it plays,
// and a handle. Its second row says how Cubase plays them: Play (Follow song or Triggered), Start (From the note or Locked to the
// song) and Trigger notes from. At its right end stand the name of the pattern in the roll and Bars, its length (M9 R5).
//
// - A click on a slot shows its pattern in the roll. That is no undo step.
// - A right-click opens the slot's menu: Rename, Duplicate to next empty slot, Copy, Paste, Clear (one undo step each; Copy is
//   none). The menu opens in the roll's menu panel, so with Keys on Space still goes to Cubase.
// - Dragging a slot's handle drags a MIDI clip out of the window: one note, the slot's trigger note, as long as the pattern
//   (TriggerClip.h).
// - On Follow song the trigger notes do nothing, so their names, Start and Trigger notes from are drawn faint. They still work.
//
// Everything it changes goes through the processor's own functions, which make the undo steps and say why something is refused.
// The names, notes and switches follow the document (refresh); the light follows StrandLockProcessor::getPlayingPattern, which the
// editor's 30 Hz timer hands over with the display frame. Message thread only.

#include "ui/Controls.h"

#include "model/Bank.h"

#include <array>
#include <functional>
#include <memory>
#include <vector>

class StrandLockProcessor;

namespace sl::ui
{
    class HoverWatch;

    namespace roll
    {
        class RollView;
        class InspectorField;
    }
}

namespace sl::ui::bank
{
    class PatternStrip final : public juce::Component
    {
    public:
        PatternStrip (const Theme&, StrandLockProcessor&, roll::RollView&);
        ~PatternStrip() override;

        /** Where the short messages go: the text and how long, in ms. */
        std::function<void (const juce::String&, int)> onToast;

        /** A control's text for the hint bar while the mouse is on it (empty: the mode's own hint). */
        std::function<void (const juce::String&)> onHint;

        /** Takes a file out of the window as a drag (false: it could not start). The system's own drag, unless a test sets it. */
        std::function<bool (const juce::File&, juce::Component&)> onDragOut;

        /** Shows what the document holds now (MainView: after every edit and on the editor's timer; cheap when nothing changed). */
        void refresh();

        /** The slot that plays now, or -1: its light is on. */
        void setPlaying (int slot);

        /** Ends the typing of a name, as a click elsewhere does: what was typed is kept. */
        void finishRename();

        void paint (juce::Graphics&) override;
        void resized() override;

        static constexpr int height = 52;

        //==========================================================================================
        // What a click, a menu item and a drag do (and the tests).

        void select (int slot);
        void openMenu (int slot);
        void setBars (int bars);
        void beginRename (int slot);
        bool dragOut (int slot);

        juce::Component& getSlot (int slot) noexcept;
        juce::String getSlotName (int slot) const { return shown[at (slot)].name; }
        juce::String getSlotNote (int slot) const { return shown[at (slot)].note; }
        bool isSlotUsed (int slot) const noexcept { return shown[at (slot)].used; }
        bool isSlotSelected (int slot) const noexcept { return shown[at (slot)].selected; }
        bool isSlotLit (int slot) const noexcept { return slot >= 0 && slot == playing && shown[at (slot)].filled(); }   // an empty slot plays nothing

        /** What a slot says while the mouse is on it (handle: on its drag handle). */
        juce::String slotText (int slot, bool handle) const;

        /** The light's and the handle's places in a slot's own pixels (every slot has the same size, within a pixel). */
        juce::Rectangle<int> getLightArea (int slot) const;
        juce::Rectangle<int> getHandleArea (int slot) const;

        /** Where a slot writes its trigger note, and in which font. */
        juce::Rectangle<int> getNoteArea (int slot) const;
        static juce::Font noteFont();

        FlatButton& getFollowSongButton() noexcept { return followSong; }
        FlatButton& getTriggeredButton() noexcept { return triggered; }
        FlatButton& getFromNoteButton() noexcept { return fromNote; }
        FlatButton& getLockedButton() noexcept { return locked; }
        juce::ComboBox& getZoneBox() noexcept { return zone; }
        juce::ComboBox& getBarsBox() noexcept { return barsBox; }
        const Caption& getStatus() const noexcept { return status; }
        const Caption& getBarsLabel() const noexcept { return barsLabel; }
        roll::InspectorField& getNameField() noexcept { return *nameField; }
        const juce::String& getStatusText() const noexcept { return status.getText(); }

    private:
        class Slot;

        /** What one slot shows. */
        struct Shown
        {
            juce::String name, note;
            bool used = false, named = false, selected = false;
            int bars = 0, notes = 0;

            /** A pattern with a length and no notes is as empty as an unused slot: it plays nothing. */
            bool filled() const noexcept { return used && notes > 0; }

            bool operator== (const Shown& o) const
            {
                return name == o.name && note == o.note && used == o.used && named == o.named && selected == o.selected && bars == o.bars && notes == o.notes;
            }
            bool operator!= (const Shown& o) const { return ! (*this == o); }
        };

        static std::size_t at (int slot) noexcept { return (std::size_t) model::bankSlot (slot); }

        juce::String title (int slot) const;   // "Pattern 3" or "Pattern 3, Refrain"
        void toast (const juce::String& text, int ms = 2600);
        void hint (const juce::String& text);
        void commitName (const juce::String& typed);
        void changed();
        void showSlots();   // all of them, but for those the name box covers

        const Theme& theme;
        StrandLockProcessor& processor;
        roll::RollView& rollView;

        std::array<std::unique_ptr<Slot>, model::kBankSlots> slots;
        std::array<Shown, model::kBankSlots> shown;
        int playing = -1;
        int zoneShown = -1;
        bool triggeredShown = false;

        Caption playLabel, startLabel, zoneLabel, status, barsLabel;
        FlatButton followSong, triggered, fromNote, locked;
        juce::ComboBox zone, barsBox;
        std::unique_ptr<roll::InspectorField> nameField;   // the name being typed, over its slot
        int naming = -1;
        std::vector<std::unique_ptr<HoverWatch>> watches;   // the second row's hints

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PatternStrip)
    };
}
