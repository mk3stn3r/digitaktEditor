/*
    EmulatedDigitakt.h - the emulated Digitakt for programs with JUCE: it
    starts in the background, plays on the audio thread, is looked at and
    operated from the message thread, and keeps what was done with it.

    SPDX-License-Identifier: GPL-3.0-or-later
*/

#pragma once

#include <atomic>
#include <deque>
#include <functional>
#include <vector>

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_events/juce_events.h>

#include "Digitakt.h"

class EmulatedDigitakt : public juce::ChangeBroadcaster,       // after a change of state or text
                         private juce::Thread
{
public:
    /** Where its projects and samples are kept: in files, which all programs
        share and one at a time may use, or in a state the host saves. */
    enum class Keeping { files, hostState };
    enum class State { off, starting, running, failed };

    explicit EmulatedDigitakt (Keeping);
    ~EmulatedDigitakt() override;

    //== the operating system, which the user has to bring =====================
    static juce::File folder();
    static bool hasOs();
    /** Looks at a file from Elektron and keeps a copy. */
    static juce::Result addOs (const juce::File&);
    //== where OS files are found =============================================
    struct Os { juce::File file; juce::String version, build; };
    /** The one in use; nothing in it when there is none. */
    static Os currentOs();
    static juce::Time osChangedAt();
    /** The folder the user keeps them in, shared by all versions of the program. */
    static juce::File osFolder();
    static void setOsFolder (const juce::File&);
    /** The Digitakt's OS files in a folder, newest first. */
    static std::vector<Os> findOs (const juce::File& folder);
    /** With none in use, takes the newest from that folder. */
    static void takeOsFromFolder();
    /** Where a file dialog had better begin. */
    static juce::File whereToLook();

    /** Whether another OS would end a session that is being kept: it starts
        from the +Drive then, without what was not saved on the Digitakt. */
    static bool hasSession();
    /** Said before that happens. */
    static juce::String aboutChangingOs();

    //== power =================================================================
    /** Both return at once. */
    void switchOn();
    /** Starts again from the +Drive, with the OS added last. */
    void changeOs();
    void switchOff();
    /** Also waits until everything is written. */
    void switchOffAndWait();

    State state() const noexcept { return current.load(); }
    /** The OS's version, how far it is, or what went wrong. */
    juce::String text() const { const juce::ScopedLock sl (textLock); return said; }

    //== audio thread ==========================================================
    /** Plays. `in` may be null; what goes out replaces `out` and `midiOut`.
        With `wait`, it is waited for rather than giving silence. */
    void process (float* const* out, int channels, const float* const* in, int inChannels, int samples, double rate,
                  const juce::MidiBuffer& midiIn, juce::MidiBuffer& midiOut, bool wait = false);
    /** How much later the sound comes at this rate, in samples. */
    static int latency (double rate);
    std::atomic<float> volume { 1.0f };

    //== message thread ========================================================
    void key (int number, bool down)  { later ({ number, down ? 1 : 0, false }); }
    void turn (int knob, int steps)   { later ({ knob, steps, true }); }

    struct Picture
    {
        std::array<std::array<juce::uint8, 128>, 64> screen {};
        std::array<juce::uint32, digiemu::Digitakt::numLeds> leds {};
        juce::uint32 number = 0;
    };
    /** False when it is still the one with this number. */
    bool picture (Picture&) const;

    /** Puts audio files into the +Drive's folder "incoming". `done` gets a
        sentence about it. */
    void addSamples (const juce::Array<juce::File>&, std::function<void (const juce::String&)> done);

    /** Samples for slots of the open project, and then SysEx dumps that need
        them. The samples go onto the +Drive, unless they are there, and into
        these slots. `done` gets what went wrong, or nothing. */
    struct SlotSample { int slot; juce::String name; std::vector<int16_t> pcm; };
    void take (std::vector<SlotSample>, std::vector<std::vector<juce::uint8>> dumps, std::function<void (const juce::String& problem)> done);
    /** Whether it is still at that. */
    bool taking() const noexcept { return takes.load() > 0; }

    //== for hosts =============================================================
    void getState (juce::MemoryBlock&);
    /** Becomes what was saved, in the background. */
    void setState (const void*, size_t);

private:
    struct Event { int number, value; bool knob; };
    void later (Event e) { const juce::ScopedLock sl (eventLock); if (events.size() < 4096) events.push_back (e); }

    void run() override;
    void job (std::function<void()>);
    void say (State, const juce::String&);
    void playSilently();
    /** For the worker: time passes while somebody plays, if need be this. */
    void letPass (int ms);
    bool place (const std::vector<digiemu::Digitakt::NewSample>&, std::vector<digiemu::Drive::Sample>&);
    void setSlots (const std::vector<SlotSample>&, const std::vector<digiemu::Drive::Sample>&);
    void tellDigitakt (const std::vector<juce::uint8>&);
    std::vector<juce::uint8> askForSettings();

    std::unique_ptr<digiemu::Digitakt> boot (std::unique_ptr<digiemu::Digitakt>, const juce::String& what);
    void start();
    void exchange (std::unique_ptr<digiemu::Digitakt>);
    std::unique_ptr<digiemu::Digitakt> fromFiles();
    std::unique_ptr<digiemu::Digitakt> factory();
    /** False when only the card could be used. */
    bool restore (digiemu::Digitakt&, const void*, size_t, bool withCard);
    juce::MemoryBlock pack (digiemu::Digitakt&, bool withCard);

    const Keeping keeping;
    std::atomic<State> current { State::off };
    juce::CriticalSection textLock;
    juce::String said;

    // The instrument belongs to whoever has the lock.
    juce::CriticalSection engineLock;
    std::unique_ptr<digiemu::Digitakt> engine;
    juce::MemoryBlock waitingState;         // what it is to become, or stays until there is an OS
    std::atomic<bool> newestOs { false };   // not the one the state was saved with
    std::atomic<int> wish { 0 };            // counts what was asked for; an old start gives up
    std::atomic<bool> crash { false };

    juce::CriticalSection jobLock;
    std::deque<std::function<void()>> jobs;
    digiemu::OsFile os;                     // the worker's
    std::unique_ptr<juce::InterProcessLock> filesLock;
    std::atomic<juce::uint64> cardWrites { 0 };
    juce::uint64 writesSeen = 0, writesKept = 0;
    juce::uint32 writesSince = 0;

    juce::CriticalSection eventLock;
    std::vector<Event> events;

    // What the worker talks with the Digitakt about, which nobody else hears.
    juce::CriticalSection talkLock;
    std::vector<juce::uint8> toSay, answer;
    bool expecting = false;
    std::atomic<int> takes { 0 };

    mutable juce::CriticalSection pictureLock;
    Picture shown;
    juce::uint32 seen = 0;

    std::atomic<juce::uint32> lastPlayed { 0 };

    // Whoever plays.
    std::vector<float> stock[2], inStock[2], scratch[2];
    juce::Interpolators::WindowedSinc resampler[2], inResampler[2];
    double lastRate = 0.0;
    std::vector<juce::uint8> message;
    juce::uint8 runningStatus = 0;

    JUCE_DECLARE_NON_COPYABLE (EmulatedDigitakt)
};
