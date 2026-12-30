/*
    EmulatorLink.h - an emulated Digitakt in place of a real one.

    digiemu (https://github.com/orwell68/digiemumac, GPLv2 or later) runs the
    Digitakt's own operating system in a program of its own. Tools/emulator/
    bridge.py starts it and connects its MIDI sockets and its audio output to
    this class over a connection inside this computer. Its audio joins the
    editor's own output, so it can be heard and recorded like everything else.

    Installed by `./build.sh emulator`. The operating system is Elektron's and
    not part of this: the user adds the file from their website.
*/

#pragma once

#include <atomic>
#include <functional>
#include <vector>

#include "MidiOut.h"
#include "SequencerEngine.h"

class EmulatorLink : private juce::Thread,
                     private juce::AsyncUpdater,
                     public SequencerEngine::ExternalAudio
{
public:
    enum class State { off, starting, running, failed };

    EmulatorLink();
    ~EmulatorLink() override;

    //== what is on this computer ==============================================
    static juce::File folder();
    static bool installed();
    /** An operating system has been added. */
    static bool ready();
    static juce::StringArray command (const juce::StringArray& arguments);

    //== running it ============================================================
    /** Returns at once; onState tells how it goes. */
    bool start (juce::String& error);
    /** Asks it to save its session and end, which it then does by itself. */
    void stop();
    /** Stops it and this object's own thread. */
    void shutdown();

    State state() const noexcept { return current.load(); }
    bool active() const noexcept { return state() == State::starting || state() == State::running; }
    /** What it said last, such as the version, or why it failed. */
    juce::String text() const { const juce::ScopedLock sl (textLock); return said; }

    /** On the message thread, after a change of state or text. */
    std::function<void()> onState;
    /** On the link's own thread, like messages of a port. */
    std::function<void (const juce::MidiMessage&)> onMidi;

    std::unique_ptr<MidiOut> createOutput();

    //== audio thread ==========================================================
    void addTo (float* const* out, int channels, int samples, double rate, float gain) override;

    //== for tests =============================================================
    /** Listens and returns the port, without starting a program. */
    int listen (const juce::String& expectedToken);
    int underruns() const noexcept { return dry.load(); }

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
    void handleAsyncUpdate() override { if (onState) onState(); }
    void queue (const juce::uint8* data, int size, double dueMs);
    void frame (char kind, const juce::uint8* data, int size);
    void set (State, const juce::String&);
    bool flush (juce::StreamingSocket&);

    std::unique_ptr<juce::StreamingSocket> server;
    juce::String token;
    std::atomic<State> current { State::off };
    std::unique_ptr<juce::ChildProcess> program;
    std::atomic<bool> quitting { false }, sentQuit { false };
    juce::CriticalSection textLock;
    juce::String said;

    juce::CriticalSection sendLock;
    std::vector<Pending> outgoing;
    Parser parser;

    // 48 kHz stereo from the emulator; a second of room.
    static constexpr int fifoSize = 48000;
    juce::AbstractFifo fifo { fifoSize };
    std::vector<float> left, right;
    // Audio thread only.
    bool flowing = false;
    double fraction = 0.0, fill = 0.0;
    std::atomic<int> dry { 0 };

    JUCE_DECLARE_NON_COPYABLE (EmulatorLink)
};

/** Adds an operating system file, which takes about half a minute. */
class EmulatorSetup : private juce::Thread
{
public:
    EmulatorSetup() : juce::Thread ("emulator setup") {}
    ~EmulatorSetup() override { stopThread (2000); }

    /** Both callbacks come on the message thread. `finished` gets digiemu's
        exit code: 0 is done, 4 means the version is untested and `yes` would
        be needed. */
    void start (const juce::File& syx, bool yes,
                std::function<void (const juce::String&)> progress,
                std::function<void (int, const juce::String&)> finished);
    bool busy() const { return isThreadRunning(); }

    static constexpr int needsYes = 4;

private:
    void run() override;
    juce::StringArray arguments;
    std::function<void (const juce::String&)> onProgress;
    std::function<void (int, const juce::String&)> onFinished;
};
