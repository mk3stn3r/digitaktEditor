#include "GroovePanel.h"

namespace
{
    const juce::Colour bgColour  { 0xff1b1d21 };
    const juce::Colour textCol   { 0xffd8dee6 };
    const juce::Colour textDim   { 0xff7d858f };
    const juce::Colour accentCol { 0xff7fc7a8 };
}

GroovePanel::GroovePanel (dtk::Groove& grooveToEdit, std::function<void()> onChangeIn)
    : groove (grooveToEdit), onChange (std::move (onChangeIn))
{
    auto styleLabel = [this] (juce::Label& l, const juce::String& text,
                              float size, bool bold = false)
    {
        addAndMakeVisible (l);
        l.setText (text, juce::dontSendNotification);
        l.setColour (juce::Label::textColourId, bold ? textCol : textDim);
        l.setFont (juce::FontOptions (size, bold ? juce::Font::bold
                                                 : juce::Font::plain));
    };

    styleLabel (title, "Pattern swing", 13.0f, true);
    styleLabel (headerTrack, "Track", 11.5f);
    styleLabel (headerSwing, "Swing (own)", 11.5f);
    styleLabel (headerShift, "Shift (ms)", 11.5f);
    styleLabel (headerCut, "Cut group", 11.5f);

    addAndMakeVisible (patternSwing);
    patternSwing.setRange (dtk::Groove::straightSwing, dtk::Groove::maxSwing, 0.5);
    patternSwing.setValue (groove.swing, juce::dontSendNotification);
    patternSwing.setTextValueSuffix (" %");
    patternSwing.onValueChange = [this]
    {
        groove.swing = patternSwing.getValue();
        pushChange();
    };

    addAndMakeVisible (resetButton);
    resetButton.onClick = [this]
    {
        // Lengths are set in the pattern view, not here, so they stay.
        const auto before = groove;
        groove.clear();
        for (size_t i = 0; i < groove.tracks.size(); ++i)
            groove.tracks[i].length = before.tracks[i].length;
        patternSwing.setValue (groove.swing, juce::dontSendNotification);
        for (int i = 0; i < numRows; ++i)
        {
            rows[i].override.setToggleState (false, juce::dontSendNotification);
            rows[i].swing.setValue (dtk::Groove::straightSwing, juce::dontSendNotification);
            rows[i].swing.setEnabled (false);
            rows[i].shift.setValue (0.0, juce::dontSendNotification);
            rows[i].cut.setSelectedId (1, juce::dontSendNotification);
        }
        pushChange();
    };

    for (int i = 0; i < numRows; ++i)
    {
        auto& r = rows[i];
        auto& track = groove.tracks[(size_t) i];

        trackHolder.addAndMakeVisible (r.name);
        r.name.setText ("T" + juce::String (i + 1), juce::dontSendNotification);
        r.name.setColour (juce::Label::textColourId, textCol);
        r.name.setFont (juce::FontOptions (12.0f, juce::Font::bold));

        trackHolder.addAndMakeVisible (r.override);
        r.override.setToggleState (track.swingOverride.has_value(),
                                   juce::dontSendNotification);
        r.override.onClick = [this, i]
        {
            auto& t = groove.tracks[(size_t) i];
            if (rows[i].override.getToggleState())
                t.swingOverride = rows[i].swing.getValue();
            else
                t.swingOverride.reset();

            rows[i].swing.setEnabled (rows[i].override.getToggleState());
            pushChange();
        };

        trackHolder.addAndMakeVisible (r.swing);
        r.swing.setRange (dtk::Groove::straightSwing, dtk::Groove::maxSwing, 0.5);
        r.swing.setValue (track.swingOverride.value_or (dtk::Groove::straightSwing),
                          juce::dontSendNotification);
        r.swing.setEnabled (track.swingOverride.has_value());
        r.swing.setTextValueSuffix (" %");
        r.swing.onValueChange = [this, i]
        {
            if (rows[i].override.getToggleState())
            {
                groove.tracks[(size_t) i].swingOverride = rows[i].swing.getValue();
                pushChange();
            }
        };

        trackHolder.addAndMakeVisible (r.cut);
        r.cut.addItem ("Own", 1);
        r.cut.addItem ("Off", 2);
        for (int gi = 1; gi <= 4; ++gi)
            r.cut.addItem ("Group " + juce::String (gi), 2 + gi);

        const int cutId = [&]
        {
            switch (track.cutGroup)
            {
                case dtk::CutGroup::own:    return 1;
                case dtk::CutGroup::off:    return 2;
                case dtk::CutGroup::group1: return 3;
                case dtk::CutGroup::group2: return 4;
                case dtk::CutGroup::group3: return 5;
                case dtk::CutGroup::group4: return 6;
            }
            return 1;
        }();
        r.cut.setSelectedId (cutId, juce::dontSendNotification);
        r.cut.onChange = [this, i]
        {
            switch (rows[i].cut.getSelectedId())
            {
                case 2:  groove.tracks[(size_t) i].cutGroup = dtk::CutGroup::off; break;
                case 3:  groove.tracks[(size_t) i].cutGroup = dtk::CutGroup::group1; break;
                case 4:  groove.tracks[(size_t) i].cutGroup = dtk::CutGroup::group2; break;
                case 5:  groove.tracks[(size_t) i].cutGroup = dtk::CutGroup::group3; break;
                case 6:  groove.tracks[(size_t) i].cutGroup = dtk::CutGroup::group4; break;
                default: groove.tracks[(size_t) i].cutGroup = dtk::CutGroup::own; break;
            }
            pushChange();
        };

        trackHolder.addAndMakeVisible (r.shift);
        r.shift.setRange (0.0, dtk::Groove::maxShiftMs, 0.5);
        r.shift.setValue (track.timingShiftMs, juce::dontSendNotification);
        r.shift.onValueChange = [this, i]
        {
            groove.tracks[(size_t) i].timingShiftMs = rows[i].shift.getValue();
            pushChange();
        };
    }

    viewport.setViewedComponent (&trackHolder, false);
    viewport.setScrollBarsShown (true, false);
    addAndMakeVisible (viewport);

    styleLabel (note,
        "Swing delays the off-beats; a shift moves every step of that track. "
        "A cut group lets one track silence another - a closed hat choking an "
        "open one. "
        "Both shape local playback and what Drive sends to the instrument - "
        "they are stored in a .groove file beside the pattern, never written "
        "into the dump, because those byte offsets are not identified.",
        11.0f);
    note.setJustificationType (juce::Justification::topLeft);
}

void GroovePanel::pushChange()
{
    if (onChange) onChange();
}

void GroovePanel::paint (juce::Graphics& g)
{
    g.fillAll (bgColour);
    g.setColour (accentCol.withAlpha (0.25f));
    g.drawHorizontalLine (74, 12.0f, (float) getWidth() - 12.0f);
}

void GroovePanel::resized()
{
    auto area = getLocalBounds().reduced (12);

    auto top = area.removeFromTop (28);
    title.setBounds (top.removeFromLeft (110));
    patternSwing.setBounds (top.removeFromLeft (250).reduced (2));
    top.removeFromLeft (8);
    resetButton.setBounds (top.removeFromLeft (90).reduced (2));

    area.removeFromTop (18);

    auto header = area.removeFromTop (18);
    headerTrack.setBounds (header.removeFromLeft (64));
    headerSwing.setBounds (header.removeFromLeft (210));
    headerShift.setBounds (header.removeFromLeft (190));
    headerCut  .setBounds (header.removeFromLeft (110));

    note.setBounds (area.removeFromBottom (64));
    area.removeFromBottom (6);

    viewport.setBounds (area);
    trackHolder.setSize (juce::jmax (area.getWidth() - 10, 660), numRows * 30);

    for (int i = 0; i < numRows; ++i)
    {
        auto row = juce::Rectangle<int> (0, i * 30, trackHolder.getWidth(), 30);
        rows[i].name.setBounds (row.removeFromLeft (32));
        rows[i].override.setBounds (row.removeFromLeft (30));
        rows[i].swing.setBounds (row.removeFromLeft (182).reduced (2));
        row.removeFromLeft (8);
        rows[i].shift.setBounds (row.removeFromLeft (182).reduced (2));
        row.removeFromLeft (8);
        rows[i].cut.setBounds (row.removeFromLeft (100).reduced (2));
    }
}
