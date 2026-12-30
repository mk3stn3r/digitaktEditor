/*  Tests for choosing a track's sample in the step grid. */

#include "PatternGrid.h"

#include <iostream>

static int failures = 0, checks = 0;

static void check (bool ok, const juce::String& what)
{
    ++checks;
    if (ok) std::cout << "  PASS  " << what << "\n";
    else  { std::cout << "  FAIL  " << what << "\n"; ++failures; }
}

struct Watcher : PatternGrid::Listener
{
    int before = 0, after = 0;
    void selectionChanged (int, int) override {}
    void aboutToEdit() override { ++before; }
    void patternEdited() override { ++after; }
};

int main()
{
    juce::ScopedJuceInitialiser_GUI init;

    auto pk = dtk::blankPatternKit (9);
    dtk::PatternEditor ed (pk);
    dtk::Groove groove;
    SamplePool pool;
    pool.setSlot (3, std::vector<float> (100, 0.1f), "kick");
    pool.setSlot (40, std::vector<float> (100, 0.1f), "snare");

    PatternGrid grid;
    Watcher w;
    grid.setSize (900, 600);
    grid.setListener (&w);
    grid.setGroove (&groove);
    grid.setPool (&pool);
    grid.setEditor (&ed);
    auto press = [&] (char c) { return grid.keyPressed (juce::KeyPress (juce::CharacterFunctions::toLowerCase (c),
                                                                       juce::ModifierKeys(), (juce::juce_wchar) c)); };

    for (int t = 0; t < 8; ++t) ed.setSampleSlot (t, 1);
    grid.setSelection (2, 5);
    check (press ('T') && ed.sampleSlot (2) == 2, "T takes the next slot");
    check (press ('t') && ed.sampleSlot (2) == 1, "t the one before");
    check (ed.sampleSlot (1) == 1 && ed.sampleSlot (3) == 1, "for this track only");
    check (! ed.get (2, 5).trig && ! ed.sampleLock (2, 5).has_value(), "and the step stays as it is");
    check (w.before == 2 && w.after == 2, "each can be undone");

    ed.setSampleSlot (2, 127); press ('T');
    check (ed.sampleSlot (2) == 127, "127 is the last");
    ed.setSampleSlot (2, 0); press ('t');
    check (ed.sampleSlot (2) == 0 && w.before == 2, "0 the first, and nothing to undo when nothing changed");
    grid.setSelection (9, 0);
    check (press ('T') && w.before == 2, "MIDI tracks have none");
    grid.setSelection (2, 5);
    press ('S');
    check (ed.sampleLock (2, 5) == 1 && ed.sampleSlot (2) == 0, "S is still the step's own sample");

    ed.setSampleSlot (2, 40);
    const auto menu = grid.sampleMenu (2);
    juce::StringArray loaded;
    int ticked = 0, total = 0;
    for (juce::PopupMenu::MenuItemIterator i (menu); i.next();)
        if (const auto& item = i.getItem(); item.itemID > 1) { loaded.add (item.text); if (item.isTicked) ticked = item.itemID; }
    check (loaded.size() == 2 && loaded[0].contains ("3") && loaded[0].contains ("kick"), "the menu starts with what is loaded");
    check (ticked == 41, "and ticks the current one");
    for (juce::PopupMenu::MenuItemIterator i (menu, true); i.next();)
        if (i.getItem().itemID > 1) ++total;
    check (total == 2 + 127, "every slot can be had");

    check (grid.slotBounds (2).getRight() <= 56 && grid.slotBounds (8).isEmpty(), "the number is beside the name, on sample tracks");
    const int tall = grid.slotBounds (2).getHeight();
    groove.tracks[2].length = 12;
    check (grid.slotBounds (2).getHeight() < tall, "and leaves room for a length of its own");

    std::cout << "\n" << (checks - failures) << "/" << checks << " checks passed\n";
    return failures == 0 ? 0 : 1;
}
