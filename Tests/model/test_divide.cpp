// Divide (PLUGIN-PLAN 4 M8.5 "divide (model)", 7.11 decisions 2 and 7): model::divide on every note of tools.json's
// clips, for every count from 1 to 128.
//
// - N pieces; each starts where the one before it ends, and the last one ends at s + l, all bit for bit;
// - Slice: every lane is sliceNodes at the piece's edges (k / N and (k + 1) / N); Repeat: every lane is the note's own,
//   node for node, and the generators are the note's in both;
// - the ids, the links, Restart sample here and the Different randoms' key are Chop's (compared with model::chop at a
//   step of l / N);
// - a count of 1 gives the same clip, and past 4096 notes it is refused with the clip unchanged;
// - the short fades the compiled snapshot gives pieces, and only pieces (decision 7).

#include "ModelFixture.h"

#include "core/JsonLite.h"
#include "core/Lanes.h"
#include "core/Snapshot.h"
#include "model/Clip.h"
#include "model/ClipEdit.h"
#include "model/History.h"
#include "model/Presets.h"
#include "model/SnapshotCompiler.h"
#include "model/Tools.h"
#include "support/Check.h"
#include "support/FixtureJson.h"
#include "support/TestRegistry.h"

#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace sl;
    using namespace sl::test;
    using model::DivideCurves;

    bool sameBits (double a, double b) noexcept { return std::bit_cast<std::uint64_t> (a) == std::bit_cast<std::uint64_t> (b); }

    /** Nodes the same bit for bit. */
    bool sameNodeBits (const model::NodeList& a, const model::NodeList& b) noexcept
    {
        if (a.size() != b.size())
            return false;
        for (std::size_t i = 0; i < a.size(); ++i)
            if (! sameBits (a[i].t, b[i].t) || ! sameBits (a[i].v, b[i].v) || a[i].shape != b[i].shape || ! sameBits (a[i].bend, b[i].bend))
                return false;
        return true;
    }

    /** The pieces of the note at index in clip, in the divided clip: count notes from the same place on. */
    std::vector<const model::Note*> piecesAt (const model::Clip& divided, std::size_t index, int count)
    {
        std::vector<const model::Note*> out;
        for (std::size_t i = index; i < divided.notes.size() && (int) out.size() < count; ++i)
            out.push_back (divided.notes[i].get());
        return out;
    }

    model::NotePtr noteOf (double p, double s, double l, const std::string& id)
    {
        return std::make_shared<const model::Note> (model::mkNote (p, s, l, id));
    }

    /** What went wrong, the first time, and how often. */
    struct Faults
    {
        int count = 0;
        std::string first;

        void add (const std::string& what)
        {
            if (count++ == 0)
                first = what;
        }

        std::string text() const { return count == 0 ? "0" : fmt ("%d; the first: %s", count, first.c_str()); }
    };
}

SL_TEST ("model", divideEveryFixtureNote)
{
    section ("Divide: every note of tools.json's clips by every count from 1 to 128, Slice and Repeat");

    core::JsonValue doc;
    std::map<std::string, model::Clip> clips;
    if (! fixture::load ("model/tools.json", doc) || ! modelfx::clipsFrom (doc, clips))
        return;

    int notes = 0, runs = 0;
    long long pieces = 0, drawnLanes = 0;
    Faults counts, edges, lastEnd, slices, repeats, gens, others, one, input;
    for (const auto& [name, clip] : clips)
    {
        const std::vector<model::NotePtr> before = clip.notes;
        for (std::size_t i = 0; i < clip.notes.size(); ++i)
        {
            const model::Note& n = *clip.notes[i];
            const model::Note copy = n;
            ++notes;
            for (int N = 1; N <= 128; ++N)
            {
                const std::string where = fmt ("%s %s / %d", name.c_str(), n.id.c_str(), N);
                for (const DivideCurves curves : { DivideCurves::slice, DivideCurves::repeat })
                {
                    ++runs;
                    const auto r = model::divide (clip, n.id, N, curves);
                    if (r.refused || r.clip.notes.size() != clip.notes.size() + (std::size_t) (N - 1)
                        || ! sameBits (r.count, (double) r.clip.notes.size()))
                    {
                        counts.add (where);
                        continue;
                    }
                    for (std::size_t j = 0; j < clip.notes.size(); ++j)   // every other note is shared, in its place
                        if (j != i && r.clip.notes[j < i ? j : j + (std::size_t) (N - 1)] != clip.notes[j])
                            others.add (where);
                    if (N == 1)
                    {
                        if (r.clip.notes[i] != clip.notes[i])
                            one.add (where);
                        continue;
                    }
                    const auto got = piecesAt (r.clip, i, N);
                    pieces += N;
                    if (! sameBits (got.front()->s, n.s))
                        edges.add (where + ": piece 0 starts elsewhere");
                    for (int k = 0; k < N; ++k)
                    {
                        const model::Note& q = *got[(std::size_t) k];
                        const double end = q.s + q.l;
                        if (k + 1 < N && ! sameBits (end, got[(std::size_t) k + 1]->s))
                            edges.add (where + fmt (": piece %d", k));
                        if (k > 0 && ! sameBits (q.s, n.s + n.l * k / N))
                            edges.add (where + fmt (": piece %d does not start at s + l k / N", k));
                        if (k + 1 == N && ! sameBits (end, n.s + n.l))
                            lastEnd.add (where);
                        for (int li = 0; li < core::kNumLanes; ++li)
                        {
                            const auto lane = static_cast<core::LaneId> (li);
                            const auto& src = model::noteLane (n, lane);
                            if (curves == DivideCurves::slice)
                            {
                                if (! sameNodeBits (q.lane (lane), model::sliceNodes (src, (double) k / N, (double) (k + 1) / N)))
                                    slices.add (where + fmt (": piece %d, %s", k, core::laneInfo (lane).code));
                            }
                            else if (! sameNodeBits (q.lane (lane), src))
                            {
                                repeats.add (where + fmt (": piece %d, %s", k, core::laneInfo (lane).code));
                            }
                            drawnLanes += src.size() > 2 ? 1 : 0;
                            // the generator is the note's, but for the key that keeps a Different random's values
                            const auto& g0 = n.genOf (lane);
                            const auto& g = q.genOf (lane);
                            auto want = g0;
                            if (want && k > 0 && want->perNote == model::PerNote::different && want->key.empty())
                                want->key = n.id;
                            if (g.has_value() != want.has_value() || (g && ! model::sameGen (*g, *want)))
                                gens.add (where + fmt (": piece %d, %s", k, core::laneInfo (lane).code));
                        }
                    }
                }
            }
            std::string why;
            if (clip.notes[i] != before[i] || ! modelfx::bitIdentical (*clip.notes[i], copy, why))
                input.add (name + " " + n.id);
        }
    }
    note (fmt ("%d notes, %d divides, %lld pieces, %lld lanes of more than 2 nodes compared", notes, runs, pieces, drawnLanes));
    check (notes == 65 && runs == 65 * 128 * 2, fmt ("every fixture note by every count, both ways (%d notes, %d divides)", notes, runs));
    check (drawnLanes > 1000, "the fixture notes hold drawn lanes, so the lanes are really compared");
    check (counts.count == 0, "a divide by N makes N pieces; wrong: " + counts.text());
    check (edges.count == 0, "piece k starts at s + l k / N and ends where the next one starts, bit for bit; wrong: " + edges.text());
    check (lastEnd.count == 0, "the last piece ends at s + l, bit for bit; wrong: " + lastEnd.text());
    check (slices.count == 0, "Slice: every lane is sliceNodes at the same edges; wrong: " + slices.text());
    check (repeats.count == 0, "Repeat: every lane is the note's, node for node; wrong: " + repeats.text());
    check (gens.count == 0, "the patterns and randoms are the note's, a Different one keyed to it; wrong: " + gens.text());
    check (one.count == 0, "a count of 1 leaves the note itself; wrong: " + one.text());
    check (others.count == 0 && input.count == 0,
           "the other notes are shared and the clip that went in is unchanged; wrong: " + others.text() + ", " + input.text());
}

SL_TEST ("model", dividePiecesAreChops)
{
    section ("Divide: the ids, links, Restart sample here and Different keys are Chop's (at a step of l / N)");

    core::JsonValue doc;
    std::map<std::string, model::Clip> clips;
    if (! fixture::load ("model/tools.json", doc) || ! modelfx::clipsFrom (doc, clips))
        return;

    int compared = 0, linksOut = 0, linksIn = 0, keys = 0;
    Faults wrong;
    for (const auto& [name, clip] : clips)
        for (std::size_t i = 0; i < clip.notes.size(); ++i)
        {
            const model::Note& n = *clip.notes[i];
            for (const int N : { 2, 3, 7, 16, 24, 100, 128 })
            {
                const auto a = model::divide (clip, n.id, N);
                const auto b = model::chop (clip, n.id, n.l / N, model::ChopStart(), model::kMaxClipNotes);
                const std::string where = fmt ("%s %s / %d", name.c_str(), n.id.c_str(), N);
                if (a.clip.notes.size() != b.clip.notes.size())
                {
                    wrong.add (where + ": another number of notes");
                    continue;
                }
                for (std::size_t j = 0; j < a.clip.notes.size(); ++j)
                {
                    const auto &x = *a.clip.notes[j], &y = *b.clip.notes[j];
                    bool same = x.id == y.id && x.glideTo == y.glideTo && x.sample.restart == y.sample.restart && sameBits (x.vel, y.vel)
                             && sameBits (x.p, y.p);
                    for (std::size_t g = 0; g < x.gen.size(); ++g)
                    {
                        same = same && x.gen[g].has_value() == y.gen[g].has_value() && (! x.gen[g] || x.gen[g]->key == y.gen[g]->key);
                        keys += x.gen[g] && ! x.gen[g]->key.empty() ? 1 : 0;
                    }
                    if (! same)
                        wrong.add (where + ": " + x.id + " and " + y.id);
                    linksIn += x.glideTo == n.id ? 1 : 0;
                    ++compared;
                }
                linksOut += n.glideTo.empty() ? 0 : 1;
                // the pieces: the first keeps the id, only the last keeps the link, all but the first restart
                const auto got = piecesAt (a.clip, i, N);
                for (int k = 0; k < N; ++k)
                {
                    const auto& q = *got[(std::size_t) k];
                    if ((q.id == n.id) != (k == 0) || q.glideTo != (k == N - 1 ? n.glideTo : std::string())
                        || q.sample.restart != (k > 0 || n.sample.restart))
                        wrong.add (where + fmt (": piece %d", k));
                }
            }
        }
    note (fmt ("%d notes compared with Chop's; %d divided notes had a link out, %d links in, %d keyed generators", compared, linksOut, linksIn, keys));
    check (linksOut > 0 && linksIn > 0 && keys > 0, "the fixture notes have links out, links in and Different randoms");
    check (wrong.count == 0, "ids, links, Restart and keys as Chop; wrong: " + wrong.text());
}

SL_TEST ("model", divideSelectionAndCaps)
{
    section ("Divide: several notes, each by its own length; a count of 1; the note cap");

    model::Clip clip = model::newClip (4.0);
    clip.notes = { noteOf (60, 0, 1, "a"), noteOf (64, 1, 0.75, "b"), noteOf (67, 2, 3, "c"), noteOf (72, 9, 2, "d") };

    const auto r = model::divide (clip, { "a", "b", "c" }, 3);
    bool own = ! r.refused && r.clip.notes.size() == 10;
    for (std::size_t i = 0; own && i < 3; ++i)
        for (std::size_t k = 0; k < 3; ++k)
        {
            const auto& q = *r.clip.notes[i * 3 + k];
            own = own && std::abs (q.l - clip.notes[i]->l / 3.0) < 1e-12 && std::abs (q.s - (clip.notes[i]->s + clip.notes[i]->l * (double) k / 3.0)) < 1e-12;
        }
    check (own && r.clip.notes.back() == clip.notes.back(), "3 notes of 1, 0.75 and 3 beats by 3: pieces of 1/3, 0.25 and 1 beat; the fourth note is shared");

    const auto same = model::divide (clip, model::Ids::all(), 1), none = model::divide (clip, std::vector<std::string>(), 7),
               low = model::divide (clip, model::Ids::all(), -5), high = model::divide (clip, "a", 1000);
    check (! same.refused && same.clip.notes == clip.notes && low.clip.notes == clip.notes && none.clip.notes == clip.notes && model::sameClip (same.clip, clip),
           "a count of 1 (or under), and no notes, give the same clip: every note the same object");
    check (high.clip.notes.size() == 4 + 127, "a count above 128 is 128");

    // the cap: 3969 notes, one of them by 128, is exactly 4096
    model::Clip full = model::newClip (4.0);
    for (int i = 0; i < 3969; ++i)
        full.notes.push_back (noteOf (60, 0.001 * i, 1, "n" + std::to_string (i)));
    const auto fits = model::divide (full, "n0", 128);
    full.notes.push_back (noteOf (60, 5, 1, "last"));
    const auto over = model::divide (full, "n0", 128, DivideCurves::repeat);
    check (! fits.refused && fits.clip.notes.size() == 4096, "3969 notes, one of them by 128: 4096 notes, accepted");
    check (over.refused && over.clip.notes == full.notes && sameBits (over.count, 4097.0), "one note more is refused: the clip unchanged, 4097 counted");
    const auto small = model::divide (clip, "a", 8, DivideCurves::slice, 10);
    check (small.refused && small.clip.notes == clip.notes && sameBits (small.count, 11.0), "a smaller maxNotes is held too");
}

SL_TEST ("model", dividePastTheLoopEnd)
{
    section ("Divide: the pieces of a note held over the loop end that would start past it go round to the clip's start");

    model::Clip clip = model::newClip (1.0);
    clip.notes = { noteOf (60, 2, 3, "held"), noteOf (64, 5, 1, "outside"), noteOf (67, 0, 1, "other") };
    clip.tieAcrossLoop = true;
    int bad = 0, movedInAll = 0;
    for (int N = 1; N <= 128; ++N)
    {
        const auto cut = model::divide (clip, { "held", "outside" }, N).clip;
        int moved = -1, want = 0;
        const auto out = model::wrapPieces (clip, cut, &moved);
        bool right = out.notes.size() == cut.notes.size();
        for (std::size_t i = 0; right && i < cut.notes.size(); ++i)
        {
            const auto &a = *cut.notes[i], &b = *out.notes[i];
            const bool goes = i < (std::size_t) N && a.s >= 4.0;   // held's pieces come first; outside never played and stays out
            want += goes ? 1 : 0;
            right = a.id == b.id && sameBits (a.l, b.l) && sameBits (b.s, goes ? a.s - 4.0 : a.s) && a.glideTo == b.glideTo && a.sample.restart == b.sample.restart
                 && (goes || cut.notes[i] == out.notes[i]);
            for (int lane = 0; right && lane < core::kNumLanes; ++lane)
                right = sameNodeBits (a.lane (static_cast<core::LaneId> (lane)), b.lane (static_cast<core::LaneId> (lane)));
        }
        bad += right && moved == want ? 0 : 1;
        movedInAll += want;
    }
    check (bad == 0 && movedInAll > 2000, fmt ("a note from beat 2 to 5 of a 4-beat clip by 1 to 128: %d pieces one loop earlier, everything else as it was (%d counts wrong)", movedInAll, bad));

    clip.tieAcrossLoop = false;
    const auto cut = model::divide (clip, "held", 6).clip;
    int moved = -1;
    const auto off = model::wrapPieces (clip, cut, &moved);
    check (moved == 0 && off.notes == cut.notes, "with Hold over the loop end off nothing moves");
}

SL_TEST ("model", divideShortFades)
{
    section ("Divide: the compiled snapshot gives the pieces short fades, and no other note (7.11 decision 7)");

    const auto capped = [] (const core::Snapshot& s)
    {
        int n = 0;
        for (const auto& x : s.notes)
            n += x.attackMax > 0.0 || x.releaseMax > 0.0 ? 1 : 0;
        return n;
    };

    model::Clip clip = model::newClip (1.0);
    clip.notes = { noteOf (60, 0, 1, "a"), noteOf (64, 0, 1, "other"), noteOf (60, 1, 1, "next") };
    const auto whole = model::compileSnapshot (clip);
    const auto divided = model::compileSnapshot (model::divide (clip, "a", 4).clip);
    int right = 0;
    for (const auto& x : divided->notes)
    {
        const std::string& id = divided->ids[(std::size_t) x.idIndex];
        const bool piece = id != "other" && id != "next";
        const double in = piece && x.s > 0.1 ? 0.0625 : 0.0, out = piece && x.s < 0.7 ? 0.0625 : 0.0;
        right += sameBits (x.attackMax, in) && sameBits (x.releaseMax, out) ? 1 : 0;
    }
    check (capped (*whole) == 0 && divided->notes.size() == 6 && right == 6,
           fmt ("a beat by 4: pieces 1 to 3 fade in and pieces 0 to 2 fade out over 1/16 beat at most; the first attack, the last release and the "
                "other notes have the engine's own times (%d of 6 notes)", right));

    // a hand-made Restart note is a piece only where it cuts a note: the same pitch, or both with Restart
    const auto restart = [] (double p, double s, double l, const char* id)
    {
        model::Note n = model::mkNote (p, s, l, id);
        n.sample.restart = true;
        return std::make_shared<const model::Note> (std::move (n));
    };
    model::Clip apart = model::newClip (1.0);
    apart.notes = { noteOf (60, 0, 0.5, "x"), restart (62, 0.5, 0.5, "otherPitch"), restart (60, 2, 1, "alone") };
    model::Clip moved = model::newClip (1.0);
    moved.notes = { restart (60, 0, 0.5, "x"), restart (62, 0.5, 0.5, "y") };
    check (capped (*model::compileSnapshot (apart)) == 0 && capped (*model::compileSnapshot (moved)) == 2,
           "a Restart note after a note at another pitch, or on its own, plays as it did; a piece moved to another row is still a piece");

    // over the loop end: a note that holds on into the next pass, cut by a piece there
    model::Clip over = model::newClip (1.0);
    over.notes = { noteOf (60, 3, 1.5, "held"), restart (60, 0.5, 0.5, "cut") };
    const auto tied = model::compileSnapshot (over);
    over.tieAcrossLoop = false;
    const auto untied = model::compileSnapshot (over);
    check (capped (*tied) == 2 && capped (*untied) == 0, "a piece also cuts a note held over the loop end, only while the clip holds notes over it");

    // a piece that ends exactly on the loop end, and the one that starts at the clip's start in the next pass
    model::Clip round = model::newClip (1.0);
    round.notes = { noteOf (60, 3.5, 0.5, "last"), restart (60, 0, 0.5, "first") };
    const auto meets = model::compileSnapshot (round);
    round.tieAcrossLoop = false;
    check (capped (*meets) == 2 && capped (*model::compileSnapshot (round)) == 0, "and one that ends on the loop end is cut by a piece at the clip's start, while the clip ties");

    int presets = 0, presetNotes = 0, presetCapped = 0, pieces = 0;
    for (const auto& p : model::clipPresets())
        if (const auto c = model::loadClipPreset (p.id))
        {
            const int shortFades = capped (*model::compileSnapshot (*c));
            if (p.id == "scattered-pieces")   // M9: made with Divide, so its pieces are cut by each other
            {
                pieces = shortFades;
                continue;
            }
            ++presets;
            presetNotes += (int) c->notes.size();
            presetCapped += shortFades;
        }
    check (presets == 17 && presetCapped == 0, fmt ("no note of the %d clip presets without pieces has a short fade (%d of %d notes)", presets, presetCapped, presetNotes));
    check (pieces >= 30, fmt ("%d of the 32 pieces of Scattered Pieces have one", pieces));
}
