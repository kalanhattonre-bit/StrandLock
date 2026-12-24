#include "PatternStrip.h"

#include "TriggerClip.h"

#include "PluginProcessor.h"
#include "core/Music.h"
#include "model/Glides.h"
#include "ui/roll/Inspector.h"
#include "ui/roll/RollGestures.h"
#include "ui/roll/RollView.h"
#include "ui/tabs/SampleControls.h"

#include <string>
#include <utility>

namespace sl::ui::bank
{
    namespace
    {
        constexpr int kSide = 8, kTop = 3, kSlotHeight = 26, kSlotGap = 3;
        constexpr int kControlsTop = 32, kControlHeight = 18, kGap = 5, kGroupGap = 14;
        constexpr int kZoneWidth = 62, kNameWidth = 170;
        constexpr const char* kLowestC = "C-2 (lowest C)";   // T1: Kalan's first try used C2 (plan 7.14 decision 31)
        constexpr int kLowestCWidth = 112;
        constexpr int kBarsWidth = 52, kBarsColumn = 8;    // the Bars box, and the numbers in one column of its menu
        constexpr int kLineHeight = 13;                    // a slot's two lines: the name, then the note and the handle
        constexpr int kHandleWidth = 18;
        constexpr int kNoteRoom = 26;                      // px the longest note name ("G#-2") needs
        constexpr int kDragStart = 4;                      // px the mouse moves on the handle before the drag starts
        constexpr float kFontPx = 11.0f, kNotePx = 9.5f;
        constexpr float kFaint = 0.55f;                    // what does nothing on Follow song
        constexpr float kCorner = 5.0f;

        const char* const kEllipsis = "\xe2\x80\xa6";   // U+2026 as UTF-8 (the source stays ASCII)

        juce::String utf8 (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }
        juce::String noteText (int note) { return utf8 (core::noteName ((double) note)); }
        juce::String counted (int n, const char* one) { return juce::String (n) + " " + one + (n == 1 ? "" : "s"); }
    }

    //==============================================================================================
    /** One slot: a click shows its pattern, the handle at its right drags its trigger note out, a right-click opens its menu. */
    class PatternStrip::Slot final : public juce::Component, public juce::TooltipClient
    {
    public:
        Slot (PatternStrip& s, int slotIndex) : strip (s), index (slotIndex)
        {
            setTitle ("Pattern " + juce::String (slotIndex + 1));
        }

        juce::Rectangle<int> light() const { return { 4, kLineHeight / 2 - 2, 7, 7 }; }

        juce::Rectangle<int> handle() const
        {
            return { getWidth() - kHandleWidth, kLineHeight, kHandleWidth, juce::jmax (0, getHeight() - kLineHeight) };
        }

        /** The trigger note's place: under the name, or from the light's left edge where the slot is too narrow for that. */
        juce::Rectangle<int> noteArea() const
        {
            const int under = light().getRight() + 3;
            const int x = handle().getX() - under >= kNoteRoom ? under : light().getX();
            return { x, kLineHeight - 1, juce::jmax (0, handle().getX() - x), juce::jmax (0, getHeight() - kLineHeight) };
        }

        bool onHandle (juce::Point<int> p) const { return strip.shown[at (index)].filled() && handle().contains (p); }

        juce::String getTooltip() override { return strip.slotText (index, overHandle); }

        void paint (juce::Graphics& g) override
        {
            const Theme& T = strip.theme;
            const auto& s = strip.shown[at (index)];
            const bool over = isMouseOver();
            const bool filled = s.filled();
            const auto r = getLocalBounds().toFloat().reduced (0.5f);

            if (filled || over)
            {
                g.setColour (T (over && ! s.selected ? Tok::hover : Tok::btn));
                g.fillRoundedRectangle (r, kCorner);
            }
            if (s.selected)
            {
                g.setColour (T (Tok::acc).withMultipliedAlpha (0.18f));
                g.fillRoundedRectangle (r, kCorner);
            }
            g.setColour (T (s.selected ? Tok::acc : Tok::btnb).withMultipliedAlpha (filled || s.selected ? 1.0f : 0.6f));
            g.drawRoundedRectangle (s.selected ? r.reduced (0.25f) : r, kCorner, s.selected ? 1.5f : 1.0f);

            // the light
            const auto lamp = light().toFloat();
            if (strip.isSlotLit (index))
            {
                g.setColour (T (Tok::meterOk).withMultipliedAlpha (0.35f));
                g.fillEllipse (lamp.expanded (2.0f));
                g.setColour (T (Tok::meterOk));
                g.fillEllipse (lamp);
            }
            else
            {
                g.setColour (T (Tok::dim).withMultipliedAlpha (filled ? 0.7f : 0.35f));
                g.drawEllipse (lamp.reduced (1.0f), 1.0f);
            }

            // the name, then the trigger note
            const int left = light().getRight() + 3;
            g.setColour (T (filled ? Tok::txt : Tok::dim).withMultipliedAlpha (filled || s.named ? 1.0f : 0.7f));
            g.setFont (Theme::px (kFontPx, filled));
            g.drawFittedText (s.name, juce::Rectangle<int> (left, 1, juce::jmax (0, getWidth() - left - 2), kLineHeight), juce::Justification::centredLeft, 1, 0.8f);
            g.setColour (T (Tok::dim).withMultipliedAlpha (strip.triggeredShown ? 1.0f : kFaint));
            g.setFont (noteFont());
            g.drawText (s.note, noteArea(), juce::Justification::centredLeft, false);

            // the handle: two rows of dots
            if (filled)
            {
                const auto c = handle().toFloat().getCentre();
                g.setColour (T (overHandle ? Tok::txt : Tok::dim));
                for (int row = 0; row < 2; ++row)
                    for (int dot = 0; dot < 3; ++dot)
                        g.fillEllipse (juce::Rectangle<float> (2.0f, 2.0f).withCentre ({ c.x + ((float) dot - 1.0f) * 3.6f, c.y + ((float) row - 0.5f) * 3.6f }));
            }
        }

        void mouseEnter (const juce::MouseEvent& e) override { hoverAt (e.getPosition()); repaint(); }
        void mouseMove (const juce::MouseEvent& e) override { hoverAt (e.getPosition()); }

        void mouseExit (const juce::MouseEvent&) override
        {
            overHandle = false;
            hinted = false;
            strip.hint ({});
            repaint();
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            strip.finishRename();
            handlePressed = dragStarted = false;
            if (e.mods.isPopupMenu())
            {
                strip.openMenu (index);
                return;
            }
            if (! e.mods.isLeftButtonDown())
                return;
            handlePressed = onHandle (e.getPosition());
            if (! handlePressed)
                strip.select (index);
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (handlePressed && ! dragStarted && e.getDistanceFromDragStart() >= kDragStart)
            {
                dragStarted = true;
                strip.dragOut (index);
            }
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            // a click on the handle that dragged nothing is a click on the slot
            if (std::exchange (handlePressed, false) && ! dragStarted)
                strip.select (index);
        }

    private:
        void hoverAt (juce::Point<int> p)
        {
            const bool on = onHandle (p);
            if (on != overHandle)
            {
                overHandle = on;
                setMouseCursor (on ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
                repaint();
                hinted = false;
            }
            if (! hinted)
            {
                hinted = true;
                strip.hint (strip.slotText (index, overHandle));
            }
        }

        PatternStrip& strip;
        const int index;
        bool overHandle = false, hinted = false;
        bool handlePressed = false, dragStarted = false;
    };

    //==============================================================================================
    PatternStrip::PatternStrip (const Theme& t, StrandLockProcessor& p, roll::RollView& r)
        : theme (t),
          processor (p),
          rollView (r),
          playLabel (t, "Play", Caption::Style::label),
          startLabel (t, "Start", Caption::Style::label),
          zoneLabel (t, "Trigger notes from", Caption::Style::label),
          status (t, {}, Caption::Style::sub),
          barsLabel (t, "Bars", Caption::Style::label),
          followSong (t, "Follow song"),
          triggered (t, "Triggered"),
          fromNote (t, "From the note"),
          locked (t, "Locked to the song"),
          nameField (std::make_unique<roll::InspectorField> (t, juce::String(), juce::String(), "The pattern's name, up to 40 characters. Enter keeps it, Escape leaves the old one."))
    {
        onDragOut = [] (const juce::File& file, juce::Component& from)
        {
            return juce::DragAndDropContainer::performExternalDragDropOfFiles (juce::StringArray (file.getFullPathName()), false, &from);
        };

        for (int i = 0; i < model::kBankSlots; ++i)
        {
            slots[at (i)] = std::make_unique<Slot> (*this, i);
            addAndMakeVisible (*slots[at (i)]);
        }

        followSong.setTooltip ("Follow song: the pattern you see plays along with the song, and every note you send plays the sound as a key");
        followSong.onClick = [this] { processor.setBankPlay (model::BankPlay::followSong); changed(); };
        triggered.onClick = [this] { processor.setBankPlay (model::BankPlay::triggered); changed(); };
        fromNote.setTooltip ("From the note: a trigger note starts its pattern at bar 1, wherever the note is in the song. For Play on Triggered.");
        fromNote.onClick = [this] { processor.setBankStart (model::BankStart::fromTheNote); changed(); };
        locked.setTooltip ("Locked to the song: the pattern keeps step with the song's bars, so you can press Play in the middle of a trigger note. For Play on Triggered.");
        locked.onClick = [this] { processor.setBankStart (model::BankStart::lockedToTheSong); changed(); };
        for (auto* b : { &followSong, &triggered, &fromNote, &locked })
        {
            b->setFontPx (kFontPx);
            addAndMakeVisible (*b);
        }
        followSong.setJoins (false, true);
        triggered.setJoins (true, false);
        fromNote.setJoins (false, true);
        locked.setJoins (true, false);

        // Every C first, then the other notes by octave. An item's id is its note + 1.
        {
            auto& menu = *zone.getRootMenu();
            juce::PopupMenu others;
            for (int c = 0; c <= model::kMaxTriggerZoneStart; c += 12)
            {
                menu.addItem (c + 1, c == 0 ? juce::String (kLowestC) : noteText (c));
                juce::PopupMenu octave;
                const int last = juce::jmin (c + 11, model::kMaxTriggerZoneStart);
                for (int note = c + 1; note <= last; ++note)
                    octave.addItem (note + 1, noteText (note));
                others.addSubMenu (noteText (c + 1) + " to " + noteText (last), octave);
            }
            menu.addSeparator();
            menu.addSubMenu ("Other notes", others);
        }
        zone.getProperties().set ("fontPx", kFontPx);
        zone.setTitle ("Trigger notes from");
        zone.onChange = [this]
        {
            if (const int id = zone.getSelectedId(); id > 0)
                processor.setTriggerZoneStart (id - 1);
            changed();
        };
        addAndMakeVisible (zone);

        // Four columns of eight, so the whole list is in sight and nothing is typed (Cubase keeps the keys).
        for (int n = 1; n <= StrandLockProcessor::kMostBars; ++n)
        {
            barsBox.addItem (juce::String (n), n);
            if (n % kBarsColumn == 0 && n < StrandLockProcessor::kMostBars)
                barsBox.getRootMenu()->addColumnBreak();
        }
        barsBox.getProperties().set ("fontPx", kFontPx);
        barsBox.setTitle ("Bars");
        barsBox.setTooltip ("How long this pattern is, 1 to 32 bars. Notes past the end are kept, and come back when you make it longer.");
        barsBox.onChange = [this]
        {
            if (const int id = barsBox.getSelectedId(); id > 0)
                setBars (id);
        };
        addAndMakeVisible (barsBox);
        for (auto* c : { &playLabel, &startLabel, &zoneLabel, &status, &barsLabel })
        {
            c->setInterceptsMouseClicks (false, false);
            addAndMakeVisible (*c);
        }

        nameField->setBoxWidth (kNameWidth);
        nameField->onCommit = [this] (const juce::String& typed) { commitName (typed); };
        addChildComponent (*nameField);

        for (auto* b : { &followSong, &triggered, &fromNote, &locked })
            watches.push_back (std::make_unique<HoverWatch> (*b, [this, b] (bool over) { hint (over ? b->getTooltip() : juce::String()); }));
        for (auto* b : { &zone, &barsBox })
            watches.push_back (std::make_unique<HoverWatch> (*b, [this, b] (bool over) { hint (over ? b->getTooltip() : juce::String()); }));

        refresh();
    }

    PatternStrip::~PatternStrip()
    {
        onHint = nullptr;
        onToast = nullptr;
        nameField->onCommit = nullptr;
    }

    //==============================================================================================
    juce::Component& PatternStrip::getSlot (int slot) noexcept
    {
        return *slots[at (slot)];
    }

    juce::Rectangle<int> PatternStrip::getLightArea (int slot) const
    {
        return slots[at (slot)]->light();
    }

    juce::Rectangle<int> PatternStrip::getHandleArea (int slot) const
    {
        return slots[at (slot)]->handle();
    }

    juce::Rectangle<int> PatternStrip::getNoteArea (int slot) const
    {
        return slots[at (slot)]->noteArea();
    }

    juce::Font PatternStrip::noteFont()
    {
        return Theme::px (kNotePx);
    }

    juce::String PatternStrip::title (int slot) const
    {
        const auto& s = shown[at (slot)];
        return "Pattern " + juce::String (slot + 1) + (s.named ? ", " + s.name : juce::String());
    }

    juce::String PatternStrip::slotText (int slot, bool handle) const
    {
        const auto& s = shown[at (slot)];
        if (handle)
            return "Drag this onto a MIDI or Instrument track in Cubase: it drops one note, " + s.note + ", as long as the pattern. "
                 + (triggeredShown ? "That note plays the pattern." : "Set Play to Triggered, and that note plays the pattern.");
        if (! s.filled())
            return title (slot) + " is empty" + (s.used ? ", " + counted (s.bars, "bar") + " long" : juce::String())
                 + ". Click it, then draw notes to fill it. Its trigger note is " + s.note + ". Right-click for Rename and Paste.";
        return title (slot) + ": " + counted (s.bars, "bar") + ", " + counted (s.notes, "note") + ". Its trigger note is " + s.note
             + ". Click to see it in the roll. Right-click for Rename, Duplicate, Copy, Paste and Clear.";
    }

    void PatternStrip::toast (const juce::String& text, int ms)
    {
        if (onToast)
            onToast (text, ms);
    }

    void PatternStrip::hint (const juce::String& text)
    {
        if (onHint)
            onHint (text);
    }

    void PatternStrip::changed()
    {
        // the roll shows what the document holds now, then MainView syncs the rows and this strip with it
        refresh();
        rollView.edited();
    }

    void PatternStrip::refresh()
    {
        const auto now = processor.getDocument().state();
        const auto& bank = now.bank;
        const bool onTriggers = bank.playMode() == model::BankPlay::triggered;
        const bool isLocked = bank.startMode() == model::BankStart::lockedToTheSong;
        const int zoneStart = bank.triggerZoneStart;

        for (int i = 0; i < model::kBankSlots; ++i)
        {
            const auto& p = bank.slots[at (i)];
            Shown s;
            s.named = ! p.name.empty();
            s.name = s.named ? utf8 (p.name) : juce::String (i + 1);
            s.note = noteText (zoneStart + i);
            s.used = p.used();
            s.selected = i == now.selected;
            if (p.clip != nullptr)
            {
                s.bars = p.clip->bars;
                s.notes = (int) p.clip->notes.size();
            }
            if (s != shown[at (i)] || onTriggers != triggeredShown)
            {
                shown[at (i)] = std::move (s);
                slots[at (i)]->repaint();
            }
        }

        followSong.setToggleState (! onTriggers, juce::dontSendNotification);
        triggered.setToggleState (onTriggers, juce::dontSendNotification);
        fromNote.setToggleState (! isLocked, juce::dontSendNotification);
        locked.setToggleState (isLocked, juce::dontSendNotification);
        if (onTriggers != triggeredShown || zoneShown < 0)
            for (juce::Component* c : { (juce::Component*) &startLabel, (juce::Component*) &fromNote, (juce::Component*) &locked,
                                        (juce::Component*) &zoneLabel, (juce::Component*) &zone })
                c->setAlpha (onTriggers ? 1.0f : kFaint);
        triggeredShown = onTriggers;
        if (zoneStart != zoneShown)
        {
            zoneShown = zoneStart;
            resized();   // the box's words and its width (zoneShown)
            const auto first = noteText (zoneStart), last = noteText (zoneStart + model::kBankSlots - 1);
            triggered.setTooltip ("Triggered: the notes " + first + " to " + last + " on the Cubase track play patterns 1 to 16, each for as long as its note. "
                                  "Other notes are keys. Preview still plays the pattern you see, and trigger notes wait while it runs.");
            zone.setTooltip ("Trigger notes from: the Cubase note that plays pattern 1 (now " + first + "). The next 15 keys play patterns 2 to 16 (up to "
                             + last + "). For Play on Triggered. C-2 is Cubase's name for the lowest key, MIDI note 0. It is four octaves below C2.");
        }

        // the length of the pattern in the roll; one the menu does not have (an older save may hold up to 64) is shown all the same
        const auto& s = shown[at (now.selected)];
        const juce::String bars (s.used ? s.bars : model::emptyPatternClip()->bars);
        if (barsBox.getText() != bars)
            barsBox.setText (bars, juce::dontSendNotification);
        const auto text = title (now.selected) + (s.filled() ? "" : " (empty)");
        if (text != status.getText())
        {
            status.setText (text);
            resized();
        }

        if (naming >= 0 && ! nameField->isBeingEdited())
        {
            naming = -1;
            nameField->setVisible (false);
            showSlots();
        }
    }

    void PatternStrip::setPlaying (int slot)
    {
        if (slot == playing)
            return;
        const int before = std::exchange (playing, slot);
        for (const int i : { before, slot })
            if (i >= 0 && i < model::kBankSlots)
                slots[at (i)]->repaint();
    }

    //==============================================================================================
    void PatternStrip::select (int slot)
    {
        processor.selectPattern (slot);
        changed();
    }

    void PatternStrip::setBars (int bars)
    {
        const int hidden = model::notesPastTheEnd (*processor.getDocument().current());
        const auto out = processor.setPatternBars (bars);
        const auto now = processor.getDocument().current();
        const int kept = model::notesPastTheEnd (*now);
        if (out.refused)
            toast (utf8 (out.message), 4000);
        else if (kept > hidden)
            toast (counted (kept, "note") + " past bar " + juce::String (now->bars) + (kept == 1 ? " is" : " are") + " kept. Make the pattern longer to see "
                       + (kept == 1 ? "it" : "them") + " again.",
                   5000);
        changed();
    }

    void PatternStrip::openMenu (int slot)
    {
        using roll::MenuItem;
        const auto& s = shown[at (slot)];
        std::vector<MenuItem> items;
        std::vector<std::function<void()>> actions;
        const auto add = [&items, &actions] (std::string label, bool enabled, std::function<void()> run)
        {
            MenuItem m;
            m.label = std::move (label);
            m.disabled = ! enabled;
            m.action = (int) actions.size();
            actions.push_back (std::move (run));
            items.push_back (std::move (m));
        };

        MenuItem header;
        header.kind = MenuItem::Kind::header;
        header.label = title (slot).toStdString();
        items.push_back (std::move (header));
        add (std::string ("Rename") + kEllipsis, true, [this, slot] { beginRename (slot); });
        add ("Duplicate to next empty slot", s.used, [this, slot]
        {
            if (const auto out = processor.duplicatePattern (slot); out.done)
                toast (title (slot) + " copied to slot " + juce::String (out.slot + 1));
        });
        add ("Copy", s.used, [this, slot]
        {
            if (processor.copyPattern (slot))
                toast (title (slot) + " copied. Right-click a slot and choose Paste.");
        });
        add ("Paste", processor.canPastePattern(), [this, slot] { processor.pastePattern (slot); });
        add ("Clear", s.used || s.named, [this, slot]
        {
            const auto name = title (slot);
            if (processor.clearPattern (slot).done)
                toast (name + " cleared. Undo brings it back.");
        });

        const auto& c = *slots[at (slot)];
        rollView.openMenuAt (c, { 0, c.getHeight() + 2 }, std::move (items), std::move (actions));
    }

    void PatternStrip::beginRename (int slot)
    {
        finishRename();
        const auto& s = shown[at (slot)];
        naming = model::bankSlot (slot);
        nameField->setValue (s.named ? s.name : juce::String());
        nameField->setCaption ("Pattern " + juce::String (naming + 1));   // the box hides the slot itself, and may be empty
        resized();
        nameField->setVisible (true);
        showSlots();
        nameField->toFront (false);
        nameField->beginTyping();
    }

    void PatternStrip::commitName (const juce::String& typed)
    {
        if (naming < 0)
            return;
        processor.renamePattern (naming, typed.toStdString());
        changed();
    }

    void PatternStrip::finishRename()
    {
        if (naming < 0)
            return;
        nameField->finishEditing();   // commits what was typed
        naming = -1;
        nameField->setVisible (false);
        showSlots();
    }

    void PatternStrip::showSlots()
    {
        // a slot half under the name box would show its number or its handle as if they were the box's
        for (auto& s : slots)
            s->setVisible (naming < 0 || ! s->getBounds().intersects (nameField->getBounds()));
    }

    bool PatternStrip::dragOut (int slot)
    {
        const auto bank = processor.getDocument().bank();
        const auto& p = bank.slots[at (slot)];
        if (! p.used())
            return false;
        const auto file = writeTriggerFile (model::bankSlot (slot), bank.triggerZoneStart + model::bankSlot (slot),
                                            (double) p.clip->bars * (double) p.clip->beatsPerBar, utf8 (p.name));
        if (file == juce::File())
        {
            toast ("Could not write the MIDI clip to drag", 4000);
            return false;
        }
        return onDragOut && onDragOut (file, *slots[at (slot)]);
    }

    //==============================================================================================
    void PatternStrip::resized()
    {
        // the slots share the width to the pixel
        const int room = getWidth() - 2 * kSide + kSlotGap;
        for (int i = 0; i < model::kBankSlots; ++i)
        {
            const int x = kSide + room * i / model::kBankSlots, next = kSide + room * (i + 1) / model::kBankSlots;
            slots[at (i)]->setBounds (x, kTop, juce::jmax (0, next - x - kSlotGap), kSlotHeight);
        }

        int x = kSide;
        const auto put = [&x] (juce::Component& c, int w, int gap)
        {
            c.setBounds (x, kControlsTop, w, kControlHeight);
            x += w + gap;
        };
        put (playLabel, playLabel.preferredWidth(), kGap);
        put (followSong, followSong.preferredWidth(), 0);
        put (triggered, triggered.preferredWidth(), kGroupGap);
        put (startLabel, startLabel.preferredWidth(), kGap);
        put (fromNote, fromNote.preferredWidth(), 0);
        put (locked, locked.preferredWidth(), kGroupGap);
        put (zoneLabel, zoneLabel.preferredWidth(), kGap);
        // the length at the right end, and before it the selected pattern's name, as much of it as there is room for
        const int right = getWidth() - kSide;
        barsBox.setBounds (right - kBarsWidth, kControlsTop, kBarsWidth, kControlHeight);
        const int label = barsLabel.preferredWidth();
        barsLabel.setBounds (barsBox.getX() - kGap - label, kControlsTop, label, kControlHeight);
        const int nameEnd = barsLabel.getX() - kGroupGap;

        // the lowest key says what it is where the name keeps its room beside it
        const bool wide = zoneShown == 0 && x + kLowestCWidth + kGroupGap + juce::jmin (status.preferredWidth(), 60) <= nameEnd;
        if (zoneShown >= 0)
        {
            zone.setSelectedId (zoneShown + 1, juce::dontSendNotification);
            if (zoneShown == 0 && ! wide)
                zone.setText (noteText (0), juce::dontSendNotification);
        }
        put (zone, wide ? kLowestCWidth : kZoneWidth, kGroupGap);

        const int whole = status.preferredWidth(), w = juce::jmin (whole, nameEnd - x);
        status.setVisible (w >= juce::jmin (whole, 60));   // less than that says nothing
        status.setBounds (nameEnd - juce::jmax (0, w), kControlsTop, juce::jmax (0, w), kControlHeight);

        if (naming >= 0)
        {
            const int h = roll::InspectorField::boxHeight;
            const int width = nameField->preferredWidth();   // "Pattern 4" and the box
            const int from = juce::jlimit (kSide, juce::jmax (kSide, right - width), slots[at (naming)]->getX());
            nameField->setBounds (from, kTop + (kSlotHeight - h) / 2, width, h);
            if (nameField->isVisible())
                showSlots();
        }
    }

    void PatternStrip::paint (juce::Graphics& g)
    {
        g.fillAll (theme (Tok::panel2));
        g.setColour (theme (Tok::line));
        g.fillRect (0, getHeight() - 1, getWidth(), 1);
    }
}
