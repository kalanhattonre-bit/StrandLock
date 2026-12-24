#include "Recorder.h"

#include "core/JsCompat.h"
#include "model/Generators.h"
#include "model/NoteSettings.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace sl::doc
{
    namespace
    {
        constexpr double kFreeLength = 0.0625;     // the shortest note with the Grid on Free (commitRec)
        constexpr double kShortest = 1e-3;         // the model's shortest note: less room than this is none

        double clamp01 (double x) noexcept { return x < 0.0 ? 0.0 : x > 1.0 ? 1.0 : x; }

        double totalBeats (const model::Clip& c) noexcept
        {
            return static_cast<double> (std::max (1, c.bars)) * static_cast<double> (std::max (1, c.beatsPerBar));
        }

        constexpr double kTemplatePerBeat = 64.0;  // how often a moving template lane is read under a wheel or the bend

        /** The template draws this lane: it is not flat at its default, where a new note already is. */
        bool drawsLane (const model::Note& n, core::LaneId lane)
        {
            const auto& nd = model::noteLane (n, lane);
            return n.genOf (lane).has_value()
                || std::any_of (nd.begin(), nd.end(), [lane] (const model::Node& q) { return std::abs (q.v - core::laneDef (lane)) > 0.0; });
        }

        /** One lane of the live template as the engine plays it on a key: its table, read by beats since the key went down. */
        class TemplateLane
        {
        public:
            TemplateLane (const model::Note& n, core::LaneId lane)
                : table (model::laneTableOfLength (n, lane, std::min (model::tableLength (n.l, 256.0), 65537.0))), length (n.l)
            {
            }

            double at (double beats) const
            {
                const double x = (length > 0.0 ? clamp01 (beats / length) : 1.0) * static_cast<double> (table.size() - 1);
                const auto i = static_cast<std::size_t> (x);
                const auto j = std::min (i + 1, table.size() - 1);
                const auto a = static_cast<double> (table[i]), b = static_cast<double> (table[j]);
                return a + (x - static_cast<double> (i)) * (b - a);
            }

        private:
            std::vector<float> table;   // at least 2 values
            double length;
        };
    }

    //==============================================================================================
    model::NodeList templateLane (const model::Note& note, core::LaneId lane, double into, double length)
    {
        const double own = note.l > 0.0 ? note.l : 1.0, u0 = std::max (0.0, into / own), u1 = u0 + length / own;
        const TemplateLane played (note, lane);
        if (u0 >= 1.0)
            return model::flat (played.at (into));   // it carried on after the template's end

        if (! note.genOf (lane).has_value())
        {
            const auto& drawn = model::noteLane (note, lane);
            auto nodes = model::sliceNodes (drawn, u0, std::min (1.0, u1));
            if (u1 > 1.0)
            {
                const double end = (1.0 - u0) / (u1 - u0), last = nodes.back().v;
                for (auto& q : nodes)
                    q.t *= end;
                nodes.back().shape = model::NodeShape::linear;
                nodes.push_back (model::mkNode (1.0, last, model::NodeShape::linear));
            }
            // a smooth segment before the held part may bow differently now: then the nodes do not draw the same curve
            bool same = nodes.size() <= static_cast<std::size_t> (model::kMaxNodes);
            for (int i = 0; same && i <= 512; ++i)
            {
                const double t = static_cast<double> (i) / 512.0, u = std::min (1.0, u0 + t * (u1 - u0));
                const double before = model::evalNodes (drawn, std::max (0.0, u - 1e-6)), after = model::evalNodes (drawn, std::min (1.0, u + 1e-6));
                if (std::abs (after - before) < 1e-3)   // not on a vertical edge, where either side is right
                    same = std::abs (model::evalNodes (nodes, t) - model::evalNodes (drawn, u)) <= model::kBakeEps;
            }
            if (same)
                return nodes;
        }

        // model::bakeGen's way: the table simplified into straight lines, at most 128 nodes
        const int count = static_cast<int> (std::clamp (std::ceil (length * 256.0) + 1.0, 2.0, 4097.0));
        std::vector<double> ts, vs;
        for (int i = 0; i < count; ++i)
        {
            ts.push_back (static_cast<double> (i) / static_cast<double> (count - 1));
            vs.push_back (played.at (into + ts.back() * length));
        }
        double eps = model::kBakeEps;
        auto keep = model::rdpIdx (ts, vs, eps);
        while (keep.size() > static_cast<std::size_t> (model::kMaxNodes))
        {
            eps *= 1.25;
            keep = model::rdpIdx (ts, vs, eps);
        }
        model::NodeList lines;
        for (const std::size_t i : keep)
            lines.push_back (model::mkNode (ts[i], vs[i], model::NodeShape::linear));
        return lines;
    }

    //==============================================================================================
    model::NodeList recordedCurve (const std::vector<RecPoint>& points)
    {
        std::vector<double> ts, vs;
        ts.reserve (points.size());
        vs.reserve (points.size());
        for (const auto& q : points)
        {
            ts.push_back (q.t);
            vs.push_back (q.v);
        }
        auto keep = model::rdpIdx (ts, vs, kRecCurveTol);
        const auto nodesOf = [&points] (const std::vector<std::size_t>& index)
        {
            model::NodeList nodes;
            nodes.reserve (index.size());
            for (const std::size_t i : index)
                nodes.push_back (model::mkNode (points[i].t, points[i].v));   // smooth, no bend
            return nodes;
        };

        // RDP measures against straight lines, and a smooth segment bows away from its line. Each round puts the worst
        // point of every segment that strays too far back in.
        const auto most = static_cast<std::size_t> (model::kMaxNodes);
        while (keep.size() < most)
        {
            const auto nodes = nodesOf (keep);
            const auto slopes = model::tangents (nodes);
            std::vector<std::pair<double, std::size_t>> worst;   // how far, which point
            for (std::size_t k = 0; k + 1 < keep.size(); ++k)
            {
                double far = kRecCurveTol;
                std::size_t at = 0;
                for (std::size_t i = keep[k] + 1; i < keep[k + 1]; ++i)
                {
                    const double off = std::abs (clamp01 (model::evalSeg (nodes, slopes, k, ts[i])) - vs[i]);
                    if (off > far)
                    {
                        far = off;
                        at = i;
                    }
                }
                if (at != 0)
                    worst.emplace_back (far, at);
            }
            if (worst.empty())
                break;
            std::sort (worst.begin(), worst.end(), [] (const auto& a, const auto& b) { return a.first > b.first; });
            worst.resize (std::min (worst.size(), most - keep.size()));
            for (const auto& w : worst)
                keep.push_back (w.second);
            std::sort (keep.begin(), keep.end());
        }
        return model::capNodes (nodesOf (keep));
    }

    //==============================================================================================
    Recorder::Recorder (RecorderHost h) : host (std::move (h)) {}

    void Recorder::arm (std::uint32_t newSession, std::uint32_t droppedSoFar)
    {
        held.clear();
        waiting.clear();
        session = newSession;
        dropped = droppedAtArm = droppedSoFar;
        droppedSaid = false;
        full = fullSaid = bendSaid = false;
    }

    void Recorder::finish (double beat, std::uint32_t droppedSoFar)
    {
        play();
        endAll (beat);
        endPass();
        if (session != 0)
        {
            dropped = droppedSoFar;
            sayDropped();
        }
        session = 0;
        waiting.clear();
    }

    void Recorder::forget()
    {
        held.clear();
        waiting.clear();
        session = 0;
        added = 0;
        full = false;
    }

    void Recorder::take (engine::RecQueue& queue)
    {
        engine::RecEvent e;
        while (queue.pop (e))
            if (session != 0 && e.session == session)
                waiting.push_back (e);
    }

    void Recorder::play()
    {
        const auto events = std::exchange (waiting, {});
        for (const auto& e : events)
            handle (e);
        sayDropped();
    }

    void Recorder::sayDropped()
    {
        if (droppedSaid || dropped == droppedAtArm)
            return;
        droppedSaid = true;
        const auto n = dropped - droppedAtArm;
        if (host.toast)
            host.toast ("Rec could not keep up: " + std::to_string (n) + (n == 1u ? " event was" : " events were") + " not recorded", 5000);
    }

    std::string Recorder::passLabel() const
    {
        return "Record (" + std::to_string (added) + (added == 1 ? " note)" : " notes)");
    }

    void Recorder::endPass()
    {
        full = bendSaid = false;
        if (added == 0)
            return;
        const auto label = passLabel();
        added = 0;
        if (host.commit)
            host.commit (label);
    }

    //==============================================================================================
    Recorder::Sample Recorder::sampleOf (const engine::RecEvent& e, double beat)
    {
        Sample s;
        s.beat = beat;
        s.wheel[0] = e.wheel[0];
        s.wheel[1] = e.wheel[1];
        s.bend = e.bend;
        return s;
    }

    void Recorder::handle (const engine::RecEvent& e)
    {
        using engine::RecKind;
        if (e.dropped != dropped)
        {
            // Events are missing here: a key that came up among them would sound for ever, so every note ends where the
            // last event was.
            dropped = e.dropped;
            endAll (lastBeat);
            endPass();
        }
        step = e.step;

        switch (e.kind)
        {
            case RecKind::begin:
                held.clear();
                break;

            case RecKind::noteOn:
            {
                // the same key again, its last note held by the pedal (or its key up never seen): that note ends here
                for (std::size_t i = held.size(); i-- > 0;)
                    if (held[i].key == e.note)
                    {
                        const Held old = std::move (held[i]);
                        held.erase (held.begin() + static_cast<std::ptrdiff_t> (i));
                        write (old, e.beat, false);
                    }
                Held h;
                h.key = e.note;
                h.velocity = e.velocity;
                h.start = e.beat;
                h.since = e.sample;
                h.samples.push_back (sampleOf (e, e.beat));
                held.push_back (std::move (h));
                break;
            }

            case RecKind::noteOff:
                for (std::size_t i = held.size(); i-- > 0;)
                {
                    if (held[i].key != e.note || held[i].pedal)
                        continue;
                    if (e.sustain)
                    {
                        held[i].pedal = true;   // the pedal holds it on
                        continue;
                    }
                    const Held old = std::move (held[i]);
                    held.erase (held.begin() + static_cast<std::ptrdiff_t> (i));
                    if (! (old.carried && old.since == e.sample))   // (M8.5: let go where a trigger starts: it ended there)
                        write (old, e.beat, false);
                }
                break;

            case RecKind::control:
                for (auto& h : held)
                    h.samples.push_back (sampleOf (e, e.beat));
                if (! e.sustain)
                {
                    // the pedal is up: the notes it held end here, in the order they were played
                    std::vector<Held> ended;
                    for (std::size_t i = 0; i < held.size();)
                    {
                        if (! held[i].pedal)
                        {
                            ++i;
                            continue;
                        }
                        ended.push_back (std::move (held[i]));
                        held.erase (held.begin() + static_cast<std::ptrdiff_t> (i));
                    }
                    for (const auto& h : ended)
                        write (h, e.beat, false);
                }
                break;

            case RecKind::wrap:
                if (const auto clip = host.clip())
                    carryOver (totalBeats (*clip), 0.0, e);
                lastBeat = 0.0;
                return;

            case RecKind::jump:
                carryOver (e.beat, e.to, e);
                lastBeat = e.to;
                return;

            case RecKind::allOff:
                endAll (e.beat);
                break;

            case RecKind::end:
                endAll (e.beat);
                endPass();
                break;
        }
        lastBeat = e.beat;
    }

    void Recorder::endAll (double beat)
    {
        const auto notes = std::exchange (held, {});
        for (const auto& h : notes)
            write (h, beat, false);
    }

    void Recorder::carryOver (double endBeat, double startBeat, const engine::RecEvent& e)
    {
        // The clip went round, or the position jumped: that pass is one step. A note still sounding is written up to here
        // and carries on from the new place.
        // M8.5: a trigger's note-off and the next one's note-on on the same sample are two jumps with nothing between them, and
        // a key can go down on a trigger's own sample.
        for (auto& h : held)
        {
            if (h.since != e.sample)
            {
                write (h, endBeat, true);
                h.into += std::max (0.0, endBeat - h.start);
            }
            h.since = e.sample;
            h.carried = true;
            h.start = startBeat;
            h.samples.clear();
            h.samples.push_back (sampleOf (e, startBeat));
        }
        endPass();
    }

    //==============================================================================================
    std::vector<RecPoint> Recorder::pointsOf (const Held& note, double shift, double start, double length,
                                              const std::function<double (const Sample&, double t)>& value, bool moving) const
    {
        // A wheel stands still between two moves. The prototype read it every 30 ms, so its curve leaves the old value 30 ms
        // before the new one: the same here, with the move at its exact place. moving: the lane also moves by itself between
        // two moves (the live template under a wheel at rest or a bend), so it is read there too. value is asked for what a
        // wheel's state plays at t, 0..1 of the note.
        std::vector<RecPoint> out;
        const auto timeOf = [&] (double beat) { return clamp01 ((beat - shift - start) / length); };
        const auto put = [&out] (double t, double v)
        {
            if (! out.empty() && t <= out.back().t)
                out.back().v = v;   // the same moment (or before a start the Grid moved later): the newest value counts
            else
                out.push_back ({ out.empty() ? 0.0 : t, v });
        };
        const auto between = [&] (const Sample& s, double t0, double t1)
        {
            const int n = moving ? static_cast<int> (std::min (4096.0, std::ceil ((t1 - t0) * length * kTemplatePerBeat))) : 0;
            for (int i = 1; i < n; ++i)
            {
                const double t = t0 + (t1 - t0) * static_cast<double> (i) / static_cast<double> (n);
                put (t, clamp01 (value (s, t)));
            }
        };
        const Sample* last = nullptr;
        for (const auto& s : note.samples)
        {
            const double t = last == nullptr ? 0.0 : timeOf (s.beat), v = clamp01 (value (s, t));
            if (last != nullptr && s.beat - step > last->beat)
            {
                const double u = timeOf (s.beat - step), was = clamp01 (value (*last, u));
                between (*last, out.back().t, u);
                if (moving || std::abs (v - was) > 0.0)
                    put (u, was);
            }
            put (t, v);
            last = &s;
        }
        if (last != nullptr && out.back().t < 1.0)
        {
            between (*last, out.back().t, 1.0);
            out.push_back ({ 1.0, clamp01 (value (*last, 1.0)) });
        }
        return out;
    }

    void Recorder::write (const Held& note, double endBeat, bool carriesOn)
    {
        const auto clip = host.clip();
        if (clip == nullptr || full)
            return;

        // sl-ui.js commitRec: the start on the Grid, at least one Grid step long, cut at the clip's end.
        const double T = totalBeats (*clip), snap = host.grid ? host.grid() : 0.0;
        double s = note.start, shift = 0.0, into = note.into;
        if (endBeat < s)
            endBeat = T;
        if (snap > 0.0)
            s = core::jsRound (s / snap) * snap;
        if (s < 0.0 && endBeat <= 0.0)
            return;   // played and let go before bar 1 (a start the Grid moves onto bar 1 stays)
        if (s <= 0.0)
        {
            into -= s;   // the live template has run since the key went down before bar 1
            s = 0.0;
        }
        if (T - s < kShortest)
        {
            // The Grid moved a start just before the loop end onto it: that is beat 0 of the next time round. A note still
            // held there carries on from beat 0 anyway.
            if (carriesOn || ! clip->loop || note.start >= T)
                return;
            s = 0.0;
            shift = T;
        }
        const double l = std::min (std::max (snap > 0.0 ? snap : kFreeLength, endBeat - shift - s), T - s);
        if (l < kShortest)
            return;

        // the roll shows C0 to C6: a key played outside that lands an octave (or two) inside it, so it can be seen and edited
        int p = note.key;
        while (p > kRecHighestKey)
            p -= 12;
        while (p < kRecLowestKey)
            p += 12;

        const auto shape = host.liveTemplate ? host.liveTemplate() : model::NotePtr();
        model::SamplePatch patch;
        patch.vel = note.velocity;
        if (shape != nullptr && shape->sample.travel == model::TravelKind::path)
            patch.travel = model::TravelKind::path;   // what its Travel lane means
        bool bentTooFar = false;
        auto made = model::addNote (*clip, p, s, l, &patch);
        if (! made.refused && ! made.ids.empty() && shape != nullptr)
            for (const auto& info : core::kLanes)
                if (drawsLane (*shape, info.id))
                    made.clip = model::setLaneNodes (made.clip, made.ids.front(), info.id, templateLane (*shape, info.id, into, l));
        if (! made.refused && ! made.ids.empty() && ! note.samples.empty())
        {
            const std::string id = made.ids.front();
            const auto targets = host.wheelTargets ? host.wheelTargets() : std::array<int, 2> { -1, -1 };
            // What a lane played with no wheel on it, at t of the note: the live template's curve, or its default.
            using Rest = std::function<double (double t)>;
            const auto restOf = [&shape, into, l] (core::LaneId lane) -> Rest
            {
                if (shape == nullptr || ! drawsLane (*shape, lane))
                    return [lane] (double) { return core::laneDef (lane); };
                return [curve = TemplateLane (*shape, lane), into, l] (double t) { return curve.at (into + t * l); };
            };
            const auto setLane = [&] (core::LaneId lane, const std::function<double (const Sample&, double)>& value)
            {
                const bool moving = shape != nullptr && drawsLane (*shape, lane);
                made.clip = model::setLaneNodes (made.clip, id, lane, recordedCurve (pointsOf (note, shift, s, l, value, moving)));
            };

            // Each wheel that was moved (and not let go since) draws its target lane; before it moved, the lane played its
            // rest value. Both on one lane: Mod 2 rules, as in the engine.
            const auto wheelOn = [&note, &targets] (int w, core::LaneId lane)
            {
                return targets[static_cast<std::size_t> (w)] == core::laneIndex (lane) && ! std::isnan (note.samples.back().wheel[w]);
            };
            const auto wheelValue = [&targets] (const Sample& q, int w, const Rest& rest, double t)
            {
                // as Voice::tick reads the wheel, or a take would not play back what was heard
                return std::isnan (q.wheel[w]) ? rest (t) : core::wheelOnLane (static_cast<core::LaneId> (targets[static_cast<std::size_t> (w)]), q.wheel[w]);
            };
            for (const int w : { 0, 1 })
            {
                const int target = targets[static_cast<std::size_t> (w)];
                if (target < 0 || target >= core::kNumLanes)
                    continue;
                const auto lane = static_cast<core::LaneId> (target);
                if (wheelOn (w, lane))
                    setLane (lane, [w, rest = restOf (lane), &wheelValue] (const Sample& q, double t) { return wheelValue (q, w, rest, t); });
            }

            // The bend, on the Pitch lane, over what a wheel or the live template put there.
            if (std::any_of (note.samples.begin(), note.samples.end(), [] (const Sample& q) { return std::abs (q.bend) > 0.0; }))
            {
                const auto pitch = core::LaneId::pitch;
                const int wheel = wheelOn (1, pitch) ? 1 : wheelOn (0, pitch) ? 0 : -1;
                const double range = static_cast<double> (host.bendRange ? host.bendRange() : 2) / 24.0;
                setLane (pitch, [wheel, range, rest = restOf (pitch), &wheelValue, &bentTooFar] (const Sample& q, double t)
                {
                    const double v = (wheel >= 0 ? wheelValue (q, wheel, rest, t) : rest (t)) + q.bend * range;
                    bentTooFar = bentTooFar || v > 1.0 + 1e-6 || v < -1e-6;
                    return v;
                });
            }
        }

        EditOutcome out;
        if (made.refused)
        {
            out.refused = true;
        }
        else
        {
            adding = true;
            out = host.add (std::move (made));
            adding = false;
        }
        if (out.accepted)
        {
            ++added;
            fullSaid = false;
            if (bentTooFar && ! bendSaid && host.toast)
                host.toast ("Bends over 12 semitones are recorded as 12 semitones", 4000);
            bendSaid = bendSaid || bentTooFar;
            return;
        }
        full = true;
        if (! fullSaid && host.toast)
        {
            // M8.5: the caps are the whole bank's. A clip that has room itself is full because of the other patterns.
            const bool clipFull = clip->notes.size() >= static_cast<std::size_t> (model::kMaxClipNotes);
            const std::string limit = std::to_string (model::kMaxClipNotes) + " notes";
            host.toast (clipFull ? "The clip is full (" + limit + "), so Rec stopped adding notes"
                        : out.message.find (std::to_string (model::kMaxClipNotes)) != std::string::npos
                            ? "The patterns are full (" + limit + " in all), so Rec stopped adding notes"
                            : "The clip is too big for more, so Rec stopped adding notes", 5000);
        }
        fullSaid = true;
    }
}
