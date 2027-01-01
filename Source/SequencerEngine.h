/*
    SequencerEngine.h - plays a Digitakt pattern through the computer's audio
    output, so the app is a working sample sequencer with nothing plugged in.

    It follows the instrument's behaviour rather than inventing its own:
      * eight audio tracks, each monophonic - a new trig steals that track's
        voice, exactly as the Digitakt does
      * a step's sample p-lock overrides which pool slot fires
      * NOTE transposes the sample, with 60 as original pitch
      * VEL scales gain, LEN gates the voice in steps
      * the step grid is sixteenths, so a step is 60 / bpm / 4 seconds

    Threading: the audio callback never touches the PatternKit. The message
    thread renders a small plain-data snapshot and publishes it into a ring of
    buffers with an atomic index, so the audio thread always reads a complete,
    stable copy without locking.
*/

#pragma once

#include <atomic>

#include <juce_audio_devices/juce_audio_devices.h>

#include "DigitaktCore.h"
#include "Groove.h"
#include "PluginRack.h"
#include "Recorder.h"
#include "SamplePool.h"

/** Where the engine's generated MIDI goes.

    An interface rather than a juce::MidiOutput directly, so remote control can
    be captured and asserted on in tests with no device attached. */
struct MidiSink
{
    virtual ~MidiSink() = default;
    /** Called from the audio thread; timestamps are sample offsets. */
    virtual void sendBlock (const juce::MidiBuffer&, double sampleRate) = 0;
};

class SequencerEngine : public juce::AudioIODeviceCallback
{
public:
    static constexpr int numAudioTracks = 8;
    static constexpr int numMidiTracks = 8;      // M1-M8, hosted as plugins
    static constexpr int numTracks = numAudioTracks + numMidiTracks;

    /** Hands a finished block to whoever is recording.

        The engine does not know what a recording is; it only offers, once a
        block, the three things anyone could want: the master exactly as it
        leaves here, one stereo bus per track, and the device's input. The tap
        runs on the audio thread, so an implementation may not allocate, lock
        or touch the filesystem - it copies and returns. */
    struct AudioTap
    {
        virtual ~AudioTap() = default;
        virtual void captureBlock (const float* const* stems, int numStemChannels,
                                   const float* const* master, int masterChannels,
                                   const float* const* input, int inputChannels,
                                   int numSamples) = 0;
    };

    /** Message thread. Passing nullptr detaches, and waits for any block
        already in the tap to finish before returning. */
    void setAudioTap (AudioTap*);
    static constexpr int maxSteps = 128;
    static constexpr int numSnapshots = 4;

    SequencerEngine (SamplePool& p, PluginRack& r) : pool (p), rack (r) {}
    ~SequencerEngine() override = default;

    /** Rebuilds the snapshot the audio thread plays from. Message thread only.

        The groove is baked into the snapshot as plain numbers, so the audio
        thread computes delays with arithmetic alone and never reads a
        container it might have to allocate. */
    void updateFromPattern (const dtk::PatternKit&, const dtk::Groove& = {});

    /** Stages a pattern to take over at the next loop point.

        A chain must not switch mid-bar, so the swap happens exactly where the
        sequence wraps. The message thread is told afterwards by polling
        `takeWrapped`, rather than the audio thread calling back into it. */
    void queuePattern (const dtk::PatternKit&, const dtk::Groove& = {});
    bool hasQueuedPattern() const noexcept { return queued.load(); }

    /** True once per completed pass; clears the flag. */
    bool takeWrapped() { return wrapped.exchange (false); }

    void start();
    void stop();
    bool isPlaying() const noexcept { return playing.load(); }

    /** The step currently sounding, or -1 when stopped. For the playhead. */
    /** Steps played since the pattern started, never wrapping. Tracks with
        their own length take their position from this. */
    int64_t stepsSinceStart() const noexcept { return playing.load() ? sinceStart.load() : -1; }

    int currentStep() const noexcept { return playing.load() ? stepIndex.load() : -1; }

    void setLooping (bool b) noexcept { looping.store (b); }
    bool isLooping() const noexcept { return looping.load(); }

    void setGain (float g) noexcept { gain.store (juce::jlimit (0.0f, 2.0f, g)); }
    float getGain() const noexcept { return gain.load(); }

    /** Fires a pool slot immediately, for auditioning. */
    void triggerAudition (int slot, int note = 60, float velocity = 1.0f);

    //== remote control =======================================================
    /** Drives a connected Digitakt from this transport.

        The machine needs MIDI clock to run from an external source, so clock
        and transport travel together by default. Notes go out on each track's
        own channel, which is what makes an edit in the grid audible on the
        instrument on the next pass - no upload, no slot overwritten. */
    struct RemoteConfig
    {
        bool enabled { false };
        bool sendClock { true };        // 24 ppqn
        /** The clock also runs while nothing plays, so the other side has the
            tempo before it is started. */
        bool clockWhenStopped { false };
        bool sendTransport { true };    // start / stop
        bool sendNotes { true };        // trigs on the per-track channels
        /** M1-M8 as notes on channels 9-16, for external instruments. Works
            on its own, whether or not the rest is enabled. */
        bool sendMidiTracks { false };
        int  firstTrackChannel { 1 };   // track 1 -> this channel (1-16)
    };

    void setMidiSink (MidiSink*);
    void setRemoteConfig (RemoteConfig);
    RemoteConfig remoteConfig() const;
    /** For an instrument that came while this plays, or has been restarted:
        it gets its start with the next first step. */
    void rejoinRemote() noexcept { remoteJoin.store (true); }

    /** Turn the sample voices off to hear only the instrument. */
    void setLocalAudioEnabled (bool b) noexcept { localAudio.store (b); }
    bool localAudioEnabled() const noexcept { return localAudio.load(); }

    /** Plugin output is controlled separately from the sample voices, so the
        MIDI-track instruments can be sent to the Digitakt on their own for
        resampling while the sample tracks stay silent. */
    void setPluginAudioEnabled (bool b) noexcept { pluginAudio.store (b); }
    bool pluginAudioEnabled() const noexcept { return pluginAudio.load(); }

    //== playing the instruments from the Digitakt ============================
    /** Feeds live MIDI from the instrument to the hosted plugins.

        Call from the MIDI input thread. Messages are queued with their
        timestamps and consumed by the audio thread at the right sample
        offsets, so a part played on the Digitakt's MIDI tracks arrives in
        time rather than quantised to the block. */
    void handleExternalMidi (const juce::MidiMessage&);

    /** `baseChannel` is the channel the Digitakt's M1 sends on; M2 is the
        next one up, and so on through M8. */
    void setExternalMidiInput (bool enabled, int baseChannel);
    bool externalMidiEnabled() const noexcept { return externalMidi.load(); }
    int  externalMidiBaseChannel() const noexcept { return externalBase.load(); }

    /** Test hook: how many external messages have been routed to a slot. */
    int externalMessagesRouted (int slot) const;

    //== played by hand =======================================================
    /** A note played while the pattern ran, and the step it belongs to. */
    struct PlayedNote
    {
        int     track { 0 }, note { 60 };
        int     velocity { 0 };         // 0: the key was let go. A note of -1: the track's own
        int64_t at { 0 };               // steps since the start, as stepsSinceStart()
        int     step { 0 };             // the same in the pattern
        double  when { 0.0 };           // exactly, in steps since the start
        bool    fromDigitakt { false };
    };

    /** From any thread: plays a track, 0-15, now. Without `sound` it is only
        caught: whoever sent it has played it already. `ms` is when it was
        played, on the clock of Time::getMillisecondCounterHiRes. */
    void playLive (int track, int note, int velocity, double ms, bool sound = true, bool fromDigitakt = false);

    /** While on, what is played by hand or from the DAW can be taken. */
    void setCatching (bool) noexcept;
    bool takePlayed (PlayedNote&);

    //== running inside a DAW =================================================
    /** Sets the engine up without an audio device. */
    void prepare (double sampleRate, int blockSize);
    double currentSampleRate() const noexcept { return publishedRate.load(); }

    /** Where the DAW's transport is at the start of the coming block. */
    struct HostPosition
    {
        bool   playing { false };
        double bpm { 120.0 };
        double quarterNotes { 0.0 };      // since the start of the song
    };

    /** Audio thread, straight before the callback. The pattern then runs from
        the song position: step 1 falls on the song's first beat, and a jump in
        the timeline is a jump here. Pass nullptr to let go of the DAW. */
    void syncToHost (const HostPosition*, int numSamples);

    /** A clock from outside that is asked at the top of every callback, such as
        Ableton Link. Returning false means there is nothing to follow. */
    struct ExternalClock
    {
        virtual ~ExternalClock() = default;
        virtual void clockAboutToStart (double sampleRate, double latencySeconds) = 0;
        virtual bool clockPosition (int numSamples, HostPosition&) = 0;
    };
    /** Set it before the audio starts, and clear it after it stopped. */
    void setExternalClock (ExternalClock* c) noexcept { clock = c; }

    /** Sound from elsewhere that joins the master, such as the emulated
        Digitakt. addTo runs on the audio thread. */
    struct ExternalAudio
    {
        virtual ~ExternalAudio() = default;
        virtual void addTo (float* const* out, int channels, int samples, double rate, float gain) = 0;
    };
    void setExternalAudio (ExternalAudio* a) noexcept { external.store (a); }

    /** Audio thread, straight before the callback: notes to play now. Channels
        1-8 play the sample tracks (60 is the original pitch), channels 9-16 go
        to the instruments on M1-M8. */
    void setHostMidi (const juce::MidiBuffer* notes) noexcept { hostMidi = notes; }

    /** Audio thread, straight after the callback: what M1-M8 played, on
        channels 9-16. */
    const juce::MidiBuffer& midiTrackNotes() const noexcept { return trackMidi; }

    /** The DAW's tempo while following it, otherwise 0. */
    double hostTempo() const noexcept { return tempoOverride.load(); }

    void audioDeviceIOCallbackWithContext (const float* const*, int,
                                           float* const* outputChannelData,
                                           int numOutputChannels, int numSamples,
                                           const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override;

private:
    struct StepData
    {
        bool trig { false };
        int  note { 60 };
        int  velocity { 100 };
        int  length { 0 };        // in steps; 0 = let the sample run out
        int  slot { 0 };          // pool slot number, 0 = off
        float probability { 1.0f };
    };

    struct Snapshot
    {
        double tempo { 120.0 };
        int    length { 16 };
        StepData steps[numTracks][maxSteps];
        // Groove, flattened: effective swing and shift per track.
        double trackSwing[numTracks] {};
        double trackShiftMs[numTracks] {};
        int    trackLength[numTracks] {};    // 0 = the pattern's
        int    restart { 0 };                // all tracks from the top; 0 = never
        int    trackSlot[numAudioTracks] {};  // the track's own sample
        dtk::CutGroup cutGroup[numTracks] {};
    };

    /** A trig whose groove delay has not elapsed yet.

        One slot per track is sufficient: a track fires at most once per step,
        and a delay is clamped below one step, so a pending trig always
        resolves before that track's next one. */
    struct PendingTrig
    {
        bool active { false };
        double samplesUntil { 0.0 };
        StepData data;
    };

    struct Voice
    {
        SamplePool::Audio audio;
        double position { 0.0 };
        double increment { 1.0 };
        float  gain { 1.0f };
        double gateSamplesLeft { -1.0 };   // negative = no gate
        bool   active { false };

        void reset() { audio.reset(); active = false; }
    };

    /** The DAW's tempo when following it, else the pattern's. */
    double tempoOf (const Snapshot& s) const noexcept
    {
        const double host = tempoOverride.load();
        return juce::jmax (30.0, host > 0.0 ? host : s.tempo);
    }
    void locate (double songSteps, double samplesPerStep);
    void playFromHost (const juce::MidiMessage&, int offset);
    void playLiveNotes (double samplesPerStep);
    void catchNote (int track, int note, int velocity, double samplesAgo, bool fromDigitakt);

    void buildSnapshot (const dtk::PatternKit&, const dtk::Groove&);
    void advanceStep (int sampleOffset);
    void firePendingTrig (int track, int sampleOffset);
    void firePendingTrigNow (int track, const StepData&, int sampleOffset,
                             double samplesPerStep);
    /** Silences the other members of this track's cut group. */
    void applyCutGroup (int track);
    /** Cheap, allocation-free roll for the audio thread. */
    bool rollFires (float probability);
    void emitPluginNoteOn (int midiTrack, const StepData&, double samplesPerStep,
                           int offset);
    void emitPluginNoteOff (int midiTrack, int offset);
    void fireStep (int step, int sampleOffset);
    void emitNoteOn (int track, const StepData&, double samplesPerStep, int offset, bool byHand = false);
    void emitNoteOff (int track, int offset);
    void allNotesOff (int offset);
    RemoteConfig currentRemote() const;
    void startVoice (Voice&, const SamplePool::Audio&, int note, float velocity,
                     double gateSamples);

    SamplePool& pool;
    PluginRack& rack;

    Snapshot snapshots[numSnapshots];
    std::atomic<int> liveSnapshot { 0 };
    std::atomic<ExternalAudio*> external { nullptr };
    std::atomic<bool> newAudioThread { false };   // set only for a real sound card
    std::atomic<int> queuedSnapshot { -1 };
    std::atomic<bool> queued { false };
    std::atomic<bool> wrapped { false };
    int writeSnapshot = 0;

    std::atomic<bool> playing { false };
    std::atomic<bool> looping { true };
    std::atomic<int>  stepIndex { 0 };
    std::atomic<int64_t> sinceStart { 0 };
    std::atomic<float> gain { 0.8f };

    double sampleRate { 48000.0 };
    double samplesUntilNextStep { 0.0 };
    PendingTrig pending[numTracks];
    uint64_t rngState { 0x9E3779B97F4A7C15ull };
    Voice voices[numAudioTracks];

    //== recording taps =======================================================
    // Filled only while a tap is attached. The master's own path is untouched
    // either way: a bus is an extra addition beside it, never instead of it,
    // so arming a recorder cannot change what comes out of the speakers.
    juce::AudioBuffer<float> stemBuses;      // 2 channels per track
    juce::SpinLock tapLock;
    AudioTap* tap { nullptr };
    std::atomic<bool> tapActive { false };
    Voice auditionVoice;

    // remote control
    MidiSink* sink = nullptr;
    RemoteConfig remote;
    mutable juce::SpinLock remoteLock;
    juce::MidiBuffer midiOut;
    double samplesUntilNextClock { 0.0 };
    int    activeMidiNote[numAudioTracks] { -1, -1, -1, -1, -1, -1, -1, -1 };
    double midiGateLeft[numAudioTracks] { -1, -1, -1, -1, -1, -1, -1, -1 };

    // Notes currently held by the hosted instruments on the MIDI tracks.
    int    pluginNote[numMidiTracks] { -1, -1, -1, -1, -1, -1, -1, -1 };
    double pluginGateLeft[numMidiTracks] { -1, -1, -1, -1, -1, -1, -1, -1 };
    std::atomic<bool> localAudio { true };
    std::atomic<bool> pluginAudio { true };

    // live MIDI in from the instrument
    juce::MidiMessageCollector externalCollector;
    std::atomic<bool> externalMidi { false };
    std::atomic<int>  externalBase { 9 };
    std::atomic<int>  externalRouted[numMidiTracks] {};
    std::atomic<bool> pendingStart { false };
    std::atomic<bool> remoteJoin { false };     // a start is owed
    std::atomic<bool> pendingStop { false };

    // following a DAW
    std::atomic<double> tempoOverride { 0.0 };
    std::atomic<double> publishedRate { 48000.0 };
    ExternalClock* clock { nullptr };
    std::atomic<bool> relocate { false };
    bool   hostRunning { false };         // audio thread only, like the rest
    double expectedQuarter { 0.0 };
    const juce::MidiBuffer* hostMidi { nullptr };
    juce::MidiBuffer trackMidi;

    // played by hand: in from any thread, out to the message thread
    struct LiveNote { int track, note, velocity; double ms; bool sound, fromDigitakt; };
    static constexpr int maxLive = 64, maxPlayed = 256;
    LiveNote liveIn[maxLive] {};
    int numLive { 0 };
    juce::SpinLock liveLock;
    std::atomic<bool> catching { false };
    std::atomic<double> outputDelay { 0.0 };      // seconds until it is heard
    juce::AbstractFifo playedFifo { maxPlayed };
    PlayedNote played[maxPlayed];

    std::atomic<int>   auditionSlot { -1 };
    std::atomic<int>   auditionNote { 60 };
    std::atomic<float> auditionVelocity { 1.0f };
};
