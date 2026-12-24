#pragma once

// Undo (PLUGIN-PLAN 2.4): model::VersionHistory over the whole document state,
// DocState { Bank bank; NonParamState np; ParamValues pv; }. The clips and the non-parameter state are shared
// immutable versions, so an undo step costs only the notes it changed.
//
// M8.5 (7.11 decision 10): one history for the whole bank. Each step remembers the slot it was made in, and Undo and Redo select
// that slot first. Which slot is selected is no part of a state, so selecting one is never a step.
//
// Undo and automation: when an action is pushed, pv copies the previous state's values and overwrites only the
// parameters that action changed. Undo and Redo then write only the parameters whose pv differs between the
// two states, so a value Cubase automation moved in between is never put back by Undo. Bypass is the host's and
// never part of a state (it is kept at its default in pv).
//
// Message thread only.

#include "ClipDocument.h"

#include "model/Bank.h"
#include "model/History.h"
#include "params/ParamIds.h"
#include "state/StateFormat.h"
#include "state/StateChunks.h"

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace sl::doc
{
    /** Every parameter's plain value (the state's PARM values), in the frozen order. */
    using ParamValues = std::array<float, params::kNumParams>;

    /** What "Reset everything" (T1, plan 7.14 decision 26) changes beside the document and the parameters, for its Undo: the editor
        settings in the project (UIST) before and after it, the project's "Keep the sound" switch, and what the project carried
        that this version does not know (a new instance carries none). */
    struct ResetRest
    {
        state::UiState uiBefore, uiAfter;
        bool keepInProjectBefore = true;
        std::vector<state::ParmEntry> parmExtras;
        state::Bytes parmTrailing;
        state::KeptLayout kept;
    };

    struct DocState
    {
        model::Bank bank;
        NonParamState np;
        ParamValues pv {};

        // The step that made this state: the slot Redo selects, and the one Undo selects when it takes the step back. They differ
        // only for a kit, which brings its own selected slot: Undo goes back to the slot the person was in.
        int slot = 0;
        int undoSlot = 0;

        // The last Reset everything before this state (none: null). The steps after a reset keep it, so the step where it changes
        // is the reset itself.
        std::shared_ptr<const ResetRest> rest;
    };

    /** The same bank (sameBank; the steps' slots do not count), the same non-parameter state, the same rest, and every pv value the
        same bits. */
    struct SameDocState
    {
        bool operator() (const DocState& a, const DocState& b) const;
    };

    class EditHistory
    {
    public:
        explicit EditHistory (int limit = model::kHistoryLimit);

        /** Forgets everything and starts from state, labelled "start" (a new instance, a state load). */
        void reset (DocState state);

        /** Adds an action after the current state: its bank and non-parameter state, the parameters it
            changed (index, new plain value; every other pv value is the previous state's), and the slot it was made in (undoSlot:
            another one for Undo). False (nothing added) when the result is the same state as the current one, or before any reset. */
        bool push (std::string label, model::Bank bank, NonParamState np, const std::vector<std::pair<int, float>>& changedParams, int slot = 0,
                   std::optional<int> undoSlot = std::nullopt, std::shared_ptr<const ResetRest> rest = nullptr);

        /** A step to apply: the state reached, and the parameters to write (those whose pv differs between the
            state left and the state reached), with their values. */
        struct Step
        {
            DocState state;
            std::vector<std::pair<int, float>> params;
            std::string label;   // the action undone or redone
            int slot = 0;        // the slot to select: the one that action was made in
            std::shared_ptr<const ResetRest> undoneReset, redoneReset;   // set when that action is Reset everything
        };

        std::optional<Step> undo();
        std::optional<Step> redo();

        bool canUndo() const noexcept { return history.canUndo(); }
        bool canRedo() const noexcept { return history.canRedo(); }
        std::optional<std::string> undoLabel() const { return history.undoLabel(); }
        std::optional<std::string> redoLabel() const { return history.redoLabel(); }

        std::optional<DocState> current() const { return history.current(); }
        std::size_t size() const noexcept { return history.size(); }

    private:
        static std::vector<std::pair<int, float>> differences (const ParamValues& from, const ParamValues& to);

        model::VersionHistory<DocState, SameDocState> history;
    };
}
