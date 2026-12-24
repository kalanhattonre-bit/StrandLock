// M8.6's pictures for review (docs/shaping/ui-spec.md section 6), the whole window: the modes Drive and Pan, all the ribbons in
// Build, the Shape tab as a new instance has it, in use and with a reason in the hint line, the smallest window, and mode 8's
// joined chips. Both runners write them (the Debug one with JUCE's assertions live).

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "core/Lanes.h"
#include "doc/ClipDocument.h"
#include "model/Clip.h"
#include "model/ClipEdit.h"
#include "model/Generators.h"
#include "model/Shapes.h"
#include "params/ParamBridge.h"
#include "params/ParamIds.h"
#include "support/TestRegistry.h"
#include "ui/MainView.h"
#include "ui/roll/RollView.h"
#include "ui/tabs/ShapeTab.h"

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using core::LaneId;
    using ui::MainView;
    using ui::ThemeId;

    /** a: a line of three nodes; b: the shape Decay; c: a pattern; d: nothing drawn. On one lane, or on both. */
    model::Clip drawnClip (std::vector<LaneId> lanes, bool toneDrawn = false)
    {
        model::Clip clip = model::newClip (4);
        const double pitches[] = { 62, 67, 64, 69 };
        for (int i = 0; i < 4; ++i)
        {
            model::Note n = model::mkNote (pitches[i], 3.0 * i + 0.5, 2.5, std::string (1, (char) ('a' + i)));
            for (const auto lane : lanes)
            {
                if (i == 0)
                {
                    model::NodeList nodes = model::flat (lane == LaneId::pan ? 0.15 : 0.1);
                    nodes.insert (nodes.begin() + 1, nodes.front());
                    nodes[1].t = 0.45;
                    nodes[1].v = 0.85;
                    nodes[2].v = 0.3;
                    n.lane (lane) = nodes;
                }
                if (i == 2)
                {
                    model::GenPatch g;
                    g.rate = core::RateId::r1_8;
                    n.lane (lane) = model::flat (0.5);
                    n.genOf (lane) = model::makeGen (model::GenKind::pattern, g);
                }
            }
            if (toneDrawn)
                n.lane (LaneId::tone) = model::flat (0.6);
            clip.notes.push_back (std::make_shared<const model::Note> (std::move (n)));
        }
        for (const auto lane : lanes)
            if (const auto shaped = model::applyShape (clip, "b", lane, model::ShapeKey::decay, model::ShapeScope::each))
                clip = *shaped;
        return clip;
    }

    struct Shot
    {
        ThemeId theme = ThemeId::dark;
        int width = 1100, height = 680, scale = 100;
        bool shape = false;   // the Shape tab open; else the tabs are folded
        int mode = 1, sub = -1;
        model::Clip clip;
        std::function<void (StrandLockEditor&, StrandLockProcessor&)> then = {};
    };

    juce::Image shootM86 (const Shot& s)
    {
        StrandLockProcessor proc;
        proc.waitForSounds();
        proc.setPlayConfigDetails (0, 2, 48000.0, 512);
        proc.prepareToPlay (48000.0, 512);
        auto& settings = proc.getUserSettings();
        settings.setTheme (s.theme);
        settings.setUiScalePercent (s.scale);
        settings.setKeysDefault (false);
        juce::Image image;
        {
            StrandLockEditor editor (proc);
            editor.setLogicalSize (s.width, s.height);
            auto& view = editor.getView();
            view.getRoll().setMenusShown (false);
            view.setFolded (! s.shape);
            if (s.shape)
                view.openTab (MainView::shapeTab);
            proc.editClip ("Start", s.clip);
            view.setMode (s.mode, s.sub);
            if (s.height > 600)   // with a note selected the inspector takes a row, and in the smallest window the tab folds for it
                proc.getDocument().setSelection ({ "a" }, std::string ("a"));
            view.getRoll().edited();
            editor.refreshNow();
            const auto& geo = view.getRoll().getGeometry();
            view.getRoll().setScroll (0.0, geo.cy (66.0) - geo.viewHeight() / 2.0);
            editor.refreshNow();
            if (s.then)
                s.then (editor, proc);
            editor.refreshNow();
            image = editor.createComponentSnapshot (editor.getLocalBounds(), true, 1.0f);
            auto& g = view.getRoll().getGestures();
            if (g.isDragging())
                g.pointerUp();
        }
        proc.releaseResources();
        settings.setTheme (state::Theme::dark);
        settings.setUiScalePercent (100);
        return image;
    }

    juce::Image driveMode (ThemeId theme) { return shootM86 ({ theme, 1100, 680, 100, false, 9, -1, drawnClip ({ LaneId::drive }) }); }

    /** Mode 0 with the last node of note a held at L 40. */
    juce::Image panMode (ThemeId theme)
    {
        Shot s { theme, 1100, 680, 100, false, 10, -1, drawnClip ({ LaneId::pan }) };
        s.then = [] (StrandLockEditor& editor, StrandLockProcessor& proc)
        {
            auto& roll = editor.getView().getRoll();
            auto& g = roll.getGestures();
            const auto& geo = roll.getGeometry();
            const auto& n = *proc.getDocument().current()->notes[0];
            const auto from = geo.nodeXY (n, LaneId::pan, 1);
            const double dy = (0.3 - n.lane (LaneId::pan)[1].v) * geo.laneHeight();
            g.pointerDown (from.x, from.y, {}, 10000.0);
            g.pointerMove (from.x, from.y - 0.5 * dy, {});
            g.pointerMove (from.x, from.y - dy, {});
            roll.edited();
        };
        return shootM86 (s);
    }

    void useShape (StrandLockProcessor& proc)
    {
        const std::pair<params::P, float> values[] = { { params::P::ampAttack, 120.0f },  { params::P::ampDecay, 450.0f }, { params::P::ampSustain, 0.5f },
                                                       { params::P::ampRelease, 1200.0f }, { params::P::driveChar, 2.0f },  { params::P::driveAmount, 12.0f },
                                                       { params::P::driveHarm, 0.3f },     { params::P::driveMix, 0.8f },   { params::P::toneRes, 0.35f } };
        for (const auto& [p, v] : values)
            params::setPlainValue (proc.getParam (p), params::index (p), v);
    }

    juce::Image shapeUsed (ThemeId theme, int scale)
    {
        return shootM86 ({ theme, 1100, 680, scale, true, 1, -1, drawnClip ({}, true), [] (StrandLockEditor&, StrandLockProcessor& p) { useShape (p); } });
    }

    juce::Image narrow (ThemeId theme)
    {
        return shootM86 ({ theme, 900, 560, 100, true, 10, -1, drawnClip ({ LaneId::pan }), [] (StrandLockEditor&, StrandLockProcessor& p) { useShape (p); } });
    }
}

SL_SNAPSHOT (m86_drive_dark)            { return driveMode (ThemeId::dark); }
SL_SNAPSHOT (m86_drive_light)           { return driveMode (ThemeId::light); }
SL_SNAPSHOT (m86_pan_dark)              { return panMode (ThemeId::dark); }
SL_SNAPSHOT (m86_pan_light)             { return panMode (ThemeId::light); }
SL_SNAPSHOT (m86_build_all_lanes_light) { return shootM86 ({ ThemeId::light, 1100, 680, 100, false, 1, -1, drawnClip ({ LaneId::drive, LaneId::pan }) }); }
SL_SNAPSHOT (m86_shape_default_light)   { return shootM86 ({ ThemeId::light, 1100, 680, 100, true, 1, -1, drawnClip ({}) }); }
SL_SNAPSHOT (m86_shape_used_dark)       { return shapeUsed (ThemeId::dark, 100); }
SL_SNAPSHOT (m86_shape_used_light)      { return shapeUsed (ThemeId::light, 100); }
SL_SNAPSHOT (m86_shape_used_dark_200)   { return shapeUsed (ThemeId::dark, 200); }
SL_SNAPSHOT (m86_shape_hint_dark)
{
    return shootM86 ({ ThemeId::dark, 1100, 680, 100, true, 1, -1, drawnClip ({}), [] (StrandLockEditor& e, StrandLockProcessor&)
                       {
                           auto& tab = e.getView().getShapeTab();
                           tab.onHint (tab.getResonance().hintText());
                       } });
}
SL_SNAPSHOT (m86_narrow_dark)           { return narrow (ThemeId::dark); }
SL_SNAPSHOT (m86_narrow_light)          { return narrow (ThemeId::light); }
SL_SNAPSHOT (m86_narrow_clear_light)
{
    return shootM86 ({ ThemeId::light, 900, 560, 100, true, 1, -1, drawnClip ({}), [] (StrandLockEditor& e, StrandLockProcessor&) { e.getView().getClearAllButton().onClick(); } });
}
SL_SNAPSHOT (m86_mode8_dark)            { return shootM86 ({ ThemeId::dark, 1100, 680, 100, false, 8, 1, drawnClip ({}) }); }
