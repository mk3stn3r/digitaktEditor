/*  Tests for the recording controller, files and all.

    This is the one that has to be convincing, because the container these
    run in has no sound card: nothing here comes from a device. Synthetic
    blocks are pushed through the tap exactly as the engine would push them,
    the .wav files are written for real, and then they are read back off the
    disk and checked - including that the master file is the sum of the stem
    files, which is the whole promise of stems.
*/

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_utils/juce_audio_utils.h>

#include "RecordController.h"
#include "Recorder.h"
#include "SamplePool.h"
#include "SettingsPanel.h"

#include <cmath>
#include <iostream>

static int failures = 0, checks = 0;

static void check (bool ok, const juce::String& what)
{
    ++checks;
    if (ok) std::cout << "  PASS  " << what << "\n";
    else  { std::cout << "  FAIL  " << what << "\n"; ++failures; }
}

static bool close (double a, double b, double tol = 1e-4)
{
    return std::abs (a - b) < tol;
}

/** Stands in for the engine: fills the buses, the master and the input the
    way audioDeviceIOCallbackWithContext does, then calls the tap. */
struct FakeBlock
{
    static constexpr int stemChannels = 2 * dtk::rec::numStems;

    juce::AudioBuffer<float> stems { stemChannels, 1024 };
    juce::AudioBuffer<float> master { 2, 1024 };
    juce::AudioBuffer<float> input { 2, 1024 };

    void clear() { stems.clear(); master.clear(); input.clear(); }

    /** Puts a constant on one track's bus and adds it to the master, which is
        what the engine does for a sounding voice. */
    void track (int t, float value, int numSamples)
    {
        for (int ch = 0; ch < 2; ++ch)
        {
            juce::FloatVectorOperations::add (stems.getWritePointer (2 * t + ch),
                                              value, numSamples);
            juce::FloatVectorOperations::add (master.getWritePointer (ch),
                                              value, numSamples);
        }
    }

    void inputAt (float value, int numSamples)
    {
        for (int ch = 0; ch < 2; ++ch)
            juce::FloatVectorOperations::fill (input.getWritePointer (ch),
                                               value, numSamples);
    }

    void send (RecordController& c, int numSamples)
    {
        c.captureBlock (stems.getArrayOfReadPointers(), stemChannels,
                        master.getArrayOfReadPointers(), 2,
                        input.getArrayOfReadPointers(), 2,
                        numSamples);
    }
};

/** Reads a written file back as mono (its two channels are identical here). */
static std::vector<float> readWav (const juce::File& f, double& rateOut,
                                   int& bitsOut, int& channelsOut)
{
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();

    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
    if (r == nullptr) return {};

    rateOut = r->sampleRate;
    bitsOut = (int) r->bitsPerSample;
    channelsOut = (int) r->numChannels;

    juce::AudioBuffer<float> buf ((int) r->numChannels, (int) r->lengthInSamples);
    r->read (&buf, 0, (int) r->lengthInSamples, 0, true, true);

    std::vector<float> out ((size_t) buf.getNumSamples());
    for (int i = 0; i < buf.getNumSamples(); ++i) out[(size_t) i] = buf.getSample (0, i);
    return out;
}

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                        .getChildFile ("dtk-record-test");
    dir.deleteRecursively();
    dir.createDirectory();

    std::cout << "\n== sampling in ==\n";
    {
        SamplePool pool;
        RecordController c (pool);
        c.prepare (48000.0, 2.0);

        check (! c.needsTap(), "an idle controller wants no tap");

        FakeBlock b;
        b.clear();
        b.inputAt (0.4f, 512);
        b.track (0, 0.1f, 512);

        // Nothing armed: a block must change nothing.
        b.send (c, 512);
        check (c.capturedSeconds() == 0.0, "a block with nothing armed is ignored");

        c.startCapture (dtk::rec::Source::audioInput, 0);
        check (c.needsTap(), "arming makes the tap necessary");

        for (int i = 0; i < 10; ++i) b.send (c, 512);
        c.stopCapture();

        const auto taken = c.takeCapture();
        check (taken.size() == 5120, "ten blocks of input are captured");
        check (close (taken[0], 0.4), "at the level they came in at");
        check (! c.needsTap(), "and stopping releases the tap");
    }

    {
        SamplePool pool;
        RecordController c (pool);
        c.prepare (48000.0, 2.0);

        FakeBlock b;
        b.clear();
        b.inputAt (0.4f, 512);
        b.track (0, 0.1f, 512);
        b.track (3, 0.2f, 512);

        // One track on its own: the bus, not the master it also went into.
        c.startCapture (dtk::rec::Source::track, 3);
        b.send (c, 512);
        c.stopCapture();
        const auto one = c.takeCapture();
        check (close (one[0], 0.2), "recording one track gives that track alone");

        c.startCapture (dtk::rec::Source::master, 0);
        b.send (c, 512);
        c.stopCapture();
        const auto all = c.takeCapture();
        check (close (all[0], 0.3), "while the master gives both tracks together");

        // The instruments source sums the eight M buses and nothing else.
        b.clear();
        b.track (0, 0.5f, 512);                               // a sample track
        b.track (dtk::rec::numAudioStems + 1, 0.25f, 512);    // M2
        b.track (dtk::rec::numAudioStems + 2, 0.25f, 512);    // M3

        c.startCapture (dtk::rec::Source::instruments, 0);
        b.send (c, 512);
        c.stopCapture();
        const auto instruments = c.takeCapture();
        check (close (instruments[0], 0.5),
               "the instruments source sums the hosted tracks");
        check (! close (instruments[0], 1.0),
               "and leaves the sample tracks out of it");
    }

    {
        // A source that is not there must record nothing, not a take full of
        // silence that looks like a recording until you play it.
        SamplePool pool;
        RecordController c (pool);
        c.prepare (48000.0, 2.0);

        c.startCapture (dtk::rec::Source::audioInput, 0);

        juce::AudioBuffer<float> stems (2 * dtk::rec::numStems, 512);
        juce::AudioBuffer<float> master (2, 512);
        stems.clear(); master.clear();

        c.captureBlock (stems.getArrayOfReadPointers(), 2 * dtk::rec::numStems,
                        master.getArrayOfReadPointers(), 2,
                        nullptr, 0, 512);
        c.stopCapture();

        check (c.takeCapture().empty(),
               "with no input channels, nothing is recorded at all");
    }

    std::cout << "\n== stems to disk ==\n";
    {
        SamplePool pool;
        RecordController c (pool);
        c.prepare (48000.0, 2.0);

        bool wanted[dtk::rec::numStems] = {};
        wanted[0] = true;                               // T1
        wanted[2] = true;                               // T3
        wanted[dtk::rec::numAudioStems] = true;         // M1

        const auto failure = c.startStems (dir, "take one", true, wanted, 48000.0);
        check (failure.isEmpty(), "the stem session starts: " + failure);
        check (c.writingStems(), "and reports that it is running");
        check (c.stemFileCount() == 4, "four files: the master and three tracks");

        FakeBlock b;
        for (int blockIndex = 0; blockIndex < 20; ++blockIndex)
        {
            b.clear();
            b.track (0, 0.5f, 512);
            b.track (2, 0.25f, 512);
            b.track (dtk::rec::numAudioStems, 0.125f, 512);
            b.send (c, 512);
        }

        check (close (c.stemSeconds(), 10240.0 / 48000.0, 1e-6),
               "the elapsed time matches what was fed in");

        c.stopStems();
        check (! c.writingStems(), "stopping stops it");
        check (! c.stemsFailed(), "and nothing failed to write");

        // Now read the files back off the disk.
        double rate = 0.0; int bits = 0, channels = 0;

        const auto master = readWav (dir.getChildFile ("take_one_master.wav"),
                                     rate, bits, channels);
        check (! master.empty(), "the master file is on disk and readable");
        check (close (rate, 48000.0, 0.1), "at the right sample rate");
        check (bits == 24, "in 24 bits");
        check (channels == 2, "and in stereo");
        check ((int) master.size() == 10240, "with every sample that was fed in");
        check (close (master[100], 0.875, 1e-3),
               "and the master holds the three tracks summed");

        const auto t1 = readWav (dir.getChildFile ("take_one_T1.wav"), rate, bits, channels);
        const auto t3 = readWav (dir.getChildFile ("take_one_T3.wav"), rate, bits, channels);
        const auto m1 = readWav (dir.getChildFile ("take_one_M1.wav"), rate, bits, channels);

        check (! t1.empty() && ! t3.empty() && ! m1.empty(),
               "and so are the three stems, under the names they were given");
        check (close (t1[100], 0.5, 1e-3), "T1 holds only what T1 played");
        check (close (t3[100], 0.25, 1e-3), "T3 only what T3 played");
        check (close (m1[100], 0.125, 1e-3), "and M1 only its instrument");

        check (! dir.getChildFile ("take_one_T2.wav").existsAsFile(),
               "a track that was not ticked writes no file");

        // The promise: the stems add up to the master. Checked on the files
        // themselves, after a round trip through 24-bit and back.
        double worst = 0.0;
        const size_t n = juce::jmin (master.size(),
                                     juce::jmin (t1.size(),
                                                 juce::jmin (t3.size(), m1.size())));
        check (n == 10240, "all four files are the same length");
        for (size_t i = 0; i < n; ++i)
            worst = juce::jmax (worst,
                                std::abs ((double) master[i]
                                          - ((double) t1[i] + t3[i] + m1[i])));
        check (worst < 1.0e-5,
               "and the stem files add back up to the master file");
    }

    {
        SamplePool pool;
        RecordController c (pool);
        c.prepare (48000.0, 2.0);

        bool none[dtk::rec::numStems] = {};
        const auto failure = c.startStems (dir, "nothing", false, none, 48000.0);
        check (failure.isNotEmpty(),
               "asking for no files at all is refused with a reason");
        check (! c.writingStems(), "and nothing is left running");
    }

    {
        // Both at once: the tap serves one and then the other in a block.
        SamplePool pool;
        RecordController c (pool);
        c.prepare (48000.0, 2.0);

        bool wanted[dtk::rec::numStems] = {};
        wanted[1] = true;
        c.startStems (dir, "both", true, wanted, 48000.0);
        c.startCapture (dtk::rec::Source::master, 0);

        FakeBlock b;
        for (int i = 0; i < 4; ++i)
        {
            b.clear();
            b.track (1, 0.6f, 256);
            b.send (c, 256);
        }

        c.stopCapture();
        c.stopStems();

        const auto taken = c.takeCapture();
        check (taken.size() == 1024, "sampling and stems can run together");
        check (close (taken[0], 0.6), "with the capture getting its source");

        double rate = 0.0; int bits = 0, ch = 0;
        const auto t2 = readWav (dir.getChildFile ("both_T2.wav"), rate, bits, ch);
        check ((int) t2.size() == 1024 && close (t2[10], 0.6, 1e-3),
               "and the stem getting its own");
    }

    {
        // A folder that does not exist yet is made rather than refused.
        SamplePool pool;
        RecordController c (pool);
        c.prepare (48000.0, 1.0);

        const auto nested = dir.getChildFile ("made/by/the/recorder");
        bool wanted[dtk::rec::numStems] = {};
        const auto failure = c.startStems (nested, "deep", true, wanted, 48000.0);
        check (failure.isEmpty(), "a folder that does not exist is created");
        check (nested.getChildFile ("deep_master.wav").existsAsFile(),
               "and the file lands in it");
        c.stopStems();
    }

    {
        // A sound card at 44.1 kHz: files say so, and samples are converted.
        SamplePool pool;
        RecordController c (pool);
        FakeBlock b;
        c.prepare (44100.0, 2.0);
        c.startCapture (dtk::rec::Source::track, 0);
        bool wanted[dtk::rec::numStems] = {};
        wanted[0] = true;
        check (c.startStems (dir, "cd", false, wanted, 44100.0, 16).isEmpty(),
               "stems start at 44.1 kHz and 16 bit");
        for (int i = 0; i < 45; ++i)
        {
            b.clear();
            b.track (0, 0.25f, 980);
            b.send (c, 980);
            juce::Thread::sleep (4);      // the disk thread needs a little time, as live
        }
        c.stopCapture();
        c.stopStems();

        double rate = 0.0; int bits = 0, ch = 0;
        const auto t = readWav (dir.getChildFile ("cd_T1.wav"), rate, bits, ch);
        check (close (rate, 44100.0) && bits == 16, "the file is labelled with both");
        check ((int) t.size() == 44100, "and holds every frame");

        const auto taken = c.takeCaptureForPool();
        check (taken.size() == 48000, "one second at 44.1 kHz is one second in the pool");
        check (close (taken[24000], 0.25, 1e-3), "at the same level");
    }

    {
        // Settings survive a restart, and nonsense in the file does no harm.
        const auto f = dir.getChildFile ("cfg/settings.xml");
        std::unique_ptr<juce::XmlElement> device;
        auto s = SoundSettings::load (f, device);
        check (s.exportRate == 48000 && s.wavBits == 24 && device == nullptr,
               "with no file the defaults apply");

        s.gain = 0.5f; s.exportRate = 44100; s.wavBits = 16;
        auto d = std::make_unique<juce::XmlElement> ("DEVICESETUP");
        d->setAttribute ("audioOutputDeviceName", "Digitakt");
        check (s.save (f, std::move (d)), "settings are written, folder and all");

        const auto back = SoundSettings::load (f, device);
        check (close (back.gain, 0.5) && back.exportRate == 44100 && back.wavBits == 16,
               "and read back");
        check (device != nullptr
                   && device->getStringAttribute ("audioOutputDeviceName") == "Digitakt",
               "with the audio device");

        f.replaceWithText ("<SETTINGS gain='99' exportRate='7' wavBits='-1'/>");
        const auto odd = SoundSettings::load (f, device);
        check (close (odd.gain, SoundSettings::defaultGain) && odd.exportRate == 48000
                   && odd.wavBits == 24 && device == nullptr,
               "values out of range fall back to the defaults");
        f.replaceWithText ("not xml");
        check (SoundSettings::load (f, device).wavBits == 24, "and so does a broken file");
    }

    dir.deleteRecursively();

    std::cout << "\n" << (checks - failures) << "/" << checks << " passed\n";
    return failures ? 1 : 0;
}
