#include "ArrangePanel.h"

namespace
{
    const juce::Colour bgColour   { 0xff1b1d21 };
    const juce::Colour rowAlt     { 0xff212429 };
    const juce::Colour textCol    { 0xffd8dee6 };
    const juce::Colour textDim    { 0xff7d858f };
    const juce::Colour accentCol  { 0xff7fc7a8 };
    const juce::Colour cellOn     { 0xff4c8ed9 };
    const juce::Colour cellOff    { 0xff2f333a };
    const juce::Colour ratchetCol { 0xffe0a33c };

    constexpr int cellSize = 22;

    // The lane controls, added up once. Taking a width that is smaller than
    // the row needs is what squeezed the volume slider to a dot.
    constexpr int laneNameWidth   = 26;
    constexpr int laneSlotWidth   = 150;
    constexpr int laneGridWidth   = 62;
    constexpr int laneBarsWidth   = 78;
    constexpr int laneVolumeWidth = 90;
    constexpr int laneToggleWidth = 38;
    constexpr int laneControlsWidth = laneNameWidth + laneSlotWidth + laneGridWidth
                                    + laneBarsWidth + laneVolumeWidth
                                    + 2 * laneToggleWidth;
    constexpr int laneGridGap = 16;
}

//==============================================================================
ArrangePanel::ArrangePanel (dtk::PatternChain& c, dtk::phrase::Section& s,
                            SamplePool& p)
    : chain (c), section (s), pool (p)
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

    styleLabel (chainTitle, "Pattern chain", 13.0f, true);
    styleLabel (phraseTitle, "Phrase lanes", 13.0f, true);
    styleLabel (phraseBarsLabel, "Bars", 11.5f);
    styleLabel (phraseOverlapLabel, "Overlap", 11.5f);

    addAndMakeVisible (chainList);
    chainList.setColour (juce::ListBox::backgroundColourId, bgColour);
    chainList.setRowHeight (22);

    auto add = [this] (juce::TextButton& b, std::function<void()> fn)
    {
        addAndMakeVisible (b);
        b.onClick = std::move (fn);
    };
    add (addButton, [this] { addEntry(); });
    add (removeButton, [this]
    {
        chain.removeAt (chainList.getSelectedRow());
        refresh();
        if (listener) listener->chainChanged();
    });
    add (clearButton, [this]
    {
        chain.clear();
        chainEnabled.setToggleState (false, juce::dontSendNotification);
        refresh();
        if (listener) listener->chainChanged();
    });

    addAndMakeVisible (chainEnabled);
    chainEnabled.setColour (juce::ToggleButton::textColourId, textCol);
    chainEnabled.onClick = [this]
    {
        chain.enabled = chainEnabled.getToggleState();
        if (chain.enabled && chain.empty())
        {
            chain.enabled = false;
            chainEnabled.setToggleState (false, juce::dontSendNotification);
            if (listener) listener->statusMessage ("The chain is empty - add "
                                                   "patterns to it first.", true);
            return;
        }
        if (chain.enabled) chain.reset();
        if (listener) listener->chainChanged();
    };

    //== phrase ===============================================================
    addAndMakeVisible (phraseBars);
    for (int b : { 1, 2, 4, 8 }) phraseBars.addItem (juce::String (b), b);
    phraseBars.setSelectedId (section.bars, juce::dontSendNotification);
    phraseBars.onChange = [this]
    {
        section.bars = juce::jmax (1, phraseBars.getSelectedId());
        for (auto& lane : section.lanes) lane.resizeCells (section.bars);
        resized();
        cells.repaint();
        if (listener) listener->phraseChanged();
    };

    addAndMakeVisible (phraseOverlap);
    phraseOverlap.addItem ("Free", 1);
    phraseOverlap.addItem ("Exclusive", 2);
    phraseOverlap.setSelectedId (
        section.overlap == dtk::phrase::Overlap::free ? 1 : 2,
        juce::dontSendNotification);
    phraseOverlap.onChange = [this]
    {
        section.overlap = phraseOverlap.getSelectedId() == 2
            ? dtk::phrase::Overlap::exclusive : dtk::phrase::Overlap::free;
        if (listener) listener->phraseChanged();
    };

    // One row on screen, one lane in the model: a row with nothing behind it
    // is a dead control, and an empty lane costs nothing because playback
    // skips any lane with no loop.
    if ((int) section.lanes.size() < dtk::phrase::maxLanes)
        section.lanes.resize ((size_t) dtk::phrase::maxLanes);
    for (auto& lane : section.lanes) lane.resizeCells (section.bars);
    for (auto& lane : section.lanes) lane.resizeCells (section.bars);

    rebuildLaneControls();
    addAndMakeVisible (cells);

    styleLabel (hint,
        "The chain switches pattern at the loop point, never mid-bar. Picking a "
        "pattern by hand takes the chain off.\n"
        "A lane plays slices of its loop where cells are on; right-click a cell "
        "for ratchets. Loops are not stretched, so one recorded at another tempo "
        "runs out before the next strike - that is the sound, not a fault.",
        11.0f);
    hint.setJustificationType (juce::Justification::topLeft);

    refresh();
}

void ArrangePanel::rebuildLaneControls()
{
    for (int i = 0; i < dtk::phrase::maxLanes; ++i)
    {
        auto& r = laneRows[i];
        const bool exists = i < (int) section.lanes.size();

        addAndMakeVisible (r.name);
        r.name.setText ("L" + juce::String (i + 1), juce::dontSendNotification);
        r.name.setColour (juce::Label::textColourId, exists ? textCol : textDim);
        r.name.setFont (juce::FontOptions (12.0f, juce::Font::bold));

        addAndMakeVisible (r.slot);
        r.slot.clear (juce::dontSendNotification);
        r.slot.addItem ("(no loop)", 1);
        for (int s = SamplePool::firstUsableSlot; s <= SamplePool::lastUsableSlot; ++s)
            if (! pool.slot (s).empty())
                r.slot.addItem (juce::String (s) + "  " + pool.slot (s).name, s + 1);

        if (exists)
            r.slot.setSelectedId (section.lanes[(size_t) i].slot + 1,
                                  juce::dontSendNotification);
        r.slot.setEnabled (exists);
        r.slot.onChange = [this, i]
        {
            if (i >= (int) section.lanes.size()) return;
            section.lanes[(size_t) i].slot = juce::jmax (0, laneRows[i].slot.getSelectedId() - 1);
            cells.repaint();
            if (listener) listener->phraseChanged();
        };

        addAndMakeVisible (r.grid);
        r.grid.clear (juce::dontSendNotification);
        r.grid.addItem ("1/4", 4);
        r.grid.addItem ("1/8", 8);
        r.grid.addItem ("1/16", 16);
        if (exists)
            r.grid.setSelectedId ((int) section.lanes[(size_t) i].grid,
                                  juce::dontSendNotification);
        r.grid.setEnabled (exists);
        r.grid.onChange = [this, i]
        {
            if (i >= (int) section.lanes.size()) return;
            section.lanes[(size_t) i].grid =
                (dtk::phrase::Grid) laneRows[i].grid.getSelectedId();
            section.lanes[(size_t) i].resizeCells (section.bars);
            cells.repaint();
            if (listener) listener->phraseChanged();
        };

        addAndMakeVisible (r.bars);
        r.bars.clear (juce::dontSendNotification);
        for (int b : { 1, 2, 4, 8 })
            r.bars.addItem (juce::String (b) + " bar" + (b > 1 ? "s" : ""), b);
        if (exists)
            r.bars.setSelectedId (section.lanes[(size_t) i].loopBars,
                                  juce::dontSendNotification);
        r.bars.setEnabled (exists);
        r.bars.onChange = [this, i]
        {
            if (i >= (int) section.lanes.size()) return;
            section.lanes[(size_t) i].loopBars = juce::jmax (1, laneRows[i].bars.getSelectedId());
            if (listener) listener->phraseChanged();
        };

        addAndMakeVisible (r.volume);
        // The default track is nearly invisible on this background, and a
        // volume you cannot read is a volume you will not touch.
        r.volume.setColour (juce::Slider::backgroundColourId, cellOff);
        r.volume.setColour (juce::Slider::trackColourId, accentCol.withAlpha (0.55f));
        r.volume.setColour (juce::Slider::thumbColourId, accentCol);
        r.volume.setRange (0.0, 1.0, 0.01);
        r.volume.setValue (exists ? section.lanes[(size_t) i].volume : 1.0,
                           juce::dontSendNotification);
        r.volume.setEnabled (exists);
        r.volume.onValueChange = [this, i]
        {
            if (i >= (int) section.lanes.size()) return;
            section.lanes[(size_t) i].volume = (float) laneRows[i].volume.getValue();
            if (listener) listener->phraseChanged();
        };

        for (auto* toggle : { &r.mute, &r.solo })
        {
            addAndMakeVisible (*toggle);
            toggle->setColour (juce::ToggleButton::textColourId, textDim);
            toggle->setEnabled (exists);
        }
        r.mute.setToggleState (exists && section.lanes[(size_t) i].muted,
                               juce::dontSendNotification);
        r.solo.setToggleState (exists && section.lanes[(size_t) i].soloed,
                               juce::dontSendNotification);
        r.mute.onClick = [this, i]
        {
            if (i >= (int) section.lanes.size()) return;
            section.lanes[(size_t) i].muted = laneRows[i].mute.getToggleState();
            if (listener) listener->phraseChanged();
        };
        r.solo.onClick = [this, i]
        {
            if (i >= (int) section.lanes.size()) return;
            section.lanes[(size_t) i].soloed = laneRows[i].solo.getToggleState();
            if (listener) listener->phraseChanged();
        };
    }
}

//==============================================================================
void ArrangePanel::addEntry()
{
    if (listener == nullptr) return;

    const auto names = listener->patternNames();
    if (names.isEmpty())
    {
        listener->statusMessage ("No patterns are loaded to chain. Download a "
                                 "whole project to get all of them at once.", true);
        return;
    }

    juce::PopupMenu menu;
    for (int i = 0; i < names.size(); ++i)
        menu.addItem (i + 1, names[i]);

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (addButton),
        [this] (int result)
        {
            if (result <= 0) return;
            if (! chain.add (result - 1))
            {
                if (listener) listener->statusMessage (
                    "The chain is full at " + juce::String (dtk::PatternChain::maxEntries)
                    + " entries.", true);
                return;
            }
            refresh();
            if (listener) listener->chainChanged();
        });
}

void ArrangePanel::refresh()
{
    chainEnabled.setToggleState (chain.enabled, juce::dontSendNotification);
    chainList.updateContent();
    chainList.repaint();

    // Rebuilt rather than repainted: the slot menus are a view of the pool,
    // and the pool changes under us.
    rebuildLaneControls();
    resized();
    cells.repaint();
    repaint();
}

int ArrangePanel::getNumRows() { return (int) chain.size(); }

void ArrangePanel::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool sel)
{
    if (row < 0 || row >= (int) chain.size()) return;

    const bool playing = chain.enabled && row == chain.position;
    g.fillAll (sel ? rowAlt.brighter (0.25f) : (row % 2 ? rowAlt : bgColour));

    if (playing)
    {
        g.setColour (accentCol.withAlpha (0.18f));
        g.fillRect (0, 0, w, h);
    }

    const auto& e = chain.entries[(size_t) row];
    juce::StringArray names;
    if (listener != nullptr) names = listener->patternNames();

    g.setColour (playing ? accentCol : textDim);
    g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
    g.drawText (juce::String (row + 1), 6, 0, 24, h, juce::Justification::centredLeft);

    g.setColour (textCol);
    g.setFont (juce::FontOptions (12.0f));
    const auto label = e.patternIndex < names.size()
        ? names[e.patternIndex] : ("pattern " + juce::String (e.patternIndex + 1));
    g.drawText (label, 32, 0, w - 90, h, juce::Justification::centredLeft);

    if (e.repeats > 1)
    {
        g.setColour (textDim);
        g.setFont (juce::FontOptions (11.0f));
        g.drawText ("x" + juce::String (e.repeats), w - 50, 0, 40, h,
                    juce::Justification::centredRight);
    }
}

//==============================================================================
void ArrangePanel::CellGrid::paint (juce::Graphics& g)
{
    g.fillAll (bgColour);

    for (size_t laneIndex = 0; laneIndex < section.lanes.size(); ++laneIndex)
    {
        const auto& lane = section.lanes[laneIndex];
        const int y = (int) laneIndex * (cellSize + 4);
        const int count = (int) lane.cells.size();

        for (int i = 0; i < count; ++i)
        {
            const auto r = juce::Rectangle<int> (i * cellSize, y,
                                                 cellSize - 2, cellSize - 2);
            const auto& cell = lane.cells[(size_t) i];

            g.setColour (cell.active ? cellOn
                                     : (lane.slot > 0 ? cellOff
                                                      : cellOff.withAlpha (0.4f)));
            g.fillRoundedRectangle (r.toFloat(), 2.0f);

            // Bar lines, so the grid reads at a glance.
            if (i % (int) lane.grid == 0)
            {
                g.setColour (accentCol.withAlpha (0.35f));
                g.drawVerticalLine (r.getX(), (float) y, (float) (y + cellSize - 2));
            }

            if (cell.active && cell.repeats > 1)
            {
                g.setColour (ratchetCol);
                for (int d = 0; d < cell.repeats; ++d)
                    g.fillEllipse ((float) r.getX() + 3.0f + (float) d * 4.0f,
                                   (float) r.getBottom() - 5.0f, 2.5f, 2.5f);
            }
        }
    }
}

void ArrangePanel::CellGrid::mouseDown (const juce::MouseEvent& e)
{
    const int laneIndex = e.getPosition().y / (cellSize + 4);
    const int cellIndex = e.getPosition().x / cellSize;

    if (laneIndex < 0 || laneIndex >= (int) section.lanes.size()) return;

    auto& lane = section.lanes[(size_t) laneIndex];
    if (cellIndex < 0 || cellIndex >= (int) lane.cells.size()) return;

    auto& cell = lane.cells[(size_t) cellIndex];

    if (e.mods.isRightButtonDown())
    {
        // Right-click cycles the ratchet count, as in Boutique.
        if (! cell.active) cell.active = true;
        cell.repeats = cell.repeats >= dtk::phrase::maxRepeats
            ? dtk::phrase::minRepeats : cell.repeats + 1;
    }
    else
    {
        cell.active = ! cell.active;
        if (! cell.active) cell.repeats = 1;
    }

    repaint();
    if (onChange) onChange();
}

//==============================================================================
void ArrangePanel::paint (juce::Graphics& g) { g.fillAll (bgColour); }

void ArrangePanel::paintOverChildren (juce::Graphics& g)
{
    // The list paints itself over the parent, so an empty list's placeholder
    // has to be drawn after the children or it is never seen.
    auto r = chainList.getBounds();
    g.setColour (textDim.withAlpha (0.35f));
    g.drawRoundedRectangle (r.toFloat().reduced (0.5f), 3.0f, 1.0f);

    if (chain.entries.empty())
    {
        g.setColour (textDim);
        g.setFont (juce::FontOptions (12.0f, juce::Font::italic));
        g.drawText ("No patterns chained - \"Add...\" offers the ones you have loaded",
                    r, juce::Justification::centred);
    }
}

void ArrangePanel::resized()
{
    auto area = getLocalBounds().reduced (10);

    // --- chain ---------------------------------------------------------------
    auto chainArea = area.removeFromTop (168);
    chainTitle.setBounds (chainArea.removeFromTop (20));

    auto chainTools = chainArea.removeFromTop (28);
    addButton   .setBounds (chainTools.removeFromLeft (80).reduced (2));
    removeButton.setBounds (chainTools.removeFromLeft (84).reduced (2));
    clearButton .setBounds (chainTools.removeFromLeft (70).reduced (2));
    chainTools.removeFromLeft (10);
    chainEnabled.setBounds (chainTools.removeFromLeft (140));

    chainArea.removeFromTop (4);
    chainList.setBounds (chainArea.removeFromLeft (460));

    area.removeFromTop (14);

    // --- phrase --------------------------------------------------------------
    phraseTitle.setBounds (area.removeFromTop (20));

    auto phraseTools = area.removeFromTop (28);
    phraseBarsLabel.setBounds (phraseTools.removeFromLeft (36));
    phraseBars     .setBounds (phraseTools.removeFromLeft (64).reduced (2));
    phraseTools.removeFromLeft (10);
    phraseOverlapLabel.setBounds (phraseTools.removeFromLeft (54));
    phraseOverlap     .setBounds (phraseTools.removeFromLeft (110).reduced (2));

    area.removeFromTop (6);
    hint.setBounds (area.removeFromBottom (58));
    area.removeFromBottom (6);

    // Lane controls on the left, the cell grid to their right.
    auto lanesArea = area;
    auto controls = lanesArea.removeFromLeft (laneControlsWidth);
    lanesArea.removeFromLeft (laneGridGap);

    for (int i = 0; i < dtk::phrase::maxLanes; ++i)
    {
        auto row = controls.removeFromTop (cellSize + 4);
        auto& r = laneRows[i];
        r.name  .setBounds (row.removeFromLeft (laneNameWidth));
        r.slot  .setBounds (row.removeFromLeft (laneSlotWidth).reduced (1));
        r.grid  .setBounds (row.removeFromLeft (laneGridWidth).reduced (1));
        r.bars  .setBounds (row.removeFromLeft (laneBarsWidth).reduced (1));
        r.volume.setBounds (row.removeFromLeft (laneVolumeWidth).reduced (2, 3));
        r.mute  .setBounds (row.removeFromLeft (laneToggleWidth));
        r.solo  .setBounds (row.removeFromLeft (laneToggleWidth));
    }

    // Only as tall as the lanes it draws, so the cells sit on the rows rather
    // than floating in whatever space is left.
    cells.setBounds (lanesArea.removeFromTop (dtk::phrase::maxLanes * (cellSize + 4)));
}
