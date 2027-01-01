/*
    EmulatorLink.h - an emulated Digitakt in place of a real one.

    Digiemu/ runs the Digitakt's own operating system. Here it gets a thread
    a MIDI output like that of a port, and its sound joins the editor's own
    output, so it can be heard and recorded like everything else. It is played
    inside the editor's audio callback: what the sequencer sends in a block is
    heard in the same block.

    The operating system is Elektron's and not part of this: the user adds the
    file from their website.
*/

#pragma once

#include <atomic>
#include <functional>
#include <vector>

#include "Digiemu/EmulatedDigitakt.h"
#include "MidiOut.h"
#include "SequencerEngine.h"

class EmulatorLink : private juce::Thread,
                     private juce::ChangeListener,
                     public SequencerEngine::ExternalAudio
{
public:
    enum class State { off, starting, running, failed };

    EmulatorLink();
    ~EmulatorLink() override;

    static juce::File folder() { return EmulatedDigitakt::folder(); }
    /** An operating system has been added. */
    static bool ready() { return EmulatedDigitakt::hasOs(); }

    /** Returns at once; onState tells how it goes. */
    bool start (juce::String& error);
    /** Saves the session and ends, in the background. */
    void stop();
    /** Stops it and waits until everything is saved. */
    void shutdown();

    State state() const noexcept;
    bool active() const noexcept { return state() == State::starting || state() == State::running; }
    /** What it said last, such as the version, or why it failed. */
    juce::String text() const { return instrument.text(); }

    /** On the message thread, after a change of state or text. */
    std::function<void()> onState;
    /** On the link's own thread, like messages of a port. */
    std::function<void (const juce::MidiMessage&)> onMidi;

    std::unique_ptr<MidiOut> createOutput();

    /** Whether its sequencer runs, which the light of its STOP key tells. */
    bool playing();

    /** For its front panel. */
    EmulatedDigitakt instrument { EmulatedDigitakt::Keeping::files };

    //== audio thread ==========================================================
    void addTo (float* const* out, int channels, int samples, double rate, float gain) override;
    /** How often it took longer than there was time for. */
    int overruns() const noexcept { return late.load(); }

    /** Turns a stream of MIDI bytes into messages. */
    class Parser
    {
    public:
        void add (const juce::uint8* data, int size,
                  const std::function<void (const juce::MidiMessage&)>& deliver);
    private:
        std::vector<juce::uint8> sysex, message;
        bool inSysEx = false;
        juce::uint8 status = 0;
    };

private:
    struct Out;
    struct Pending { double dueMs; std::vector<juce::uint8> bytes; };

    void run() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void queue (const juce::uint8* data, int size, double dueMs);

    juce::CriticalSection sendLock;
    std::vector<Pending> outgoing;

    void takeQueued (juce::MidiBuffer&, double now, int samples, double rate);
    void deliver();

    std::atomic<juce::uint32> lastAsked { 0 };
    std::atomic<int> late { 0 };
    // Audio thread only.
    std::vector<float> left, right;
    juce::MidiBuffer fromSequencer, input, output;
    std::vector<juce::MidiMessage> said;
    // What it said, on its way to the link's thread.
    juce::CriticalSection saidLock;
    std::vector<juce::MidiMessage> saidQueue;

    JUCE_DECLARE_NON_COPYABLE (EmulatorLink)
};

/** Adds an operating system file and tries it, which takes a few seconds. */
class EmulatorSetup : private juce::ChangeListener
{
public:
    /** Both callbacks come on the message thread. `finished` gets what went
        wrong, or nothing. */
    void start (const juce::File& syx, std::function<void (const juce::String&)> progress,
                std::function<void (const juce::String&)> finished);
    bool busy() const { return trial != nullptr; }

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    std::unique_ptr<EmulatedDigitakt> trial;
    std::function<void (const juce::String&)> onProgress, onFinished;
};
