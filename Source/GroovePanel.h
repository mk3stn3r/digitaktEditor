/*
    GroovePanel.h - swing, per-track override and timing shift.

    Modelled on Boutique's GroovePanelView: one global control, then the same
    two controls per track. The arrangement matters more than it looks - a
    single swing value is a drum machine, but swing you can take off one track
    is what makes a pattern sit.

    Per-step probability is not here. It belongs on the step, and lives in the
    grid's right-click menu.
*/

#pragma once

#include <functional>

#include <juce_gui_basics/juce_gui_basics.h>

#include "Groove.h"

class GroovePanel : public juce::Component
{
public:
    GroovePanel (dtk::Groove& grooveToEdit, std::function<void()> onChangeIn);

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    struct TrackRow
    {
        juce::ToggleButton override { "" };
        juce::Slider swing { juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight };
        juce::Slider shift { juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight };
        juce::Label name;
        juce::ComboBox cut;
    };

    void pushChange();

    dtk::Groove& groove;
    std::function<void()> onChange;

    juce::Label title, swingLabel, headerTrack, headerSwing, headerShift,
                headerCut, note;
    juce::Slider patternSwing { juce::Slider::LinearHorizontal,
                                juce::Slider::TextBoxRight };
    juce::TextButton resetButton { "Reset all" };
    juce::Viewport viewport;
    juce::Component trackHolder;

    // Audio tracks only: the MIDI tracks drive hosted plugins, where a shift
    // would fight whatever timing the instrument already has.
    static constexpr int numRows = 8;
    TrackRow rows[numRows];

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GroovePanel)
};
