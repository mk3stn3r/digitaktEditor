#include "SettingsPanel.h"

namespace
{
    const juce::Colour bgColour { 0xff16181c };
    const juce::Colour textCol  { 0xffd8dee6 };
    const juce::Colour textDim  { 0xff8a929c };
    const juce::Colour warnCol  { 0xffe07a5f };

    constexpr double silentDb = -60.0;
}

//==============================================================================
SettingsPanel::SettingsPanel (juce::AudioDeviceManager& d, SequencerEngine& e,
                              SoundSettings& s, Listener& l, bool inPlugin)
    : devices (d), engine (e), settings (s), listener (l)
{
    if (! inPlugin)
    {
        selector = std::make_unique<juce::AudioDeviceSelectorComponent> (
            d, 0, 2, 1, 2, false, false, true, false);
        addAndMakeVisible (*selector);
    }

    for (auto* t : { &deviceTitle, &levelTitle, &fileTitle })
    {
        addAndMakeVisible (*t);
        t->setColour (juce::Label::textColourId, juce::Colour (0xff8fbf9f));
        t->setFont (juce::FontOptions (13.0f, juce::Font::bold));
    }
    for (auto* t : { &volumeLabel, &rateLabel, &bitsLabel })
    {
        addAndMakeVisible (*t);
        t->setJustificationType (juce::Justification::centredRight);
    }
    for (auto* t : { &deviceInfo, &fileInfo })
    {
        addAndMakeVisible (*t);
        t->setFont (juce::FontOptions (12.0f));
        t->setColour (juce::Label::textColourId, textDim);
        t->setJustificationType (juce::Justification::topLeft);
    }

    if (selector != nullptr) addAndMakeVisible (scanButton);
    scanButton.setTooltip ("Finds an interface that was plugged in after the editor "
                           "started. Playback stops for a moment.");
    scanButton.onClick = [this] { listener.lookForDevices(); refresh(); };

    addAndMakeVisible (volume);
    volume.setRange (silentDb, 6.0, 0.1);
    volume.setSkewFactorFromMidPoint (-12.0);
    volume.setDoubleClickReturnValue (true,
        juce::Decibels::gainToDecibels (SoundSettings::defaultGain));
    volume.textFromValueFunction = [] (double v)
        { return v <= silentDb ? juce::String ("off") : juce::String (v, 1) + " dB"; };
    volume.valueFromTextFunction = [] (const juce::String& t)
        { return t.trim().startsWithIgnoreCase ("off") ? silentDb : t.getDoubleValue(); };
    volume.onValueChange = [this]
    {
        settings.gain = juce::Decibels::decibelsToGain ((float) volume.getValue(), (float) silentDb);
        engine.setGain (settings.gain);
        // Heard while dragging, written once at the end of it.
        if (! volume.isMouseButtonDown()) listener.soundSettingsChanged();
    };
    volume.onDragEnd = [this] { listener.soundSettingsChanged(); };

    for (auto* t : { &samplesOn, &instrumentsOn })
    {
        addAndMakeVisible (*t);
        t->setColour (juce::ToggleButton::textColourId, textCol);
        t->setTooltip ("Not remembered, so the editor never starts up silent.");
    }
    samplesOn.onClick     = [this] { listener.sampleAudioChanged (samplesOn.getToggleState()); };
    instrumentsOn.onClick = [this] { listener.pluginAudioChanged (instrumentsOn.getToggleState()); };

    addAndMakeVisible (rateBox);
    for (const int r : SoundSettings::exportRates) rateBox.addItem (juce::String (r) + " Hz", r);
    rateBox.onChange = [this]
        { settings.exportRate = rateBox.getSelectedId(); listener.soundSettingsChanged(); };

    addAndMakeVisible (bitsBox);
    bitsBox.addItem ("16 bit", 16);
    bitsBox.addItem ("24 bit", 24);
    bitsBox.addItem ("32 bit float", 32);
    bitsBox.onChange = [this]
        { settings.wavBits = bitsBox.getSelectedId(); listener.soundSettingsChanged(); };

    fileInfo.setText ("The bit depth also applies to stems from the Record tab; their "
                      "sample rate is the audio device's.", juce::dontSendNotification);

    addAndMakeVisible (defaultsButton);
    defaultsButton.onClick = [this] { listener.restoreSoundDefaults(); refresh(); };

    refresh();
    startTimer (250);
}

void SettingsPanel::refresh()
{
    volume.setValue (juce::Decibels::gainToDecibels (engine.getGain(), (float) silentDb),
                     juce::dontSendNotification);
    volume.updateText();
    rateBox.setSelectedId (settings.exportRate, juce::dontSendNotification);
    bitsBox.setSelectedId (settings.wavBits, juce::dontSendNotification);
    timerCallback();
}

void SettingsPanel::timerCallback()
{
    // The same switches exist on the Instruments and Remote tabs.
    samplesOn.setToggleState (engine.localAudioEnabled(), juce::dontSendNotification);
    instrumentsOn.setToggleState (engine.pluginAudioEnabled(), juce::dontSendNotification);

    // A running file cannot change its sample rate halfway through.
    const bool recording = listener.recordingInProgress();
    if (selector != nullptr) selector->setEnabled (! recording);
    scanButton.setEnabled (! recording);
    defaultsButton.setEnabled (! recording);
    bitsBox.setEnabled (! recording);

    juce::String text;
    bool warn = false;
    if (selector == nullptr)
        text << "The DAW provides the audio: " << juce::roundToInt (engine.currentSampleRate())
             << " Hz.\nDevice, sample rate and buffer are set there.";
    else if (recording)
        text = "Recording - the device can be changed when it is finished.";
    else if (auto* d = devices.getCurrentAudioDevice())
    {
        const double rate = d->getCurrentSampleRate();
        const int block = d->getCurrentBufferSizeSamples();
        if (rate > 0.0)
            text << juce::roundToInt (rate) << " Hz, buffer "
                 << juce::String (1000.0 * block / rate, 1) << " ms, latency "
                 << juce::String (1000.0 * d->getOutputLatencyInSamples() / rate, 1)
                 << " ms, CPU " << juce::roundToInt (devices.getCpuUsage() * 100.0) << " %";
        const int gaps = devices.getXRunCount();
        if (gaps > 0)
        {
            text << "\n" << gaps << " dropout(s) - a larger buffer helps";
            warn = true;
        }
        else if (juce::roundToInt (rate) != 48000)
            text << "\nThe Digitakt works at 48000 Hz. Samples are converted while playing.";
    }
    else
    {
        text = "No audio device is open - nothing can be heard.";
        warn = true;
    }
    deviceInfo.setText (text, juce::dontSendNotification);
    deviceInfo.setColour (juce::Label::textColourId, warn ? warnCol : textDim);
}

void SettingsPanel::paint (juce::Graphics& g) { g.fillAll (bgColour); }

void SettingsPanel::resized() { layout(); }

void SettingsPanel::childBoundsChanged (juce::Component* child)
{
    // The selector grows and shrinks with what the chosen device offers.
    if (child != nullptr && child == selector.get()) layout();
}

void SettingsPanel::layout()
{
    if (layingOut) return;
    const juce::ScopedValueSetter<bool> guard (layingOut, true);

    const int margin = 12, w = getWidth() - 2 * margin;
    const int labelW = juce::roundToInt ((float) w * 0.35f) - 5, fieldX = margin + labelW + 5;
    const int fieldW = w - labelW - 5;
    int y = 8;

    deviceTitle.setBounds (margin, y, w, 22);
    y += 20;
    if (selector != nullptr)
    {
        selector->setBounds (margin, y, w, selector->getHeight());
        selector->resized();                // sets its own height
        y += selector->getHeight() - 14;    // it leaves an empty line at its end
    }
    deviceInfo.setBounds (margin, y, selector != nullptr ? w - 170 : w, 36);
    scanButton.setBounds (margin + w - 160, y, 160, 24);
    y += 44;

    levelTitle.setBounds (margin, y, w, 22);
    y += 26;
    volumeLabel.setBounds (margin, y, labelW, 24);
    volume.setBounds (fieldX, y, fieldW, 24);
    y += 28;
    samplesOn.setBounds (fieldX, y, fieldW / 2, 24);
    instrumentsOn.setBounds (fieldX + fieldW / 2, y, fieldW / 2, 24);
    y += 34;

    fileTitle.setBounds (margin, y, w, 22);
    y += 26;
    rateLabel.setBounds (margin, y, labelW, 24);
    rateBox.setBounds (fieldX, y, 150, 24);
    y += 28;
    bitsLabel.setBounds (margin, y, labelW, 24);
    bitsBox.setBounds (fieldX, y, 150, 24);
    y += 30;
    fileInfo.setBounds (margin, y, w, 20);
    y += 28;
    defaultsButton.setBounds (margin + w - 130, y, 130, 24);
    y += 34;

    setSize (getWidth(), y);
}
