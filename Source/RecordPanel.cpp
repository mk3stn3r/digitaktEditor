#include "RecordPanel.h"

#include <cmath>

namespace
{
    const juce::Colour bgColour   { 0xff1b1d21 };
    const juce::Colour textCol    { 0xffd8dee6 };
    const juce::Colour textDim    { 0xff7d858f };
    const juce::Colour accentCol  { 0xff7fc7a8 };
    const juce::Colour armedCol   { 0xffd2706b };
    const juce::Colour meterBack  { 0xff24272c };

    juce::String dbString (float linear)
    {
        if (linear <= 0.00001f) return "-inf";
        return juce::String (20.0f * std::log10 (linear), 1) + " dB";
    }
}

void RecordPanel::Meter::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.setColour (meterBack);
    g.fillRoundedRectangle (r, 2.0f);

    auto bar = [&] (float level, juce::Colour c)
    {
        const float w = juce::jlimit (0.0f, 1.0f, level) * r.getWidth();
        if (w <= 0.0f) return;
        g.setColour (c);
        g.fillRoundedRectangle (r.withWidth (w), 2.0f);
    };

    bar (rms, accentCol.withAlpha (0.45f));
    bar (peak, peak > 0.99f ? armedCol : accentCol.withAlpha (0.85f));

    // The last 1 dB marked, because the only level that matters on the way in
    // is whether it is about to hit the top.
    g.setColour (textDim.withAlpha (0.6f));
    const float at = r.getWidth() * 0.891f;      // -1 dBFS
    g.drawVerticalLine ((int) at, r.getY(), r.getBottom());
}

RecordPanel::RecordPanel (RecordController& c, SamplePool& p)
    : controller (c), pool (p)
{
    auto label = [this] (juce::Label& l, const juce::String& t, float size,
                         bool bold = false)
    {
        addAndMakeVisible (l);
        l.setText (t, juce::dontSendNotification);
        l.setColour (juce::Label::textColourId, bold ? textCol : textDim);
        l.setFont (juce::FontOptions (size, bold ? juce::Font::bold
                                                 : juce::Font::plain));
    };

    //== sampling ============================================================
    label (sampleTitle, "Sample into a slot", 13.0f, true);
    label (sourceLabel, "Source", 11.5f);
    label (lengthLabel, "Max length", 11.5f);
    label (slotLabel, "Into slot", 11.5f);
    label (captureInfo, "Nothing recorded yet.", 11.5f);

    addAndMakeVisible (sourceBox);
    sourceBox.addItem ("Audio input (the Digitakt, over USB)", 1);
    sourceBox.addItem ("Hosted instruments", 2);
    sourceBox.addItem ("Master", 3);
    sourceBox.addItem ("One track", 4);
    sourceBox.setSelectedId (1, juce::dontSendNotification);
    sourceBox.onChange = [this] { updateEnablement(); };

    addAndMakeVisible (trackBox);
    for (int i = 0; i < dtk::rec::numAudioStems; ++i)
        trackBox.addItem ("T" + juce::String (i + 1), i + 1);
    for (int i = 0; i < dtk::rec::numMidiStems; ++i)
        trackBox.addItem ("M" + juce::String (i + 1),
                          dtk::rec::numAudioStems + i + 1);
    trackBox.setSelectedId (1, juce::dontSendNotification);

    addAndMakeVisible (maxLength);
    maxLength.setRange (1.0, 120.0, 1.0);
    maxLength.setValue (30.0, juce::dontSendNotification);
    maxLength.setTextValueSuffix (" s");

    addAndMakeVisible (recordButton);
    recordButton.onClick = [this] { toggleSampling(); };

    addAndMakeVisible (meter);

    addAndMakeVisible (trimToggle);
    trimToggle.setToggleState (true, juce::dontSendNotification);
    addAndMakeVisible (normaliseToggle);

    addAndMakeVisible (slotBox);
    addAndMakeVisible (keepButton);
    keepButton.onClick = [this] { keepCapture(); };
    addAndMakeVisible (discardButton);
    discardButton.onClick = [this] { discardCapture(); };

    //== stems ===============================================================
    label (stemTitle, "Record to files", 13.0f, true);
    label (sessionLabel, "Session", 11.5f);
    label (folderLabel, "(no folder chosen)", 11.0f);
    label (stemInfo, "The master and any tracks you tick, one file each, "
                     "written while the sequencer plays.", 11.5f);

    addAndMakeVisible (sessionName);
    sessionName.setText ("take", juce::dontSendNotification);

    addAndMakeVisible (folderButton);
    folderButton.onClick = [this] { chooseFolder(); };

    addAndMakeVisible (masterToggle);
    masterToggle.setToggleState (true, juce::dontSendNotification);
    masterToggle.setColour (juce::ToggleButton::textColourId, textCol);

    for (int i = 0; i < dtk::rec::numStems; ++i)
    {
        auto& t = trackToggles[i];
        addAndMakeVisible (t);
        const bool audio = i < dtk::rec::numAudioStems;
        t.setButtonText ((audio ? "T" : "M")
                         + juce::String (audio ? i + 1 : i - dtk::rec::numAudioStems + 1));
        t.setColour (juce::ToggleButton::textColourId, textDim);
    }

    addAndMakeVisible (allButton);
    allButton.onClick = [this]
    {
        for (auto& t : trackToggles) t.setToggleState (true, juce::dontSendNotification);
    };
    addAndMakeVisible (noneButton);
    noneButton.onClick = [this]
    {
        for (auto& t : trackToggles) t.setToggleState (false, juce::dontSendNotification);
    };

    addAndMakeVisible (stemButton);
    stemButton.onClick = [this] { toggleStems(); };

    refresh();
    updateEnablement();
    startTimerHz (20);
}

RecordPanel::~RecordPanel()
{
    stopTimer();
}

void RecordPanel::refresh()
{
    const int previous = slotBox.getSelectedId();
    slotBox.clear (juce::dontSendNotification);

    slotBox.addItem ("Next free slot", 1);
    for (int i = SamplePool::firstUsableSlot; i <= SamplePool::lastUsableSlot; ++i)
    {
        const auto& s = pool.slot (i);
        slotBox.addItem (juce::String (i) + (s.empty() ? "  (empty)" : "  " + s.name),
                         i + 1);
    }

    slotBox.setSelectedId (previous > 0 ? previous : 1, juce::dontSendNotification);
}

void RecordPanel::updateEnablement()
{
    const bool oneTrack = sourceBox.getSelectedId() == 4;
    trackBox.setEnabled (oneTrack && ! controller.capturing());

    const bool busy = controller.capturing();
    sourceBox.setEnabled (! busy);
    maxLength.setEnabled (! busy);

    const bool havePending = ! pending.empty();
    keepButton.setEnabled (havePending);
    discardButton.setEnabled (havePending);
    slotBox.setEnabled (havePending);
    trimToggle.setEnabled (havePending);
    normaliseToggle.setEnabled (havePending);

    const bool writing = controller.writingStems();
    sessionName.setEnabled (! writing);
    folderButton.setEnabled (! writing);
    masterToggle.setEnabled (! writing);
    allButton.setEnabled (! writing);
    noneButton.setEnabled (! writing);
    for (auto& t : trackToggles) t.setEnabled (! writing);
}

void RecordPanel::toggleSampling()
{
    if (controller.capturing())
    {
        controller.stopCapture();
        pending = controller.takeCaptureForPool();

        recordButton.setButtonText ("Record");
        recordButton.setColour (juce::TextButton::buttonColourId,
                                juce::Colours::transparentBlack);

        juce::String note;
        note << juce::String ((double) pending.size() / 48000.0, 2) << " s captured, peak "
             << dbString (controller.capturedPeak());
        if (controller.captureFilledUp())
            note << " - it ran to the end of the buffer";
        captureInfo.setText (note, juce::dontSendNotification);

        if (listener != nullptr)
        {
            listener->recordingStateChanged();
            listener->statusMessage (note, false);
        }

        updateEnablement();
        return;
    }

    pending.clear();

    // Arming a recorder that no audio will ever reach would sit at "0.0 s"
    // for as long as the user was willing to watch it.
    if (listener != nullptr && ! listener->audioRunning())
    {
        listener->statusMessage ("No audio device is running, so there is "
                                 "nothing to record. Open one under File > Settings.",
                                 true);
        return;
    }

    const auto source = [this]
    {
        switch (sourceBox.getSelectedId())
        {
            case 1:  return dtk::rec::Source::audioInput;
            case 2:  return dtk::rec::Source::instruments;
            case 4:  return dtk::rec::Source::track;
            default: return dtk::rec::Source::master;
        }
    }();

    if (source == dtk::rec::Source::audioInput
        && listener != nullptr && ! listener->audioInputAvailable())
    {
        listener->statusMessage ("The open audio device has no inputs, so "
                                 "there is nothing coming in to record. Pick "
                                 "a device with inputs under File > Settings - for "
                                 "the Digitakt that is its own USB audio "
                                 "device.", true);
        return;
    }

    controller.prepare (listener != nullptr ? listener->audioSampleRate() : 48000.0,
                        maxLength.getValue());
    controller.startCapture (source, trackBox.getSelectedId() - 1);

    recordButton.setButtonText ("Stop");
    recordButton.setColour (juce::TextButton::buttonColourId, armedCol);
    captureInfo.setText ("Recording...", juce::dontSendNotification);

    // The tap has to exist before the next block, so this comes after arming.
    if (listener != nullptr)
    {
        listener->recordingStateChanged();
        listener->statusMessage ("Recording from "
                                 + juce::String (dtk::rec::sourceName (source))
                                 + ".", false);
    }

    updateEnablement();
}

void RecordPanel::keepCapture()
{
    if (pending.empty()) return;

    auto samples = pending;

    juce::String note;

    if (trimToggle.getToggleState())
    {
        const auto t = dtk::rec::findTrim (samples, 48000.0);
        if (t.trimmed)
        {
            const auto before = samples.size();
            samples = dtk::rec::applyTrim (samples, t);
            note << "trimmed " << juce::String ((double) (before - samples.size()) / 48000.0, 2)
                 << " s, ";
        }
    }

    if (samples.empty())
    {
        if (listener != nullptr)
            listener->statusMessage ("Nothing left after trimming - not kept.", true);
        return;
    }

    if (normaliseToggle.getToggleState())
    {
        const float g = dtk::rec::normaliseGain (samples);
        if (! juce::exactlyEqual (g, 1.0f))
        {
            for (auto& v : samples) v *= g;
            note << "normalised " << juce::String (20.0f * std::log10 (g), 1)
                 << " dB, ";
        }
    }

    const int chosen = slotBox.getSelectedId();
    const int slot = chosen <= 1 ? pool.firstFreeSlot() : chosen - 1;

    if (slot < SamplePool::firstUsableSlot || slot > SamplePool::lastUsableSlot)
    {
        if (listener != nullptr)
            listener->statusMessage ("No free slot to keep it in.", true);
        return;
    }

    const auto name = "rec " + juce::Time::getCurrentTime().formatted ("%H%M%S");
    pool.setSlot (slot, samples, name);

    // setSlot can refuse quietly - slot 0 is reserved - so the slot is read
    // back rather than assumed. Losing a take to a silent refusal would be
    // the worst failure this panel could have.
    if (pool.slot (slot).empty())
    {
        if (listener != nullptr)
            listener->statusMessage ("Slot " + juce::String (slot)
                                     + " would not take it.", true);
        return;
    }

    pending.clear();
    refresh();
    slotBox.setSelectedId (slot + 1, juce::dontSendNotification);

    note << "kept " << juce::String ((double) samples.size() / 48000.0, 2)
         << " s in slot " << slot;
    captureInfo.setText (note, juce::dontSendNotification);

    if (listener != nullptr)
    {
        listener->poolChanged();
        listener->statusMessage (note.substring (0, 1).toUpperCase()
                                 + note.substring (1), false);
    }

    updateEnablement();
}

void RecordPanel::discardCapture()
{
    pending.clear();
    captureInfo.setText ("Discarded.", juce::dontSendNotification);
    updateEnablement();
}

void RecordPanel::chooseFolder()
{
    chooser = std::make_unique<juce::FileChooser> (
        "Where should the files go?",
        folder.isDirectory() ? folder
            : juce::File::getSpecialLocation (juce::File::userHomeDirectory));

    chooser->launchAsync (juce::FileBrowserComponent::openMode
                        | juce::FileBrowserComponent::canSelectDirectories,
        [this] (const juce::FileChooser& fc)
        {
            const auto picked = fc.getResult();
            if (picked == juce::File()) return;
            folder = picked;
            folderLabel.setText (folder.getFullPathName(), juce::dontSendNotification);
        });
}

void RecordPanel::toggleStems()
{
    if (controller.writingStems())
    {
        const auto seconds = controller.stemSeconds();
        const auto names = controller.stemFileNames();
        const bool failed = controller.stemsFailed();

        controller.stopStems();

        stemButton.setButtonText ("Record stems");
        stemButton.setColour (juce::TextButton::buttonColourId,
                              juce::Colours::transparentBlack);

        juce::String note;
        note << "Wrote " << names.size() << " file(s), "
             << juce::String (seconds, 2) << " s: " << names.joinIntoString (", ");

        stemInfo.setText (note, juce::dontSendNotification);

        if (listener != nullptr)
        {
            listener->recordingStateChanged();
            listener->statusMessage (
                failed ? note + " - but the disk could not keep up, so there "
                                "are gaps in them"
                       : note, failed);
        }

        updateEnablement();
        return;
    }

    if (listener != nullptr && ! listener->audioRunning())
    {
        listener->statusMessage ("No audio device is running, so the files "
                                 "would be empty. Open one under File > Settings.", true);
        return;
    }

    if (! folder.isDirectory())
    {
        if (listener != nullptr)
        {
            folder = listener->recordingFolder();
            folderLabel.setText (folder.getFullPathName(), juce::dontSendNotification);
        }
        if (! folder.isDirectory())
        {
            if (listener != nullptr)
                listener->statusMessage ("Choose a folder first.", true);
            return;
        }
    }

    bool wanted[dtk::rec::numStems] = {};
    for (int i = 0; i < dtk::rec::numStems; ++i)
        wanted[i] = trackToggles[i].getToggleState();

    const auto failure = controller.startStems (folder, sessionName.getText(),
                                                masterToggle.getToggleState(),
                                                wanted,
                                                listener != nullptr ? listener->audioSampleRate() : 48000.0,
                                                listener != nullptr ? listener->wavBitDepth() : 24);

    if (failure.isNotEmpty())
    {
        if (listener != nullptr) listener->statusMessage (failure, true);
        return;
    }

    stemButton.setButtonText ("Stop");
    stemButton.setColour (juce::TextButton::buttonColourId, armedCol);

    if (listener != nullptr)
    {
        listener->recordingStateChanged();
        listener->statusMessage ("Recording "
                                 + juce::String (controller.stemFileCount())
                                 + " file(s) - play the sequencer now.", false);
    }

    updateEnablement();
}

void RecordPanel::timerCallback()
{
    if (controller.capturing())
    {
        const auto l = controller.levels();
        meter.setLevel (l.peak, l.rms);

        juce::String note;
        note << "Recording " << juce::String (controller.capturedSeconds(), 1)
             << " s of " << juce::String (maxLength.getValue(), 0) << " s   peak "
             << dbString (controller.capturedPeak());
        captureInfo.setText (note, juce::dontSendNotification);

        // The buffer is fixed, so running out stops it: say so rather than
        // leaving a Stop button that has nothing left to stop.
        if (controller.captureFilledUp()) toggleSampling();
    }
    else
    {
        meter.setLevel (0.0f, 0.0f);
    }

    if (controller.writingStems())
    {
        juce::String note;
        note << "Writing " << controller.stemFileCount() << " file(s)   "
             << juce::String (controller.stemSeconds(), 1) << " s";
        if (controller.stemsFailed()) note << "   (the disk is not keeping up)";
        stemInfo.setText (note, juce::dontSendNotification);
    }
}

void RecordPanel::paint (juce::Graphics& g)
{
    g.fillAll (bgColour);

    g.setColour (accentCol.withAlpha (0.2f));
    g.drawHorizontalLine (dividerY, 12.0f, (float) getWidth() - 12.0f);
}

void RecordPanel::resized()
{
    auto area = getLocalBounds().reduced (12);

    // The sampling half takes what it needs rather than half the tab: an
    // empty gap down the middle made the two sections look unrelated.
    auto top = area.removeFromTop (160);
    dividerY = top.getBottom() + 7;

    //== sampling ============================================================
    sampleTitle.setBounds (top.removeFromTop (20));
    top.removeFromTop (6);

    {
        auto row = top.removeFromTop (26);
        sourceLabel.setBounds (row.removeFromLeft (52));
        sourceBox.setBounds (row.removeFromLeft (260).reduced (1));
        row.removeFromLeft (6);
        trackBox.setBounds (row.removeFromLeft (70).reduced (1));
        row.removeFromLeft (16);
        lengthLabel.setBounds (row.removeFromLeft (72));
        maxLength.setBounds (row.removeFromLeft (130).reduced (1));
    }

    top.removeFromTop (8);

    {
        auto row = top.removeFromTop (28);
        recordButton.setBounds (row.removeFromLeft (90).reduced (1));
        row.removeFromLeft (10);
        meter.setBounds (row.removeFromLeft (260).reduced (0, 6));
    }

    top.removeFromTop (6);
    captureInfo.setBounds (top.removeFromTop (20));
    top.removeFromTop (4);

    {
        auto row = top.removeFromTop (26);
        trimToggle.setBounds (row.removeFromLeft (108));
        normaliseToggle.setBounds (row.removeFromLeft (100));
        row.removeFromLeft (10);
        slotLabel.setBounds (row.removeFromLeft (56));
        slotBox.setBounds (row.removeFromLeft (170).reduced (1));
        row.removeFromLeft (8);
        keepButton.setBounds (row.removeFromLeft (100).reduced (1));
        row.removeFromLeft (4);
        discardButton.setBounds (row.removeFromLeft (84).reduced (1));
    }

    //== stems ===============================================================
    area.removeFromTop (14);
    stemTitle.setBounds (area.removeFromTop (20));
    area.removeFromTop (6);

    {
        auto row = area.removeFromTop (26);
        sessionLabel.setBounds (row.removeFromLeft (52));
        sessionName.setBounds (row.removeFromLeft (150).reduced (1));
        row.removeFromLeft (8);
        folderButton.setBounds (row.removeFromLeft (84).reduced (1));
        row.removeFromLeft (8);
        folderLabel.setBounds (row);
    }

    area.removeFromTop (8);

    {
        auto row = area.removeFromTop (24);
        masterToggle.setBounds (row.removeFromLeft (84));
        row.removeFromLeft (8);
        allButton.setBounds (row.removeFromLeft (46).reduced (1));
        noneButton.setBounds (row.removeFromLeft (56).reduced (1));
    }

    area.removeFromTop (4);

    // Two rows of eight, sample tracks above hosted instruments, which is how
    // they are laid out everywhere else in the editor.
    for (int line = 0; line < 2; ++line)
    {
        auto row = area.removeFromTop (24);
        for (int i = 0; i < dtk::rec::numAudioStems; ++i)
            trackToggles[line * dtk::rec::numAudioStems + i]
                .setBounds (row.removeFromLeft (58));
    }

    area.removeFromTop (8);
    {
        auto row = area.removeFromTop (28);
        stemButton.setBounds (row.removeFromLeft (120).reduced (1));
        row.removeFromLeft (10);
        stemInfo.setBounds (row);
    }
}
