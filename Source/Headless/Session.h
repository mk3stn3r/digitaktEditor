/*
    Session.h - what the terminal version edits and plays, without a screen.

    It is the counterpart of MainComponent's document half and works on the same
    files: Documents/Digitakt Patterns/pattern-NN.json, .syx with its sidecars,
    and digitakt-editor/settings.xml. A pattern saved in one opens in the other.
*/

#pragma once

#include "TrackLengths.h"

#include <map>
#include <memory>
#include <optional>

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_formats/juce_audio_formats.h>

#include "../DigitaktCore.h"
#include "../DigitaktMidi.h"
#include "../DumpRequester.h"
#include "../Groove.h"
#include "../GrooveMidi.h"
#include "../LinkSync.h"
#include "../LiveRecorder.h"
#include "../PatternJson.h"
#include "../PluginRack.h"
#include "../SamplePool.h"
#include "../SequencerEngine.h"
#include "../SoundSettings.h"
#include "../UndoHistory.h"

class Session : private DigitaktMidi::Listener,
                private DumpRequester::Listener,
                private juce::ChangeListener
{
public:
    Session();
    ~Session() override;

    //== status line ==========================================================
    juce::String status;
    bool statusIsError = false;
    void say (const juce::String& text, bool isError = false)
        { status = text; statusIsError = isError; }

    //== document =============================================================
    dtk::PatternEditor* pattern() const { return editor.get(); }
    dtk::Groove& groove() { return grooveState; }
    dtk::ElkDump* dump();

    /** Goes up whenever anything on screen may look different. */
    int changes = 1;

    /** Call before a change, then `edited()` after it. */
    void aboutToEdit();
    void edited();
    void undo();
    void redo();
    bool canUndo() const { return history.canUndo(); }
    bool canRedo() const { return history.canRedo(); }

    void newPattern();
    bool open (const juce::File&);                 // .json or .syx
    bool saveSyx (const juce::File&);
    juce::File syxFile() const { return currentFile; }
    void forgetFile() { currentFile = juce::File(); }
    /** The pattern as the bytes of a .json or .syx file. */
    juce::MemoryBlock serialised (bool asJson);
    juce::String importMidi (const juce::File&);
    bool exportMidi (const juce::File&, const dtk::gmidi::Options&);
    bool exportWav (const juce::File&, bool loop, int repetitions);
    int defaultRepetitions() const;

    //== patterns 01-99 =======================================================
    struct BankInfo { bool stored { false }, unsaved { false }; };
    int number() const { return bankNumber; }
    void selectNumber (int);
    BankInfo info (int number) const;
    /** This number's file holds something else than what is on screen. */
    bool wouldReplaceAnother() const;
    bool saveNumber();
    bool currentUnsaved() const { return unsaved (dirty, bankDirty, dumps.size()); }
    juce::StringArray unsavedNumbers() const;
    static juce::File folder();
    static juce::File fileFor (int number);

    //== sound ================================================================
    SamplePool pool;
    PluginRack rack;
    SequencerEngine engine { pool, rack };
    LiveRecorder live { engine };
    LinkSync link;                      // before the devices: their thread asks it
    juce::AudioDeviceManager devices;
    SoundSettings sound;

    /** Opens the saved or default audio device. Without it nothing sounds, but
        everything else works. */
    void openAudio();
    juce::String audioError;
    juce::String audioDescription() const;
    /** Empty, or what went wrong. */
    juce::String setAudio (const juce::String& output, double rate, int buffer);
    void saveSettings();
    void togglePlay();
    void play();
    void stop();
    /** Record or overdub; the same again ends it and the pattern plays on. */
    void record (LiveRecorder::Mode);
    /** Plays T1-T8. */
    void pad (int track);
    /** What a MIDI keyboard plays. */
    std::atomic<int> selectedTrack { 0 };
    void setLink (bool on);
    void setLinkStartStop (bool on);
    /** The Link session's tempo while Link is on, else the pattern's. */
    double tempo() const;
    void setTempo (double);
    bool loadSample (int slot, const juce::File&);
    void poolChanged() { ++changes; refreshEngine(); }

    //== Digitakt =============================================================
    juce::Array<juce::MidiDeviceInfo> outputs, inputs;
    int outputIndex = -1, inputIndex = -1;
    /** Looks at the ports; opens a Digitakt that has appeared by itself. */
    void refreshPorts();
    void openOutput (int index);
    void openInput (int index);
    void emulatorChanged();
    /** To be called regularly. */
    void regular();
    /** Its front, for whoever shows one. */
    EmulatedDigitakt& emulated() noexcept { return midi.emulator.instrument; }
    bool emulatorOn() const noexcept { return midi.emulatorOpen(); }
    /** Says what is in the way, or nothing. */
    juce::String switchEmulatorOn();
    void switchEmulatorOff() { if (emulatorOn()) { openInput (-1); openOutput (-1); } }
    void requestPattern (int slot);
    void requestProject();
    bool downloading() const { return requester.isBusy(); }
    void cancelDownload() { requester.cancel(); }
    bool receiving() const { return midi.isReceiving(); }
    void startReceiving();
    void stopReceiving();
    /** Sends steps 1-64, or 65-128 as the pattern for the next slot. */
    bool send (bool secondHalf);
    void setMidiTracksOut (bool);
    void setDriveDigitakt (bool);

private:
    struct Snapshot
    {
        dtk::Bytes pattern, second;
        int extraSteps { 0 };
        dtk::Groove groove;
    };
    struct Parked
    {
        std::vector<dtk::ElkDump> dumps;
        dtk::Groove groove;
        juce::File currentFile;
        bool dirty { false }, bankDirty { false }, fromBank { false };
    };
    SequencerEngine::RemoteConfig beforeEmulator;
    std::shared_ptr<int> living = std::make_shared<int> (0);     // for answers that come late
    bool emulatorRan = false, emulatorJoined = false;
    juce::uint32 emulatorCheck = 0;
    struct Sink : MidiSink
    {
        std::atomic<MidiOut*> output { nullptr };
        void sendBlock (const juce::MidiBuffer& b, double rate) override
        {
            if (auto* o = output.load())
                o->sendBlockOfMessages (b, juce::Time::getMillisecondCounterHiRes() + 1.0, rate);
        }
    };

    static bool unsaved (bool syx, bool json, size_t count) { return syx && (json || count > 1); }
    void stopEmulatorIfAlone();
    void liveMidiReceived (const juce::MidiMessage& m) override
        { LiveRecorder::route (engine, m, midi.inputIsDigitakt(), selectedTrack.load()); }
    Snapshot capture();
    void apply (const Snapshot&);
    bool take (std::vector<dtk::ElkDump>, const juce::String& what);
    void show (int number);
    juce::String asJson();
    juce::StringArray restoreSamples (const patternjson::Loaded&);
    void refreshEngine();

    void dumpReceived (const dtk::ElkDump&) override;
    void receiveProgress (int bytes) override;
    void midiError (const juce::String& e) override { say (e, true); }
    void rawSysExReceived (const dtk::Bytes& m) override { requester.handleSysEx (m); }
    void dumpsArriving (int count, const juce::String& latest) override;
    void dumpsComplete (std::vector<dtk::ElkDump>) override;
    void dumpsFailed (const juce::String& why) override { say (why, true); }
    void changeListenerCallback (juce::ChangeBroadcaster*) override {}

    std::vector<dtk::ElkDump> dumps;
    int active = -1;
    std::unique_ptr<dtk::PatternEditor> editor;
    dtk::Groove grooveState;
    UndoHistory<Snapshot> history;
    juce::File currentFile;
    bool dirty = false, bankDirty = false, fromBank = false, switchAtLoop = false;
    int bankNumber = 1;
    std::map<int, Parked> parked;

    DigitaktMidi midi;
    DumpRequester requester;
    Sink sink;
    bool audioOpen = false;

    JUCE_DECLARE_NON_COPYABLE (Session)
};
