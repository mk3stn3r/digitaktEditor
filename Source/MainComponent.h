/*
    MainComponent.h - the application window.
*/

#pragma once

#include <map>

#include <juce_gui_basics/juce_gui_basics.h>

#include "DigitaktCore.h"
#include "DigitaktMidi.h"
#include "PatternGrid.h"
#include "PatternBankBar.h"
#include "PatternJson.h"
#include <juce_audio_utils/juce_audio_utils.h>

#include "DumpRequester.h"
#include "ArrangePanel.h"
#include "Groove.h"
#include "TrackLengths.h"
#include "GrooveMidi.h"
#include "PatternChain.h"
#include "PatternRenderer.h"
#include "PhraseLanes.h"
#include "UndoHistory.h"
#include "InstrumentsPanel.h"
#include "LinkSync.h"
#include "LiveRecorder.h"
#include "PluginRack.h"
#include "PoolPanel.h"
#include "FirmwarePanel.h"
#include "RecordController.h"
#include "RecordPanel.h"
#include "RemotePanel.h"
#include "SamplePool.h"
#include "SequencerEngine.h"
#include "SettingsPanel.h"
#include "SamplesPanel.h"

class MainComponent : public juce::Component,
                      public juce::ApplicationCommandTarget,
                      private juce::MenuBarModel,
                      private PatternGrid::Listener,
                      private DigitaktMidi::Listener,
                      private SamplesPanel::Listener,
                      private DumpRequester::Listener,
                      private PoolPanel::Listener,
                      private RemotePanel::Listener,
                      private InstrumentsPanel::Listener,
                      private ArrangePanel::Listener,
                      private RecordPanel::Listener,
                      private FirmwarePanel::Listener,
                      private SettingsPanel::Listener,
                      private juce::ChangeListener,
                      private juce::Timer
{
public:
    /** What a plugin wrapper offers in place of a window and a sound card. */
    struct Host
    {
        virtual ~Host() = default;
        virtual void editorStateChanged() = 0;      // the project is now unsaved
        virtual void showAtDefaultSize() = 0;
    };

    /** With a Host this is the inside of a plugin: the DAW calls the engine,
        and everything about devices, windows and quitting is left out. */
    explicit MainComponent (Host* = nullptr);
    ~MainComponent() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    //== in a plugin (PluginState.cpp) ==========================================
    SequencerEngine& sequencer() noexcept { return engine; }
    bool followsHost() const noexcept { return followHost.load(); }

    /** Everything there is, in one block: all patterns, samples, instruments,
        lanes and levels. Message thread. */
    juce::MemoryBlock saveState();
    void restoreState (const void* data, size_t size);

    /** The plugin's window went away; nothing of ours may stay behind. */
    void hostWindowClosed();

    static constexpr int defaultWidth = 1180, defaultHeight = 760;

    /** The window listens to these so shortcuts work wherever the focus is. */
    juce::KeyListener* shortcutListener() { return commands.getKeyMappings(); }

    //== menu bar (AppMenu.cpp) ================================================
    juce::ApplicationCommandTarget* getNextCommandTarget() override { return nullptr; }
    void getAllCommands (juce::Array<juce::CommandID>&) override;
    void getCommandInfo (juce::CommandID, juce::ApplicationCommandInfo&) override;
    bool perform (const InvocationInfo&) override;

    // What the menu entries do.
    void newPattern();
    void openFile();
    void saveFile (bool saveAs);
    void importMidi();
    void sendToDevice();
    void toggleReceive();
    void downloadPattern();
    void showProbe();
    void showGroovePanel();
    void undo();
    void redo();
    void exportWav();
    void renderToFile (const juce::File&, bool loop, int reps);
    void exportMidi();
    void writeMidiToFile (const juce::File&, const dtk::gmidi::Options&);
    void playMidiIntoDevice (const dtk::gmidi::Options&);
    void stopMidiPlayback();
    /** One line saying what the groove becomes on the instrument's own grid. */
    juce::String microTimingSummary() const;
    void togglePlay();
    void playPressed();
    void stopPressed();
    /** Record or overdub; the same again ends it and the pattern plays on. */
    void recordPressed (LiveRecorder::Mode);
    void showSettings();

    /** Loads a .syx given on the command line. Returns false on failure. */
    bool loadFile (const juce::File&);

    bool hasUnsavedChanges() const noexcept { return unsaved (dirty, bankDirty, dumps.size()); }

    /** The numbers whose work is in neither a .json nor a .syx. */
    juce::StringArray unsavedPatterns() const;

private:
    juce::StringArray getMenuBarNames() override;
    juce::PopupMenu getMenuForIndex (int, const juce::String&) override;
    void menuItemSelected (int, int) override {}     // every item is a command
    void showShortcuts();
    void updateWindowTitle();
    bool showingPlayhead = false;

    void selectionChanged (int track, int step) override;
    void aboutToEdit() override;
    void patternEdited() override;
    void padPlayed (int track) override;
    void recordKey (bool overdub) override { recordPressed (overdub ? LiveRecorder::Mode::overdub : LiveRecorder::Mode::record); }

    void assignSampleToSlot (const dtk::api::DirEntry&, int slot) override;
    void statusMessage (const juce::String&, bool isError) override;
    void deviceVersionKnown (const juce::String& build,
                             const juce::String& osVersion) override;

    void dumpReceived (const dtk::ElkDump&) override;
    void receiveProgress (int bytes) override;
    void midiError (const juce::String&) override;
    void rawSysExReceived (const dtk::Bytes&) override;
    void liveMidiReceived (const juce::MidiMessage&) override;

    void dumpsArriving (int count, const juce::String& latest) override;
    void dumpsComplete (std::vector<dtk::ElkDump>) override;
    void dumpsFailed (const juce::String& why) override;

    void poolChanged() override;
    void instrumentsChanged() override;
    void recordingStateChanged() override;
    bool audioRunning() override;
    double audioSampleRate() override;
    int wavBitDepth() override { return sound.wavBits; }

    // the settings page
    void soundSettingsChanged() override;
    bool recordingInProgress() override { return recorder.needsTap(); }
    void lookForDevices() override;
    void restoreSoundDefaults() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void attachEngineToDevice();
    void preferDigitaktRate();
    void tellHost() { if (host != nullptr && ! restoring) host->editorStateChanged(); }
    void showAudioSwitches();

    bool audioInputAvailable() override;
    int  detectedModelId() override;
    bool instrumentBusy() override;
    juce::File recordingFolder() override;

    juce::StringArray patternNames() override;
    void chainChanged() override;
    void phraseChanged() override;
    void externalMidiChanged (bool enabled, int baseChannel) override;
    void pluginAudioChanged (bool) override;
    void sampleAudioChanged (bool) override;

    void remoteConfigChanged (SequencerEngine::RemoteConfig) override;
    void autoSendChanged (bool) override;
    void sendProgramChange (int patternSlot) override;
    void followSlot (int index);
    void sendControlChange (int channel, int cc, int value) override;
    void localAudioChanged (bool) override;
    void refreshEngine();

    void timerCallback() override;

    /** Runs `proceed` immediately when clean, or after the user confirms. */
    void withDiscardConfirmation (std::function<void()> proceed);
    void loadDumps (std::vector<dtk::ElkDump>, const juce::String& sourceName);
    void refreshHeaderFields();
    void refreshInspector();
    void refreshMidiPorts();
    void openOutputPort (int index);
    void openInputPort (int index);
    void openEmulator();
    void setRestart (int steps);
    void emulatorChanged();
    void setUpEmulator();
    void setUpEmulator (const juce::File& os);
    void offerEmulatorOs (const juce::File& os);
    void showEmulator();
    void refreshAudioOutputName();

    /** Everything an undo step has to put back. The pattern travels as its
        encoded bytes: exact by construction, and it sidesteps any question
        about how cleanly the structures copy. */
    struct EditorSnapshot
    {
        dtk::Bytes pattern;
        dtk::Bytes second;          // steps 65-128, empty if never used
        int extraSteps { 0 };
        dtk::Groove groove;
    };

    EditorSnapshot captureSnapshot() const;
    void applySnapshot (const EditorSnapshot&);
    void registerUndoSnapshot();

    void loadGrooveSidecar (const juce::File& patternFile);
    void saveGrooveSidecar (const juce::File& patternFile) const;

    /** Steps 65-128 live beside the .syx, because a Digitakt I dump ends at
        64. Both return an empty string, or what went wrong. */
    static juce::File stepsSidecarFor (const juce::File& patternFile);
    static juce::String loadStepsSidecar (const juce::File&, std::vector<dtk::ElkDump>&);
    juce::String saveStepsSidecar (const juce::File&) const;

    void sendFirstHalf();
    void sendToEmulator();
    void offerSecondHalf();
    void layoutGrid();

    /** Shows the pattern's length, or while Shift is held the selected
        track's, which is then what the field edits. */
    void updateLengthField();
    void setLengthFromField (int steps);
    /** With Link on, the tempo field is the session's tempo and its label says
        how many other programs share it. */
    void updateTempoField();
    void setLinkEnabled (bool);
    bool tempoIsLinks = false;
    bool lengthIsForTrack = false;
    int  defaultRepetitions() const;
    void openRawPortInBackground();
    void setStatus (const juce::String&, bool isError = false);
    void markDirty();
    dtk::ElkDump* activeDump();
    const dtk::ElkDump* activeDumpConst() const;
    void autoSendNow();

    //== state ================================================================
    Host* const host;
    std::atomic<bool> followHost { true };
    bool restoring = false;
    /** Takes made here have no file; their encoded audio is kept between saves. */
    std::map<int, std::pair<std::shared_ptr<const std::vector<float>>, juce::MemoryBlock>> encodedSlots;

    std::vector<dtk::ElkDump> dumps;
    int activeDumpIndex = -1;
    std::unique_ptr<dtk::PatternEditor> editor;
    juce::File currentFile;
    bool dirty = false;             // changed since the last .syx save

    //== patterns 01-99 =======================================================
    /*  Each number is a whole document. Moving to another one parks this one
        here, edits and all, so flipping through the numbers never loses work
        and never has to ask. The .json files are only read the first time a
        number is visited and only written by the Save button. */
    struct BankEntry
    {
        std::vector<dtk::ElkDump> dumps;
        dtk::Groove groove;
        juce::File currentFile;
        bool dirty { false }, bankDirty { false }, fromBank { false };
    };
    std::map<int, BankEntry> parked;
    int  bankNumber = 1;
    bool bankDirty = false;         // changed since the last .json save
    bool bankMatchesFile = false;   // this pattern is what the .json holds

    /** A .json holds one pattern, so it does not cover a whole project. */
    static bool unsaved (bool syx, bool json, size_t count) { return syx && (json || count > 1); }

    static juce::File bankFolder();
    static juce::File bankFile (int number);
    void selectBankPattern (int number);
    void openBankPattern (int number);
    void saveBankPattern();
    void writeBankPattern();
    void refreshBankBar();
    juce::StringArray restoreSurroundings (const patternjson::Loaded&);

    /** Set while a new pattern should wait for the loop point. */
    bool switchAtLoop = false;

    DigitaktMidi midi;
    DumpRequester requester;

    // Offline playback: the app is a working sample sequencer with no
    // instrument attached.
    SamplePool pool;
    PluginRack rack;
    SequencerEngine engine { pool, rack };
    LiveRecorder live { engine };
    std::atomic<int> selectedTrack { 0 };   // what a MIDI keyboard plays
    LinkSync link;                  // before the devices: their thread asks it
    juce::AudioDeviceManager audioDevices;
    SoundSettings sound;
    /** Set by Restore defaults, until another device or rate is chosen. */
    std::optional<juce::AudioDeviceManager::AudioDeviceSetup> defaultSetup;
    bool audioReady = false;
    bool audioInputsOpen = false;
    juce::String audioStartupError;

    // Storage version the connected instrument writes, once known.
    int deviceStorageVersion = dtk::latestDT1PatternVersion;
    juce::String deviceOsVersion;

    static constexpr int portScanTicks = 60;   // ~2 s at a 33 ms tick
    int portScanCountdown = 1;

    /** Editor-only timing and probability, kept in a sidecar beside the .syx
        so the dump itself stays byte-exact. */
    dtk::Groove groove;
    UndoHistory<EditorSnapshot> history;
    dtk::PatternChain chain;
    dtk::phrase::Section phraseSection;

    /** Switches the engine to `patternIndex` at the next loop point. */
    void queuePatternForChain (int patternIndex);
    void handlePatternWrapped();

    /** Feeds the engine's generated MIDI to the open output port. */
    struct OutputSink : MidiSink
    {
        std::atomic<MidiOut*> output { nullptr };
        void sendBlock (const juce::MidiBuffer& buffer, double sampleRate) override
        {
            if (auto* o = output.load())
                o->sendBlockOfMessages (buffer,
                                        juce::Time::getMillisecondCounterHiRes() + 1.0,
                                        sampleRate);
        }
    };
    OutputSink midiSink;
    EmulatorSetup emulatorSetup;
    bool emulatorRan = false;
    juce::uint32 emulatorCheck = 0;
    void stopEmulatorIfAlone();
    int followedSlot = -1;
    /** Where a Digitakt listens for program changes: PROGRAM CH IN is its auto
        channel unless that was changed, and that is 14. */
    static constexpr int programChannel = 14;
    std::unique_ptr<juce::DocumentWindow> emulatorWindow;

    // Set while the rawmidi probe is running on a worker thread.
    std::atomic<bool> rawProbeRunning { false };

    /** Plays a rendered event list out of the open port in real time, so the
        instrument's own live recording can capture the groove. It is a thread
        rather than the audio callback because it must keep running whether or
        not an audio device opened, and it sends nothing but notes - the
        sequencer on the other end is the one being recorded into. */
    class MidiPlayer : public juce::Thread
    {
    public:
        MidiPlayer (MainComponent& o) : juce::Thread ("groove-to-midi"), owner (o) {}
        ~MidiPlayer() override { stopThread (2000); }

        void start (dtk::gmidi::Result r, MidiOut* out);
        void run() override;

    private:
        MainComponent& owner;
        dtk::gmidi::Result rendered;
        std::atomic<MidiOut*> output { nullptr };
    };

    MidiPlayer midiPlayer { *this };
    std::atomic<bool> midiPlaying { false };

    // Auto-send debounce: upload only once the user stops editing.
    static constexpr int autoSendTicks = 60;   // ~2 s
    bool autoSendArmed = false;
    int  autoSendCountdown = 0;

    //== widgets ==============================================================
    juce::ApplicationCommandManager commands;
    juce::MenuBarComponent menuBar;

    juce::Label      nameLabel     { {}, "Name" };
    juce::TextEditor nameEditor;
    juce::Label      tempoLabel    { {}, "Tempo" };
    juce::Slider     tempoSlider   { juce::Slider::IncDecButtons, juce::Slider::TextBoxLeft };
    juce::Label      lengthLabel   { {}, "Length" };
    juce::Slider     lengthSlider  { juce::Slider::IncDecButtons, juce::Slider::TextBoxLeft };
    juce::Label      slotLabel     { {}, "Slot" };
    juce::Slider     slotSlider    { juce::Slider::IncDecButtons, juce::Slider::TextBoxLeft };

    juce::Label      portLabel     { {}, "Digitakt port" };
    juce::ComboBox   outputPortBox, inputPortBox;

    juce::TooltipWindow tooltips { this, 500 };
    PatternBankBar bankBar;
    PatternGrid grid;
    juce::Viewport gridViewport;
    /** Lays the grid out again whenever its tab is resized, including when
        the window changed size while another tab was in front. */
    struct GridPage : juce::Component
    {
        std::function<void()> onResize;
        void resized() override { if (onResize) onResize(); }
    };
    GridPage gridPage;
    SamplesPanel samplesPanel;
    PoolPanel poolPanel { pool, engine };
    RemotePanel remotePanel;
    ArrangePanel arrangePanel { chain, phraseSection, pool };
    RecordController recorder;
    RecordPanel recordPanel { recorder, pool };
    FirmwarePanel firmwarePanel;
    InstrumentsPanel instrumentsPanel { rack };
    juce::TabbedComponent tabs { juce::TabbedButtonBar::TabsAtTop };

    juce::Label inspectorLabel;
    juce::Label statusLabel;

    std::unique_ptr<juce::DocumentWindow> settingsWindow;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::Array<juce::MidiDeviceInfo> outputs, inputs;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};
