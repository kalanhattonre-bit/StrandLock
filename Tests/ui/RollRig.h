#pragma once

// A roll with no window for the gesture tests: a ClipDocument, an EditHistory (the processor's undo, without the
// processor), and RollGestures writing into both. commit counts the undo steps pushed; the toasts and
// what the gestures let the person hear are kept in order. The clock, the keys and "the song runs" are the test's own.

#include "core/JsCompat.h"
#include "doc/ClipDocument.h"
#include "doc/EditHistory.h"
#include "model/Clip.h"
#include "params/ParamBridge.h"
#include "ui/roll/RollGestures.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace sl::test
{
    struct RollRig
    {
        params::NonParamAtomics atomics;
        doc::ClipDocument doc { atomics };
        doc::EditHistory history;
        int steps = 0;                      // undo steps pushed since the start
        std::vector<std::string> labels;    // their labels
        std::vector<std::string> toasts;
        std::vector<std::string> heard;     // "note n1", "chord n1", "tone 62 new", "tone 62.4", "let go", "stop"
        double clock = 0.0;                 // what the gestures read as the time (ms)
        ui::roll::Mods keys;                // the modifier keys as they are now, without a mouse event
        bool playing = false;               // Cubase or Preview runs
        int builds = 0;                     // how often the Build button was to pulse
        double toneVelocity = 0.0;          // the last tone's
        std::unique_ptr<ui::roll::RollGestures> g;

        /** What was heard since the last call, in one line: "note n1, let go". */
        std::string hearing()
        {
            std::string out;
            for (const auto& h : heard)
                out += (out.empty() ? "" : ", ") + h;
            heard.clear();
            return out;
        }

        explicit RollRig (const model::Clip& clip)
        {
            doc.replace (std::make_shared<const model::Clip> (clip));
            doc::DocState start;
            start.bank = model::bankOf (doc.current());
            start.np = doc.nonParam();
            history.reset (start);
            ui::roll::RollHost host { doc,
                                      [this] (const std::string& label)
                                      {
                                          const bool pushed = history.push (label, model::bankOf (doc.current()), doc.nonParam(), {});
                                          if (pushed)
                                          {
                                              ++steps;
                                              labels.push_back (label);
                                          }
                                          return pushed;
                                      },
                                      ui::roll::RollHearing {
                                          [this] (const std::string& id) { heard.push_back ("note " + id); },
                                          [this] (const std::string& id) { heard.push_back ("chord " + id); },
                                          [this] (double pitch, double velocity, bool again)
                                          {
                                              heard.push_back ("tone " + core::jsNumberToString (core::jsRound (pitch * 100.0) / 100.0) + (again ? " new" : ""));
                                              toneVelocity = velocity;
                                          },
                                          [this] { heard.push_back ("let go"); },
                                          [this] { heard.push_back ("stop"); },
                                          [this] { return playing; } },
                                      [this] (const std::string& t) { toasts.push_back (t); } };
            host.showBuild = [this] { ++builds; };
            host.now = [this] { return clock; };
            host.keys = [this] { return keys; };
            g = std::make_unique<ui::roll::RollGestures> (std::move (host));
        }

        RollRig (const RollRig&) = delete;
        RollRig& operator= (const RollRig&) = delete;

        ui::roll::RollGestures& gestures() noexcept { return *g; }

        /** The processor's undo, on the document alone. */
        bool undo()
        {
            const auto step = history.undo();
            if (! step)
                return false;
            doc.setNonParam (step->state.np);
            doc.replace (step->state.bank.slots[0].clip);
            return true;
        }

        std::optional<std::string> lastToast() const
        {
            if (toasts.empty())
                return std::nullopt;
            return toasts.back();
        }
    };
}
