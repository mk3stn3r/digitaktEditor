#include "PatternBankBar.h"

namespace
{
    // The yellow-green of the Digitakt's own display.
    const juce::Colour ledOn   { 0xffd2f03c };
    const juce::Colour ledBack { 0xff0d1006 };

    // Segments a-g, one bit each, for 0-9.
    const int segmentsFor[] = { 0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f };

    /** A bar with pointed ends, the way the segments of a real display meet. */
    juce::Path segment (juce::Point<float> a, juce::Point<float> b, float w)
    {
        const bool flat = juce::exactlyEqual (a.y, b.y);
        const float h = w * 0.5f, gap = 0.7f;
        juce::Path p;
        if (flat)
        {
            a.x += gap; b.x -= gap;
            p.startNewSubPath (a);
            p.lineTo (a.x + h, a.y - h); p.lineTo (b.x - h, b.y - h); p.lineTo (b);
            p.lineTo (b.x - h, b.y + h); p.lineTo (a.x + h, a.y + h);
        }
        else
        {
            a.y += gap; b.y -= gap;
            p.startNewSubPath (a);
            p.lineTo (a.x + h, a.y + h); p.lineTo (b.x + h, b.y - h); p.lineTo (b);
            p.lineTo (b.x - h, b.y - h); p.lineTo (a.x - h, a.y + h);
        }
        p.closeSubPath();
        return p;
    }

    void drawDigit (juce::Graphics& g, juce::Rectangle<float> box, int digit, float brightness)
    {
        const float w = 3.6f;
        const auto r = box.withSizeKeepingCentre (13.0f, 22.0f);
        const float l = r.getX(), x = r.getRight(), t = r.getY(), m = r.getCentreY(), b = r.getBottom();

        const juce::Path parts[] = {
            segment ({ l, t }, { x, t }, w), segment ({ x, t }, { x, m }, w),
            segment ({ x, m }, { x, b }, w), segment ({ l, b }, { x, b }, w),
            segment ({ l, m }, { l, b }, w), segment ({ l, t }, { l, m }, w),
            segment ({ l, m }, { x, m }, w) };

        const auto slant = juce::AffineTransform::shear (-0.09f, 0.0f)
                               .translated (0.09f * box.getCentreY(), 0.0f);

        for (int i = 0; i < 7; ++i)
        {
            auto p = parts[i];
            p.applyTransform (slant);
            const bool lit = (segmentsFor[digit] >> i) & 1;
            if (lit)
            {
                g.setColour (ledOn.withAlpha (0.22f * brightness));
                g.strokePath (p, juce::PathStrokeType (2.4f));
            }
            // Unlit segments stay faintly visible, as they do on the real thing.
            g.setColour (lit ? ledOn.withAlpha (brightness) : ledOn.withAlpha (0.08f));
            g.fillPath (p);
        }
    }
}

PatternBankBar::PatternBankBar()
{
    addAndMakeVisible (leds);
    addAndMakeVisible (saveButton);
    addAndMakeVisible (info);

    // The grid keeps the keyboard, so its shortcuts go on working.
    for (auto* c : { (juce::Component*) &leds, (juce::Component*) &saveButton })
    {
        c->setWantsKeyboardFocus (false);
        c->setMouseClickGrabsKeyboardFocus (false);
    }

    saveButton.onClick = [this] { if (onSave) onSave(); };
    info.setColour (juce::Label::textColourId, juce::Colour (0xff7d858f));
    info.setFont (juce::FontOptions (12.0f));
    show (1, false, false, {});
}

void PatternBankBar::show (int number, bool stored, bool unsaved,
                           const juce::String& description)
{
    leds.number = number;
    leds.stored = stored;
    leds.repaint();
    saveButton.setButtonText ("Save " + twoDigits (number) + (unsaved ? " *" : ""));
    info.setText (description, juce::dontSendNotification);
}

void PatternBankBar::resized()
{
    auto r = getLocalBounds().withTrimmedLeft (4).withSizeKeepingCentre (getWidth() - 4, digitSize);
    leds.setBounds (r.removeFromLeft (2 * digitSize));
    r.removeFromLeft (8);
    saveButton.setBounds (r.removeFromLeft (84).reduced (0, 3));
    r.removeFromLeft (8);
    info.setBounds (r);
}

void PatternBankBar::Leds::paint (juce::Graphics& g)
{
    const auto mouse = getMouseXYRelative();

    for (int i = 0; i < 2; ++i)
    {
        const juce::Rectangle<int> cell (i * digitSize, 0, digitSize, digitSize);
        const auto box = cell.toFloat().reduced (1.0f);
        g.setColour (ledBack);
        g.fillRoundedRectangle (box, 3.0f);

        // Which half you are about to press.
        if (isMouseOver() && cell.contains (mouse))
        {
            const bool up = mouse.y < digitSize / 2;
            g.setColour (juce::Colours::white.withAlpha (0.09f));
            g.fillRect (up ? cell.reduced (2).withHeight (digitSize / 2 - 2)
                           : cell.reduced (2).withTrimmedTop (digitSize / 2 - 2));
        }

        drawDigit (g, box, i == 0 ? number / 10 : number % 10, stored ? 1.0f : 0.55f);
        g.setColour (juce::Colour (0xff3e4722));
        g.drawRoundedRectangle (box, 3.0f, 1.0f);
    }
}

void PatternBankBar::Leds::choose (int n)
{
    if (n != number && owner.onSelect) owner.onSelect (n);
}

void PatternBankBar::Leds::mouseDown (const juce::MouseEvent& e)
{
    const bool up = e.y < digitSize / 2;

    if (e.x < digitSize)
    {
        // Tens on their own: 95 goes to 05, not to a number nobody asked for.
        const int tens = (number / 10 + (up ? 1 : 9)) % 10;
        choose (juce::jmax (lowest, tens * 10 + number % 10));
        return;
    }
    const int n = number + (up ? 1 : -1);
    choose (n > highest ? lowest : n < lowest ? highest : n);
}

void PatternBankBar::Leds::mouseWheelMove (const juce::MouseEvent&,
                                           const juce::MouseWheelDetails& w)
{
    // Trackpads send many small movements; count them up to one step.
    wheel += w.isReversed ? -w.deltaY : w.deltaY;
    if (std::abs (wheel) < 0.1f) return;
    const int n = number + (wheel > 0 ? 1 : -1);
    wheel = 0.0f;
    choose (n > highest ? lowest : n < lowest ? highest : n);
}
