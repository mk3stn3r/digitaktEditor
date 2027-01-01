/*
    PanelComponent.h - the front of the emulated Digitakt: screen, keys, knobs.

    SPDX-License-Identifier: GPL-3.0-or-later
*/

#pragma once

#include <map>

#include <juce_gui_basics/juce_gui_basics.h>

#include "EmulatedDigitakt.h"

/** Any size with the same proportions. Without an operating system it asks for
    the file instead. */
class PanelComponent : public juce::Component,
                       public juce::FileDragAndDropTarget,
                       private juce::ChangeListener,
                       private juce::Timer
{
public:
    explicit PanelComponent (EmulatedDigitakt&);
    ~PanelComponent() override;

    static constexpr int baseWidth = 980, baseHeight = 590;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed (const juce::KeyPress&) override;
    void focusLost (FocusChangeType) override { letGoTyped (true); }
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int, int) override;

private:
    struct Button { int key; juce::Rectangle<float> area; juce::String name, second; };
    struct Dial { int knob, push; juce::Point<float> centre; float radius; juce::String name; double angle = 0.0; };

    void changeListenerCallback (juce::ChangeBroadcaster*) override { repaint(); }
    void timerCallback() override;
    void paintScreen (juce::Graphics&);
    void paintButton (juce::Graphics&, const Button&);
    void paintDial (juce::Graphics&, const Dial&);
    void set (int key, bool down);
    void release();
    Dial* dialAt (juce::Point<float>);
    void turn (Dial&, double notches);
    void chooseSamples();
    void addSamples (const juce::Array<juce::File>&);
    void chooseOs();
    void useOs (const juce::File&);
    void takeOs (const juce::File&);
    juce::Point<float> base (const juce::MouseEvent& e) const { return e.position.transformedBy (toBase); }

    static constexpr int volumeKnob = -1;

    EmulatedDigitakt& instrument;
    EmulatedDigitakt::Picture picture;
    std::vector<Button> buttons;
    std::vector<Dial> dials;
    juce::Rectangle<float> screen, samplesArea, powerArea, osArea;
    juce::AffineTransform toScreen, toBase;

    std::map<int, bool> held;               // true: it stays down when let go
    int pressed = 0;
    Dial* turning = nullptr;
    double dragged = 0.0, rest = 0.0;
    float lastY = 0.0f;
    // What is held on the computer's keyboard: key code -> key, 0 for one that
    // does nothing until it has been let go; and since when it is up. X11
    // repeats a held key as if it were let go and pressed again each time.
    struct Hold { int key; juce::uint32 upSince; };
    std::map<int, Hold> typed;
    void letGoTyped (bool all);
    juce::String note;
    juce::uint32 noteUntil = 0;
    std::unique_ptr<juce::FileChooser> chooser;

    JUCE_DECLARE_NON_COPYABLE (PanelComponent)
};
