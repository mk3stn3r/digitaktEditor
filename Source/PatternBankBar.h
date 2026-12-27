/*
    PatternBankBar.h - the strip above the grid: a two-digit LED pattern
    number, a save button, and what is stored under that number.

    Each digit is a 32 x 32 seven-segment display. Clicking its upper half
    counts up and its lower half down; the mouse wheel steps through one by
    one. The left digit moves in tens.
*/

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

class PatternBankBar : public juce::Component
{
public:
    static constexpr int digitSize = 32;
    static constexpr int height = digitSize + 8;
    static constexpr int lowest = 1, highest = 99;

    PatternBankBar();

    std::function<void (int)> onSelect;
    std::function<void()> onSave;

    /** `stored` lights the digits fully; an empty number is dimmer. */
    void show (int number, bool stored, bool unsaved, const juce::String& description);

    static juce::String twoDigits (int n) { return juce::String (n).paddedLeft ('0', 2); }

    void resized() override;

private:
    class Leds : public juce::Component
    {
    public:
        explicit Leds (PatternBankBar& o) : owner (o) { setRepaintsOnMouseActivity (true); }
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override { repaint(); }
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
        int number { 1 };
        bool stored { false };
    private:
        void choose (int);
        PatternBankBar& owner;
        float wheel { 0.0f };
    };

    Leds leds { *this };
    juce::TextButton saveButton;
    juce::Label info;
};
