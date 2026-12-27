/*
    UndoHistory.h - snapshot undo/redo.

    A port of Boutique's UndoHistory (Models/UndoHistory.swift): generic, pure,
    and testable with no UI and no audio attached.

    Two details carry the design:

      * Pre-state semantics. `recordBeforeChange` runs BEFORE a mutation and
        stores the state as it was. That is what makes undo mean "put it back",
        without the caller having to reason about ordering.

      * Coalescing. Changes that arrive inside a short window share one undo
        step, so dragging a slider is one entry rather than eighty.
*/

#pragma once

#include <chrono>
#include <cstddef>
#include <optional>
#include <vector>

template <typename State>
class UndoHistory
{
public:
    using Clock = std::chrono::steady_clock;
    using TimePoint = Clock::time_point;

    explicit UndoHistory (size_t limitIn = 100,
                          std::chrono::milliseconds coalescingIn
                              = std::chrono::milliseconds (300))
        : limit (limitIn), coalescing (coalescingIn) {}

    bool canUndo() const noexcept { return ! undoStack.empty(); }
    bool canRedo() const noexcept { return ! redoStack.empty(); }

    size_t undoDepth() const noexcept { return undoStack.size(); }
    size_t redoDepth() const noexcept { return redoStack.size(); }

    /** Call with the current state BEFORE changing anything. */
    void recordBeforeChange (const State& state, TimePoint now = Clock::now())
    {
        // Any new edit invalidates the redo branch.
        redoStack.clear();

        if (lastRecord.has_value() && (now - *lastRecord) < coalescing)
        {
            // Still the same gesture: the pre-state is already on the stack.
            lastRecord = now;
            return;
        }

        undoStack.push_back (state);
        if (undoStack.size() > limit)
            undoStack.erase (undoStack.begin());

        lastRecord = now;
    }

    /** Returns the state to restore, or nullopt when there is nothing to undo. */
    std::optional<State> undo (const State& current)
    {
        if (undoStack.empty()) return std::nullopt;

        State previous = std::move (undoStack.back());
        undoStack.pop_back();
        redoStack.push_back (current);

        // End the coalescing window, so the next edit starts a fresh step
        // rather than merging into the one we just stepped out of.
        lastRecord.reset();
        return previous;
    }

    std::optional<State> redo (const State& current)
    {
        if (redoStack.empty()) return std::nullopt;

        State next = std::move (redoStack.back());
        redoStack.pop_back();
        undoStack.push_back (current);

        lastRecord.reset();
        return next;
    }

    /** Dropped on a new document: an undo across that boundary is nonsense. */
    void clear()
    {
        undoStack.clear();
        redoStack.clear();
        lastRecord.reset();
    }

    /** Ends the current coalescing window without recording anything, so the
        next change is its own step. Used when a gesture finishes. */
    void breakCoalescing() { lastRecord.reset(); }

private:
    std::vector<State> undoStack, redoStack;
    std::optional<TimePoint> lastRecord;
    size_t limit;
    std::chrono::milliseconds coalescing;
};
