#include "PresetMenus.h"

#include "model/Presets.h"
#include "roll/RollView.h"

#include <cmath>
#include <utility>

namespace sl::ui
{
    namespace
    {
        constexpr int kPad = 12, kGap = 6, kButtonHeight = 26, kNameHeight = 28;
        constexpr int kShadowSide = 18, kShadowTop = 12, kShadowBottom = 24;   // room for the drop shadow
        constexpr float kCorner = 10.0f;

        const char* const kEllipsis = "\xe2\x80\xa6";   // U+2026 as UTF-8 (the source stays ASCII)
        const char* const kCross = "\xc3\x97";          // U+00D7, the multiplication sign

        juce::String utf8 (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }

        juce::String megabytes (std::uint64_t bytes) { return juce::String ((double) bytes / 1.0e6, 1) + " MB"; }

        /** sl-ui-sample.js nice, on a clip preset's own name. */
        std::string niceClipName (const std::string& name)
        {
            return name == "Scatter 1/8T" ? std::string ("Scatter 1/8 triplet") : name;
        }

        const char* nounOf (state::PresetKind kind)
        {
            return kind == state::PresetKind::kit ? "kit" : "preset";
        }

        /** "All 3 patterns", "The pattern", "No patterns yet" */
        juce::String patternsOf (const StrandLockProcessor& p)
        {
            int used = 0;
            const auto bank = p.getDocument().bank();
            for (const auto& slot : bank.slots)
                used += slot.used() ? 1 : 0;
            if (used < 2)
                return used == 1 ? "The pattern" : "No patterns yet";
            return "All " + juce::String (used) + " patterns";
        }

        /** "4 bars, 26 notes" */
        std::string clipSize (int bars, std::size_t notes)
        {
            return std::to_string (bars) + (bars == 1 ? " bar, " : " bars, ") + std::to_string (notes) + (notes == 1 ? " note" : " notes");
        }
    }

    //==============================================================================================
    /** The name being typed. The editor's focus rules switch every child's wish for the keyboard off (the Keys switch); a
        click here asks for it again, as a click on any text box does. */
    class PresetSaveBox::NameBox final : public juce::TextEditor
    {
    public:
        explicit NameBox (const Theme& t) : theme (t) { applyColours(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            setWantsKeyboardFocus (true);
            juce::TextEditor::mouseDown (e);
        }

        void lookAndFeelChanged() override
        {
            juce::TextEditor::lookAndFeelChanged();
            applyColours();
        }

    private:
        void applyColours()
        {
            setColour (juce::TextEditor::textColourId, theme (Tok::txt));
            setColour (juce::TextEditor::backgroundColourId, theme (Tok::btn));
            setColour (juce::TextEditor::outlineColourId, theme (Tok::btnb));
            setColour (juce::TextEditor::focusedOutlineColourId, theme (Tok::acc));
            setColour (juce::TextEditor::highlightColourId, theme (Tok::acc).withAlpha (0.35f));
            setColour (juce::TextEditor::highlightedTextColourId, theme (Tok::txt));
            setColour (juce::CaretComponent::caretColourId, theme (Tok::txt));
            applyColourToAllText (theme (Tok::txt));
        }

        const Theme& theme;
    };

    PresetSaveBox::PresetSaveBox (const Theme& t, StrandLockProcessor& p)
        : theme (t),
          processor (p),
          linkOnly (t, "Link only (smaller file)"),
          saveButton (t, "Save"),
          cancelButton (t, "Cancel"),
          wholeButton (t, "Yes"),
          regionButton (t, "Just the Region"),
          linkButton (t, "Link only")
    {
        linkOnly.setClickingTogglesState (false);
        linkOnly.onClick = [this]
        {
            linkOnly.setToggleState (! linkOnly.getToggleState(), juce::dontSendNotification);
            update();
        };
        saveButton.onClick = [this] { save(); };
        cancelButton.onClick = [this] { close(); };
        wholeButton.onClick = [this] { finish (StrandLockProcessor::PresetKeep::wholeFile); };
        regionButton.onClick = [this] { finish (StrandLockProcessor::PresetKeep::region); };
        linkButton.onClick = [this] { finish (StrandLockProcessor::PresetKeep::linkOnly); };
        for (auto* b : { &linkOnly, &saveButton, &cancelButton, &wholeButton, &regionButton, &linkButton })
            addChildComponent (*b);
        setVisible (false);
    }

    PresetSaveBox::~PresetSaveBox() = default;

    void PresetSaveBox::open (state::PresetKind k, const juce::Component& from)
    {
        auto* parent = getParentComponent();
        if (parent == nullptr)
            return;
        kind = k;
        // the same switch and answers, in the words of what is saved
        const juce::String what (nounOf (kind));
        linkOnly.setTooltip ("The " + what + " names the sound file and holds no copy of it: the file has to stay where it is");
        linkButton.setTooltip (linkOnly.getTooltip());
        wholeButton.setTooltip ("The " + what + " holds the whole file, so it plays on any computer");
        regionButton.setTooltip ("The " + what + " holds the Region and up to 1 s either side, as 24-bit FLAC");
        asking = false;
        anchor = parent->getLocalArea (&from, from.getLocalBounds());
        linkOnly.setToggleState (false, juce::dontSendNotification);

        name = std::make_unique<NameBox> (theme);
        name->setTitle (kind == state::PresetKind::kit ? "Kit name" : "Preset name");
        name->setFont (Theme::px (13.0f));
        name->setIndents (7, 6);
        name->setPopupMenuEnabled (false);
        name->setInputRestrictions (state::kMaxPresetName);
        name->setSelectAllWhenFocused (true);
        name->setText (state::freePresetName (kind), juce::dontSendNotification);
        name->onTextChange = [this] { update(); };
        name->onReturnKey = [this] { save(); };
        name->onEscapeKey = [this] { close(); };
        addAndMakeVisible (*name);

        update();
        setVisible (true);
        toFront (false);
        if (name->isShowing())
            name->grabKeyboardFocus();
        if (onOpened)
            onOpened();
    }

    void PresetSaveBox::close()
    {
        // The box may be closing from its own key callback: the name goes at the next open, not under its own feet.
        asking = false;
        setVisible (false);
        if (name != nullptr && name->hasKeyboardFocus (true))
            name->giveAwayKeyboardFocus();
    }

    bool PresetSaveBox::isTyping() const
    {
        return isVisible() && name != nullptr && name->hasKeyboardFocus (true);
    }

    juce::String PresetSaveBox::getName() const
    {
        return name != nullptr ? name->getText() : juce::String();
    }

    void PresetSaveBox::setName (const juce::String& newName)
    {
        if (name != nullptr)
            name->setText (newName, juce::dontSendNotification);
        update();
    }

    juce::String PresetSaveBox::planText (const StrandLockProcessor::PresetPlan& plan, bool link, const char* what)
    {
        using Sound = StrandLockProcessor::PresetSound;
        const juce::String the = "the " + juce::String (what), The = "The " + juce::String (what);
        if (plan.sound == Sound::builtIn)
            return "\"" + utf8 (plan.name) + "\" is a built-in sound, so " + the + " plays on any computer as it is.";
        if (plan.sound == Sound::loading)
            return "A sound is still loading.";
        if (plan.sound == Sound::missing)
            return "\"" + utf8 (plan.name) + "\" was not found, so " + the + " can only name it.";
        if (link)
            return The + " names \"" + utf8 (plan.name) + "\" and holds no copy of it. The file has to stay where it is.";
        switch (plan.sound)
        {
            case Sound::whole:
                return The + " holds \"" + utf8 (plan.name) + "\" (" + megabytes (plan.bytes) + "), so it plays on any computer.";
            case Sound::ask:
                return "\"" + utf8 (plan.name) + "\" is " + megabytes (plan.bytes) + ": Save asks how much of it to keep.";
            case Sound::region:
                return "\"" + utf8 (plan.name) + "\" is " + megabytes (plan.bytes) + ", so " + the + " holds the Region and up to 1 s either side.";
            case Sound::kept:
                return The + " holds the copy of \"" + utf8 (plan.name) + "\" that plays now, so it plays on any computer.";
            case Sound::builtIn:
            case Sound::missing:
            case Sound::loading:
                break;
        }
        return {};
    }

    void PresetSaveBox::update()
    {
        const auto plan = processor.getPresetPlan();
        shownFor = contents();
        const bool kit = kind == state::PresetKind::kit;
        const bool sound = kind == state::PresetKind::sound || kit;   // it has a sound in it
        const auto legal = state::legalPresetName (getName());
        if (asking && plan.sound != StrandLockProcessor::PresetSound::ask)
            asking = false;   // another sound came in meanwhile

        // A built-in sound, and a missing one, leave nothing to choose.
        const bool canLink = sound && ! asking && plan.sound != StrandLockProcessor::PresetSound::builtIn
                          && plan.sound != StrandLockProcessor::PresetSound::missing && plan.sound != StrandLockProcessor::PresetSound::loading;
        title = asking ? "Save \"" + legal + "\"" : juce::String (kit ? "Save the whole instrument as my kit" : sound ? "Save this sound as my preset" : "Save these notes as my clip preset");
        if (asking)
            text = "\"" + utf8 (plan.name) + "\" is " + megabytes (plan.bytes)
                 + ". Put the whole file in the " + nounOf (kind) + ", so it plays on any computer?";
        else if (kit)
            text = patternsOf (processor) + ", every setting and the sound. " + planText (plan, canLink && linkOnly.getToggleState(), nounOf (kind));
        else if (sound)
            text = planText (plan, canLink && linkOnly.getToggleState());
        else if (const auto clip = processor.getDocument().current())
            text = utf8 (clipSize (clip->bars, clip->notes.size())) + ", with all their lanes. The sound is not in it.";

        if (name != nullptr)
            name->setVisible (! asking);
        linkOnly.setVisible (canLink);
        saveButton.setVisible (! asking);
        saveButton.setButtonText (legal.isNotEmpty() && state::presetFile (kind, legal).existsAsFile() ? "Replace" : "Save");
        saveButton.setEnabled (legal.isNotEmpty() && ! (sound && plan.sound == StrandLockProcessor::PresetSound::loading));
        cancelButton.setVisible (true);
        for (auto* b : { &wholeButton, &regionButton, &linkButton })
            b->setVisible (asking);
        place();
        resized();
        repaint();
    }

    void PresetSaveBox::refresh()
    {
        if (isVisible() && contents() != shownFor)
            update();
    }

    std::string PresetSaveBox::contents() const
    {
        if (kind == state::PresetKind::clip)
        {
            const auto clip = processor.getDocument().current();
            return clip != nullptr ? clipSize (clip->bars, clip->notes.size()) : std::string();
        }
        const auto plan = processor.getPresetPlan();
        const auto patterns = kind == state::PresetKind::kit ? patternsOf (processor).toStdString() + ":" : std::string();
        return patterns + std::to_string ((int) plan.sound) + ":" + std::to_string (plan.bytes) + ":" + plan.name;
    }

    void PresetSaveBox::place()
    {
        const auto* parent = getParentComponent();
        if (parent == nullptr)
            return;
        const int h = kind == state::PresetKind::clip ? clipHeight : kind == state::PresetKind::kit ? kitHeight : soundHeight;
        const int below = anchor.getBottom() + kGap;
        const int y = below + h + 4 <= parent->getHeight() ? below : anchor.getY() - kGap - h;
        const int x = juce::jlimit (4, juce::jmax (4, parent->getWidth() - boxWidth - 4), anchor.getX());
        box = { kShadowSide, kShadowTop, boxWidth, h };
        const juce::Rectangle<int> area (x - kShadowSide, juce::jmax (4, y) - kShadowTop, boxWidth + 2 * kShadowSide, h + kShadowTop + kShadowBottom);
        if (getBounds() != area)
            setBounds (area);
    }

    void PresetSaveBox::resized()
    {
        auto r = box.reduced (kPad);
        titleArea = r.removeFromTop (18);
        r.removeFromTop (kGap);
        auto buttons = r.removeFromBottom (kButtonHeight);
        if (name != nullptr && ! asking)
        {
            name->setBounds (r.removeFromTop (kNameHeight));
            r.removeFromTop (kGap);
        }
        if (linkOnly.isVisible())
        {
            linkOnly.setBounds (r.removeFromTop (kButtonHeight).withWidth (linkOnly.preferredWidth()));
            r.removeFromTop (kGap);
        }
        r.removeFromBottom (kGap);
        textArea = kind == state::PresetKind::clip ? buttons : r;

        int right = buttons.getRight();
        auto put = [&right, &buttons] (FlatButton& b)
        {
            if (! b.isVisible())
                return;
            const int w = b.preferredWidth();
            b.setBounds (right - w, buttons.getY(), w, buttons.getHeight());
            right -= w + kGap;
        };
        // From the right: Save and Cancel, or the question's answers (Yes first, reading from the left) and Cancel.
        put (cancelButton);
        put (saveButton);
        put (linkButton);
        put (regionButton);
        put (wholeButton);
        if (kind == state::PresetKind::clip)
            textArea = textArea.withRight (right - kGap);   // a clip's one line sits beside its buttons
    }

    void PresetSaveBox::paint (juce::Graphics& g)
    {
        juce::Path shape;
        shape.addRoundedRectangle (box.toFloat(), kCorner);
        juce::DropShadow (theme (Tok::shadow), 18, { 0, 6 }).drawForPath (g, shape);
        g.setColour (theme (Tok::menu));
        g.fillPath (shape);
        juce::Path border;
        border.addRoundedRectangle (box.toFloat().reduced (0.5f), kCorner - 0.5f);
        g.setColour (theme (Tok::line));
        g.strokePath (border, juce::PathStrokeType (1.0f));

        g.setColour (theme (Tok::txt));
        g.setFont (Theme::px (13.0f, true));
        g.drawText (title, titleArea, juce::Justification::centredLeft, true);
        g.setColour (theme (asking ? Tok::txt : Tok::dim));
        g.setFont (Theme::px (12.0f));
        g.drawFittedText (text, textArea, kind == state::PresetKind::clip ? juce::Justification::centredLeft : juce::Justification::topLeft, 4, 0.9f);
    }

    void PresetSaveBox::save()
    {
        if (! isVisible() || ! saveButton.isEnabled() || asking)
            return;
        if (kind == state::PresetKind::clip)
        {
            if (processor.saveClipPreset (getName()))
                close();
            return;
        }
        if (linkOnly.isVisible() && linkOnly.getToggleState())
        {
            finish (StrandLockProcessor::PresetKeep::linkOnly);
            return;
        }
        if (processor.getPresetPlan().sound == StrandLockProcessor::PresetSound::ask)
        {
            asking = true;
            update();
            return;
        }
        finish (StrandLockProcessor::PresetKeep::automatic);
    }

    void PresetSaveBox::finish (StrandLockProcessor::PresetKeep keep)
    {
        const bool saving = kind == state::PresetKind::kit ? processor.saveKit (getName(), keep) : processor.saveSoundPreset (getName(), keep);
        if (saving)
            close();
    }

    //==============================================================================================
    PresetMenus::PresetMenus (const Theme& t, StrandLockProcessor& p, roll::RollView& r)
        : processor (p), rollView (r), saveBox (t, p)
    {
    }

    void PresetMenus::toast (const juce::String& text, int ms)
    {
        if (onToast)
            onToast (text, ms);
    }

    void PresetMenus::clipLoaded (const doc::EditOutcome& outcome, const juce::String& name)
    {
        if (outcome.refused)
            toast (utf8 (outcome.message), 5000);
        else
            toast (name + " loaded. The sound stays; Undo brings your notes back.");
        rollView.edited();
    }

    void PresetMenus::loadClipFile (const juce::File& file)
    {
        clipLoaded (processor.loadClipPresetFile (file), file.getFileNameWithoutExtension());
    }

    void PresetMenus::loadSoundFile (const juce::File& file)
    {
        toast ("Loading " + file.getFileNameWithoutExtension() + "...", 2600);
        processor.loadSoundPresetFile (file);
    }

    void PresetMenus::loadKitFile (const juce::File& file)
    {
        toast ("Loading " + file.getFileNameWithoutExtension() + "...", 2600);
        processor.loadKitFile (file);
    }

    PresetMenus::Menu PresetMenus::makeMenu (state::PresetKind kind, juce::Component& from)
    {
        using roll::MenuItem;
        Menu m;
        const bool sound = kind == state::PresetKind::sound;
        const bool kit = kind == state::PresetKind::kit;
        const juce::Component::SafePointer<juce::Component> where (&from);

        auto action = [&m] (std::function<void()> fn)
        {
            m.actions.push_back (std::move (fn));
            return (int) m.actions.size() - 1;
        };
        auto header = [&m] (const std::string& text)
        {
            MenuItem h;
            h.kind = MenuItem::Kind::header;
            h.label = text;
            m.items.push_back (std::move (h));
        };
        auto separator = [&m]
        {
            MenuItem s;
            s.kind = MenuItem::Kind::separator;
            m.items.push_back (std::move (s));
        };
        auto ghost = [&m] (MenuItem& item, roll::GhostPreview::Make make)
        {
            m.hovers.push_back (std::move (make));
            item.hover = (int) m.hovers.size() - 1;
        };

        // The built-in ones (there are no built-in kits).
        header (kit ? "Kits: the sound, every setting and all patterns" : sound ? "Sound presets: your notes stay" : "Clip presets: the sound stays");
        if (kit)
        {
            // the person's own follow under the one header
        }
        else if (sound)
        {
            for (const auto& p : model::soundPresets())
            {
                MenuItem item;
                item.label = p.name;
                item.on = processor.isSoundPresetLoaded (p.id);
                item.action = action ([this, id = std::string (p.id), name = juce::String (p.name)]
                {
                    toast ("Loading " + name + "...", 2600);
                    processor.loadSoundPreset (id);
                });
                m.items.push_back (std::move (item));
            }
        }
        else
        {
            for (const auto& p : model::clipPresets())
            {
                MenuItem item;
                const auto name = niceClipName (p.name);
                item.label = name;
                item.action = action ([this, id = p.id, name] { clipLoaded (processor.loadClipPreset (id), utf8 (name)); });
                ghost (item, [id = p.id] { return model::loadClipPreset (id); });
                m.items.push_back (std::move (item));
            }
        }

        // The person's own files, each with its cross; a click on the cross asks first, in the same place.
        const auto mine = state::listPresets (kind);
        if (! mine.empty() && ! kit)
        {
            separator();
            header (sound ? "My sound presets" : "My clip presets");
        }
        for (const auto& p : mine)
        {
            MenuItem row;
            row.kind = MenuItem::Kind::row;
            MenuItem a, b;
            if (p.file == confirming)
            {
                a.label = ("Remove \"" + p.name + "\"").toStdString();
                a.action = action ([this, file = p.file]
                {
                    confirming = juce::File();
                    processor.removePreset (file);
                });
                b.label = "Keep";
                b.action = action ([this] { confirming = juce::File(); });
            }
            else
            {
                a.label = p.name.toStdString();
                a.on = kit ? processor.isKitLoaded (p.name.toStdString()) : sound && processor.isSoundPresetLoaded ("mine:" + p.name.toStdString());
                a.action = action ([this, sound, kit, file = p.file]
                {
                    if (kit)
                        loadKitFile (file);
                    else if (sound)
                        loadSoundFile (file);
                    else
                        loadClipFile (file);
                });
                if (kind == state::PresetKind::clip)
                    ghost (a, [file = p.file]() -> std::optional<model::Clip>
                    {
                        juce::MemoryBlock bytes;
                        if (! file.loadFileAsData (bytes))
                            return std::nullopt;
                        return state::decodeClipPreset (bytes.getData(), bytes.getSize());
                    });
                b.label = kCross;
                b.action = action ([this, kind, where, file = p.file]
                {
                    confirming = file;
                    if (auto* c = where.getComponent())
                        openMenu (kind, *c);
                });
                row.lastWidth = 28;
            }
            row.row.push_back (std::move (a));
            row.row.push_back (std::move (b));
            m.items.push_back (std::move (row));
        }
        if (! kit || ! mine.empty())
            separator();

        MenuItem save;
        save.label = std::string (kit ? "Save the whole instrument as my kit" : sound ? "Save this sound as my preset" : "Save these notes as my clip preset") + kEllipsis;
        save.action = action ([this, kind, where]
        {
            if (auto* c = where.getComponent())
                saveBox.open (kind, *c);
        });
        m.items.push_back (std::move (save));
        return m;
    }

    void PresetMenus::openMenu (state::PresetKind kind, juce::Component& from)
    {
        auto m = makeMenu (kind, from);
        saveBox.close();
        rollView.openMenuAt (from, { 0, from.getHeight() + 4 }, std::move (m.items), std::move (m.actions), std::move (m.hovers));
        confirming = juce::File();   // the question stands while this menu is open; the next one shows an ordinary row again
    }
}
