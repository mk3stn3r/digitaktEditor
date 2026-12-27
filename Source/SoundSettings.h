/*
    SoundSettings.h - what digitakt-editor/settings.xml remembers.

    Shared by the window and the terminal version, so both open the same audio
    device and export in the same format.
*/

#pragma once

#include <memory>

#include <juce_core/juce_core.h>

/** What is remembered besides the audio device. */
struct SoundSettings
{
    static constexpr float defaultGain = 0.8f;

    float gain       { defaultGain };
    int   exportRate { 48000 };     // Export WAV; recordings use the device's
    int   wavBits    { 24 };        // 32 means float
    bool  link       { false };     // Ableton Link, and its shared play/stop
    bool  linkStartStop { false };

    static juce::File file();

    static constexpr int exportRates[] = { 44100, 48000, 88200, 96000 };
    static constexpr int bitDepths[]   = { 16, 24, 32 };

    /** Reads the file. `device` receives the saved audio device, if any.
        Anything missing or out of range keeps its default. */
    static SoundSettings load (const juce::File&, std::unique_ptr<juce::XmlElement>& device);
    bool save (const juce::File&, std::unique_ptr<juce::XmlElement> device) const;
};
