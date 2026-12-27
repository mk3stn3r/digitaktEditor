/*
    SettingsPanel.h - File > Settings: everything about sound in one place.

    The device half is JUCE's own selector, which knows what each driver can
    do. The rest is the editor's: levels, and the format of the WAV files it
    writes. Values are remembered in digitakt-editor/settings.xml.
*/

#pragma once

#include <juce_audio_utils/juce_audio_utils.h>

#include "SequencerEngine.h"
#include "SoundSettings.h"

class SettingsPanel : public juce::Component,
                      private juce::Timer
{
public:
    struct Listener
    {
        virtual ~Listener() = default;
        /** Something other than the device changed and should be saved. */
        virtual void soundSettingsChanged() = 0;
        virtual void sampleAudioChanged (bool enabled) = 0;
        virtual void pluginAudioChanged (bool enabled) = 0;
        virtual bool recordingInProgress() = 0;
        virtual void lookForDevices() = 0;
        virtual void restoreSoundDefaults() = 0;
    };

    /** In a plugin the DAW owns the device, so `inPlugin` leaves that part out. */
    SettingsPanel (juce::AudioDeviceManager&, SequencerEngine&, SoundSettings&, Listener&,
                   bool inPlugin = false);

    /** Re-reads every control from the engine and the settings. */
    void refresh();

    void paint (juce::Graphics&) override;
    void resized() override;
    void childBoundsChanged (juce::Component*) override;

private:
    void timerCallback() override;
    void layout();

    juce::AudioDeviceManager& devices;
    SequencerEngine& engine;
    SoundSettings& settings;
    Listener& listener;

    std::unique_ptr<juce::AudioDeviceSelectorComponent> selector;   // null in a plugin
    juce::Label deviceTitle { {}, "Audio device" }, levelTitle { {}, "Levels" },
                fileTitle { {}, "WAV files" };
    juce::Label deviceInfo;
    juce::TextButton scanButton { "Look for new devices" };

    juce::Label volumeLabel { {}, "Master volume:" };
    juce::Slider volume { juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight };
    juce::ToggleButton samplesOn { "Sample tracks T1-T8" };
    juce::ToggleButton instrumentsOn { "Instruments M1-M8" };

    juce::Label rateLabel { {}, "Export sample rate:" }, bitsLabel { {}, "Bit depth:" };
    juce::ComboBox rateBox, bitsBox;
    juce::Label fileInfo;
    juce::TextButton defaultsButton { "Restore defaults" };

    bool layingOut = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SettingsPanel)
};
