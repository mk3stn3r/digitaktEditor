/*
    ArrangePanel.h - the pattern chain and the phrase lanes.

    Two arrangement-level ideas from Boutique, in one tab because they answer
    the same question: what plays, and when.

      * The chain steps through the patterns that are loaded. On a Digitakt
        that means a downloaded project's own slots, not invented banks.
      * Phrase lanes hold a loop and a grid of cells deciding which slice of
        it plays where.
*/

#pragma once

#include <functional>

#include <juce_gui_basics/juce_gui_basics.h>

#include "PatternChain.h"
#include "PhraseLanes.h"
#include "SamplePool.h"

class ArrangePanel : public juce::Component,
                     private juce::ListBoxModel
{
public:
    struct Listener
    {
        virtual ~Listener() = default;
        /** Names of the loaded patterns, for the "add to chain" menu. */
        virtual juce::StringArray patternNames() = 0;
        virtual void chainChanged() = 0;
        virtual void phraseChanged() = 0;
        virtual void statusMessage (const juce::String&, bool isError) = 0;
    };

    ArrangePanel (dtk::PatternChain&, dtk::phrase::Section&, SamplePool&);

    void setListener (Listener* l) { listener = l; }
    void refresh();

    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;

private:
    int  getNumRows() override;
    void paintListBoxItem (int row, juce::Graphics&, int w, int h, bool) override;

    void addEntry();
    void rebuildLaneControls();

    struct LaneRow
    {
        juce::Label name;
        juce::ComboBox slot, grid, bars;
        juce::Slider volume { juce::Slider::LinearHorizontal,
                              juce::Slider::NoTextBox };
        juce::ToggleButton mute { "M" }, solo { "S" };
    };

    /** The cell grid: click toggles, right-click cycles the ratchet count. */
    class CellGrid : public juce::Component
    {
    public:
        CellGrid (dtk::phrase::Section& s, std::function<void()> onEdit)
            : section (s), onChange (std::move (onEdit)) {}

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;

    private:
        dtk::phrase::Section& section;
        std::function<void()> onChange;
    };

    dtk::PatternChain& chain;
    dtk::phrase::Section& section;
    SamplePool& pool;
    Listener* listener = nullptr;

    juce::Label chainTitle, phraseTitle, hint;
    juce::ListBox chainList { "chain", this };
    juce::TextButton addButton { "Add..." }, removeButton { "Remove" },
                     clearButton { "Clear" };
    juce::ToggleButton chainEnabled { "Play the chain" };

    juce::ComboBox phraseBars, phraseOverlap;
    juce::Label phraseBarsLabel, phraseOverlapLabel;
    LaneRow laneRows[dtk::phrase::maxLanes];
    CellGrid cells { section, [this] { if (listener) listener->phraseChanged(); } };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ArrangePanel)
};
