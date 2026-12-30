/*
    MidiOut.h - where MIDI for a Digitakt goes: a port of this computer, or the
    emulated one (EmulatorLink.h). Everything that sends uses this.
*/

#pragma once

#include <memory>

#include <juce_audio_devices/juce_audio_devices.h>

struct MidiOut
{
    virtual ~MidiOut() = default;
    virtual void sendMessageNow (const juce::MidiMessage&) = 0;
    /** `startMs` is on the scale of Time::getMillisecondCounterHiRes. Safe to
        call from the audio thread. */
    virtual void sendBlockOfMessages (const juce::MidiBuffer&, double startMs, double sampleRate) = 0;
    /** How much longer than over USB an answer may take. */
    virtual int patience() const { return 1; }
};

class PortMidiOut : public MidiOut
{
public:
    /** Null when the port cannot be opened. */
    static std::unique_ptr<MidiOut> open (const juce::String& identifier)
    {
        auto p = juce::MidiOutput::openDevice (identifier);
        if (p == nullptr) return nullptr;
        // A background thread is what makes timestamped clock accurate.
        p->startBackgroundThread();
        std::unique_ptr<PortMidiOut> out (new PortMidiOut());
        out->port = std::move (p);
        return out;
    }

    void sendMessageNow (const juce::MidiMessage& m) override { port->sendMessageNow (m); }
    void sendBlockOfMessages (const juce::MidiBuffer& b, double startMs, double rate) override
        { port->sendBlockOfMessages (b, startMs, rate); }

private:
    PortMidiOut() = default;
    std::unique_ptr<juce::MidiOutput> port;
};
