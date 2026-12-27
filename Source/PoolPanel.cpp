#include "PoolPanel.h"

#include <cmath>

namespace
{
    const juce::Colour bgColour   { 0xff1b1d21 };
    const juce::Colour rowAlt     { 0xff212429 };
    const juce::Colour textCol    { 0xffd8dee6 };
    const juce::Colour textDim    { 0xff7d858f };
    const juce::Colour usedColour { 0xff7fc7a8 };
    const juce::Colour dropColour { 0xff8fbf7f };
}

PoolPanel::PoolPanel (SamplePool& p, SequencerEngine& e) : pool (p), engine (e)
{
    addAndMakeVisible (list);
    list.setColour (juce::ListBox::backgroundColourId, bgColour);
    list.setRowHeight (22);
    list.setMultipleSelectionEnabled (true);

    auto add = [this] (juce::TextButton& b, std::function<void()> fn)
    {
        addAndMakeVisible (b);
        b.onClick = std::move (fn);
    };
    add (loadButton,  [this] { loadIntoSelected(); });
    add (clearButton, [this] { clearSelected(); });
    add (auditionButton, [this]
    {
        const int row = list.getSelectedRow();
        if (row >= 0) engine.triggerAudition (row);
    });

    addAndMakeVisible (header);
    header.setColour (juce::Label::textColourId, textCol);
    header.setFont (juce::FontOptions (13.0f, juce::Font::bold));

    addAndMakeVisible (hint);
    hint.setColour (juce::Label::textColourId, textDim);
    hint.setFont (juce::FontOptions (11.5f));
    hint.setText ("Drop audio files onto a slot to load it. Double-click to audition. "
                  "Slots highlighted in green are used by the loaded pattern.",
                  juce::dontSendNotification);

    addAndMakeVisible (procHeader);
    procHeader.setColour (juce::Label::textColourId, textCol);
    procHeader.setFont (juce::FontOptions (12.5f, juce::Font::bold));

    auto addKnob = [this] (Knob& k, const juce::String& name,
                           double lo, double hi, double step,
                           const juce::String& suffix)
    {
        addAndMakeVisible (k.slider);
        k.slider.setRange (lo, hi, step);
        k.slider.setTextValueSuffix (suffix);
        k.slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 62, 16);
        k.slider.onValueChange = [this] { applyProcessing(); };

        addAndMakeVisible (k.label);
        k.label.setText (name, juce::dontSendNotification);
        k.label.setColour (juce::Label::textColourId, textDim);
        k.label.setFont (juce::FontOptions (10.5f));
        k.label.setJustificationType (juce::Justification::centred);
    };

    // Seconds for the time stages, so a value means the same thing whatever
    // the sample's length or the device's rate.
    addKnob (attack,  "Attack",  0.0, 2.0, 0.005, " s");
    addKnob (decay,   "Decay",   0.0, 4.0, 0.005, " s");
    addKnob (sustain, "Sustain", 0.0, 1.0, 0.01,  "");
    addKnob (release, "Release", 0.0, 4.0, 0.005, " s");
    addKnob (pitch,   "Pitch",   (double) dtk::SlotProcessing::minPitch,
                                 (double) dtk::SlotProcessing::maxPitch, 1.0, " st");

    addAndMakeVisible (reverseToggle);
    reverseToggle.onClick = [this] { applyProcessing(); };

    addAndMakeVisible (resetProcButton);
    resetProcButton.onClick = [this]
    {
        const int slot = processingSlot();
        if (slot < 0) return;
        pool.setProcessing (slot, {});
        refreshProcessing();
        refresh();
        if (listener != nullptr) listener->poolChanged();
    };

    refresh();
    refreshProcessing();
}

int PoolPanel::processingSlot() const
{
    const int row = list.getSelectedRow();
    if (row < SamplePool::firstUsableSlot || row > SamplePool::lastUsableSlot)
        return -1;
    return pool.slot (row).empty() ? -1 : row;
}

void PoolPanel::selectedRowsChanged (int) { refreshProcessing(); }

void PoolPanel::refreshProcessing()
{
    const int slot = processingSlot();
    const bool live = slot >= 0;

    procHeader.setText (live ? "Slot " + juce::String (slot) + " - "
                                   + pool.slot (slot).name
                             : "Select a loaded slot to shape it",
                        juce::dontSendNotification);

    for (auto* k : { &attack, &decay, &sustain, &release, &pitch })
        k->slider.setEnabled (live);
    reverseToggle.setEnabled (live);
    resetProcButton.setEnabled (live);

    const auto p = live ? pool.processing (slot) : dtk::SlotProcessing {};

    // Writing the controls must not look like the user turning them.
    const juce::ScopedValueSetter<bool> guard (updatingProcessing, true);
    attack .slider.setValue (p.envelope.attack,  juce::dontSendNotification);
    decay  .slider.setValue (p.envelope.decay,   juce::dontSendNotification);
    sustain.slider.setValue (p.envelope.sustain, juce::dontSendNotification);
    release.slider.setValue (p.envelope.release, juce::dontSendNotification);
    pitch  .slider.setValue ((double) p.pitchSemitones, juce::dontSendNotification);
    reverseToggle.setToggleState (p.reversed, juce::dontSendNotification);
}

void PoolPanel::applyProcessing()
{
    if (updatingProcessing) return;

    const int slot = processingSlot();
    if (slot < 0) return;

    dtk::SlotProcessing p = pool.processing (slot);
    p.envelope.attack  = attack .slider.getValue();
    p.envelope.decay   = decay  .slider.getValue();
    p.envelope.sustain = sustain.slider.getValue();
    p.envelope.release = release.slider.getValue();
    p.pitchSemitones   = (int) std::lround (pitch.slider.getValue());
    p.reversed         = reverseToggle.getToggleState();

    pool.setProcessing (slot, p);
    refresh();
    if (listener != nullptr) listener->poolChanged();
}

void PoolPanel::setSlotsInUse (const std::vector<int>& used)
{
    slotsInUse = used;
    list.repaint();
}

void PoolPanel::refresh()
{
    header.setText ("Local sample pool - " + juce::String (pool.numLoaded())
                    + " of 127 slots loaded (slot 0 is 'off')",
                    juce::dontSendNotification);
    list.updateContent();
    list.repaint();
}

void PoolPanel::paint (juce::Graphics& g) { g.fillAll (bgColour); }

void PoolPanel::resized()
{
    auto area = getLocalBounds().reduced (8);

    auto toolbar = area.removeFromTop (28);
    loadButton    .setBounds (toolbar.removeFromLeft (130).reduced (2));
    clearButton   .setBounds (toolbar.removeFromLeft (90).reduced (2));
    auditionButton.setBounds (toolbar.removeFromLeft (90).reduced (2));

    area.removeFromTop (4);
    header.setBounds (area.removeFromTop (20));
    hint.setBounds (area.removeFromBottom (18));
    area.removeFromBottom (4);

    // The processing strip sits under the list: the slot you picked above is
    // the one the knobs act on, so the eye travels the same way the edit does.
    auto strip = area.removeFromBottom (112);
    area.removeFromBottom (6);
    list.setBounds (area);

    procHeader.setBounds (strip.removeFromTop (18));
    strip.removeFromTop (2);

    auto knobRow = strip.removeFromTop (76);
    for (auto* k : { &attack, &decay, &sustain, &release, &pitch })
    {
        auto cell = knobRow.removeFromLeft (76);
        k->label.setBounds (cell.removeFromBottom (14));
        k->slider.setBounds (cell.reduced (2, 0));
    }

    knobRow.removeFromLeft (12);
    auto side = knobRow.removeFromLeft (120);
    reverseToggle  .setBounds (side.removeFromTop (26));
    side.removeFromTop (4);
    resetProcButton.setBounds (side.removeFromTop (26).withWidth (80));
}

//==============================================================================
int PoolPanel::getNumRows() { return SamplePool::numSlots; }

void PoolPanel::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected)
{
    if (row < 0 || row >= SamplePool::numSlots) return;

    const bool inUse = std::find (slotsInUse.begin(), slotsInUse.end(), row)
                           != slotsInUse.end();

    g.fillAll (selected ? rowAlt.brighter (0.25f)
                        : (row == dropRow ? dropColour.withAlpha (0.2f)
                                          : (row % 2 ? rowAlt : bgColour)));

    const auto& s = pool.slot (row);

    // Slot 0 is the instrument's "off" entry, not a place to put a sample.
    if (row == 0)
    {
        g.setColour (textDim.withAlpha (0.6f));
        g.setFont (juce::FontOptions (11.0f));
        g.drawText ("0", 6, 0, 34, h, juce::Justification::centredRight);
        g.setFont (juce::FontOptions (12.0f, juce::Font::italic));
        g.drawText ("off - no sample", 48, 0, w - 130, h,
                    juce::Justification::centredLeft);
        return;
    }

    g.setColour (inUse ? usedColour : textDim);
    g.setFont (juce::FontOptions (11.0f, inUse ? juce::Font::bold : juce::Font::plain));
    g.drawText (juce::String (row), 6, 0, 34, h, juce::Justification::centredRight);

    g.setColour (s.empty() ? textDim.withAlpha (0.5f) : textCol);
    g.setFont (juce::FontOptions (12.5f));
    g.drawText (s.empty() ? "(empty)" : s.name, 48, 0, w - 130, h,
                juce::Justification::centredLeft);

    if (! s.empty())
    {
        g.setColour (textDim);
        g.setFont (juce::FontOptions (11.0f));
        g.drawText (juce::String (s.seconds(), 2) + " s", w - 76, 0, 68, h,
                    juce::Justification::centredRight);
    }
}

void PoolPanel::listBoxItemClicked (int, const juce::MouseEvent&) {}

void PoolPanel::listBoxItemDoubleClicked (int row, const juce::MouseEvent&)
{
    if (row < 0 || pool.slot (row).empty()) return;
    engine.triggerAudition (row);
}

//==============================================================================
bool PoolPanel::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& f : files)
    {
        const auto ext = juce::File (f).getFileExtension().toLowerCase();
        if (ext == ".wav" || ext == ".aif" || ext == ".aiff" || ext == ".flac"
            || ext == ".ogg" || ext == ".mp3")
            return true;
    }
    return false;
}

void PoolPanel::fileDragEnter (const juce::StringArray& f, int x, int y)
{
    fileDragMove (f, x, y);
}

void PoolPanel::fileDragMove (const juce::StringArray&, int x, int y)
{
    const auto local = list.getLocalPoint (this, juce::Point<int> (x, y));
    dropRow = list.getRowContainingPosition (local.x, local.y);
    list.repaint();
}

void PoolPanel::fileDragExit (const juce::StringArray&)
{
    dropRow = -1;
    list.repaint();
}

void PoolPanel::filesDropped (const juce::StringArray& files, int x, int y)
{
    const auto local = list.getLocalPoint (this, juce::Point<int> (x, y));
    int row = list.getRowContainingPosition (local.x, local.y);
    dropRow = -1;

    // Dropping past the end, or onto the "off" row, starts at the first free
    // usable slot rather than failing or overwriting something.
    if (row < SamplePool::firstUsableSlot)
    {
        row = pool.firstFreeSlot();
        if (row < 0) row = SamplePool::firstUsableSlot;
    }
    loadFiles (files, row);
}

void PoolPanel::loadFiles (const juce::StringArray& paths, int firstSlot)
{
    int slot = juce::jmax (SamplePool::firstUsableSlot, firstSlot);
    int loaded = 0;
    juce::StringArray problems;

    for (const auto& p : paths)
    {
        while (slot <= SamplePool::lastUsableSlot && ! pool.slot (slot).empty()
               && paths.size() > 1)
            ++slot;                        // a multi-file drop fills free slots

        if (slot > SamplePool::lastUsableSlot)
        {
            problems.add ("ran out of free slots");
            break;
        }

        juce::String error;
        if (pool.loadFromFile (slot, juce::File (p), error)) { ++loaded; ++slot; }
        else problems.add (error);
    }

    refresh();
    refreshProcessing();
    if (listener != nullptr)
    {
        listener->poolChanged();
        listener->statusMessage (
            juce::String (loaded) + " sample(s) loaded into the pool"
                + (problems.isEmpty() ? "" : " - " + problems.joinIntoString ("; ")),
            ! problems.isEmpty());
    }
}

void PoolPanel::loadIntoSelected()
{
    const int row = juce::jmax (SamplePool::firstUsableSlot, list.getSelectedRow());

    chooser = std::make_unique<juce::FileChooser> (
        "Load audio into slot " + juce::String (row),
        juce::File(), "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");

    chooser->launchAsync (juce::FileBrowserComponent::openMode
                        | juce::FileBrowserComponent::canSelectFiles
                        | juce::FileBrowserComponent::canSelectMultipleItems,
        [this, row] (const juce::FileChooser& fc)
        {
            juce::StringArray paths;
            for (const auto& f : fc.getResults()) paths.add (f.getFullPathName());
            if (! paths.isEmpty()) loadFiles (paths, row);
        });
}

void PoolPanel::clearSelected()
{
    for (int i = 0; i < list.getNumSelectedRows(); ++i)
        pool.clearSlot (list.getSelectedRow (i));

    refresh();
    refreshProcessing();
    if (listener != nullptr) listener->poolChanged();
}
