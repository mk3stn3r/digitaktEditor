#include "PatternGrid.h"

namespace
{
    // A restrained palette: the grid should read at a glance, so colour is
    // used to distinguish trig states and beat divisions, nothing else.
    const juce::Colour bgColour        { 0xff1b1d21 };
    const juce::Colour rowAlt          { 0xff212429 };
    const juce::Colour gridLine        { 0xff2f333a };
    const juce::Colour beatLine        { 0xff444a54 };
    const juce::Colour textDim         { 0xff7d858f };
    const juce::Colour textBright      { 0xffd8dee6 };
    const juce::Colour trigPlain       { 0xff4c8ed9 };
    const juce::Colour trigWithNote    { 0xffe0a33c };
    const juce::Colour selectionColour { 0xffe8eef5 };
    const juce::Colour midiTrackTint   { 0xff262a30 };
    const juce::Colour sampleLockColour{ 0xff7fc7a8 };
    const juce::Colour playheadColour  { 0xffe8eef5 };
    const juce::Colour beatZoneTint    { 0x0affffff };
    const juce::Colour barMarkerColour { 0xff7fc7a8 };
    const juce::Colour pageOrange      { 0xffff7a1a };
}

PatternGrid::PatternGrid()
{
    setWantsKeyboardFocus (true);

    for (int i = 0; i < numPages; ++i)
    {
        auto& b = pageButtons[i];
        addAndMakeVisible (b);

        // The grid keeps the keyboard, or turning a page would stop the step
        // shortcuts working until a cell was clicked.
        b.setWantsKeyboardFocus (false);
        b.setMouseClickGrabsKeyboardFocus (false);
        b.setTitle ("Bars " + juce::String (i * 2 + 1) + " and "
                    + juce::String (i * 2 + 2));
        b.setTooltip ("Bars " + juce::String (i * 2 + 1) + " and " + juce::String (i * 2 + 2));
        b.onClick = [this, i] { setPage (i); };
    }

    addChildComponent (extendButton);
    extendButton.setWantsKeyboardFocus (false);
    extendButton.setMouseClickGrabsKeyboardFocus (false);
    extendButton.onClick = [this] { extendToPage(); };
}

//== a track's own sample =====================================================
juce::Rectangle<int> PatternGrid::slotBounds (int track) const
{
    if (editor == nullptr || track < 0 || track >= editor->numTracks()
        || ! editor->isAudioTrack (track)) return {};
    // Its length is written below when it has one of its own.
    const bool ownLength = trackLength (track) != editor->length();
    return { 28, rowY (track), labelWidth - 30, ownLength ? rowHeight / 2 + 1 : rowHeight };
}

int PatternGrid::slotAt (juce::Point<int> p) const
{
    if (editor == nullptr || p.y < headerHeight) return -1;
    const int track = (p.y - headerHeight) / rowHeight;
    return slotBounds (track).contains (p) ? track : -1;
}

void PatternGrid::hoverSlot (int track)
{
    if (track == hovered) return;
    repaint (slotBounds (hovered));
    hovered = track;
    repaint (slotBounds (hovered));
    setMouseCursor (track >= 0 ? juce::MouseCursor::PointingHandCursor
                               : juce::MouseCursor::NormalCursor);
}

void PatternGrid::mouseMove (const juce::MouseEvent& e) { hoverSlot (slotAt (e.getPosition())); }

juce::String PatternGrid::slotName (int slot) const
{
    if (slot == 0) return "no sample";
    if (pool == nullptr || pool->slot (slot).empty()) return "empty";
    return pool->slot (slot).name;
}

juce::String PatternGrid::getTooltip()
{
    if (hovered < 0 || editor == nullptr) return {};
    const int slot = editor->sampleSlot (hovered);
    return juce::String (dtk::trackLabel (hovered)) + " plays slot " + juce::String (slot)
         + ": " + slotName (slot) + ". Click to change";
}

void PatternGrid::setTrackSlot (int track, int slot)
{
    if (editor == nullptr || ! editor->isAudioTrack (track)) return;
    slot = juce::jlimit (0, SamplePool::lastUsableSlot, slot);
    if (slot == editor->sampleSlot (track)) return;
    if (listener != nullptr) listener->aboutToEdit();
    editor->setSampleSlot (track, slot);
    if (listener != nullptr) { listener->patternEdited();
                               listener->selectionChanged (selectedTrack, selectedStep); }
    repaint();
}

juce::PopupMenu PatternGrid::sampleMenu (int track) const
{
    juce::PopupMenu menu;
    if (editor == nullptr) return menu;
    const int now = editor->sampleSlot (track);
    auto add = [&] (juce::PopupMenu& m, int slot)
        { m.addItem (slot + 1, juce::String (slot) + "   " + slotName (slot), true, slot == now); };

    menu.addSectionHeader ("Sample of " + juce::String (dtk::trackLabel (track)));
    bool any = false;
    for (int s = SamplePool::firstUsableSlot; s <= SamplePool::lastUsableSlot; ++s)
        if (pool != nullptr && ! pool->slot (s).empty()) { add (menu, s); any = true; }
    if (! any) menu.addItem (-1, "The sample pool is empty", false);
    menu.addSeparator();

    // Empty ones, too: the Digitakt may well have a sample there.
    juce::PopupMenu all;
    for (int first = SamplePool::firstUsableSlot; first <= SamplePool::lastUsableSlot; first += 16)
    {
        const int last = juce::jmin (first + 15, SamplePool::lastUsableSlot);
        juce::PopupMenu part;
        for (int s = first; s <= last; ++s) add (part, s);
        all.addSubMenu (juce::String (first) + "-" + juce::String (last), part, true, nullptr,
                        now >= first && now <= last);
    }
    menu.addSubMenu ("All slots", all);
    menu.addItem (1, "No sample", true, now == 0);
    return menu;
}

void PatternGrid::showSampleMenu (int track)
{
    sampleMenu (track).showMenuAsync (
        juce::PopupMenu::Options().withTargetComponent (this)
            .withTargetScreenArea (localAreaToGlobal (slotBounds (track))),
        [safe = juce::Component::SafePointer<PatternGrid> (this), track, before = editor] (int result)
        {
            // Not if another pattern came up in the meantime.
            if (safe != nullptr && result > 0 && safe->editor == before)
                safe->setTrackSlot (track, result - 1);
        });
}

void PatternGrid::setPage (int newPage)
{
    if (editor == nullptr) return;
    newPage = juce::jlimit (0, numPages - 1, newPage);
    setSelection (selectedTrack, newPage * stepsPerPage + selectedStep % stepsPerPage);
}

void PatternGrid::extendToPage()
{
    if (editor == nullptr) return;
    if (listener != nullptr) listener->aboutToEdit();
    editor->setLength (juce::jmin (editor->stepCount(), (page + 1) * stepsPerPage));
    if (listener != nullptr) listener->patternEdited();
    refreshPages();
    repaint();
}

int PatternGrid::trackLength (int track) const
{
    const int pattern = editor != nullptr ? editor->length() : 0;
    return groove != nullptr ? groove->trackLength (track, pattern) : pattern;
}

void PatternGrid::refreshPages()
{
    const int length = editor != nullptr ? editor->length() : 0;

    // A page is in use when any track reaches it, not only the pattern.
    int longest = length;
    if (editor != nullptr)
        for (int t = 0; t < editor->numTracks(); ++t)
            longest = juce::jmax (longest, trackLength (t));

    for (int i = 0; i < numPages; ++i)
    {
        const int from = i * stepsPerPage;
        const auto state = longest >= from + stepsPerPage ? PageButton::State::inPattern
                         : longest > from                ? PageButton::State::partly
                                                         : PageButton::State::pastEnd;
        const bool playing = playhead >= from && playhead < from + stepsPerPage;

        pageButtons[i].setVisible (editor != nullptr);
        pageButtons[i].set (i, state, i == page, playing);
    }

    // Only offered where it does something: on a page the pattern does not
    // reach the end of.
    const int target = (page + 1) * stepsPerPage;
    extendButton.setVisible (editor != nullptr && length < target);
    extendButton.setTooltip ("Extend the pattern to " + juce::String (target) + " steps");
}

void PatternGrid::PageButton::set (int pageIndex, State s, bool isShown, bool isPlaying)
{
    if (index == pageIndex && state == s && shown == isShown && playing == isPlaying)
        return;
    index = pageIndex; state = s; shown = isShown; playing = isPlaying;
    repaint();
}

void PatternGrid::PageButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    // Lit when it is the page on screen, dimmer when it is part of the
    // pattern, and only an outline when the pattern ends before it.
    const auto r = getLocalBounds().toFloat().reduced (1.5f);

    float fill = shown ? 1.0f : state == State::inPattern ? 0.42f
                              : state == State::partly    ? 0.30f : 0.07f;
    if (over && ! shown) fill += 0.12f;
    if (down) fill = 0.8f;

    g.setColour (pageOrange.withAlpha (fill));
    g.fillRoundedRectangle (r, 4.0f);
    g.setColour (pageOrange.withAlpha (state == State::pastEnd && ! shown ? 0.45f : 1.0f));
    g.drawRoundedRectangle (r, 4.0f, 1.2f);

    const int first = index * stepsPerPage + 1;
    g.setColour (shown ? bgColour : state == State::pastEnd ? textDim : textBright);
    g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
    g.drawText (juce::String (first) + "-" + juce::String (first + stepsPerPage - 1),
                getLocalBounds(), juce::Justification::centred);

    if (playing)
    {
        // Along the bottom edge, where it does not crowd the numbers.
        g.setColour (shown ? bgColour : playheadColour);
        g.fillRoundedRectangle (r.reduced (8.0f, 0.0f).removeFromBottom (4.0f)
                                 .withTrimmedBottom (1.5f), 1.0f);
    }
}

void PatternGrid::ExtendButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    const auto r = getLocalBounds().toFloat().reduced (1.5f);
    g.setColour (pageOrange.withAlpha (down ? 0.8f : over ? 0.25f : 0.0f));
    g.fillRoundedRectangle (r, 4.0f);
    g.setColour (pageOrange);
    g.drawRoundedRectangle (r, 4.0f, 1.2f);

    const float cx = r.getCentreX(), y = r.getCentreY();
    g.setColour (down ? bgColour : pageOrange);
    g.drawArrow ({ cx - 9.0f, y, cx + 5.0f, y }, 2.0f, 8.0f, 6.0f);
    g.fillRect (cx + 7.0f, y - 6.0f, 2.0f, 12.0f);
}

void PatternGrid::resized()
{
    // One group against the right edge of the steps, page 4 outermost, with
    // "Extend" to its left so the buttons never move.
    const int tracks = editor != nullptr ? editor->numTracks() : 16;
    auto bar = juce::Rectangle<int> (labelWidth, rowY (tracks),
                                     cellWidth() * stepsPerPage, pageBarHeight)
                   .reduced (0, 8);

    for (int i = numPages - 1; i >= 0; --i)
        pageButtons[i].setBounds (bar.removeFromRight (pageButtonWidth).reduced (2, 0));
    bar.removeFromRight (4);
    extendButton.setBounds (bar.removeFromRight (34).reduced (2, 0));
}

int PatternGrid::cellWidth() const
{
    return juce::jmax (22, (getWidth() - labelWidth - 8) / stepsPerPage);
}

int PatternGrid::rowY (int track) const
{
    return headerHeight + track * rowHeight;
}

juce::Rectangle<int> PatternGrid::cellBounds (int track, int step) const
{
    return { labelWidth + (step - firstStep()) * cellWidth(), rowY (track),
             cellWidth(), rowHeight };
}

PatternGrid::Cell PatternGrid::cellAt (juce::Point<int> p) const
{
    if (editor == nullptr) return {};
    if (p.x < labelWidth || p.y < headerHeight) return {};

    const int column = (p.x - labelWidth) / cellWidth();
    if (column >= stepsPerPage) return {};

    const int track = (p.y - headerHeight) / rowHeight;
    if (track >= editor->numTracks()) return {};
    return { track, firstStep() + column };
}

int PatternGrid::playedStep (int track) const
{
    if (groove == nullptr || sinceStart < 0) return playhead;
    return dtk::Groove::stepFor (*groove, track, playhead, sinceStart, editor->length());
}

void PatternGrid::repaintPlayhead()
{
    if (editor == nullptr) return;
    const int first = firstStep(), last = first + stepsPerPage, cw = cellWidth();

    if (playhead >= first && playhead < last)
        repaint (labelWidth + (playhead - first) * cw - 1, rowY (0),
                 cw + 2, editor->numTracks() * rowHeight);

    // Tracks with a length of their own are somewhere else.
    if (sinceStart < 0) return;
    for (int t = 0; t < editor->numTracks(); ++t)
    {
        const int at = playedStep (t);
        if (at == playhead) continue;
        if (at >= first && at < last)
            repaint (labelWidth + (at - first) * cw - 1, rowY (t), cw + 2, rowHeight);
    }
}

void PatternGrid::paint (juce::Graphics& g)
{
    g.fillAll (bgColour);

    if (editor == nullptr)
    {
        g.setColour (textDim);
        g.setFont (juce::FontOptions (15.0f));
        g.drawText ("No pattern loaded. Use File > New, Open, or Receive from Digitakt.",
                    getLocalBounds(), juce::Justification::centred);
        return;
    }

    const int nTracks = editor->numTracks();
    const int patLen  = editor->length();
    const int first   = firstStep();
    const int last    = first + stepsPerPage;       // one past the end
    const int cw      = cellWidth();
    const int gridWidth = cw * stepsPerPage;

    // step ruler: absolute step numbers, with the bar called out
    g.setFont (juce::FontOptions (11.0f));
    const bool ruler = g.clipRegionIntersects ({ 0, 0, getWidth(), headerHeight });
    for (int s = first; ruler && s < last; ++s)
    {
        const auto r = juce::Rectangle<int> (labelWidth + (s - first) * cw, 0,
                                             cw, headerHeight);
        if (s % 16 == 0)
        {
            g.setColour (barMarkerColour);
            g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
            g.drawText ("BAR " + juce::String (s / 16 + 1), r,
                        juce::Justification::centredLeft, false);
            g.setFont (juce::FontOptions (11.0f));
        }
        else
        {
            // Beat starts are simply brighter.
            const bool onBeat = (s % 4) == 0;
            g.setColour (onBeat ? textBright : textDim.withAlpha (0.5f));
            g.drawText (juce::String (s + 1), r, juce::Justification::centred);
        }
    }

    for (int t = 0; t < nTracks; ++t)
    {
        const bool audio = editor->isAudioTrack (t);
        const int trackLen = trackLength (t);
        const bool ownLength = trackLen != patLen;
        const auto rowArea = juce::Rectangle<int> (0, rowY (t),
                                                   getWidth(), rowHeight);
        if (! g.clipRegionIntersects (rowArea)) continue;
        g.setColour (audio ? (t % 2 ? rowAlt : bgColour) : midiTrackTint);
        g.fillRect (rowArea);

        // The second bar of the page is washed lighter, over the row colour
        // so that it shows.
        g.setColour (beatZoneTint);
        g.fillRect (labelWidth + gridWidth / 2, rowArea.getY(), gridWidth / 2, rowHeight);

        // label, with the sample slot for audio tracks
        const bool labels = g.clipRegionIntersects (rowArea.withWidth (labelWidth));
        if (labels)
        {
        g.setColour (t == selectedTrack ? textBright : textDim);
        g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
        g.drawText (dtk::trackLabel (t),
                    juce::Rectangle<int> (4, rowArea.getY(), 28, rowHeight),
                    juce::Justification::centredLeft);

        if (audio)
        {
            const bool over = t == hovered;
            if (over)
            {
                g.setColour (gridLine);
                g.fillRoundedRectangle (slotBounds (t).toFloat().reduced (0.0f, ownLength ? 0.0f : 6.0f), 3.0f);
            }
            g.setColour (over ? textBright : textDim.withAlpha (0.8f));
            g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String (editor->sampleSlot (t)),
                        juce::Rectangle<int> (32, rowArea.getY(), 20,
                                              ownLength ? rowHeight / 2 : rowHeight),
                        juce::Justification::centredLeft);
        }

        if (ownLength)
        {
            g.setColour (pageOrange);
            g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
            g.drawText (juce::String (trackLen),
                        audio ? juce::Rectangle<int> (32, rowArea.getY() + rowHeight / 2 - 2,
                                                      24, rowHeight / 2)
                              : juce::Rectangle<int> (32, rowArea.getY(), 24, rowHeight),
                        juce::Justification::centredLeft);
        }
        }

        for (int s = first; s < last; ++s)
        {
            auto cell = cellBounds (t, s).reduced (2);
            if (! g.clipRegionIntersects (cell)) continue;
            const auto step = editor->get (t, s);
            const bool beyond = s >= trackLen;

            if (step.trig)
            {
                auto c = step.note.has_value() ? trigWithNote : trigPlain;
                if (beyond) c = c.withAlpha (0.28f);

                // Velocity shows as fill height, so dynamics are visible
                // without opening the inspector.
                const float amount = step.velocity.has_value()
                                   ? juce::jlimit (0.25f, 1.0f, (float) *step.velocity / 127.0f)
                                   : 1.0f;
                auto filled = cell.toFloat();
                filled = filled.withTrimmedTop (filled.getHeight() * (1.0f - amount));
                g.setColour (c);
                g.fillRoundedRectangle (filled, 2.0f);
                g.setColour (c.withAlpha (beyond ? 0.3f : 0.55f));
                g.drawRoundedRectangle (cell.toFloat(), 2.0f, 1.0f);
            }
            else
            {
                const auto line = audio ? gridLine : beatLine;
                g.setColour (beyond ? line.withAlpha (0.6f) : line);
                g.drawRoundedRectangle (cell.toFloat(), 2.0f, 1.0f);
            }

            // A sample lock overrides which +Drive sample this step fires, so
            // it earns the slot number printed right in the cell.
            // Probability shows as a row of dots: three = certain, fewer =
            // less likely. Only drawn when it is not 1.0, so a plain pattern
            // stays plain.
            if (groove != nullptr && step.trig)
            {
                const double p = groove->tracks[(size_t) juce::jlimit (0, 15, t)]
                                     .probabilityAt (s);
                if (p < 1.0)
                {
                    const int dots = juce::jlimit (0, 3, (int) std::round (p * 4.0));
                    // Along the top: a sample lock occupies the bottom of the cell.
                    g.setColour (juce::Colours::white.withAlpha (beyond ? 0.4f : 0.95f));
                    for (int d = 0; d < juce::jmax (1, dots); ++d)
                    {
                        const float dx = (float) cell.getCentreX()
                                       - (float) (juce::jmax (1, dots) - 1) * 2.0f
                                       + (float) d * 4.0f;
                        g.fillEllipse (dx - 1.5f, (float) cell.getY() + 2.0f,
                                       3.0f, 3.0f);
                    }
                }
            }

            if (step.sampleLock.has_value())
            {
                const auto strip = cell.removeFromBottom (10);
                g.setColour (sampleLockColour.withAlpha (beyond ? 0.4f : 1.0f));
                g.fillRoundedRectangle (strip.toFloat(), 1.5f);
                g.setColour (bgColour);
                g.setFont (juce::FontOptions (8.5f, juce::Font::bold));
                g.drawText (juce::String (*step.sampleLock), strip,
                            juce::Justification::centred);
            }
        }
    }

    // beat divisions on top of everything
    const int top = rowY (0), bottom = rowY (nTracks);
    for (int s = 0; s <= stepsPerPage; s += 4)
    {
        g.setColour (s % 16 == 0 ? beatLine : gridLine);
        g.drawVerticalLine (labelWidth + s * cw, (float) top, (float) bottom);
    }

    for (int t = 0; t < nTracks; ++t)
    {
        const int length = trackLength (t);
        if (length == patLen) continue;

        // Where this track starts over, and where it is right now.
        if (length > first && length <= last)
        {
            g.setColour (pageOrange);
            g.fillRect (labelWidth + (length - first) * cw - 1, rowY (t) + 2, 2, rowHeight - 4);
        }

        const int at = sinceStart >= 0 ? playedStep (t) : -1;
        if (at >= first && at < last)
        {
            g.setColour (pageOrange.withAlpha (0.35f));
            g.fillRect (labelWidth + (at - first) * cw, rowY (t), cw, rowHeight);
        }
    }

    // playhead: the pattern's own position
    if (playhead >= first && playhead < last)
    {
        const int x = labelWidth + (playhead - first) * cw;
        g.setColour (playheadColour.withAlpha (0.16f));
        g.fillRect (x, top, cw, bottom - top);
        g.setColour (playheadColour.withAlpha (0.7f));
        g.drawVerticalLine (x, (float) top, (float) bottom);
    }

    // selection
    const auto sel = cellBounds (selectedTrack, selectedStep);
    g.setColour (selectionColour);
    g.drawRoundedRectangle (sel.reduced (1).toFloat(), 3.0f, 1.6f);
}

void PatternGrid::mouseDown (const juce::MouseEvent& e)
{
    if (editor == nullptr) return;
    grabKeyboardFocus();

    // Clicking a track's name selects the track and leaves its steps alone.
    if (e.x < labelWidth && e.y >= headerHeight)
    {
        const int track = (e.y - headerHeight) / rowHeight;
        if (track < editor->numTracks()) setSelection (track, selectedStep);
        painting = false;
        if (const int t = slotAt (e.getPosition()); t >= 0) showSampleMenu (t);
        return;
    }

    const auto cell = cellAt (e.getPosition());
    if (cell.track < 0) return;

    setSelection (cell.track, cell.step);

    painting = false;
    if (e.mods.isRightButtonDown())
    {
        if (groove == nullptr) return;

        const int track = cell.track, step = cell.step;
        juce::PopupMenu menu;
        menu.addSectionHeader ("Trig probability");
        const int percents[] = { 100, 75, 50, 25, 10 };
        const double current = groove->tracks[(size_t) juce::jlimit (0, 15, track)]
                                   .probabilityAt (step);
        for (int pc : percents)
            menu.addItem (pc, juce::String (pc) + " %", true,
                          std::abs (current * 100.0 - pc) < 0.5);

        // At the step, not at the corner of the whole grid.
        menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition(),
            [this, track, step] (int result)
            {
                if (result <= 0 || groove == nullptr) return;
                if (listener != nullptr) listener->aboutToEdit();
                groove->tracks[(size_t) juce::jlimit (0, 15, track)]
                    .setProbability (step, (double) result / 100.0);
                if (listener != nullptr) listener->patternEdited();
                repaint();
            });
        return;
    }

    {
        if (listener != nullptr) listener->aboutToEdit();
        const bool now = ! editor->get (cell.track, cell.step).trig;
        editor->setTrig (cell.track, cell.step, now);
        dragValue = now;
        painting = true;
        if (listener != nullptr) listener->patternEdited();
        repaint();
    }
}

void PatternGrid::mouseDrag (const juce::MouseEvent& e)
{
    if (! painting) return;
    if (editor == nullptr || e.mods.isRightButtonDown()) return;

    const auto cell = cellAt (e.getPosition());
    if (cell.track < 0) return;

    if (editor->get (cell.track, cell.step).trig != dragValue)
    {
        if (listener != nullptr) listener->aboutToEdit();
        editor->setTrig (cell.track, cell.step, dragValue);
        setSelection (cell.track, cell.step);
        if (listener != nullptr) listener->patternEdited();
        repaint();
    }
}

bool PatternGrid::keyStateChanged (bool)
{
    for (int i = 0; i < 8; ++i)
        if (pads[i].down && pads[i].upSince == 0 && ! juce::KeyPress::isKeyCurrentlyDown ('1' + i))
            pads[i].upSince = juce::jmax ((juce::uint32) 1, juce::Time::getMillisecondCounter());
    return false;
}

bool PatternGrid::keyPressed (const juce::KeyPress& key)
{
    if (editor == nullptr) return false;

    const auto code = key.getKeyCode();

    // Ctrl+Z and friends belong to the window. Claiming them as an edit pushed
    // a snapshot of the current state first, so undo appeared to do nothing
    // and the redo history was lost.
    if (key.getModifiers().isCommandDown() || key.getModifiers().isCtrlDown()
        || key.getModifiers().isAltDown())
        return false;

    if (const int pad = code - '1'; pad >= 0 && pad < 8 && ! key.getModifiers().isShiftDown())
    {
        // A key that is held comes again and again, on X11 even as if it had
        // been let go in between. Nobody does that in 25 ms.
        auto& p = pads[pad];
        const bool held = p.down && (p.upSince == 0 || juce::Time::getMillisecondCounter() - p.upSince < 25);
        p = { true, 0 };
        if (! held && listener != nullptr) listener->padPlayed (pad);
        return true;
    }
    if (const auto c = juce::CharacterFunctions::toLowerCase (key.getTextCharacter()); c == 'r' || c == 'o')
    {
        if (listener != nullptr) listener->recordKey (c == 'o');
        return true;
    }

    // Only keys that really change something open an undo step.
    const bool edits = code == juce::KeyPress::spaceKey
                    || juce::String ("nNvVlLcCsSdpP").containsChar (key.getTextCharacter());
    if (edits && listener != nullptr) listener->aboutToEdit();
    auto bump = [this] (const char* field, int delta, int lo, int hi)
    {
        const auto step = editor->get (selectedTrack, selectedStep);
        std::optional<int> cur;
        if      (juce::String (field) == "note")     cur = step.note;
        else if (juce::String (field) == "velocity") cur = step.velocity;
        else                                         cur = step.length;

        const auto& track = editor->patternKit().pattern.tracks[(size_t) selectedTrack];
        if (! cur.has_value())
            cur = juce::String (field) == "note"     ? track.defaultNote()
                : juce::String (field) == "velocity" ? track.defaultVelocity()
                                                     : 14;

        const int v = juce::jlimit (lo, hi, *cur + delta);
        if      (juce::String (field) == "note")     editor->setNote (selectedTrack, selectedStep, v);
        else if (juce::String (field) == "velocity") editor->setVelocity (selectedTrack, selectedStep, v);
        else                                         editor->setStepLength (selectedTrack, selectedStep, v);

        if (juce::String (field) == "note" && ! step.trig)
            editor->setTrig (selectedTrack, selectedStep, true);

        if (listener != nullptr) { listener->patternEdited();
                                   listener->selectionChanged (selectedTrack, selectedStep); }
        repaint();
    };

    if (code == juce::KeyPress::leftKey)  { setSelection (selectedTrack, selectedStep - 1); return true; }
    if (code == juce::KeyPress::rightKey) { setSelection (selectedTrack, selectedStep + 1); return true; }
    if (code == juce::KeyPress::upKey)    { setSelection (selectedTrack - 1, selectedStep); return true; }
    if (code == juce::KeyPress::downKey)  { setSelection (selectedTrack + 1, selectedStep); return true; }

    if (code == juce::KeyPress::spaceKey)
    {
        const bool now = ! editor->get (selectedTrack, selectedStep).trig;
        editor->setTrig (selectedTrack, selectedStep, now);
        if (listener != nullptr) { listener->patternEdited();
                                   listener->selectionChanged (selectedTrack, selectedStep); }
        repaint();
        return true;
    }

    const auto ch = key.getTextCharacter();
    switch (ch)
    {
        case 'n': bump ("note",     -1, 0, 127); return true;
        case 'N': bump ("note",      1, 0, 127); return true;
        case 'v': bump ("velocity", -1, 0, 127); return true;
        case 'V': bump ("velocity",  1, 0, 127); return true;
        case 'l': bump ("length",   -1, 1, 127); return true;
        case 'L': bump ("length",    1, 1, 127); return true;
        case 't': case 'T':
            setTrackSlot (selectedTrack, editor->sampleSlot (selectedTrack) + (ch == 'T' ? 1 : -1));
            return true;
        case 'p': case 'P':
        {
            // Chance, in steps of 5 %. It lives in the groove, not the dump.
            if (groove == nullptr) return true;
            auto& track = groove->tracks[(size_t) juce::jlimit (0, 15, selectedTrack)];
            const int now = juce::roundToInt (track.probabilityAt (selectedStep) * 100.0);
            track.setProbability (selectedStep,
                                  juce::jlimit (0, 100, now + (ch == 'P' ? 5 : -5)) / 100.0);
            if (listener != nullptr) { listener->patternEdited();
                                       listener->selectionChanged (selectedTrack, selectedStep); }
            repaint();
            return true;
        }
        case 'c':
            editor->setNote (selectedTrack, selectedStep, std::nullopt);
            editor->setVelocity (selectedTrack, selectedStep, std::nullopt);
            editor->setStepLength (selectedTrack, selectedStep, std::nullopt);
            editor->setSampleLock (selectedTrack, selectedStep, std::nullopt);
            if (listener != nullptr) { listener->patternEdited();
                                       listener->selectionChanged (selectedTrack, selectedStep); }
            repaint();
            return true;
        case 's': case 'S':
        {
            // Sample lock: cycle the slot, wrapping past the pool size.
            const auto cur = editor->sampleLock (selectedTrack, selectedStep);
            const int delta = (ch == 'S') ? 1 : -1;
            int next = cur.has_value() ? *cur + delta : (delta > 0 ? 1 : 127);
            if (next < 1 || next > 127)
            {
                editor->setSampleLock (selectedTrack, selectedStep, std::nullopt);
            }
            else if (! editor->setSampleLock (selectedTrack, selectedStep, next))
            {
                if (listener != nullptr)
                    listener->patternEdited();
                return true;    // all 80 lanes claimed; nothing changed
            }
            if (! editor->get (selectedTrack, selectedStep).trig)
                editor->setTrig (selectedTrack, selectedStep, true);
            if (listener != nullptr) { listener->patternEdited();
                                       listener->selectionChanged (selectedTrack, selectedStep); }
            repaint();
            return true;
        }
        case 'd':
            editor->setSampleLock (selectedTrack, selectedStep, std::nullopt);
            if (listener != nullptr) { listener->patternEdited();
                                       listener->selectionChanged (selectedTrack, selectedStep); }
            repaint();
            return true;
        case 'C':
            editor->clearTrack (selectedTrack);
            if (listener != nullptr) { listener->patternEdited();
                                       listener->selectionChanged (selectedTrack, selectedStep); }
            repaint();
            return true;
        default: break;
    }
    return false;
}
