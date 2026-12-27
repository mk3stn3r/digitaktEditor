/*
    Recorder.h - capturing audio, in both directions.

    Two jobs that sound like one:

      * Recording INTO the editor. Pick a source - the audio input (which is
        the Digitakt itself when it is the audio device), the hosted
        instruments, the master, or one track - record, and the result lands in
        a pool slot, playable at once. This is resampling, the way the
        instrument does it.

      * Recording the editor OUT to files. The master, and one file per track
        as stems, written while the sequencer runs.

    What they share is the hard part: the audio thread must hand samples to a
    disk or a vector without ever allocating, locking or blocking. Capture is
    that handover, and it is deliberately dull - a buffer sized once on the
    message thread, an atomic write cursor, and a flag when it fills.

    The buses the stems come from are collected additively, beside the master
    rather than in place of it: the master's own code path does not change at
    all when recording starts, so arming a recorder cannot alter what you
    hear. The stems add back up to the master because they are literally the
    same additions, counted twice.
*/

#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace dtk::rec
{

/** Eight audio tracks plus eight hosted-instrument tracks. */
constexpr int numAudioStems = 8;
constexpr int numMidiStems  = 8;
constexpr int numStems      = numAudioStems + numMidiStems;

/** Where a recording is taken from. */
enum class Source
{
    audioInput,     // the device's own input: the Digitakt, over USB
    instruments,    // the hosted plugins, before they reach the master
    master,         // everything, exactly as it leaves the application
    track           // one audio track on its own
};

const char* sourceName (Source);

/** Where it goes. */
enum class Destination
{
    poolSlot,       // a sample slot, playable at once
    file            // a .wav on disk
};

/** A bounded, allocation-free mono capture.

    Mono because that is what the destination is: Digitakt samples are mono,
    and the pool stores mono. A stereo source is summed on the way in, which
    is both what the instrument does to a stereo input and the only honest
    thing to do when the result has one channel.

    The audio thread only ever writes and advances a cursor. The message
    thread sizes the buffer before arming and takes the result after stopping.
    Nothing is shared in between except atomics.
*/
class Capture
{
public:
    /** Sizes the buffer. Message thread only, and never while recording. */
    void prepare (double sampleRate, double maxSeconds);

    void arm() noexcept;
    void stop() noexcept;

    bool recording() const noexcept { return active.load(); }
    bool full() const noexcept      { return filled.load(); }

    /** Audio thread. Silently stops at the end of the buffer rather than
        growing it: a recorder that allocates is a recorder that drops out. */
    void write (const float* mono, int numSamples) noexcept;
    void writeStereo (const float* left, const float* right, int numSamples) noexcept;

    /** Message thread, after stop(). Hands over what was captured and leaves
        the capture empty and ready to arm again. */
    std::vector<float> take();

    int64_t frames() const noexcept { return written.load(); }
    double  seconds() const noexcept;
    float   peak() const noexcept { return peakLevel.load(); }
    double  capacitySeconds() const noexcept;

    /** How full the buffer is, 0 to 1, for a progress bar. */
    double fullness() const noexcept;

private:
    std::vector<float> buffer;
    double rate { 48000.0 };

    std::atomic<bool>    active { false };
    std::atomic<bool>    filled { false };
    std::atomic<int64_t> written { 0 };
    std::atomic<float>   peakLevel { 0.0f };
};

/** Converts between sample rates with a band-limited (windowed sinc) filter.

    The pool is always 48 kHz, whatever the sound card runs at, so a take has
    to be converted before it is kept. `circular` treats the input as a loop:
    the filter reads across the join, which keeps a seamless loop seamless. */
std::vector<float> convertRate (const std::vector<float>&, double from, double to,
                                bool circular = false);

/** Peak and RMS of a block, for a meter. Cheap enough for the audio thread. */
struct Levels
{
    float peak { 0.0f };
    float rms { 0.0f };
};

Levels measure (const float* samples, int numSamples) noexcept;

/** Trims silence from the head and tail of a capture.

    A recording almost always begins before the sound and ends after it, and a
    sample slot with half a second of nothing at the front is unusable for
    anything rhythmic. The threshold is relative to the recording's own peak,
    so a quiet take is not trimmed away entirely, and the whole thing is kept
    if it never crosses the threshold - better a sample with silence in it
    than an empty one.

    `padMs` leaves a little air before the first transient so an attack is not
    clipped by the trim itself. */
struct TrimResult
{
    int64_t startFrame { 0 };
    int64_t endFrame { 0 };     // exclusive
    bool    trimmed { false };
};

TrimResult findTrim (const std::vector<float>& samples, double sampleRate,
                     float relativeThreshold = 0.004f, double padMs = 5.0);

std::vector<float> applyTrim (const std::vector<float>&, const TrimResult&);

/** Scales a capture so its peak sits just under full scale.

    Offered rather than applied: a resampled loop that is meant to sit under
    something else should keep its level. Returns the gain used, or 1 when the
    recording is silent or already at the top. */
float normaliseGain (const std::vector<float>&, float target = 0.98f);

/** Which stems a session is writing, and what the files are called.

    Kept apart from the writing itself so the naming - the part that is easy
    to get wrong and annoying to discover afterwards - can be tested without
    a sound card. */
struct StemPlan
{
    struct Entry
    {
        int         index { 0 };        // -1 for the master
        std::string fileName;
        bool        isMaster { false };
    };

    std::vector<Entry> entries;

    /** Files are prefixed with the session name and numbered the way the
        editor numbers its tracks: T1-T8 for the sample tracks, M1-M8 for the
        hosted instruments. */
    static StemPlan build (const std::string& sessionName,
                           bool wantMaster,
                           const bool (&tracksWanted)[numStems]);

    int count() const { return (int) entries.size(); }
};

/** A name that is safe on every filesystem and still recognisable. */
std::string sanitiseName (const std::string&);

} // namespace dtk::rec
