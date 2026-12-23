// Notes past the clip end (PLUGIN-PLAN 7.11 decision 9): with Hold over the loop end on, a note's end can be dragged or
// typed past the clip end, up to one loop; the part that plays at the clip's start is drawn there as a faint ghost, which
// no press selects. With the switch off the clip end stops the note, as before.
//
// - pastEndDragged: the end dot (and the start dot and a move of a note already held over) on RollGestures;
// - pastEndGhost: the ghost's line against the note's own, one loop earlier; not hit by a press or a box; the roll grows;
// - pastEndInTheEditor: the inspector's Length and Start boxes, the drawn ghost's pixels, Divide of such a note.
// Pictures: m85_past_end_*.

#include <juce_audio_processors/juce_audio_processors.h>

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "RollRig.h"

#include "model/Clip.h"
#include "model/ClipCodec.h"
#include "support/Check.h"
#include "support/TestRegistry.h"
#include "ui/MainView.h"
#include "ui/roll/RollPainter.h"
#include "ui/roll/RollView.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using ui::ThemeId;
    using ui::roll::RollGeometry;

    /** One bar: a note of a beat on beat 3 (with a bent pitch), a whole-bar note, and one that ends exactly at the end. */
    model::Clip clipWith (bool hold)
    {
        model::Clip c = model::newClip (1.0);
        c.tieAcrossLoop = hold;
        model::Note a = model::mkNote (64, 2.0, 1.0, "a");
        a.lane (core::LaneId::pitch) = { model::mkNode (0.0, 0.5), model::mkNode (1.0, 0.75) };
        c.notes = { std::make_shared<const model::Note> (std::move (a)), std::make_shared<const model::Note> (model::mkNote (57, 0.0, 1.0, "b")),
                    std::make_shared<const model::Note> (model::mkNote (52, 3.0, 1.0, "c")) };
        return c;
    }

    model::NotePtr noteIn (const model::Clip& c, const std::string& id)
    {
        for (const auto& n : c.notes)
            if (n->id == id)
                return n;
        return nullptr;
    }

    bool near9 (double a, double b) { return std::abs (a - b) < 1e-9; }

    /** A roll with Auto Slide off, so no slide handle lies on an end dot. */
    struct PastRig : RollRig
    {
        explicit PastRig (const model::Clip& clip) : RollRig (clip)
        {
            g->settings().inst.glideMode = core::GlideMode::off;
            g->sync();
        }
    };

    /** Drags a note's end (or start) dot to a beat, at the dot's own height; every move is a step of the way. */
    void dragEdge (RollRig& rig, const std::string& id, bool end, double toBeat)
    {
        auto& g = rig.gestures();
        g.sync();
        const auto n = noteIn (*rig.doc.current(), id);
        rig.doc.setSelection ({ id }, id);
        const auto dot = end ? g.geometry().endDot (*n) : g.geometry().startDot (*n);
        static double clock = 1000.0;
        g.pointerDown (dot.x, dot.y, {}, clock += 5000.0);
        for (int i = 1; i <= 8; ++i)
            g.pointerMove (dot.x + (toBeat * g.geometry().beatWidth() - dot.x) * i / 8.0, dot.y, {});
        g.pointerUp();
    }
}

SL_TEST ("ui", pastEndDragged)
{
    section ("Past the clip end: a note's end dragged over it with Hold over the loop end on, and stopped there with it off");

    struct Row
    {
        const char* id;
        double to;
        double held, off;   // the length wanted with the switch on and off
    };
    // the clip is 4 beats: a starts on 2, b on 0, c on 3
    const Row rows[] = { { "a", 3.5, 1.5, 1.5 }, { "a", 5.0, 3.0, 2.0 }, { "a", 6.0, 4.0, 2.0 }, { "a", 9.0, 4.0, 2.0 },
                         { "b", 6.0, 4.0, 4.0 }, { "c", 6.5, 3.5, 1.0 }, { "c", 20.0, 4.0, 1.0 } };
    int right = 0, one = 0;
    std::string bad;
    for (const bool hold : { true, false })
        for (const auto& row : rows)
        {
            PastRig rig (clipWith (hold));
            const double l0 = noteIn (*rig.doc.current(), row.id)->l;
            dragEdge (rig, row.id, true, row.to);
            const double l = noteIn (*rig.doc.current(), row.id)->l, want = hold ? row.held : row.off;
            right += near9 (l, want) ? 1 : 0;
            one += rig.steps == (near9 (l0, want) ? 0 : 1) ? 1 : 0;
            if (! near9 (l, want) && bad.empty())
                bad = fmt ("; %s to beat %.1f, hold %d: %.3f, want %.3f", row.id, row.to, (int) hold, l, want);
        }
    const int rowCount = 2 * (int) (sizeof (rows) / sizeof (rows[0]));
    check (right == rowCount && one == rowCount,
           fmt ("on: up to one loop long; off: to the clip end (%d of %d lengths, %d of %d with one undo step or none)%s", right, rowCount, one, rowCount,
                bad.c_str()));

    // a note held over the end: its start moves, the note moves, but never further over, and never longer than the loop
    {
        PastRig rig (clipWith (true));
        dragEdge (rig, "a", true, 5.0);   // 2 .. 5
        dragEdge (rig, "a", false, 0.0);
        const auto longer = noteIn (*rig.doc.current(), "a");
        const bool start = near9 (longer->s, 1.0) && near9 (longer->l, 4.0);
        rig.undo();
        auto& g = rig.gestures();
        g.sync();
        const auto n = noteIn (*rig.doc.current(), "a");
        const double bw = g.geometry().beatWidth(), x = (n->s + 0.5 * n->l) * bw, y = g.geometry().baseYAt (*n, 0.5);
        const auto moveBy = [&] (double beats, double at)
        {
            g.pointerDown (x, y, {}, at);
            g.pointerMove (x + beats * bw, y, {});
            const double s = noteIn (*rig.doc.current(), "a")->s;
            g.pointerMove (x, y, {});
            g.pointerUp();
            return s;
        };
        const double left = moveBy (-0.5, 60000.0), rightward = moveBy (0.5, 70000.0);
        check (start && near9 (left, 1.5) && near9 (rightward, 2.0),
               fmt ("its start dragged to 0 stops one loop before its end (%.2f, %.2f long); moved left it goes along (%.2f), right it stays (%.2f)",
                    longer->s, longer->l, left, rightward));
    }
    // its start dragged to the right stops inside the clip: past the end the note would never play again
    {
        int inside = 0, kept = 0;
        std::string got;
        for (const double to : { 4.0, 4.5, 4.9 })
        {
            PastRig rig (clipWith (true));
            dragEdge (rig, "a", true, 5.0);   // 2 .. 5
            dragEdge (rig, "a", false, to);
            const auto n = noteIn (*rig.doc.current(), "a");
            inside += n->s > 3.0 && n->s < 4.0 && RollGeometry::carriedBeats (*rig.doc.current(), *n) > 0.0 ? 1 : 0;
            kept += near9 (n->s + n->l, 5.0) ? 1 : 0;
            got += fmt (" %.3f", n->s);
        }
        check (inside == 3 && kept == 3, "its start dragged to beats 4, 4.5 and 4.9 of a 4-beat clip stays before the clip end, and its end stays put (starts:" + got + ")");
    }
    {
        PastRig rig (clipWith (true));
        auto& g = rig.gestures();
        rig.doc.setSelection ({ "a" }, std::string ("a"));
        g.sync();
        const auto dot = g.geometry().endDot (*noteIn (*rig.doc.current(), "a"));
        g.pointerDown (dot.x, dot.y, {}, 1000.0);
        g.pointerMove (5.0 * g.geometry().beatWidth(), dot.y, {});
        const std::string said = g.readout() ? g.readout()->text : std::string();
        g.pointerUp();
        check (said.find ("Length 3 beats") == 0 && said.find ("holds over the loop end") != std::string::npos, "the readout says so: \"" + said + "\"");
    }
}

SL_TEST ("ui", pastEndGhost)
{
    section ("Past the clip end: the ghost at the clip's start is the note one loop earlier, and no press finds it");

    PastRig rig (clipWith (true));
    dragEdge (rig, "a", true, 5.5);   // 2 .. 5.5: 1.5 beats over
    rig.doc.setSelection ({}, std::string());
    auto& g = rig.gestures();
    g.sync();
    const auto& geo = g.geometry();
    const auto clip = rig.doc.current();
    const auto n = noteIn (*clip, "a");

    ui::Theme theme (ThemeId::dark);
    ui::roll::PaintState state;
    state.colours = &theme.colours();
    state.geo = &geo;
    state.clip = clip;
    state.roll = rig.doc.rollState();
    state.prepare();
    const ui::roll::RollPainter painter (state);
    const auto line = painter.carriedLine (*n);
    double worst = 0.0;
    for (const auto& p : line)
    {
        const double beat = (double) p.x / geo.beatWidth();
        worst = std::max (worst, std::abs ((double) p.y - geo.baseYAt (*n, (beat + 4.0 - n->s) / n->l)));
    }
    const bool ends = line.size() > 4 && std::abs (line.front().x) < 1e-3f && std::abs ((double) line.back().x - 1.5 * geo.beatWidth()) < 1e-3;
    check (ends && worst < 0.05 && near9 (RollGeometry::carriedBeats (*clip, *n), 1.5),
           fmt ("1.5 beats over the end: the ghost runs from beat 0 to 1.5 on the note's own line, %.4f px off at most", worst));
    check (painter.carriedLine (*noteIn (*clip, "b")).empty() && painter.carriedLine (*noteIn (*clip, "c")).empty(),
           "a note that ends inside the clip, or exactly at its end, has none");

    // presses, boxes: only the note itself is found
    int hits = 0;
    for (const auto& p : line)
        hits += geo.hitNote (*clip, rig.doc.rollState(), (double) p.x, (double) p.y) != nullptr ? 1 : 0;
    const double x = (double) line[line.size() / 2].x, y = (double) line[line.size() / 2].y;
    g.pointerDown (x, y, {}, 90000.0);
    g.pointerUp();
    const bool press = rig.doc.rollState().selected.empty();
    g.pointerDown (x - 30.0, y - 20.0, {}, 95000.0);
    g.pointerMove (x + 30.0, y + 20.0, {});
    g.pointerUp();
    const bool box = rig.doc.rollState().selected.empty();
    check (hits == 0 && press && box, "a press on the ghost, or a box around it, selects nothing");

    // the roll grows to show the end, and the switch off takes ghost and room away
    const double grown = geo.contentWidth();
    model::Clip off = *clip;
    off.tieAcrossLoop = false;
    RollGeometry plain;
    plain.setClip (std::make_shared<const model::Clip> (off));
    check (near9 (grown, std::ceil (5.5 * geo.beatWidth() + 60.0)) && near9 (plain.contentWidth(), std::ceil (4.0 * plain.beatWidth() + 60.0))
               && near9 (RollGeometry::carriedBeats (off, *n), 0.0),
           fmt ("the roll is %.0f px wide, to where the note ends; with the switch off %.0f, to the clip end, and no ghost", grown, plain.contentWidth()));
}

namespace
{
    struct Shown
    {
        StrandLockProcessor proc;
        std::unique_ptr<StrandLockEditor> editor;

        explicit Shown (const model::Clip& clip, ThemeId theme = ThemeId::dark, bool wait = false)
        {
            if (wait)
                proc.waitForSounds();
            auto& s = proc.getUserSettings();
            s.setTheme (theme);
            s.setUiScalePercent (100);
            s.setKeysDefault (false);
            editor = std::make_unique<StrandLockEditor> (proc);
            editor->getView().setFolded (true);
            proc.editClip ("Start", clip);
            roll().setMenusShown (false);
            roll().setScroll (0.0, roll().getGeometry().cy (60.0) - roll().getGeometry().viewHeight() / 2.0);
            proc.getDocument().setSelection ({ "a" }, std::string ("a"));
            editor->refreshNow();
        }

        ~Shown()
        {
            editor.reset();
            proc.getUserSettings().setTheme (state::Theme::dark);
        }

        ui::roll::RollView& roll() { return editor->getView().getRoll(); }
        model::NotePtr note (const char* id) { return noteIn (*proc.getDocument().current(), id); }
    };
}

SL_TEST ("ui", pastEndInTheEditor)
{
    section ("Past the clip end in the editor: typed in the inspector, drawn, and divided");

    for (const bool hold : { true, false })
    {
        Shown e (clipWith (hold));
        auto& insp = e.editor->getView().getInspector();
        insp.getLength().type ("3");
        const double three = e.note ("a")->l;
        insp.getLength().type ("50");
        const double most = e.note ("a")->l;
        insp.getStart().type ("1.4.1");
        const double start = e.note ("a")->s;
        check (near9 (three, hold ? 3.0 : 2.0) && near9 (most, hold ? 4.0 : 2.0) && near9 (start, 2.0),
               fmt ("%s: a length of 3 typed at beat 2 of a 4-beat clip gives %.2f, 50 gives %.2f; typed a beat later the start stays (%.2f)",
                    hold ? "on" : "off", three, most, start));
    }

    Shown e (clipWith (true));
    const auto canvas = e.roll().getCanvasArea();
    const auto shot = [&e] { return e.editor->createComponentSnapshot (e.editor->getLocalBounds(), true, 1.0f, juce::SoftwareImageType()); };
    const auto before = shot();
    e.editor->getView().getInspector().getLength().type ("3");
    e.editor->refreshNow();
    const auto after = shot();
    // the pixels of the first beat, in the rows of the ghost: a's end pitch is 6 semitones above it
    const auto& geo = e.roll().getGeometry();
    const auto origin = e.editor->getLocalPoint (&e.roll(), canvas.getPosition());
    int changed = 0;
    for (int x = 4; x < (int) geo.beatWidth() - 8; ++x)
        for (int row = 66; row <= 71; ++row)
        {
            const int y = (int) (geo.cy ((double) row) - geo.scrollY());
            changed += before.getPixelAt (origin.x + x, origin.y + y) != after.getPixelAt (origin.x + x, origin.y + y) ? 1 : 0;
        }
    check (changed > 0, fmt ("the ghost is drawn in the clip's first beat (%d of the sampled pixels changed)", changed));

    // Divide and Chop: the pieces past the clip end go round to its start, where the note itself sounded, so all of them play
    const auto cutUp = [&e] (const std::function<void()>& cut)
    {
        const auto before = e.proc.getDocument().current();
        cut();
        std::vector<double> at;
        for (const auto& n : e.proc.getDocument().current()->notes)
            if (n->id == "a" || std::none_of (before->notes.begin(), before->notes.end(), [&n] (const auto& o) { return o->id == n->id; }))
                at.push_back (n->s);
        std::sort (at.begin(), at.end());
        return at;
    };
    const auto are = [] (const std::vector<double>& got, const std::vector<double>& want)
    { return got.size() == want.size() && std::equal (got.begin(), got.end(), want.begin(), near9); };

    bool did = false;
    const auto six = cutUp ([&] { did = e.roll().getTools().divide (6); });
    const std::string said = e.editor->getView().getToastText().toStdString();
    check (did && are (six, { 0.0, 0.5, 2.0, 2.5, 3.0, 3.5 }) && said == "Divided into 6 pieces. 2 play at the clip's start, where the note was held over",
           fmt ("a note of 3 beats on beat 2 divided by 6: %d pieces, two of them at beats 0 and 0.5: \"%s\"", (int) six.size(), said.c_str()));
    e.proc.undo();
    e.editor->refreshNow();
    const bool again = e.roll().getTools().divide (2);   // 2 .. 3.5, and one that crosses the end stays: 3.5 .. 5
    bool crosses = false;
    for (const auto& n : e.proc.getDocument().current()->notes)
        crosses = crosses || (near9 (n->s, 3.5) && near9 (n->l, 1.5));
    check (again && crosses && e.editor->getView().getToastText() == "Divided into 2 pieces", "divided by 2, the piece that crosses the end is held over it");
    e.proc.undo();
    e.editor->refreshNow();
    e.roll().getTools().settings().chop.rate = core::RateId::r1_4;
    const auto quarters = cutUp ([&] { e.roll().getTools().chop(); });
    check (are (quarters, { 0.0, 2.0, 3.0 }) && e.editor->getView().getToastText().contains ("1 plays at the clip's start"),
           fmt ("Chop does the same: at 1/4 it makes %d pieces, the third at beat 0", (int) quarters.size()));
}

namespace
{
    juce::Image shootPastEnd (ThemeId theme)
    {
        model::Clip c = clipWith (true);
        model::Note a = *c.notes[0];
        a.l = 3.5;
        a.lane (core::LaneId::amp) = { model::mkNode (0.0, 0.3), model::mkNode (0.4, 1.0), model::mkNode (1.0, 0.5) };
        c.notes[0] = std::make_shared<const model::Note> (std::move (a));
        model::Note low = *c.notes[2];
        low.l = 2.0;
        c.notes[2] = std::make_shared<const model::Note> (std::move (low));
        Shown e (c, theme, true);
        e.roll().zoomBy (2.0, 1.0);
        e.roll().setScroll (0.0, e.roll().getGeometry().cy (62.0) - e.roll().getGeometry().viewHeight() / 2.0);
        e.editor->refreshNow();
        return e.editor->createComponentSnapshot (e.editor->getLocalBounds(), true, 1.0f);
    }
}

SL_SNAPSHOT (m85_past_end_dark)  { return shootPastEnd (ThemeId::dark); }
SL_SNAPSHOT (m85_past_end_light) { return shootPastEnd (ThemeId::light); }
