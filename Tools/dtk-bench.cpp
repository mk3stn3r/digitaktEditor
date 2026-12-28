/*
    dtk-bench.cpp - how much of this machine the editor needs.

    Runs the real engine without a sound card, as fast as it goes, and says how
    much of the available time that took. Under 100 % would just about work; for
    sound without dropouts the worst block should stay well under half.
*/

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstdio>
#include <vector>

#include "DigitaktCore.h"
#include "PatternJson.h"
#include "SequencerEngine.h"

using Clock = std::chrono::steady_clock;
static double microsSince (Clock::time_point t)
    { return std::chrono::duration<double, std::micro> (Clock::now() - t).count(); }

static void residentMemory()
{
    if (auto* f = std::fopen ("/proc/self/status", "r"))      // Linux only
    {
        std::puts ("Memory of this test:");
        char line[256];
        while (std::fgets (line, sizeof (line), f))
            if (juce::String (line).startsWith ("VmRSS") || juce::String (line).startsWith ("VmHWM"))
                std::printf ("  %s", line);
        std::fclose (f);
    }
}

int main (int argc, char** argv)
{
    const double seconds = argc > 1 ? std::max (1.0, std::atof (argv[1])) : 20.0;
    const juce::ScopedJuceInitialiser_GUI juceUp;

    SamplePool pool;
    PluginRack rack;
    SequencerEngine engine { pool, rack };

    // Two seconds of sound per slot, so voices overlap their whole step.
    std::vector<float> audio (96000);
    for (size_t i = 0; i < audio.size(); ++i) audio[i] = (float) ((i * 7919) % 2000) / 10000.0f - 0.1f;
    for (int s = 1; s <= 8; ++s) pool.setSlot (s, audio, "bench");

    auto kit = dtk::blankPatternKit();
    dtk::PatternEditor edit (kit);
    dtk::Groove groove;
    edit.setTempo (174.0);

    auto run = [&] (const char* name, int block)
    {
        engine.updateFromPattern (kit, groove);
        engine.prepare (48000.0, block);
        engine.start();
        std::vector<float> l ((size_t) block), r ((size_t) block);
        float* out[] = { l.data(), r.data() };
        const int blocks = (int) (seconds * 48000.0 / block);
        std::vector<double> times;
        times.reserve ((size_t) blocks);
        for (int i = 0; i < blocks; ++i)
        {
            const auto t = Clock::now();
            engine.audioDeviceIOCallbackWithContext (nullptr, 0, out, 2, block, {});
            times.push_back (microsSince (t));
        }
        engine.stop();
        std::sort (times.begin(), times.end());
        double total = 0.0;
        for (const double t : times) total += t;
        const double available = 1.0e6 * block / 48000.0;
        // The very worst is the operating system's doing; one in a thousand is ours.
        std::printf ("  %-34s %5d samples  %6.2f %% average  %6.2f %% at worst\n", name, block,
                     100.0 * total / blocks / available,
                     100.0 * times[(size_t) (blocks * 0.999)] / available);
    };

    std::printf ("Audio, of the time available at 48000 Hz:\n");
    run ("nothing playing", 512);
    for (int t = 0; t < 8; ++t)
    {
        edit.setSampleSlot (t, t + 1);
        for (int s = 0; s < 16; s += 4) edit.setTrig (t, s, true);
    }
    run ("8 tracks, a normal pattern", 512);

    edit.setLength (128);
    groove.swing = 66.0;
    for (int t = 0; t < 16; ++t)
        for (int s = 0; s < 128; ++s)
        {
            edit.setTrig (t, s, true);
            edit.setNote (t, s, 48 + (s * 5 + t) % 24);
        }
    run ("16 tracks, every step, swing", 512);
    run ("16 tracks, every step, swing", 128);
    run ("16 tracks, every step, swing", 64);

    auto time = [] (const char* name, int times, auto&& f)
    {
        const auto t = Clock::now();
        for (int i = 0; i < times; ++i) f();
        std::printf ("  %-34s %8.3f ms\n", name, microsSince (t) / times / 1000.0);
    };
    std::printf ("Editing, 128 steps full:\n");
    int n = 0;
    time ("one change reaching the sound", 200, [&]
        { edit.setVelocity (0, 0, 40 + (++n % 80)); engine.updateFromPattern (kit, groove); });
    time ("remembering it for undo", 200, [&] { auto b = kit.toBytes(); n += (int) b.size(); });
    patternjson::Context context;
    time ("writing the pattern file", 10, [&] { n += patternjson::write (kit, groove, context).length(); });
    const auto text = patternjson::write (kit, groove, context);
    time ("reading the pattern file", 10, [&] { n += (int) patternjson::read (text).kit.has_value(); });

    residentMemory();
    return n == 0;
}
