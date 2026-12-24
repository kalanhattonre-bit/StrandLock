#include "RollPainter.h"

#include "core/JsCompat.h"
#include "core/Music.h"
#include "model/Glides.h"
#include "model/Node.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace sl::ui::roll
{
    namespace
    {
        constexpr double kPi = 3.14159265358979323846;

        /** sl-ui.js SOUND_LANES: the ribbons every note shows, drawn in this order. M8.6: Drive and Pan after them; at their
            defaults both have no area. */
        constexpr core::LaneId kSoundLanes[] = { core::LaneId::amp, core::LaneId::vib, core::LaneId::tone, core::LaneId::formant,
                                                 core::LaneId::hollow, core::LaneId::drive, core::LaneId::pan };

        bool isBlack (int p) noexcept
        {
            const int pc = ((p % 12) + 12) % 12;
            return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
        }

        double clampD (double v, double a, double b) noexcept { return v < a ? a : v > b ? b : v; }

        juce::Point<float> pt (double x, double y) noexcept { return { (float) x, (float) y }; }

        juce::Rectangle<float> rectF (double x, double y, double w, double h) noexcept
        {
            return { (float) x, (float) y, (float) w, (float) h };
        }

        juce::Rectangle<double> around (double x, double y, double r) noexcept
        {
            return { x - r, y - r, 2.0 * r, 2.0 * r };
        }

        /** A square of half-size r turned 45 degrees at (x, y): filled, then a 2 px outline (sl-ui.js diamond). */
        void diamond (juce::Graphics& g, double x, double y, double r, juce::Colour fill, juce::Colour stroke)
        {
            juce::Path p;
            p.addRectangle ((float) -r, (float) -r, (float) (2.0 * r), (float) (2.0 * r));
            p.applyTransform (juce::AffineTransform::rotation ((float) (kPi / 4.0)).translated ((float) x, (float) y));
            g.setColour (fill);
            g.fillPath (p);
            g.setColour (stroke);
            g.strokePath (p, juce::PathStrokeType (2.0f));
        }

        /** The outline of a circle, thickness pixels wide, in the current colour: the path JUCE's software renderer
            fills for Graphics::drawEllipse on a circle, so its pictures are unchanged. Direct2D's own drawEllipse
            skips an ellipse whose area misses the clip even when its outline reaches into it (it tests the area
            alone), so a partial repaint lost the slivers of rings along its edges (run 44200621878: 111 pixels);
            a path is never skipped. */
        void ring (juce::Graphics& g, juce::Rectangle<float> circle, float thickness)
        {
            juce::Path p;
            p.addEllipse (circle.expanded (thickness * 0.5f));
            p.addEllipse (circle.reduced (thickness * 0.5f));
            p.setUsingNonZeroWinding (false);
            g.fillPath (p);
        }

        /** A path stroked in dashes of on and off pixels (canvas setLineDash), in the current colour. */
        void dashed (juce::Graphics& g, const juce::Path& path, float width, float on, float off)
        {
            juce::Path d;
            const float dashes[] = { on, off };
            juce::PathStrokeType (width).createDashedStroke (d, path, dashes, 2);
            g.fillPath (d);
        }

        /** The prototype writes the link emoji after a slide link's start; JUCE's fonts have none, so two links of
            a chain are drawn there instead, about the emoji's size (11 px). baseline as fillText's y. */
        void linkIcon (juce::Graphics& g, double x, double baseline, juce::Colour c)
        {
            juce::Path p;
            p.addRoundedRectangle (-5.2f, -2.1f, 6.6f, 4.2f, 2.1f);
            p.addRoundedRectangle (-1.4f, -2.1f, 6.6f, 4.2f, 2.1f);
            p.applyTransform (juce::AffineTransform::rotation ((float) (-kPi / 4.0)).translated ((float) x + 6.0f, (float) baseline - 5.0f));
            g.setColour (c);
            g.strokePath (p, juce::PathStrokeType (1.4f));
        }

        juce::Rectangle<double> linkIconBounds (double x, double baseline) noexcept
        {
            return { x - 1.0, baseline - 13.0, 16.0, 16.0 };
        }

        /** Where a slide link draws: from the end of its note to the start of the note it slides into. */
        struct LinkLine
        {
            double x1 = 0.0, y1 = 0.0, x2 = 0.0, y2 = 0.0;
        };

        std::optional<LinkLine> linkLine (const PaintState& s, const std::string& id, const model::Glide& g)
        {
            const auto n = s.noteById (id), t = s.noteById (g.toId);
            if (n == nullptr || t == nullptr || s.isHidden (*n) || s.isHidden (*t))
                return std::nullopt;
            const auto& geo = *s.geo;
            const double bw = geo.beatWidth(), rh = geo.rowHeight();
            LinkLine l;
            l.x1 = (n->s + n->l) * bw;
            l.y1 = geo.baseYAt (*n, 1.0);
            l.x2 = t->s * bw;
            l.y2 = geo.cy (t->p) - (model::evalNodes (model::noteLane (*t, core::LaneId::pitch), 0.0) - 0.5) * 24.0 * rh;
            return l;
        }

        /** The slide diamonds show on the primary note in Build and in Pitch mode, unless Freehand is on. */
        bool showsSlideHandles (const PaintState& s)
        {
            const auto lane = s.roll.activeLane();
            return ! s.free && (s.roll.mode == 1 || (lane.has_value() && *lane == core::LaneId::pitch));
        }
    }

    //==============================================================================================
    void PaintState::prepare()
    {
        byId.clear();
        selected.clear();
        if (clip != nullptr)
        {
            byId.reserve (clip->notes.size());
            for (const auto& n : clip->notes)
                byId.emplace (n->id, n);
        }
        for (const auto& id : roll.selected)
            selected.insert (id);
    }

    model::NotePtr PaintState::noteById (const std::string& id) const
    {
        if (id.empty())
            return nullptr;
        const auto it = byId.find (id);
        return it != byId.end() ? it->second : nullptr;
    }

    bool PaintState::isHidden (const model::Note& n) const
    {
        return clip != nullptr && model::pastTheEnd (*clip, n) && ! isSelected (n.id);
    }

    //==============================================================================================
    Tok RollPainter::laneToken (core::LaneId id) noexcept
    {
        switch (id)
        {
            case core::LaneId::pitch:   return Tok::lanePitch;
            case core::LaneId::amp:     return Tok::laneAmp;
            case core::LaneId::vib:     return Tok::laneVib;
            case core::LaneId::tone:    return Tok::laneTone;
            case core::LaneId::formant: return Tok::laneFormant;
            case core::LaneId::hollow:  return Tok::laneHollow;
            case core::LaneId::travel:
            case core::LaneId::heads:
            case core::LaneId::grain:
            case core::LaneId::refresh: return Tok::laneSample;
            case core::LaneId::drive:   return Tok::laneDrive;
            case core::LaneId::pan:     return Tok::lanePan;
        }
        return Tok::acc;
    }

    juce::Colour RollPainter::laneColour (const Palette& p, core::LaneId id) noexcept
    {
        return p[laneToken (id)];
    }

    //==============================================================================================
    // sl-ui.js drawRoll: the rows, then the grid.

    void RollPainter::paintRows (juce::Graphics& g, juce::Rectangle<double> visible) const
    {
        const auto& T = *s.colours;
        const auto& geo = *s.geo;
        const double bw = geo.beatWidth(), rh = geo.rowHeight();
        const double sx = visible.getX(), sy = visible.getY(), W = visible.getWidth(), H = visible.getHeight();
        const double total = s.clip != nullptr ? RollGeometry::totalBeats (*s.clip) : 0.0, Wc = total * bw;
        const int beatsPerBar = s.clip != nullptr ? std::max (1, s.clip->beatsPerBar) : model::kDefaultBeatsPerBar;
        const int key = s.inst.key;
        const bool chromatic = s.inst.scale == 0;

        // rows: the key's root, the notes outside the scale, the black keys, and a line under every row
        const int pTop = geo.pitchAt (sy), pBot = geo.pitchAt (sy + H);
        const double xw = std::max (0.0, std::min (sx + W, Wc) - sx);
        for (int p = pBot; p <= pTop; ++p)
        {
            const double y = (double) (kMaxPitch - p) * rh;
            const bool inS = core::inScale ((double) p, key, (int) s.inst.scale);
            const bool isRoot = ! chromatic && ((p - key) % 12 + 12) % 12 == 0;
            g.setColour (isRoot ? T[Tok::rowRoot] : ! inS ? T[Tok::rowOut] : isBlack (p) ? T[Tok::rowBlack] : T[Tok::row]);
            g.fillRect (rectF (sx, y, xw, rh));
            g.setColour (p % 12 == 0 ? T[Tok::octLine] : T[Tok::rowLine]);
            g.fillRect (rectF (sx, y + rh - 1.0, xw, 1.0));
        }

        // the grid: the Grid's steps (at least 6 px apart), beats and bars, up to the clip's end
        const double yT = (double) (kMaxPitch - pTop) * rh;
        const double yB = std::min ((double) kRows * rh, (double) (kMaxPitch - pBot + 1) * rh);
        double sub = s.snap > 0.0 ? s.snap : 0.25;
        while (sub * bw < 6.0 && sub < 4.0)
            sub *= 2.0;
        const double last = std::min (total, (sx + W) / bw) + 1e-6;
        for (double b = std::max (0.0, std::floor (sx / bw / sub) * sub); b <= last; b += sub)
        {
            const double x = core::jsRound (b * bw);
            const double bars = b / (double) beatsPerBar;
            const bool isBar = std::abs (bars - core::jsRound (bars)) < 1e-6;
            const bool isBeat = std::abs (b - core::jsRound (b)) < 1e-6;
            g.setColour (isBar ? T[Tok::gridBar] : isBeat ? T[Tok::gridBeat] : T[Tok::gridSub]);
            g.fillRect (rectF (x, yT, 1.0, yB - yT));
        }
    }

    std::vector<model::NotePtr> RollPainter::visibleNotes (juce::Rectangle<double> visible) const
    {
        std::vector<std::pair<int, model::NotePtr>> vis;
        if (s.clip == nullptr)
            return {};
        const auto& geo = *s.geo;
        const double bw = geo.beatWidth(), rh = geo.rowHeight(), lh = geo.laneHeight();
        const double sx = visible.getX(), sy = visible.getY(), W = visible.getWidth(), H = visible.getHeight();
        for (const auto& n : s.clip->notes)
        {
            const double x0 = n->s * bw, x1 = (n->s + n->l) * bw;
            if (x1 < sx - 20.0 || x0 > sx + W + 20.0 || s.isHidden (*n))
                continue;
            const NoteGeom& G = geo.geom (*n);
            const double top = geo.cy (n->p) - G.smax * rh - lh - 8.0, bot = geo.cy (n->p) - G.smin * rh + 8.0;
            if (bot < sy || top > sy + H)
                continue;
            // unselected, then selected, then the primary: (selected, primary) in that order
            vis.emplace_back ((s.isSelected (n->id) ? 2 : 0) + (s.isPrimary (n->id) ? 1 : 0), n);
        }
        std::stable_sort (vis.begin(), vis.end(), [] (const auto& a, const auto& b) { return a.first < b.first; });
        std::vector<model::NotePtr> out;
        out.reserve (vis.size());
        for (auto& v : vis)
            out.push_back (std::move (v.second));
        return out;
    }

    //==============================================================================================
    // sl-ui.js drawNote and ribbonPath.

    void RollPainter::paintNote (juce::Graphics& g, const model::Note& n, bool isSel) const
    {
        const auto& T = *s.colours;
        const auto& geo = *s.geo;
        const NoteGeom& G = geo.geom (n);
        const int K = G.K;
        if (K < 2 || (int) G.base.size() != K || (int) G.vib.size() != K)
            return;

        const double bw = geo.beatWidth(), rh = geo.rowHeight(), lh = geo.laneHeight();
        const double x0 = n.s * bw, x1 = (n.s + n.l) * bw, base = geo.cy (n.p);
        const auto X = [x0, x1, K] (int i) { return x0 + (x1 - x0) * (double) i / (double) (K - 1); };
        const auto BY = [&G, base, rh] (int i) { return base - (double) G.base[(std::size_t) i] * rh; };
        const auto AL = s.roll.activeLane();
        const int mode = s.roll.mode;

        // Build: the sound lanes. A lane mode: the others, then its own lane last (Pitch has no ribbon).
        // Sample: the sound lanes, then its lane.
        std::array<core::LaneId, std::size (kSoundLanes) + 1> order {};
        int count = 0;
        for (const auto id : kSoundLanes)
            if (mode == 1 || mode == 8 || ! AL.has_value() || id != *AL)
                order[(std::size_t) count++] = id;
        if (AL.has_value() && mode != 1 && (mode == 8 || *AL != core::LaneId::pitch))
            order[(std::size_t) count++] = *AL;

        // Refresh does nothing while the Sample tab's Refresh is Smooth: its ribbon is dimmed.
        const bool dimRefresh = s.inst.refresh.mode == core::RefreshMode::smooth;
        const float aAct = T.number (Tok::aAct), aActSel = T.number (Tok::aActSel);
        const float aIdle = T.number (Tok::aIdle), aIdleSel = T.number (Tok::aIdleSel);

        juce::Path path;
        path.preallocateSpace (3 * (2 * K + 2));
        for (int o = 0; o < count; ++o)
        {
            const auto id = order[(std::size_t) o];
            const bool act = AL.has_value() && id == *AL;
            const auto& a = geo.laneTable (n, id);
            if ((int) a.size() != K)
                continue;
            const float dim = id == core::LaneId::refresh && dimRefresh ? 0.35f : 1.0f;

            // ribbonPath: along the lane's line, then back along the note's line (Pan: along the middle of the band, its centre,
            // so colour above is right and colour below is left)
            const double baseLine = id == core::LaneId::pan ? 0.5 * lh : 0.0;
            path.clear();
            path.startNewSubPath (pt (X (0), BY (0) - (double) a[0] * lh));
            for (int i = 1; i < K; ++i)
                path.lineTo (pt (X (i), BY (i) - (double) a[(std::size_t) i] * lh));
            for (int i = K - 1; i >= 0; --i)
                path.lineTo (pt (X (i), BY (i) - baseLine));
            path.closeSubPath();

            const float alpha = act ? (isSel ? aActSel : aAct)
                                    : mode == 1 ? (isSel ? aIdleSel : aIdle) : aIdle * (mode == 8 ? 0.45f : 0.7f);
            const auto colour = laneColour (T, id);
            g.setColour (colour.withAlpha (dim * alpha));
            g.fillPath (path);

            if (act)
            {
                path.clear();
                path.startNewSubPath (pt (X (0), BY (0) - (double) a[0] * lh));
                for (int i = 1; i < K; ++i)
                    path.lineTo (pt (X (i), BY (i) - (double) a[(std::size_t) i] * lh));
                g.setColour (colour.withAlpha (dim * (isSel ? 1.0f : 0.65f)));
                g.strokePath (path, juce::PathStrokeType (1.6f));
            }
        }

        // Travel (the speed kind): the middle line is "stopped". Pan: it is the centre
        const bool travelLine = AL.has_value() && *AL == core::LaneId::travel && n.sample.travel != model::TravelKind::path;
        const bool panLine = AL.has_value() && *AL == core::LaneId::pan;
        if (isSel && (travelLine || panLine))
        {
            path.clear();
            path.startNewSubPath (pt (X (0), BY (0) - 0.5 * lh));
            for (int i = 1; i < K; ++i)
                path.lineTo (pt (X (i), BY (i) - 0.5 * lh));
            g.setColour (laneColour (T, *AL).withAlpha (panLine ? 0.9f : 0.7f));
            dashed (g, path, 1.0f, 3.0f, 3.0f);
        }

        // the note line: pitch and slide, the vibrato drawn as a real squiggle
        path.clear();
        path.startNewSubPath (pt (X (0), BY (0) - (double) G.vib[0] * rh));
        for (int i = 1; i < K; ++i)
            path.lineTo (pt (X (i), BY (i) - (double) G.vib[(std::size_t) i] * rh));
        const auto lineColour = isSel ? T[Tok::noteLineSel] : T[Tok::noteLine];
        g.setColour (lineColour);
        g.strokePath (path, juce::PathStrokeType (isSel ? 3.2f : 2.4f));

        // the start dot (a ring) and the end dot
        const double ys = BY (0) - (double) G.vib[0] * rh;
        const double ye = BY (K - 1) - (double) G.vib[(std::size_t) (K - 1)] * rh;
        const auto start = around (x0 + 3.0, ys, isSel ? 6.0 : 4.5).toFloat();
        g.setColour (T[Tok::dotFill]);
        g.fillEllipse (start);
        g.setColour (T[Tok::startRing]);
        ring (g, start, 2.2f);
        const auto end = around (x1 - 3.0, ye, isSel ? 6.0 : 4.0).toFloat();
        g.setColour (lineColour);
        g.fillEllipse (end);
        g.setColour (T[Tok::dotFill]);
        ring (g, end, 2.0f);

        // sl-ui.js runNoteDecorators: the note's decorations right after it (M6)
        paintDecorations (g, n, isSel);
    }

    //==============================================================================================
    // sl-ui-panels.js decorate (M6, plan 7.8 decision 5).

    RollPainter::Decorations RollPainter::decorations (const model::Note& n, bool sel) const
    {
        Decorations out;
        if (s.geo == nullptr)
            return out;
        const auto& geo = *s.geo;
        const auto& I = s.inst;
        const int mode = s.roll.mode;
        const double bw = geo.beatWidth(), rh = geo.rowHeight();
        const double x0 = n.s * bw, x1 = (n.s + n.l) * bw, W = x1 - x0;
        out.thumbAlpha = thumbAlpha (mode, sel);
        out.strength = chevronStrength (mode, sel);

        if (W >= kDecorMinWidth && s.decor != nullptr)
        {
            const int N = simPoints (W);
            const auto& G = geo.geom (n);
            const auto& e = s.decor->entry (n, I, geo.getBpm(), geo.laneTable (n, core::LaneId::travel), geo.laneTable (n, core::LaneId::pitch),
                                            N, G.res);
            const auto& sim = e.sim;

            // U7: what this note plays, faint, just above its line, in the waveform strip's colour
            if ((int) e.amps.size() == N)
            {
                const double h = std::max (6.0, rh * 1.1), cw = W / (double) N;
                for (int i = 0; i < N; ++i)
                {
                    const double a = (double) e.amps[(std::size_t) i];
                    if (! (a > 0.015))
                        continue;
                    const double yc = geo.baseYAt (n, ((double) i + 0.5) / (double) N) - 3.0 - h / 2.0, hh = std::max (1.0, a * h);
                    out.columns.push_back (rectF (x0 + (double) i * cw, yc - hh / 2.0, std::max (1.0, cw - 0.7), hh));
                }
            }

            // H4: chevrons for the way and the speed, just under the line
            if ((int) sim.pos.size() == N + 1)
            {
                const auto motion = n.sample.motion.value_or (I.motion);
                const auto& heads = geo.laneTable (n, core::LaneId::heads);
                double x = x0 + 10.0;
                while (x < x1 - 7.0)
                {
                    const double t = (x - x0) / W;
                    const auto i = (std::size_t) std::min ((double) N, core::jsRound (t * (double) N));
                    const double y = geo.baseYAt (n, t) + 6.5;
                    if (std::isnan (sim.pos[i]))   // silent from here (At the end: Stop)
                    {
                        out.stops.push_back (rectF (x - 2.5, y - 2.5, 5.0, 5.0));
                        break;
                    }
                    const int d = sim.dir[i];
                    const double sp = (double) sim.sp[i];
                    if (d == 0 || sp < 0.02)   // standing still
                    {
                        out.stops.push_back (rectF (x - 2.6, y - 3.0, 1.6, 6.0));
                        out.stops.push_back (rectF (x + 1.0, y - 3.0, 1.6, 6.0));
                        x += 24.0;
                        continue;
                    }
                    out.chevrons.push_back ({ x, y, d, 1.0 });
                    if (sp >= 2.5)
                        out.chevrons.push_back ({ x + 3.6 * (double) d, y, d, 1.0 });
                    if (motion == core::Motion::mirror && I.heads + (tabAt (heads, t) - 0.5) * 14.0 + (I.macros[2] - 0.5) * 14.0 >= 1.5)
                        out.mirrors.push_back ({ x, y + 6.0, -d, 0.75 });
                    x += clampD (14.0 / std::sqrt (sp), 6.0, 40.0);
                }
                for (int i = 1; i <= N; ++i)   // Scatter's jumps
                    if (sim.jump[(std::size_t) i] != 0)
                    {
                        const double t = (double) i / (double) N, y = geo.baseYAt (n, t) + 6.5;
                        out.jumps.push_back (rectF (x0 + t * W - 0.6, y - 4.5, 1.2, 9.0));
                    }
            }
        }

        // S7: a dot on notes with settings of their own
        if (hasOwnSettings (n))
            out.ownDot = around (x0 + 3.0, geo.baseYAt (n, 0.0) - 11.0, 3.2).toFloat();

        // a slide whose target starts well inside its source: the engine cuts the source short there
        if (! n.glideTo.empty())
            if (const auto m = s.noteById (n.glideTo); m != nullptr && n.l > 0.0 && slideWarns (n, *m))
                out.warning = juce::Point<double> (m->s * bw, geo.baseYAt (n, (m->s - n.s) / n.l));
        return out;
    }

    void RollPainter::paintDecorations (juce::Graphics& g, const model::Note& n, bool sel) const
    {
        const auto& T = *s.colours;
        const auto d = decorations (n, sel);
        const auto col = T[Tok::laneSample];

        if (! d.columns.empty())
        {
            juce::RectangleList<float> columns;
            for (const auto& r : d.columns)
                columns.addWithoutMerging (r);
            g.setColour (T[Tok::wave].withMultipliedAlpha (d.thumbAlpha));
            g.fillRectList (columns);
        }

        // the chevrons: 1.4 px, round ends and joins (each one a path, so Direct2D clips them as the software renderer does)
        const auto chevrons = [] (const std::vector<Decorations::Chevron>& list)
        {
            juce::Path p;
            for (const auto& c : list)
            {
                const double dx = 1.7 * (double) c.dir * c.scale, dy = 3.0 * c.scale;
                p.startNewSubPath (pt (c.x - dx, c.y - dy));
                p.lineTo (pt (c.x + dx, c.y));
                p.lineTo (pt (c.x - dx, c.y + dy));
            }
            return p;
        };
        const juce::PathStrokeType stroke (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
        if (! d.stops.empty())
        {
            juce::RectangleList<float> stops;
            for (const auto& r : d.stops)
                stops.addWithoutMerging (r);
            g.setColour (col.withMultipliedAlpha (d.strength));
            g.fillRectList (stops);
        }
        if (! d.chevrons.empty())
        {
            g.setColour (col.withMultipliedAlpha (d.strength));
            g.strokePath (chevrons (d.chevrons), stroke);
        }
        if (! d.mirrors.empty())
        {
            g.setColour (col.withMultipliedAlpha (d.strength * 0.5f));
            g.strokePath (chevrons (d.mirrors), stroke);
        }
        if (! d.jumps.empty())
        {
            juce::RectangleList<float> jumps;
            for (const auto& r : d.jumps)
                jumps.addWithoutMerging (r);
            g.setColour (col.withMultipliedAlpha (d.strength * 0.85f));
            g.fillRectList (jumps);
        }

        if (d.ownDot)
        {
            g.setColour (col);
            g.fillEllipse (*d.ownDot);
            g.setColour (T[Tok::dotFill]);
            ring (g, *d.ownDot, 1.2f);
        }

        if (d.warning)
        {
            const double x = d.warning->x, y = d.warning->y;
            const auto warn = T[Tok::warn];
            juce::Path line;
            line.startNewSubPath (pt (x, y - 8.0));
            line.lineTo (pt (x, y + 8.0));
            g.setColour (warn);
            dashed (g, line, 1.5f, 2.0f, 2.0f);
            juce::Path tri;
            tri.addTriangle (pt (x, y - 22.0), pt (x + 6.5, y - 11.0), pt (x - 6.5, y - 11.0));
            g.fillPath (tri);
            // "!" in bold 9 px, the page's colour, centred on x with its baseline 12.5 px above the line
            juce::GlyphArrangement mark;
            mark.addLineOfText (Theme::px (9.0f, true), "!", 0.0f, 0.0f);
            const auto box = mark.getBoundingBox (0, -1, true);
            g.setColour (T[Tok::bg]);
            mark.draw (g, juce::AffineTransform::translation ((float) x - box.getCentreX(), (float) (y - 12.5)));
        }
    }

    juce::Rectangle<double> RollPainter::noteBoundsIn (const RollGeometry& geo, const model::Note& n)
    {
        // The ribbons rise up to a lane band above the note's base line (the line without the vibrato); the line
        // itself is the base plus the squiggle (smin .. smax); the dots sit on the line at both ends. The decorations
        // (M6): the thumbnail, the own-settings dot and the slide warning stay inside the lane band above the line
        // (at most 3 + 1.1 rows, 15 px and 22 px above it, the band 2.6 rows plus the padding); the chevrons and marks
        // reach 15.5 px under the line (decorPad).
        const NoteGeom& G = geo.geom (n);
        double hiBase = -std::numeric_limits<double>::infinity(), loBase = std::numeric_limits<double>::infinity();
        for (const float b : G.base)
        {
            hiBase = std::max (hiBase, (double) b);
            loBase = std::min (loBase, (double) b);
        }
        const double rh = geo.rowHeight(), bw = geo.beatWidth(), cy = geo.cy (n.p);
        const double top = cy - std::max (hiBase * rh + geo.laneHeight(), G.smax * rh) - notePad;
        const double bottom = cy - std::min (loBase, G.smin) * rh + decorPad;
        const double left = n.s * bw - notePad, right = (n.s + n.l) * bw + notePad;
        if (! std::isfinite (top) || ! std::isfinite (bottom) || ! std::isfinite (left) || ! std::isfinite (right))
            return {};
        return { left, top, right - left, bottom - top };
    }

    //==============================================================================================
    // What is drawn over the notes.

    void RollPainter::paintOverlay (juce::Graphics& g) const
    {
        paintCarried (g);
        paintLiveTag (g);
        paintPanMarks (g);
        paintLinks (g);
        paintHandles (g);
        paintHover (g);
        paintDivide (g);
        paintGhost (g);
        paintBox (g);
    }

    //==============================================================================================
    // M8.5: a note held over the clip end, and the cuts of the open Divide preview.

    std::vector<juce::Point<float>> RollPainter::carriedLine (const model::Note& n) const
    {
        std::vector<juce::Point<float>> out;
        const double beats = s.clip != nullptr ? RollGeometry::carriedBeats (*s.clip, n) : 0.0;
        if (! (beats > 0.0))
            return out;
        const auto& geo = *s.geo;
        const NoteGeom& G = geo.geom (n);
        const int K = G.K;
        if (K < 2 || (int) G.base.size() != K || (int) G.vib.size() != K)
            return out;
        // the note's own line, one loop earlier: from the clip end's place in the note to where the note stops
        const double bw = geo.beatWidth(), rh = geo.rowHeight(), base = geo.cy (n.p);
        const double from = RollGeometry::totalBeats (*s.clip) - n.s, to = from + beats;
        const auto at = [&] (double b)
        {
            const double f = clampD (b / n.l, 0.0, 1.0) * (double) (K - 1);
            const auto i = (std::size_t) std::min ((double) (K - 2), std::floor (f));
            const double w = f - (double) i;
            const double semis = (1.0 - w) * ((double) G.base[i] + (double) G.vib[i]) + w * ((double) G.base[i + 1] + (double) G.vib[i + 1]);
            return pt ((b - from) * bw, base - semis * rh);
        };
        out.push_back (at (from));
        for (int i = 0; i < K; ++i)
            if (const double b = n.l * (double) i / (double) (K - 1); b > from && b < to)
                out.push_back (at (b));
        out.push_back (at (to));
        return out;
    }

    void RollPainter::paintCarried (juce::Graphics& g) const
    {
        if (s.clip == nullptr || s.geo == nullptr || ! RollGeometry::holdsOver (*s.clip))
            return;
        for (const auto& n : s.clip->notes)
        {
            const auto line = carriedLine (*n);
            if (line.size() < 2)
                continue;
            juce::Path path;
            path.startNewSubPath (line.front());
            for (std::size_t i = 1; i < line.size(); ++i)
                path.lineTo (line[i]);
            const bool sel = s.isSelected (n->id);
            g.setColour ((*s.colours)[sel ? Tok::noteLineSel : Tok::noteLine].withAlpha (sel ? 0.45f : 0.32f));
            g.strokePath (path, juce::PathStrokeType (2.4f));
            ring (g, around ((double) line.back().x, (double) line.back().y, 3.5).toFloat(), 1.5f);   // where the note stops
        }
    }

    std::vector<double> RollPainter::divideCuts (const model::Note& n) const
    {
        std::vector<double> out;
        if (s.divide < 2 || s.geo == nullptr)
            return out;
        const double bw = s.geo->beatWidth(), gap = n.l * bw / (double) s.divide;
        const int every = gap >= 3.0 ? 1 : (int) std::min ((double) s.divide, std::ceil (3.0 / std::max (1e-6, gap)));
        for (int k = every; k < s.divide; k += every)
            out.push_back ((n.s + n.l * (double) k / (double) s.divide) * bw);
        return out;
    }

    void RollPainter::paintDivide (juce::Graphics& g) const
    {
        if (s.divide < 2 || s.clip == nullptr || s.geo == nullptr)
            return;
        const auto& geo = *s.geo;
        g.setColour ((*s.colours)[Tok::ghost].withAlpha (0.95f));
        for (const auto& n : s.clip->notes)
        {
            if (! s.isSelected (n->id))
                continue;
            const auto cuts = divideCuts (*n);
            const float width = cuts.size() > 1 && cuts[1] - cuts[0] < 6.0 ? 1.0f : 1.6f;
            juce::Path lines;
            for (const double x : cuts)
            {
                const double y = geo.baseYAt (*n, (x / geo.beatWidth() - n->s) / n->l), reach = std::max (9.0, geo.rowHeight() * 0.8);
                lines.startNewSubPath (pt (x, y - reach));
                lines.lineTo (pt (x, y + reach));
            }
            if (! cuts.empty())
                g.strokePath (lines, juce::PathStrokeType (width));
        }
    }

    std::optional<juce::Rectangle<double>> RollPainter::liveTag() const
    {
        const auto n = s.noteById (s.liveTemplate);
        if (n == nullptr || s.geo == nullptr || s.isHidden (*n))
            return std::nullopt;
        // clear of the start dot and the own-settings dot (3 px right, 11 px up), and off the line
        return juce::Rectangle<double> (n->s * s.geo->beatWidth() + 9.0, s.geo->baseYAt (*n, 0.0) - 20.0, 26.0, 12.0);
    }

    void RollPainter::paintLiveTag (juce::Graphics& g) const
    {
        const auto box = liveTag();
        if (! box)
            return;
        const auto& T = *s.colours;
        g.setColour (T[Tok::acc]);
        g.fillRoundedRectangle (box->toFloat(), 3.0f);
        g.setColour (T[Tok::onacc]);
        g.setFont (Theme::px (9.0f, true));
        g.drawText ("LIVE", box->toFloat(), juce::Justification::centred, false);
    }

    // M8.6: which side is which, beside the primary note's Pan band.

    std::optional<RollPainter::PanMarks> RollPainter::panMarks() const
    {
        if (s.geo == nullptr || s.roll.activeLane() != core::LaneId::pan || s.geo->rowHeight() < 12.0)
            return std::nullopt;
        const auto n = s.noteById (s.roll.primary);
        if (n == nullptr)
            return std::nullopt;
        const auto& geo = *s.geo;
        const NoteGeom& G = geo.geom (*n);
        if (G.K < 2 || (int) G.base.size() != G.K)
            return std::nullopt;
        const double x = (n->s + n->l) * geo.beatWidth() + 9.0;
        const double line = geo.cy (n->p) - (double) G.base.back() * geo.rowHeight();
        const auto box = [x] (double y) { return juce::Rectangle<double> (x - 6.0, y - 6.0, 12.0, 12.0); };
        return PanMarks { box (line - geo.laneHeight() + 3.0), box (line - 4.0) };
    }

    void RollPainter::paintPanMarks (juce::Graphics& g) const
    {
        const auto marks = panMarks();
        if (! marks)
            return;
        g.setColour (laneColour (*s.colours, core::LaneId::pan));
        g.setFont (Theme::px (9.0f, true));
        g.drawText ("R", marks->right.toFloat(), juce::Justification::centred, false);
        g.drawText ("L", marks->left.toFloat(), juce::Justification::centred, false);
    }

    void RollPainter::paintLinks (juce::Graphics& g) const
    {
        // sl-ui.js drawLinks: a dashed line from the end of a linked note to the start of the note it slides into
        if (s.clip == nullptr)
            return;
        const auto colour = (*s.colours)[Tok::link];
        const float dashes[] = { 4.0f, 4.0f };
        for (const auto& [id, glide] : s.geo->glideMap())
        {
            if (! glide.linked)
                continue;
            const auto l = linkLine (s, id, glide);
            if (! l)
                continue;
            g.setColour (colour);
            g.drawDashedLine (juce::Line<float> (pt (l->x1, l->y1), pt (l->x2, l->y2)), dashes, 2, 1.5f);
            linkIcon (g, l->x1 + 3.0, l->y1 - 4.0, colour);
        }
    }

    void RollPainter::paintHandles (juce::Graphics& g) const
    {
        // sl-ui.js drawHandles, with T1's bigger dots
        if (s.clip == nullptr)
            return;
        const auto P = s.noteById (s.roll.primary);
        if (P != nullptr && showsSlideHandles (s))
            paintSlideHandles (g, *P, 1.0f);

        const auto AL = s.roll.activeLane();
        if (! AL.has_value())
            return;
        for (const auto& n : RollGeometry::handleNotes (*s.clip, s.roll))
            paintNodes (g, *n, *AL, 1.0f);

        // the primary note's segment diamonds; none while the Nodes switch has nodes picked (a press there drags the
        // picked nodes)
        if (P != nullptr && ! s.free && ! (s.nodes && ! s.roll.picks.empty()))
            paintSegments (g, *P, *AL, 1.0f);
    }

    void RollPainter::paintSlideHandles (juce::Graphics& g, const model::Note& n, float strength) const
    {
        const auto& T = *s.colours;
        if (const auto gh = s.geo->glideHandles (n))
        {
            const auto link = T[Tok::link].withMultipliedAlpha (strength);
            diamond (g, gh->start.x, gh->start.y, 5.0, link, link);
            diamond (g, gh->mid.x, gh->mid.y, 5.0, T[Tok::dotFill].withMultipliedAlpha (strength), link);
        }
    }

    void RollPainter::paintNodes (juce::Graphics& g, const model::Note& n, core::LaneId lane, float strength) const
    {
        const auto& T = *s.colours;
        const auto& geo = *s.geo;
        const auto col = laneColour (T, lane).withMultipliedAlpha (strength);
        const auto& nd = model::noteLane (n, lane);
        const int count = (int) nd.size();
        if (count == 0)
            return;
        // the nodes joined by a dashed line
        juce::Path line;
        for (int k = 0; k < count; ++k)
        {
            const auto q = geo.nodeXY (n, lane, k);
            if (k == 0)
                line.startNewSubPath (pt (q.x, q.y));
            else
                line.lineTo (pt (q.x, q.y));
        }
        g.setColour (col.withMultipliedAlpha (0.9f));
        dashed (g, line, 1.0f, 3.0f, 3.0f);

        // crowded nodes (a Squiggle on a short note): small dots, and below 6 px apart only the ends (nodeShown, which the
        // mouse asks too); the selected node and the picked ones are bigger, with a ring in node-sel
        const auto* ks = s.roll.picksOf (n.id);
        const double gap = count > 1 ? (n.l * geo.beatWidth()) / (double) (count - 1) : 99.0;
        const bool crowded = gap < 16.0;
        const auto& act = s.roll.activeNode;
        for (int k = 0; k < count; ++k)
        {
            if (! nodeShown (geo, n, lane, k, s.roll))
                continue;
            const bool chosen = (ks != nullptr && ks->has (k)) || (act.has_value() && act->id == n.id && act->k == k && act->lane == lane);
            const auto q = geo.nodeXY (n, lane, k);
            const auto dot = around (q.x, q.y, chosen ? 8.0 : crowded ? 3.5 : 6.5).toFloat();
            g.setColour (col);
            g.fillEllipse (dot);
            g.setColour ((chosen ? T[Tok::nodeSel] : T[Tok::handleRing]).withMultipliedAlpha (strength));
            ring (g, dot, chosen ? 2.5f : crowded ? 1.0f : 2.0f);
        }
    }

    void RollPainter::paintSegments (juce::Graphics& g, const model::Note& n, core::LaneId lane, float strength) const
    {
        // the segment diamonds (filled when the segment is bent)
        const auto& T = *s.colours;
        const auto col = laneColour (T, lane).withMultipliedAlpha (strength);
        const auto& nd = model::noteLane (n, lane);
        for (int k = 0; k + 1 < (int) nd.size(); ++k)
        {
            const auto xy = segmentDiamond (*s.geo, n, lane, k);
            if (! xy)
                continue;
            const auto& q = nd[(std::size_t) k];
            const bool bent = q.shape == model::NodeShape::bend && std::abs (q.bend) > 1e-3;
            diamond (g, xy->x, xy->y, 3.6, bent ? col : T[Tok::dotFill].withMultipliedAlpha (strength), col);
        }
    }

    void RollPainter::paintHover (juce::Graphics& g) const
    {
        const auto& h = s.hover;
        if (h.id.empty() || h.kind == SpotKind::paint || s.geo == nullptr || s.clip == nullptr)
            return;
        const auto n = s.noteById (h.id);
        if (n == nullptr || s.isHidden (*n))
            return;
        const auto& T = *s.colours;
        const auto& geo = *s.geo;
        const auto AL = s.roll.activeLane();
        const bool sel = s.isSelected (h.id), primary = s.isPrimary (h.id);
        constexpr float faint = 0.6f;

        // the line of a note that is not selected yet, half way to how a selected one looks
        const NoteGeom& G = geo.geom (*n);
        if (! sel && G.K > 1 && (int) G.base.size() == G.K)
        {
            const double x0 = n->s * geo.beatWidth(), w = n->l * geo.beatWidth();
            juce::Path line;
            for (int i = 0; i < G.K; ++i)
            {
                const auto p = pt (x0 + w * (double) i / (double) (G.K - 1),
                                   geo.cy (n->p) - ((double) G.base[(std::size_t) i] + (double) G.vib[(std::size_t) i]) * geo.rowHeight());
                if (i == 0)
                    line.startNewSubPath (p);
                else
                    line.lineTo (p);
            }
            g.setColour (T[Tok::noteLineSel].withMultipliedAlpha (0.55f));
            g.strokePath (line, juce::PathStrokeType (3.2f));
        }

        if (h.handles)
        {
            const bool nodesShow = primary || (sel && s.roll.selected.size() <= 16);
            if (AL && ! nodesShow)
                paintNodes (g, *n, *AL, faint);
            if (AL && ! primary && ! (s.nodes && ! s.roll.picks.empty()))
                paintSegments (g, *n, *AL, faint);
            if (! primary && (s.roll.mode == 1 || AL == core::LaneId::pitch))
                paintSlideHandles (g, *n, faint);
        }

        // the ends, as big as a selected note's, in every mode
        if (h.handles && ! h.box && ! h.link)
        {
            const auto a = geo.startDot (*n), b = geo.endDot (*n);
            const auto start = around (a.x, a.y, 6.0).toFloat(), end = around (b.x, b.y, 6.0).toFloat();
            g.setColour (T[Tok::dotFill]);
            g.fillEllipse (start);
            g.setColour (T[Tok::startRing]);
            ring (g, start, 2.2f);
            g.setColour (T[Tok::noteLineSel]);
            g.fillEllipse (end);
            g.setColour (T[Tok::dotFill]);
            ring (g, end, 2.0f);
        }

        // what a press takes
        g.setColour (T[Tok::acc]);
        if (h.isHandle())
            ring (g, around (h.at.x, h.at.y, 10.0).toFloat(), 2.0f);
        else if (h.kind == SpotKind::start || h.kind == SpotKind::end)
        {
            const auto dot = h.kind == SpotKind::start ? geo.startDot (*n) : geo.endDot (*n);
            ring (g, around (dot.x, dot.y, 9.0).toFloat(), 2.0f);
        }
        else if (h.kind == SpotKind::curve && AL)
        {
            const auto dot = around (h.at.x, h.at.y, 6.5).toFloat();
            g.setColour (laneColour (T, *AL).withMultipliedAlpha (0.55f));
            g.fillEllipse (dot);
            g.setColour (T[Tok::acc]);
            ring (g, dot, 1.5f);
        }
    }

    std::vector<juce::Rectangle<double>> RollPainter::hoverBounds (juce::Rectangle<double> visible, bool whole) const
    {
        std::vector<juce::Rectangle<double>> out;
        if (! s.readout && s.tip)
            if (const auto box = readoutBox (visible))
                out.push_back (box->translated (visible.getX(), visible.getY()).expanded (2.0));
        const auto& h = s.hover;
        if (h.id.empty() || s.geo == nullptr || s.clip == nullptr)
            return out;
        const auto n = s.noteById (h.id);
        if (n == nullptr)
            return out;
        if (whole)
            out.push_back (noteBounds (*n).expanded (4.0));
        else if (h.isHandle() || h.kind == SpotKind::curve)
            out.push_back (around (h.at.x, h.at.y, 13.0));
        else if (h.kind == SpotKind::start || h.kind == SpotKind::end)
        {
            const auto dot = h.kind == SpotKind::start ? s.geo->startDot (*n) : s.geo->endDot (*n);
            out.push_back (around (dot.x, dot.y, 13.0));
        }
        return out;
    }

    std::vector<RollPainter::GhostLink> RollPainter::ghostLinks() const
    {
        // sl-ui-panels.js decorate: for each note of the clip whose ghost note slides elsewhere, from where the note ends
        // now (its own line, without the ghost's slide) to the start of the note the ghost slides it into; or, when the
        // ghost slides it nowhere, a cross half way to the note it slides into now
        std::vector<GhostLink> out;
        if (s.ghost == nullptr || s.clip == nullptr || s.geo == nullptr)
            return out;
        std::unordered_map<std::string, const model::Note*> ghostById;
        ghostById.reserve (s.ghost->notes.size());
        for (const auto& q : s.ghost->notes)
            ghostById.emplace (q->id, q.get());
        const auto& geo = *s.geo;
        const double bw = geo.beatWidth(), rh = geo.rowHeight();
        for (const auto& n : s.clip->notes)
        {
            const auto it = ghostById.find (n->id);
            if (it == ghostById.end() || it->second->glideTo == n->glideTo)
                continue;
            const model::Note& gn = *it->second;
            GhostLink l;
            l.x1 = (n->s + n->l) * bw;
            l.y1 = geo.baseYAt (*n, 1.0);
            const auto tg = gn.glideTo.empty() ? ghostById.end() : ghostById.find (gn.glideTo);
            if (tg != ghostById.end())
            {
                const model::Note& t = *tg->second;
                l.x2 = t.s * bw;
                l.y2 = geo.cy (t.p) - (model::evalNodes (model::noteLane (t, core::LaneId::pitch), 0.0) - 0.5) * 24.0 * rh;
                out.push_back (l);
            }
            else if (! n->glideTo.empty())
            {
                if (const auto m = s.noteById (n->glideTo); m != nullptr && ! s.isHidden (*m))
                {
                    l.x2 = m->s * bw;
                    l.y2 = geo.cy (m->p);
                    l.removed = true;
                    out.push_back (l);
                }
            }
        }
        return out;
    }

    void RollPainter::paintGhost (juce::Graphics& g) const
    {
        // sl-ui.js drawGhost: the notes of the preview that differ from the clip, dashed
        if (s.ghost == nullptr || s.ghostGeo == nullptr)
            return;

        // its slide links first (sl-ui-panels.js decorate, the Connect and Disconnect previews): dashed in the ghost
        // colour with a dot where the slide would land, or a cross on a link the preview takes away
        g.setColour ((*s.colours)[Tok::ghost].withAlpha (0.9f));
        for (const auto& l : ghostLinks())
        {
            if (l.removed)
            {
                const double xm = (l.x1 + l.x2) / 2.0, ym = (l.y1 + l.y2) / 2.0;
                juce::Path cross;
                cross.startNewSubPath (pt (xm - 4.0, ym - 4.0));
                cross.lineTo (pt (xm + 4.0, ym + 4.0));
                cross.startNewSubPath (pt (xm + 4.0, ym - 4.0));
                cross.lineTo (pt (xm - 4.0, ym + 4.0));
                g.strokePath (cross, juce::PathStrokeType (1.6f, juce::PathStrokeType::mitered, juce::PathStrokeType::rounded));
                continue;
            }
            juce::Path line;
            line.startNewSubPath (pt (l.x1, l.y1));
            line.lineTo (pt (l.x2, l.y2));
            dashed (g, line, 1.6f, 5.0f, 4.0f);
            g.fillEllipse (around (l.x2, l.y2, 3.0).toFloat());
        }

        const auto& gg = *s.ghostGeo;
        const double bw = gg.beatWidth(), rh = gg.rowHeight(), lh = gg.laneHeight();
        const auto AL = s.roll.activeLane();
        g.setColour ((*s.colours)[Tok::ghost].withAlpha (0.75f));
        for (const auto& n : s.ghost->notes)
        {
            if (s.noteById (n->id) == n)
                continue;   // the same note: unchanged
            const NoteGeom& G = gg.geom (*n);
            const int K = G.K;
            if (K < 2 || (int) G.base.size() != K || (int) G.vib.size() != K)
                continue;
            const double x0 = n->s * bw, x1 = (n->s + n->l) * bw, base = gg.cy (n->p);
            const auto X = [x0, x1, K] (int i) { return x0 + (x1 - x0) * (double) i / (double) (K - 1); };
            juce::Path path;
            if (AL.has_value() && *AL != core::LaneId::pitch)
            {
                const auto& a = gg.laneTable (*n, *AL);
                if ((int) a.size() == K)
                {
                    path.startNewSubPath (pt (X (0), base - (double) G.base[0] * rh - (double) a[0] * lh));
                    for (int i = 1; i < K; ++i)
                        path.lineTo (pt (X (i), base - (double) G.base[(std::size_t) i] * rh - (double) a[(std::size_t) i] * lh));
                    dashed (g, path, 1.6f, 5.0f, 4.0f);
                }
            }
            path.clear();
            path.startNewSubPath (pt (X (0), base - (double) G.base[0] * rh - (double) G.vib[0] * rh));
            for (int i = 1; i < K; ++i)
                path.lineTo (pt (X (i), base - (double) G.base[(std::size_t) i] * rh - (double) G.vib[(std::size_t) i] * rh));
            dashed (g, path, 1.6f, 5.0f, 4.0f);
        }
    }

    void RollPainter::paintBox (juce::Graphics& g) const
    {
        if (! s.box)
            return;
        const auto& b = *s.box;
        const double w = b.x1 - b.x0, h = b.y1 - b.y0;
        g.setColour ((*s.colours)[Tok::boxFill]);
        g.fillRect (rectF (b.x0, b.y0, w, h));
        juce::Path outline;
        outline.addRectangle ((float) (b.x0 + 0.5), (float) (b.y0 + 0.5), (float) w, (float) h);
        g.setColour ((*s.colours)[Tok::boxLine]);
        dashed (g, outline, 1.0f, 4.0f, 3.0f);
    }

    std::optional<juce::Rectangle<double>> RollPainter::readoutBox (juce::Rectangle<double> visible) const
    {
        // shell.html #readout: 11.5 px text, 3 px by 7 px padding, at the pointer + (14, -30), kept inside the view
        const auto& r = s.readout ? s.readout : s.tip;
        if (! r || r->text.empty())
            return std::nullopt;
        const auto text = juce::String::fromUTF8 (r->text.c_str());
        const double w = std::ceil ((double) Theme::textWidth (Theme::px (11.5f), text)) + 14.0, h = 21.0;
        const double sx = r->x - visible.getX(), sy = r->y - visible.getY();
        const double left = clampD (sx + 14.0, 4.0, std::max (4.0, visible.getWidth() - w - 4.0));
        const double top = clampD (sy - 30.0, 4.0, std::max (4.0, visible.getHeight() - 24.0));
        return juce::Rectangle<double> (left, top, w, h);
    }

    void RollPainter::paintReadout (juce::Graphics& g, juce::Rectangle<double> visible) const
    {
        const auto box = readoutBox (visible);
        if (! box)
            return;
        const auto r = box->toFloat();
        g.setColour ((*s.colours)[Tok::tipBg]);
        g.fillRoundedRectangle (r, 6.0f);
        g.setColour ((*s.colours)[Tok::tipTxt]);
        g.setFont (Theme::px (11.5f));
        g.drawText (juce::String::fromUTF8 ((s.readout ? s.readout : s.tip)->text.c_str()), r, juce::Justification::centred, false);
    }

    std::vector<juce::Rectangle<double>> RollPainter::overlayBounds (juce::Rectangle<double> visible) const
    {
        std::vector<juce::Rectangle<double>> out;
        if (s.clip == nullptr || s.geo == nullptr)
            return out;
        const auto& geo = *s.geo;

        // the slide links and their chain marks
        for (const auto& [id, glide] : geo.glideMap())
        {
            if (! glide.linked)
                continue;
            if (const auto l = linkLine (s, id, glide))
            {
                out.push_back (juce::Rectangle<double>::leftTopRightBottom (std::min (l->x1, l->x2), std::min (l->y1, l->y2),
                                                                            std::max (l->x1, l->x2), std::max (l->y1, l->y2))
                                   .expanded (3.0));
                out.push_back (linkIconBounds (l->x1 + 3.0, l->y1 - 4.0));
            }
        }

        if (const auto tag = liveTag())
            out.push_back (tag->expanded (2.0));
        if (const auto marks = panMarks())
        {
            out.push_back (marks->right);
            out.push_back (marks->left);
        }

        // M8.5: the ghosts of notes held over the clip end, and the Divide preview's cuts
        for (const auto& n : s.clip->notes)
        {
            const auto line = carriedLine (*n);
            if (! line.empty())
            {
                float left = line.front().x, right = left, top = line.front().y, bottom = top;
                for (const auto& p : line)
                {
                    left = std::min (left, p.x);
                    right = std::max (right, p.x);
                    top = std::min (top, p.y);
                    bottom = std::max (bottom, p.y);
                }
                out.push_back (juce::Rectangle<float>::leftTopRightBottom (left, top, right, bottom).expanded (6.0f).toDouble());
            }
            if (s.divide > 1 && s.isSelected (n->id))
                out.push_back (noteBounds (*n));
        }

        // the primary note's slide diamonds and segment diamonds, the nodes of the notes whose nodes show
        const auto P = s.noteById (s.roll.primary);
        if (P != nullptr && showsSlideHandles (s))
            if (const auto gh = geo.glideHandles (*P))
            {
                out.push_back (around (gh->start.x, gh->start.y, 10.0));
                out.push_back (around (gh->mid.x, gh->mid.y, 10.0));
            }
        if (const auto AL = s.roll.activeLane())
        {
            for (const auto& n : RollGeometry::handleNotes (*s.clip, s.roll))
            {
                const auto& nd = model::noteLane (*n, *AL);
                std::optional<juce::Rectangle<double>> nodes;
                for (int k = 0; k < (int) nd.size(); ++k)
                {
                    const auto q = geo.nodeXY (*n, *AL, k);
                    const auto r = around (q.x, q.y, 11.0);
                    nodes = nodes ? nodes->getUnion (r) : r;
                }
                if (nodes)
                    out.push_back (*nodes);
            }
            if (P != nullptr && ! s.free)
            {
                const auto& nd = model::noteLane (*P, *AL);
                for (int k = 0; k + 1 < (int) nd.size(); ++k)
                    if (const auto xy = segmentDiamond (geo, *P, *AL, k))
                        out.push_back (around (xy->x, xy->y, 8.0));
            }
        }

        // the ghost's notes that differ from the clip, and its slide links
        if (s.ghost != nullptr && s.ghostGeo != nullptr)
        {
            for (const auto& n : s.ghost->notes)
                if (s.noteById (n->id) != n)
                    out.push_back (noteBoundsIn (*s.ghostGeo, *n));
            for (const auto& l : ghostLinks())
            {
                if (l.removed)
                    out.push_back (around ((l.x1 + l.x2) / 2.0, (l.y1 + l.y2) / 2.0, 7.0));
                else
                    out.push_back (juce::Rectangle<double>::leftTopRightBottom (std::min (l.x1, l.x2), std::min (l.y1, l.y2), std::max (l.x1, l.x2),
                                                                                std::max (l.y1, l.y2))
                                       .expanded (5.0));
            }
        }

        // the box and the readout
        if (s.box)
            out.push_back (juce::Rectangle<double>::leftTopRightBottom (s.box->x0, s.box->y0, s.box->x1, s.box->y1).expanded (2.0));
        if (const auto r = readoutBox (visible))
            out.push_back (r->translated (visible.getX(), visible.getY()).expanded (2.0));
        return out;
    }
}
