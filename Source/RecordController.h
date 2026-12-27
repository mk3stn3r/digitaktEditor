/*
    RecordController.h - the tap, and what hangs off it.

    One object sits on the engine's audio tap and serves both recording jobs,
    because both want the same block and attaching two taps would mean two
    copies of everything.

      * Sampling in: one source is chosen, summed to mono and kept in RAM,
        where it can be trimmed and handed to a pool slot.

      * Stems out: the master and any subset of the sixteen track buses are
        streamed to their own .wav files.

    Everything reached from captureBlock() is allocation-free and lock-free.
    The writers are JUCE's threaded ones, which take a block into a FIFO and
    let a background thread do the file I/O - the audio thread never waits for
    a disk.
*/

#pragma once

#include <atomic>
#include <memory>
#include <vector>

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_utils/juce_audio_utils.h>

#include "Recorder.h"
#include "SamplePool.h"
#include "SequencerEngine.h"

class RecordController : public SequencerEngine::AudioTap
{
public:
    explicit RecordController (SamplePool&);
    ~RecordController() override;

    /** Message thread. Sizes every buffer that the audio thread will use. */
    void prepare (double sampleRate, double maxCaptureSeconds);

    //== sampling into the editor =============================================

    /** `track` is only read when the source is one track, 0-15. */
    void startCapture (dtk::rec::Source, int track);
    void stopCapture();

    bool   capturing() const noexcept  { return capture.recording(); }
    double capturedSeconds() const noexcept { return capture.seconds(); }
    double capturedFullness() const noexcept { return capture.fullness(); }
    float  capturedPeak() const noexcept { return capture.peak(); }
    bool   captureFilledUp() const noexcept { return capture.full(); }
    dtk::rec::Source captureSource() const noexcept { return source; }

    /** Message thread, after stopping. Empties the capture. */
    std::vector<float> takeCapture() { return capture.take(); }

    /** The same, converted from the rate it was captured at to the pool's. */
    std::vector<float> takeCaptureForPool()
        { return dtk::rec::convertRate (capture.take(), captureRate, SamplePool::rate); }

    //== stems out ============================================================

    /** Returns an empty string on success, or why it could not start. */
    juce::String startStems (const juce::File& directory,
                             const juce::String& sessionName,
                             bool wantMaster,
                             const bool (&tracks)[dtk::rec::numStems],
                             double sampleRate, int bitsPerSample = 24);
    void stopStems();

    bool writingStems() const noexcept { return stemsRunning.load(); }
    double stemSeconds() const noexcept;
    juce::StringArray stemFileNames() const;
    int stemFileCount() const noexcept { return (int) stemNames.size(); }
    bool stemsFailed() const noexcept { return stemWriteFailed.load(); }

    /** Whether the engine needs its tap attached at all. */
    bool needsTap() const noexcept { return capturing() || stemsRunning.load(); }

    /** The most recent block's level on whatever is being recorded, for a
        meter. Read from the message thread; it is only ever a hint. */
    dtk::rec::Levels levels() const noexcept
        { return { lastPeak.load(), lastRms.load() }; }

    void captureBlock (const float* const* stems, int numStemChannels,
                       const float* const* master, int masterChannels,
                       const float* const* input, int inputChannels,
                       int numSamples) override;

private:
    /** Resolves the chosen source to a stereo pair for this block. Returns
        false when the source is not present - no input channels, say - which
        is quieter than recording a buffer of zeros and calling it a take. */
    bool pickSource (const float* const* stems, int numStemChannels,
                     const float* const* master, int masterChannels,
                     const float* const* input, int inputChannels,
                     int numSamples,
                     const float*& leftOut, const float*& rightOut) noexcept;

    SamplePool& pool;

    dtk::rec::Capture capture;
    std::atomic<int> sourceIndex { (int) dtk::rec::Source::master };
    dtk::rec::Source source { dtk::rec::Source::master };
    std::atomic<int> sourceTrack { 0 };

    /** Scratch for summing the eight instrument buses, sized up front. */
    std::vector<float> mixL, mixR;

    std::atomic<float> lastPeak { 0.0f }, lastRms { 0.0f };

    //== stem writing =========================================================
    struct Stem
    {
        std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> writer;
        int busChannel { -1 };      // -1 for the master
    };

    juce::TimeSliceThread writerThread { "stem-writer" };
    juce::CriticalSection stemLock;        // message thread only
    std::vector<Stem> stems;
    juce::StringArray stemNames;

    std::atomic<bool>    stemsRunning { false };
    std::atomic<int64_t> stemFrames { 0 };
    std::atomic<bool>    stemWriteFailed { false };
    double stemRate { 48000.0 };
    double captureRate { 48000.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RecordController)
};
