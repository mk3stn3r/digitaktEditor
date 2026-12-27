#include "RecordController.h"

#include "Log.h"

RecordController::RecordController (SamplePool& p) : pool (p)
{
    writerThread.startThread (juce::Thread::Priority::normal);
}

RecordController::~RecordController()
{
    stopStems();
    writerThread.stopThread (2000);
}

void RecordController::prepare (double sampleRate, double maxCaptureSeconds)
{
    captureRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    capture.prepare (captureRate, maxCaptureSeconds);

    // Big enough for any block an audio device is going to hand us; sized
    // here so captureBlock never has to think about it.
    mixL.assign (8192, 0.0f);
    mixR.assign (8192, 0.0f);
}

//== sampling in ==============================================================

void RecordController::startCapture (dtk::rec::Source s, int track)
{
    source = s;
    sourceIndex.store ((int) s);
    sourceTrack.store (juce::jlimit (0, dtk::rec::numStems - 1, track));
    lastPeak.store (0.0f);
    lastRms.store (0.0f);
    capture.arm();
}

void RecordController::stopCapture()
{
    capture.stop();
}

bool RecordController::pickSource (const float* const* stemBuses, int numStemChannels,
                                   const float* const* master, int masterChannels,
                                   const float* const* input, int inputChannels,
                                   int numSamples,
                                   const float*& leftOut, const float*& rightOut) noexcept
{
    const auto s = (dtk::rec::Source) sourceIndex.load();

    switch (s)
    {
        case dtk::rec::Source::audioInput:
        {
            if (input == nullptr || inputChannels <= 0) return false;
            leftOut = input[0];
            rightOut = inputChannels > 1 ? input[1] : input[0];
            return leftOut != nullptr;
        }

        case dtk::rec::Source::master:
        {
            if (master == nullptr || masterChannels <= 0) return false;
            leftOut = master[0];
            rightOut = masterChannels > 1 ? master[1] : master[0];
            return leftOut != nullptr;
        }

        case dtk::rec::Source::track:
        {
            const int t = sourceTrack.load();
            if (2 * t + 1 >= numStemChannels) return false;
            leftOut = stemBuses[2 * t];
            rightOut = stemBuses[2 * t + 1];
            return leftOut != nullptr;
        }

        case dtk::rec::Source::instruments:
        {
            // The eight hosted instruments, summed - what they contribute to
            // the master between them, without the sample tracks on top.
            if (numSamples > (int) mixL.size()) return false;

            std::fill (mixL.begin(), mixL.begin() + numSamples, 0.0f);
            std::fill (mixR.begin(), mixR.begin() + numSamples, 0.0f);

            for (int m = 0; m < dtk::rec::numMidiStems; ++m)
            {
                const int base = 2 * (dtk::rec::numAudioStems + m);
                if (base + 1 >= numStemChannels) break;

                const float* l = stemBuses[base];
                const float* r = stemBuses[base + 1];
                if (l == nullptr || r == nullptr) continue;

                for (int i = 0; i < numSamples; ++i)
                {
                    mixL[(size_t) i] += l[i];
                    mixR[(size_t) i] += r[i];
                }
            }

            leftOut = mixL.data();
            rightOut = mixR.data();
            return true;
        }
    }

    return false;
}

//== stems out ================================================================

juce::String RecordController::startStems (const juce::File& directory,
                                           const juce::String& sessionName,
                                           bool wantMaster,
                                           const bool (&tracks)[dtk::rec::numStems],
                                           double sampleRate, int bitsPerSample)
{
    stopStems();

    const auto plan = dtk::rec::StemPlan::build (sessionName.toStdString(),
                                                 wantMaster, tracks);
    if (plan.count() == 0)
        return "Choose the master or at least one track first.";

    if (! directory.isDirectory())
    {
        const auto created = directory.createDirectory();
        if (created.failed())
            return "Could not use that folder: " + created.getErrorMessage();
    }

    juce::WavAudioFormat wav;
    std::vector<Stem> built;
    juce::StringArray names;

    for (const auto& entry : plan.entries)
    {
        const auto file = directory.getChildFile (entry.fileName);
        file.deleteFile();

        auto stream = std::unique_ptr<juce::FileOutputStream> (file.createOutputStream());
        if (stream == nullptr || ! stream->openedOk())
            return "Could not write " + file.getFileName() + ".";

        auto* writer = wav.createWriterFor (stream.get(), sampleRate, 2, bitsPerSample, {}, 0);
        if (writer == nullptr)
            return "Could not create a WAV writer for " + file.getFileName() + ".";

        stream.release();   // the writer owns it now

        Stem s;
        s.busChannel = entry.isMaster ? -1 : 2 * entry.index;
        s.writer = std::make_unique<juce::AudioFormatWriter::ThreadedWriter> (
            writer, writerThread, 32768);

        built.push_back (std::move (s));
        names.add (file.getFileName());
    }

    {
        const juce::ScopedLock sl (stemLock);
        stems = std::move (built);
        stemNames = names;
    }

    stemRate = sampleRate;
    stemFrames.store (0);
    stemWriteFailed.store (false);
    stemsRunning.store (true);

    dtklog::write ("record", "stems started: " + names.joinIntoString (", "));
    return {};
}

void RecordController::stopStems()
{
    if (! stemsRunning.exchange (false)) return;

    // The writers are torn down only after the flag is down, so no block can
    // still be on its way into one.
    const juce::ScopedLock sl (stemLock);
    stems.clear();

    dtklog::write ("record", "stems stopped after "
                   + juce::String (stemSeconds(), 2) + " s");
}

double RecordController::stemSeconds() const noexcept
{
    return stemRate > 0.0 ? (double) stemFrames.load() / stemRate : 0.0;
}

juce::StringArray RecordController::stemFileNames() const
{
    return stemNames;
}

//== the tap ==================================================================

void RecordController::captureBlock (const float* const* stemBuses,
                                     int numStemChannels,
                                     const float* const* master, int masterChannels,
                                     const float* const* input, int inputChannels,
                                     int numSamples)
{
    if (capture.recording())
    {
        const float* l = nullptr;
        const float* r = nullptr;

        if (pickSource (stemBuses, numStemChannels, master, masterChannels,
                        input, inputChannels, numSamples, l, r))
        {
            capture.writeStereo (l, r, numSamples);

            const auto lv = dtk::rec::measure (l, numSamples);
            lastPeak.store (lv.peak);
            lastRms.store (lv.rms);
        }
    }

    if (stemsRunning.load())
    {
        // A try-lock: if the message thread is between takes, this block is
        // missed rather than the audio thread being blocked on a file.
        const juce::ScopedTryLock sl (stemLock);
        if (sl.isLocked())
        {
            for (auto& s : stems)
            {
                if (s.writer == nullptr) continue;

                const float* channels[2] = { nullptr, nullptr };

                if (s.busChannel < 0)
                {
                    if (masterChannels <= 0 || master[0] == nullptr) continue;
                    channels[0] = master[0];
                    channels[1] = masterChannels > 1 && master[1] != nullptr
                                ? master[1] : master[0];
                }
                else
                {
                    if (s.busChannel + 1 >= numStemChannels) continue;
                    channels[0] = stemBuses[s.busChannel];
                    channels[1] = stemBuses[s.busChannel + 1];
                }

                if (channels[0] == nullptr || channels[1] == nullptr) continue;

                if (! s.writer->write (channels, numSamples))
                    stemWriteFailed.store (true);
            }

            stemFrames.fetch_add (numSamples);
        }
    }
}
