// Drive and Pan in the roll (M8.6 part S4; docs/shaping/ui-spec.md sections 1, 2 and 4; PLUGIN-PLAN 7.12 decisions 21 and 22):
//
// - the ten modes stand on one row at 1100 px and on two at 900 px, and nothing on the mode row, in the selection row or among the
//   tabs covers anything else, also while Clear all asks "Click again";
// - seeded drags in both modes: one undo step each, only the mode's own lane changes, the note stays; Pan snaps to the centre;
// - the readouts, typed back, are the same place; the words people type; the marks R and L; the hints and Try this;
// - when the Shape tab says that nothing is driven.

#include "RollRig.h"

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "core/Inst.h"
#include "core/Lanes.h"
#include "core/Seeds.h"
#include "model/Clip.h"
#include "model/ClipEdit.h"
#include "model/Generators.h"
#include "model/History.h"
#include "model/LaneFormat.h"
#include "support/Check.h"
#include "support/TestRegistry.h"
#include "ui/HintBar.h"
#include "ui/MainView.h"
#include "ui/ShapeTabRules.h"
#include "ui/roll/InspectorText.h"
#include "ui/roll/RollGeometry.h"
#include "ui/roll/RollView.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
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
    namespace rules = sl::ui::rules;

    model::Clip twoNotes()
    {
        model::Clip c = model::newClip (4);
        for (int i = 0; i < 2; ++i)
            c.notes.push_back (std::make_shared<const model::Note> (model::mkNote (60 + 9 * i, 4.0 * i, 3.0, i == 0 ? "a" : "b")));
        return c;
    }

    struct WindowRig
    {
        StrandLockProcessor proc;
        std::unique_ptr<StrandLockEditor> editor;

        WindowRig (int width, int height)
        {
            proc.waitForSounds();
            proc.getUserSettings().setKeysDefault (false);
            proc.getUserSettings().setUiScalePercent (100);
            editor = std::make_unique<StrandLockEditor> (proc);
            editor->setLogicalSize (width, height);
            proc.editClip ("Start", twoNotes());
            editor->refreshNow();
        }

        MainView& view() { return editor->getView(); }
    };

    const model::Note& noteOf (const doc::ClipDocument& d, std::size_t i) { return *d.current()->notes[i]; }
}

SL_TEST ("ui", modeRowOfTen)
{
    section ("The mode row: ten modes on one row at 1100 px, two rows at 900 px, and nothing covers anything");

    struct Size { int width, height, rows; };
    for (const auto size : { Size { 1100, 680, 1 }, Size { 900, 560, 2 } })
    {
        WindowRig r (size.width, size.height);
        auto& view = r.view();
        for (const bool asks : { false, true })
        {
            if (asks)
                view.getClearAllButton().onClick();
            r.editor->refreshNow();
            std::vector<int> rows;
            int outside = 0;
            for (const auto& item : view.getModeItems())
                if (item.component != nullptr)
                {
                    const auto b = item.component->getBounds();
                    if (rows.empty() || b.getY() > rows.back() + 10)
                        rows.push_back (b.getY());
                    outside += b.getX() < 0 || b.getRight() > view.getWidth() ? 1 : 0;
                }
            // every two visible parts of the view that stand in the mode row, the selection row or the tabs
            std::vector<juce::Component*> parts;
            const auto selection = view.getSelectionRowArea(), tabs = view.getTabsArea();
            for (auto* child : view.getChildren())
            {
                const auto b = child->getBounds();
                const bool isMode = std::any_of (view.getModeItems().begin(), view.getModeItems().end(), [child] (const ui::FlowItem& i) { return i.component == child; });
                if (child->isVisible() && ! b.isEmpty() && (isMode || selection.contains (b.getCentre()) || tabs.contains (b.getCentre()))
                    && b.getWidth() < view.getWidth() - 60)
                    parts.push_back (child);
            }
            int covered = 0;
            std::string first;
            for (std::size_t i = 0; i < parts.size(); ++i)
                for (std::size_t k = i + 1; k < parts.size(); ++k)
                    if (parts[i]->getBounds().intersects (parts[k]->getBounds()))
                    {
                        ++covered;
                        if (first.empty())
                            first = (parts[i]->getBounds().toString() + " and " + parts[k]->getBounds().toString()).toStdString();
                    }
            check ((int) rows.size() == size.rows && outside == 0 && covered == 0 && parts.size() >= 20 && (view.getClearAllButton().getButtonText() == "Click again") == asks,
                   fmt ("%d x %d%s: %d row(s) of modes, %d of %d parts cover another %s", size.width, size.height, asks ? ", asking \"Click again\"" : "",
                        (int) rows.size(), covered, (int) parts.size(), first.c_str()));
        }
    }

    // the buttons: 9 and 0 stand after Sample, each picks its mode
    WindowRig r (1100, 680);
    auto& view = r.view();
    int picks = 0;
    for (const int mode : { 9, 10 })
    {
        view.getModeButton (mode).onClick();
        picks += view.getMode() == mode && r.proc.getDocument().rollState().activeLane() == (mode == 9 ? LaneId::drive : LaneId::pan) ? 1 : 0;
    }
    check (picks == 2, "the Drive and Pan buttons pick modes 9 and 10 and their lanes");
}

SL_TEST ("ui", drivePanDrags)
{
    section ("Modes 9 and 0: 400 seeded drags each: one undo step a change, and nothing but the mode's own lane and a note's ends ever moves");

    for (const int mode : { 9, 10 })
    {
        const auto lane = mode == 9 ? LaneId::drive : LaneId::pan;
        RollRig rig (twoNotes());
        auto& g = rig.gestures();
        g.setMode (mode);
        std::int32_t draw = 0;
        const auto rnd = [&draw, mode] { return core::rand01 (core::hash32 (8600 + mode, draw++)); };
        double clock = 1e6;
        int changed = 0, unchanged = 0, wrongSteps = 0, others = 0, legal = 0;
        for (int i = 0; i < 400; ++i)
        {
            const auto before = rig.doc.current();
            const auto& n = noteOf (rig.doc, rnd() < 0.5 ? 0 : 1);
            rig.doc.setSelection ({ n.id }, n.id);
            g.sync();
            const auto& geo = g.geometry();
            const auto& nodes = model::noteLane (n, lane);
            double x = 0, y = 0;
            const double kind = rnd();
            if (kind < 0.5)
            {
                const auto p = geo.nodeXY (n, lane, (int) (rnd() * (double) nodes.size()));
                x = p.x;
                y = p.y;
            }
            else
            {
                const double t = rnd();
                x = (n.s + n.l * t) * geo.beatWidth();
                y = geo.baseYAt (n, t) - geo.laneHeight() * (kind < 0.8 ? model::evalNodes (nodes, t) : rnd());
            }
            const int steps = rig.steps;
            const bool twice = rnd() < 0.3 && nodes.size() < 60;
            const ui::roll::Mods mods { rnd() < 0.2, false };
            if (twice)
            {
                g.pointerDown (x, y, mods, clock);
                g.pointerUp();
                clock += 90.0;
            }
            const auto middle = rig.doc.current();
            const int stepsMiddle = rig.steps;
            // 7.14 decision 15: a press on a note's end, its start, its first or its last node may change its start and its length
            using ui::roll::SpotKind;
            const auto spot = g.spotAt (x, y, mods);
            const bool onEnd = spot.kind == SpotKind::start || spot.kind == SpotKind::end || (spot.kind == SpotKind::node && spot.id == n.id
                                   && (spot.k == 0 || spot.k + 1 == (int) nodes.size()));
            g.pointerDown (x, y, mods, clock);
            for (int k = (int) (rnd() * 4.0); k > 0; --k)
                g.pointerMove (x += (rnd() - 0.5) * 120.0, y += (rnd() - 0.5) * 60.0, mods);
            g.pointerUp();
            clock += 700.0;
            const auto after = rig.doc.current();
            const bool did = ! model::sameClip (*after, *middle);
            (did ? changed : unchanged) += 1;
            wrongSteps += rig.steps - stepsMiddle != (did ? 1 : 0) || stepsMiddle - steps != (model::sameClip (*middle, *before) ? 0 : 1) ? 1 : 0;
            bool clean = after->notes.size() == before->notes.size();
            for (std::size_t k = 0; clean && k < after->notes.size(); ++k)
            {
                const auto &a = *after->notes[k], &b = *before->notes[k];
                clean = std::abs (a.p - b.p) <= 0 && ((std::abs (a.s - b.s) <= 0 && std::abs (a.l - b.l) <= 0) || (onEnd && a.id == spot.id));
                for (int li = 0; clean && li < core::kNumLanes; ++li)
                    clean = li == core::laneIndex (lane) || model::sameNodes (a.c[static_cast<std::size_t> (li)], b.c[static_cast<std::size_t> (li)]);
            }
            others += clean ? 0 : 1;
            bool inside = true;
            for (const auto& note : after->notes)
                for (const auto& q : model::noteLane (*note, lane))
                    inside = inside && q.v >= 0 && q.v <= 1 && q.t >= 0 && q.t <= 1;
            legal += inside ? 1 : 0;
        }
        check (wrongSteps == 0 && others == 0 && legal == 400 && changed >= 100 && unchanged >= 20,
               fmt ("mode %d: %d drags changed the lane, %d did not; %d with a wrong count of undo steps, %d moved something else", mode, changed, unchanged, wrongSteps, others));
    }
}

SL_TEST ("ui", panSnapsToTheCentre)
{
    section ("A Pan node snaps to the centre within 0.05; Shift is free; several picked nodes move together, free");

    struct Row { double to; bool shift; double want; };
    const Row rows[] = { { 0.53, false, 0.5 }, { 0.46, false, 0.5 }, { 0.56, false, 0.56 }, { 0.44, false, 0.44 }, { 0.53, true, 0.53 }, { 0.02, false, 0.02 } };
    int right = 0;
    for (const auto& row : rows)
        for (const int mode : { 9, 10 })
        {
            const auto lane = mode == 9 ? LaneId::drive : LaneId::pan;
            model::Clip clip = twoNotes();
            model::Note n = *clip.notes[0];
            n.lane (lane) = model::flat (0.8);
            clip.notes[0] = std::make_shared<const model::Note> (n);
            RollRig rig (clip);
            auto& g = rig.gestures();
            g.setMode (mode);
            rig.doc.setSelection ({ "a" }, std::string ("a"));
            g.sync();
            const auto p = g.geometry().nodeXY (n, lane, 1);
            const double dy = (row.to - 0.8) * g.geometry().laneHeight();
            g.pointerDown (p.x, p.y, { row.shift, false }, 1e6);
            g.pointerMove (p.x, p.y - dy * 0.5, { row.shift, false });
            g.pointerMove (p.x, p.y - dy, { row.shift, false });
            g.pointerUp();
            const double got = model::noteLane (noteOf (rig.doc, 0), lane).back().v;
            const double want = mode == 10 ? row.want : row.to;   // Drive never snaps
            const bool ok = std::abs (got - want) < 1e-6;
            right += ok ? 1 : 0;
            if (! ok)
                note (fmt ("mode %d to %.2f%s: got %.4f, wanted %.4f", mode, row.to, row.shift ? " with Shift" : "", got, want));
        }
    check (right == 12, fmt ("%d of 12 drags end where they should", right));

    model::Clip clip = twoNotes();
    model::Note n = *clip.notes[0];
    n.lane (LaneId::pan) = model::flat (0.8);
    clip.notes[0] = std::make_shared<const model::Note> (n);
    RollRig rig (clip);
    auto& g = rig.gestures();
    g.setMode (10);
    g.toggleNodes();
    rig.doc.setSelection ({ "a" }, std::string ("a"));
    std::vector<doc::NodePick> picks (1);
    picks[0].id = "a";
    picks[0].ks = { 0, 1 };
    rig.doc.setNodePicks (picks);
    g.sync();
    const auto p = g.geometry().nodeXY (n, LaneId::pan, 1);
    const double dy = -0.28 * g.geometry().laneHeight();
    g.pointerDown (p.x, p.y, {}, 1e6);
    g.pointerMove (p.x, p.y - dy * 0.5, {});
    g.pointerMove (p.x, p.y - dy, {});
    g.pointerUp();
    const auto& moved = model::noteLane (noteOf (rig.doc, 0), LaneId::pan);
    check (std::abs (moved.front().v - 0.52) < 1e-6 && std::abs (moved.back().v - 0.52) < 1e-6 && rig.steps == 1,
           fmt ("two picked nodes moved from 0.80 to %.4f and %.4f (0.52, no snap)", moved.front().v, moved.back().v));
}

SL_TEST ("ui", drivePanReadouts)
{
    section ("What Drive and Pan show, and what can be typed for them");

    const model::LaneCtx ctx {};
    struct Shown { LaneId lane; double v; const char* text; };
    const Shown shown[] = { { LaneId::drive, 0, "0.0 dB" }, { LaneId::drive, 0.5, "+12.0 dB" }, { LaneId::drive, 1, "+24.0 dB" }, { LaneId::pan, 0, "L 100" },
                            { LaneId::pan, 0.3, "L 40" }, { LaneId::pan, 0.5, "C" }, { LaneId::pan, 0.7, "R 40" }, { LaneId::pan, 1, "R 100" } };
    int right = 0;
    for (const auto& s : shown)
    {
        const auto got = ui::roll::laneText (s.lane, s.v, ctx);
        right += got == s.text ? 1 : 0;
        if (got != s.text)
            note (fmt ("%.2f shows \"%s\", not \"%s\"", s.v, got.c_str(), s.text));
    }
    check (right == 8, fmt ("%d of 8 readouts", right));

    // every place of a fine grid, typed back as it reads
    int same = 0, all = 0;
    for (const auto lane : { LaneId::drive, LaneId::pan })
        for (int i = 0; i <= 240; ++i)
        {
            const auto text = ui::roll::laneText (lane, i / 240.0, ctx);
            const auto back = ui::roll::laneValueFromText (lane, text, ctx);
            ++all;
            same += back.ok && back.text == text ? 1 : 0;
        }
    check (same == all && all == 482, fmt ("%d of %d readouts typed back give the same readout", same, all));

    struct Typed { LaneId lane; const char* text; double v; };
    const Typed typed[] = { { LaneId::drive, "12", 0.5 },      { LaneId::drive, "+6 dB", 0.25 },  { LaneId::drive, "99", 1 },         { LaneId::drive, "-3", 0 },
                            { LaneId::pan, "L 40", 0.3 },      { LaneId::pan, "l40", 0.3 },       { LaneId::pan, "left 40", 0.3 },    { LaneId::pan, "40 L", 0.3 },
                            { LaneId::pan, "-40", 0.3 },       { LaneId::pan, "R 40", 0.7 },      { LaneId::pan, "right 40", 0.7 },   { LaneId::pan, "40", 0.7 },
                            { LaneId::pan, "C", 0.5 },         { LaneId::pan, "centre", 0.5 },    { LaneId::pan, "0", 0.5 },          { LaneId::pan, "left", 0 },
                            { LaneId::pan, "R", 1 },           { LaneId::pan, "R 300", 1 } };
    int taken = 0;
    for (const auto& t : typed)
    {
        const auto got = ui::roll::laneValueFromText (t.lane, t.text, ctx);
        const bool ok = got.ok && std::abs (got.v - t.v) < 1e-9;
        taken += ok ? 1 : 0;
        if (! ok)
            note (fmt ("\"%s\" gives %.4f (%s), not %.4f", t.text, got.v, got.text.c_str(), t.v));
    }
    const bool refused = ! ui::roll::laneValueFromText (LaneId::pan, "loud", ctx).ok && ! ui::roll::laneValueFromText (LaneId::pan, "5 rows", ctx).ok
                      && ! ui::roll::laneValueFromText (LaneId::drive, "much", ctx).ok;
    check (taken == 18 && refused, fmt ("%d of 18 typed values; words that mean nothing are refused", taken));
}

SL_TEST ("ui", drivePanWords)
{
    section ("Modes 9 and 0 on screen: the hints, Try this, and Pan's letters");

    WindowRig r (1100, 680);
    auto& view = r.view();
    r.proc.getDocument().setSelection ({ "a" }, std::string ("a"));
    view.setMode (9);
    r.editor->refreshNow();
    const auto drive = view.getHintText();
    view.setMode (10);
    r.editor->refreshNow();
    const auto pan = view.getHintText();
    check (drive.startsWith ("DRIVE: pull curve = node") && drive.contains ("notes stay put (1 moves them)") && drive.contains ("up to +24 dB on top of the Drive knob"), ("Drive's hint: " + drive).toStdString());
    check (pan.startsWith ("PAN: pull curve = node") && pan.contains ("notes stay put (1 moves them)") && pan.contains ("nodes snap to the centre"), ("Pan's hint: " + pan).toStdString());
    const auto tryDrive = ui::tryThis (9, LaneId::travel, nullptr, {}), tryPan = ui::tryThis (10, LaneId::travel, nullptr, {});
    check (tryDrive.startsWith ("Shapes") && tryDrive.contains ("Decay") && tryPan.startsWith ("Pattern") && tryPan.contains ("1/4"),
           ("Try this: " + tryDrive + " / " + tryPan).toStdString());
}

SL_TEST ("ui", nothingDrivenRules)
{
    section ("When the Shape tab says that nothing is driven: the knob, the notes' Drive lines, and the wheels");

    const auto clipWith = [] (const model::NodeList& nodes, bool pattern)
    {
        model::Clip c = twoNotes();
        model::Note n = *c.notes[1];
        n.lane (LaneId::drive) = nodes;
        if (pattern)
            n.genOf (LaneId::drive) = model::makeGen (model::GenKind::pattern);
        c.notes[1] = std::make_shared<const model::Note> (std::move (n));
        return c;
    };
    const auto flat = clipWith (model::flat (0), false), drawn = clipWith (model::flat (0.2), false), pattern = clipWith (model::flat (0), true);
    core::Inst rest, knob, aimed, away;
    rest.mod1.target = rest.mod2.target = core::kModOff;
    knob = aimed = away = rest;
    knob.shape.driveAmount = 0.5;
    aimed.mod2.target = static_cast<std::int8_t> (core::laneIndex (LaneId::drive));
    away.mod2.target = static_cast<std::int8_t> (core::laneIndex (LaneId::tone));
    const rules::WheelValues up { rules::kWheelsAtRest[0], 0.4 }, down { rules::kWheelsAtRest[0], 0.0 };
    struct Case { const char* what; const core::Inst* inst; const model::Clip* clip; const rules::WheelValues* wheels; bool nothing; };
    const Case cases[] = { { "a new instance", &rest, nullptr, &rules::kWheelsAtRest, true },
                           { "flat lines", &rest, &flat, &rules::kWheelsAtRest, true },
                           { "the knob", &knob, &flat, &rules::kWheelsAtRest, false },
                           { "a drawn line", &rest, &drawn, &rules::kWheelsAtRest, false },
                           { "a pattern", &rest, &pattern, &rules::kWheelsAtRest, false },
                           { "a wheel on Drive, up", &aimed, &flat, &up, false },
                           { "a wheel on Drive, down", &aimed, &flat, &down, true },
                           { "a wheel on Tone, up", &away, &flat, &up, true } };
    int right = 0;
    for (const auto& c : cases)
    {
        const bool ok = rules::nothingDriven (*c.inst, c.clip, *c.wheels) == c.nothing;
        right += ok ? 1 : 0;
        if (! ok)
            note (fmt ("%s: wrong", c.what));
    }
    check (right == 8, fmt ("%d of 8 cases", right));
}
