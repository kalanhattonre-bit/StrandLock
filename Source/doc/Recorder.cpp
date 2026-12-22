#include "Recorder.h"

#include "core/JsCompat.h"
#include "core/Lanes.h"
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
        full = fullSaid = false;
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
        full = false;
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
        for (auto& h : held)
        {
            write (h, endBeat, true);
            h.start = startBeat;
            h.samples.clear();
            h.samples.push_back (sampleOf (e, startBeat));
        }
        endPass();
    }

    //==============================================================================================
    std::vector<RecPoint> Recorder::pointsOf (const Held& note, double shift, double start, double length,
                                              const std::function<double (const Sample&)>& value) const
    {
        // A wheel stands still between two moves. The prototype read it every 30 ms, so its curve leaves the old value 30 ms
        // before the new one: the same here, with the move at its exact place.
        std::vector<RecPoint> out;
        const auto put = [&] (double beat, double v)
        {
            const double t = clamp01 ((beat - shift - start) / length);
            if (! out.empty() && t <= out.back().t)
                out.back().v = v;   // the same moment (or before a start the Grid moved later): the newest value counts
            else
                out.push_back ({ out.empty() ? 0.0 : t, v });
        };
        double lastAt = note.start, last = 0.0;
        for (const auto& s : note.samples)
        {
            const double v = clamp01 (value (s));
            if (! out.empty() && s.beat - step > lastAt && std::abs (v - last) > 0.0)
                put (s.beat - step, last);
            put (s.beat, v);
            lastAt = s.beat;
            last = v;
        }
        if (! out.empty() && out.back().t < 1.0)
            out.push_back ({ 1.0, out.back().v });
        return out;
    }

    void Recorder::write (const Held& note, double endBeat, bool carriesOn)
    {
        const auto clip = host.clip();
        if (clip == nullptr || full)
            return;

        // sl-ui.js commitRec: the start on the Grid, at least one Grid step long, cut at the clip's end.
        const double T = totalBeats (*clip), snap = host.grid ? host.grid() : 0.0;
        double s = note.start, shift = 0.0;
        if (endBeat < s)
            endBeat = T;
        if (snap > 0.0)
            s = core::jsRound (s / snap) * snap;
        if (s < 0.0 && endBeat <= 0.0)
            return;   // played and let go before bar 1 (a start the Grid moves onto bar 1 stays)
        if (s <= 0.0)
            s = 0.0;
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

        model::SamplePatch patch;
        patch.vel = note.velocity;
        auto made = model::addNote (*clip, p, s, l, &patch);
        if (! made.refused && ! made.ids.empty() && ! note.samples.empty())
        {
            const std::string id = made.ids.front();
            const auto targets = host.wheelTargets ? host.wheelTargets() : std::array<int, 2> { -1, -1 };
            const auto setLane = [&] (core::LaneId lane, const std::function<double (const Sample&)>& value)
            {
                made.clip = model::setLaneNodes (made.clip, id, lane, recordedCurve (pointsOf (note, shift, s, l, value)));
            };

            // Each wheel that was moved (and not let go since) draws its target lane; before it moved, the lane rested at its
            // default, which is what the key played. Both on one lane: Mod 2 rules, as in the engine.
            const auto wheelOn = [&note, &targets] (int w, core::LaneId lane)
            {
                return targets[static_cast<std::size_t> (w)] == core::laneIndex (lane) && ! std::isnan (note.samples.back().wheel[w]);
            };
            const auto wheelValue = [] (const Sample& q, int w, core::LaneId lane)
            {
                return std::isnan (q.wheel[w]) ? core::laneDef (lane) : q.wheel[w];
            };
            for (const int w : { 0, 1 })
            {
                const int target = targets[static_cast<std::size_t> (w)];
                if (target < 0 || target >= core::kNumLanes)
                    continue;
                const auto lane = static_cast<core::LaneId> (target);
                if (wheelOn (w, lane))
                    setLane (lane, [w, lane, &wheelValue] (const Sample& q) { return wheelValue (q, w, lane); });
            }

            // The bend, on the Pitch lane, over what a wheel put there.
            if (std::any_of (note.samples.begin(), note.samples.end(), [] (const Sample& q) { return std::abs (q.bend) > 0.0; }))
            {
                const auto pitch = core::LaneId::pitch;
                const int wheel = wheelOn (1, pitch) ? 1 : wheelOn (0, pitch) ? 0 : -1;
                const double range = static_cast<double> (host.bendRange ? host.bendRange() : 2) / 24.0;
                setLane (pitch, [wheel, range, pitch, &wheelValue] (const Sample& q)
                {
                    return (wheel >= 0 ? wheelValue (q, wheel, pitch) : 0.5) + q.bend * range;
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
            return;
        }
        full = true;
        if (! fullSaid && host.toast)
            host.toast (clip->notes.size() >= static_cast<std::size_t> (model::kMaxClipNotes)
                            ? "The clip is full (" + std::to_string (model::kMaxClipNotes) + " notes), so Rec stopped adding notes"
                            : "The clip is too big for more, so Rec stopped adding notes", 5000);
        fullSaid = true;
    }
}
