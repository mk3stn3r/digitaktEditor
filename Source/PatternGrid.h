/*
    PatternGrid.h - the step grid: sixteen tracks down, steps across,
    laid out the way the machine itself is.

    Two bars are on screen at a time. The four orange buttons under M8 choose which two, the way the instrument's PAGE key does, so
    128 steps fit without scrolling and without the cells getting tiny.
*/

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "DigitaktCore.h"
#include "Groove.h"
#include "SamplePool.h"

class PatternGrid : public juce::Component,
                    public juce::TooltipClient
{
public:
    struct Listener
    {
        virtual ~Listener() = default;
        virtual void selectionChanged (int track, int step) = 0;
        /** Called before a mutation, so the pre-state can be captured for
            undo. Coalescing turns a drag into a single step. */
        virtual void aboutToEdit() {}
        virtual void patternEdited() = 0;
        /** Keys 1-8 play T1-T8. */
        virtual void padPlayed (int) {}
        /** Keys r and o. */
        virtual void recordKey (bool) {}
    };

    static constexpr int stepsPerPage = 32;     // two bars
    static constexpr int numPages     = 4;      // 128 steps

    PatternGrid();

    void setEditor (dtk::PatternEditor* e)
    {
        editor = e;
        selectedTrack = selectedStep = 0;
        page = 0;
        refreshPages();
        repaint();
    }

    void setListener (Listener* l) { listener = l; }

    /** Per-step probability is editor-only state, so the grid reads it from
        the groove rather than from the pattern. */
    void setGroove (dtk::Groove* g) { groove = g; repaint(); }

    /** Where the names in the sample menu come from. */
    void setPool (const SamplePool* p) { pool = p; }

    /** The slot a sample track plays wherever a step has none of its own.
        Goes through the listener, so it can be undone. */
    void setTrackSlot (int track, int slot);
    /** The samples to choose from; an item's ID is its slot plus one. */
    juce::PopupMenu sampleMenu (int track) const;
    /** Where a track's slot number is, which opens that menu. */
    juce::Rectangle<int> slotBounds (int track) const;

    /** Highlights the step currently sounding, or -1 when stopped. */
    void setPlayhead (int step, int64_t stepsSinceStart = -1)
    {
        if (step == playhead && stepsSinceStart == sinceStart) return;
        // Only the columns it leaves and enters, not the whole grid: this
        // runs on every step for as long as the pattern plays.
        repaintPlayhead();
        playhead = step;
        sinceStart = stepsSinceStart;
        refreshPages();
        repaintPlayhead();
    }

    int getSelectedTrack() const noexcept { return selectedTrack; }
    int getSelectedStep()  const noexcept { return selectedStep; }

    void setSelection (int track, int step)
    {
        if (editor == nullptr) return;
        selectedTrack = juce::jlimit (0, editor->numTracks() - 1, track);
        selectedStep  = juce::jlimit (0, editor->stepCount() - 1, step);
        // Walking off the edge of a page turns it, so the selected step is
        // always one you can see.
        page = selectedStep / stepsPerPage;
        refreshPages();
        if (listener != nullptr) listener->selectionChanged (selectedTrack, selectedStep);
        repaint();
    }

    int  getPage() const noexcept { return page; }

    /** Shows a page and moves the selection to the same place on it: a
        selection left behind would let the keyboard edit steps nobody sees. */
    void setPage (int newPage);

    /** Re-reads the pattern length. Call after changing it elsewhere. */
    void refreshPages();

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hoverSlot (-1); }
    juce::String getTooltip() override;
    bool keyPressed (const juce::KeyPress&) override;
    bool keyStateChanged (bool isKeyDown) override;

    /** Height needed to show every track without scrolling. */
    int idealHeight() const
    {
        const int tracks = editor != nullptr ? editor->numTracks() : 16;
        return headerHeight + tracks * rowHeight + pageBarHeight + 8;
    }

    static constexpr int minimumWidth = 56 + stepsPerPage * 22 + 8;

private:
    struct Cell { int track = -1, step = -1; };
    Cell cellAt (juce::Point<int>) const;
    juce::Rectangle<int> cellBounds (int track, int step) const;
    int trackLength (int track) const;
    int playedStep (int track) const;       // where the track is, playing
    int slotAt (juce::Point<int>) const;
    void hoverSlot (int track);
    void showSampleMenu (int track);
    juce::String slotName (int slot) const;
    void repaintPlayhead();
    int64_t sinceStart = -1;

    int cellWidth() const;
    int rowY (int track) const;
    int firstStep() const { return page * stepsPerPage; }
    void extendToPage();

    /** Lengthens the pattern to the end of the page: an arrow pushing a bar
        outwards. What it will do is spelled out in its tooltip. */
    class ExtendButton : public juce::Button
    {
    public:
        ExtendButton() : juce::Button ("Extend pattern") {}
        void paintButton (juce::Graphics&, bool over, bool down) override;
    };

    /** One of the four page buttons. */
    class PageButton : public juce::Button
    {
    public:
        PageButton() : juce::Button ({}) {}
        enum class State { inPattern, partly, pastEnd };
        void set (int pageIndex, State, bool shown, bool playing);
        void paintButton (juce::Graphics&, bool over, bool down) override;
    private:
        int index { 0 };
        State state { State::inPattern };
        bool shown { false }, playing { false };
    };

    static constexpr int labelWidth   = 56;
    static constexpr int headerHeight = 22;
    static constexpr int rowHeight    = 30;
    static constexpr int pageBarHeight = 38;
    static constexpr int pageButtonWidth = 58;    // just fits "97-128"

    PageButton pageButtons[numPages];
    ExtendButton extendButton;
    int page = 0;

    dtk::PatternEditor* editor = nullptr;
    Listener* listener = nullptr;
    int selectedTrack = 0, selectedStep = 0;
    int playhead = -1;
    dtk::Groove* groove = nullptr;
    const SamplePool* pool = nullptr;
    int hovered = -1;           // the track whose slot number the mouse is on
    struct Pad { bool down = false; juce::uint32 upSince = 0; } pads[8];
    bool dragValue = true;
    bool painting = false;      // a drag that began on a step

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PatternGrid)
};
