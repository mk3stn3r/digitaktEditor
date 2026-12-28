/*  Tests for the recording core.

    The capture is the part that runs on the audio thread, so the things
    pinned here are the ones that would otherwise show up as a dropout or a
    corrupted take: that it never writes past its buffer, that it stops and
    says so rather than wrapping, and that what comes out is exactly what went
    in. The trimming and naming are tested because they are easy to get subtly
    wrong and tedious to discover by hand.
*/

#include "Recorder.h"

#include <algorithm>
#include <cstdlib>
#include <utility>
#include <cmath>
#include <iostream>
#include <string>
#include <thread>

using namespace dtk::rec;

static int failures = 0, checks = 0;

static void check (bool ok, const std::string& what)
{
    ++checks;
    if (ok) std::cout << "  PASS  " << what << "\n";
    else  { std::cout << "  FAIL  " << what << "\n"; ++failures; }
}

static bool close (double a, double b, double tol = 1e-6)
{
    return std::fabs (a - b) < tol;
}

int main()
{
    std::cout << "\n== capture ==\n";
    {
        Capture c;
        c.prepare (48000.0, 2.0);

        check (close (c.capacitySeconds(), 2.0), "the buffer holds what it was asked for");
        check (! c.recording(), "and starts idle");

        std::vector<float> block (480, 0.25f);
        c.write (block.data(), (int) block.size());
        check (c.frames() == 0, "a write before arming is ignored");

        c.arm();
        check (c.recording(), "arming starts it");

        c.write (block.data(), (int) block.size());
        check (c.frames() == 480, "and then a block is taken");
        check (close (c.seconds(), 0.01, 1e-9), "with the right duration");
        check (close (c.peak(), 0.25, 1e-6), "and the peak is tracked");

        for (int i = 0; i < 9; ++i) c.write (block.data(), (int) block.size());
        check (c.frames() == 4800, "ten blocks make ten blocks");

        c.stop();
        check (! c.recording(), "stopping stops it");

        const auto taken = c.take();
        check (taken.size() == 4800, "and the take is the length that was recorded");

        bool allRight = true;
        for (float v : taken) if (! close (v, 0.25, 1e-9)) allRight = false;
        check (allRight, "with every sample exactly as it was handed over");

        check (c.frames() == 0, "taking leaves it empty, ready to arm again");
    }

    {
        // The case that matters: a recording that runs past the end must stop
        // cleanly, not wrap over its own beginning and not run off the buffer.
        Capture c;
        c.prepare (48000.0, 1.0);          // 48000 frames
        c.arm();

        std::vector<float> ramp (10000);
        for (size_t i = 0; i < ramp.size(); ++i) ramp[i] = (float) i / 10000.0f;

        for (int i = 0; i < 6; ++i) c.write (ramp.data(), (int) ramp.size());

        check (c.frames() == 48000, "it stops exactly at the end of the buffer");
        check (c.full(), "and reports that it filled up");
        check (! c.recording(), "and disarms itself rather than wrapping");

        const auto taken = c.take();
        check (taken.size() == 48000, "the take is the whole buffer, no more");

        // The 48000th frame is the 8000th sample of the fifth ramp.
        check (close (taken[47999], 7999.0f / 10000.0f, 1e-6),
               "and its last sample is the one that was next in line");
        check (close (taken[0], 0.0, 1e-9),
               "while the beginning was never overwritten");
    }

    {
        Capture c;
        c.prepare (48000.0, 1.0);
        c.arm();

        // Correlated channels: averaging keeps the level, summing would add
        // 6 dB and clip a source that was already near the top.
        std::vector<float> l (100, 0.9f), r (100, 0.9f);
        c.writeStereo (l.data(), r.data(), 100);
        const auto same = c.take();
        check (close (same[0], 0.9, 1e-6),
               "two identical channels average back to the same level");

        c.arm();
        std::vector<float> a (100, 1.0f), b (100, -1.0f);
        c.writeStereo (a.data(), b.data(), 100);
        const auto cancelled = c.take();
        check (close (cancelled[0], 0.0, 1e-6),
               "and opposite channels cancel, as a downmix should");

        c.arm();
        c.writeStereo (a.data(), nullptr, 100);
        const auto monoOnly = c.take();
        check (monoOnly.size() == 100 && close (monoOnly[0], 1.0, 1e-9),
               "a missing right channel falls back to the left one");

        c.arm();
        c.write (nullptr, 100);
        check (c.frames() == 0, "and a null block is simply ignored");
    }

    {
        // The audio thread writes while the message thread watches. Nothing
        // here should tear or trip an assertion.
        Capture c;
        c.prepare (48000.0, 2.0);
        c.arm();

        std::atomic<bool> go { true };
        std::thread writer ([&]
        {
            std::vector<float> block (256, 0.5f);
            while (go.load() && ! c.full())
                c.write (block.data(), (int) block.size());
        });

        int64_t seen = 0;
        bool monotonic = true;
        for (int i = 0; i < 2000; ++i)
        {
            const int64_t n = c.frames();
            if (n < seen) monotonic = false;
            seen = n;
            (void) c.peak();
            (void) c.fullness();
        }

        go.store (false);
        writer.join();

        check (monotonic, "the frame count only ever goes forwards");
        check (c.frames() <= 96000, "and never passes the end of the buffer");
    }

    std::cout << "\n== trimming ==\n";
    {
        // Silence, a burst, then silence - the shape of nearly every take.
        std::vector<float> s (48000, 0.0f);
        for (int i = 20000; i < 30000; ++i) s[(size_t) i] = 0.8f;

        const auto t = findTrim (s, 48000.0, 0.004f, 5.0);
        check (t.trimmed, "silence at both ends is found");

        const int64_t pad = 240;        // 5 ms at 48 kHz
        check (t.startFrame == 20000 - pad, "the start keeps 5 ms of air before it");
        check (t.endFrame == 30000 + pad, "and the end keeps 5 ms after");

        const auto trimmed = applyTrim (s, t);
        check ((int) trimmed.size() == 10000 + 2 * pad, "so the result is that long");

        float peak = 0.0f;
        for (float v : trimmed) peak = std::max (peak, std::fabs (v));
        check (close (peak, 0.8, 1e-6), "and the sound itself is untouched");
    }

    {
        // A take that is quiet throughout must not be trimmed to nothing: the
        // threshold is relative to its own peak, not to full scale.
        std::vector<float> quiet (10000, 0.001f);
        for (int i = 4000; i < 5000; ++i) quiet[(size_t) i] = 0.01f;

        const auto t = findTrim (quiet, 48000.0);
        const auto out = applyTrim (quiet, t);
        check (! out.empty(), "a quiet recording survives trimming");

        // Its floor sits at a tenth of its peak, which is nowhere near
        // silence. Keeping the whole thing is right: the threshold is
        // relative to the take, so a quiet take is not treated as an empty
        // one just because it never gets loud.
        check (out.size() == quiet.size(),
               "and a floor well above the threshold is kept, not cut away");
    }

    {
        // A real noise floor, 60 dB under the sound, is what the trim is for.
        std::vector<float> take (48000, 0.0f);
        for (size_t i = 0; i < take.size(); ++i)
            take[i] = ((i * 2654435761u) % 1000) / 1000.0f * 0.0008f - 0.0004f;
        for (int i = 24000; i < 26000; ++i) take[(size_t) i] = 0.8f;

        const auto t = findTrim (take, 48000.0);
        const auto out = applyTrim (take, t);
        check (t.trimmed, "a take sitting on a quiet noise floor is trimmed");
        check (out.size() < 3000, "down to the sound and its 5 ms of air");

        float peak = 0.0f;
        for (float v : out) peak = std::max (peak, std::fabs (v));
        check (close (peak, 0.8, 1e-6), "with the sound itself intact");
    }

    {
        std::vector<float> silence (1000, 0.0f);
        const auto t = findTrim (silence, 48000.0);
        check (! t.trimmed && t.endFrame == 1000,
               "a silent recording is kept whole rather than reduced to nothing");

        const std::vector<float> empty;
        const auto e = findTrim (empty, 48000.0);
        check (e.startFrame == 0 && e.endFrame == 0, "and an empty one does not crash");
    }

    {
        std::vector<float> flat (1000, 0.5f);
        const auto t = findTrim (flat, 48000.0);
        const auto out = applyTrim (flat, t);
        check (out.size() == flat.size(),
               "a recording that is loud all the way through loses nothing");
    }

    std::cout << "\n== normalising ==\n";
    {
        std::vector<float> half (100, 0.49f);
        const float g = normaliseGain (half, 0.98f);
        check (close (g, 2.0, 1e-4), "a half-scale take is doubled");

        std::vector<float> loud (100, 0.98f);
        check (close (normaliseGain (loud, 0.98f), 1.0, 1e-9),
               "and one already at the target is left alone");

        std::vector<float> over (100, 1.96f);
        check (close (normaliseGain (over, 0.98f), 0.5, 1e-4),
               "while one over the top is brought down");

        std::vector<float> silent (100, 0.0f);
        check (close (normaliseGain (silent), 1.0, 1e-9),
               "silence is never multiplied by infinity");
    }

    std::cout << "\n== measurement ==\n";
    {
        std::vector<float> dc (1000, 0.5f);
        const auto l = measure (dc.data(), (int) dc.size());
        check (close (l.peak, 0.5, 1e-6) && close (l.rms, 0.5, 1e-6),
               "a constant block has the same peak and rms");

        std::vector<float> sine (48000);
        for (size_t i = 0; i < sine.size(); ++i)
            sine[i] = (float) std::sin (2.0 * 3.14159265358979 * 100.0
                                        * (double) i / 48000.0);
        const auto s = measure (sine.data(), (int) sine.size());
        check (close (s.peak, 1.0, 1e-3), "a full-scale sine peaks at one");
        check (close (s.rms, 0.7071, 1e-3), "and its rms is 1/sqrt(2), as it must be");

        const auto none = measure (nullptr, 100);
        check (close (none.peak, 0.0) && close (none.rms, 0.0),
               "measuring nothing gives nothing");
    }

    std::cout << "\n== the stem plan ==\n";
    {
        bool want[numStems] = {};
        want[0] = want[2] = true;        // T1 and T3
        want[8] = true;                  // M1

        const auto plan = StemPlan::build ("My Take", true, want);
        check (plan.count() == 4, "master plus three tracks is four files");
        check (plan.entries[0].isMaster && plan.entries[0].fileName == "My_Take_master.wav",
               "the master is first and named for the session");
        check (plan.entries[1].fileName == "My_Take_T1.wav", "sample tracks are T1 upwards");
        check (plan.entries[2].fileName == "My_Take_T3.wav", "skipping the ones not wanted");
        check (plan.entries[3].fileName == "My_Take_M1.wav",
               "and the hosted instruments are M1 upwards, not T9");

        const auto noMaster = StemPlan::build ("x", false, want);
        check (noMaster.count() == 3 && ! noMaster.entries[0].isMaster,
               "the master can be left out");

        bool none[numStems] = {};
        const auto masterOnly = StemPlan::build ("x", true, none);
        check (masterOnly.count() == 1, "and so can every track");

        const auto nothing = StemPlan::build ("x", false, none);
        check (nothing.count() == 0, "asking for nothing plans nothing");
    }

    {
        check (sanitiseName ("hello") == "hello", "a plain name is left alone");
        check (sanitiseName ("my take") == "my_take", "spaces become underscores");
        check (sanitiseName ("a/b\\c:d") == "a-b-c-d", "path characters cannot escape");
        check (sanitiseName ("my   take!!!") == "my_take",
               "and runs of replacements collapse rather than piling up");
        check (sanitiseName ("") == "session", "an empty name still gives a usable file");
        check (sanitiseName ("...") == "session", "and so does one with nothing usable in it");
        check (sanitiseName (std::string (200, 'x')).size() == 64,
               "a very long name is cut to something a filesystem will take");
    }

    {
        // Changing sample rate must change neither pitch nor level.
        auto sine = [] (double hz, double rate, int n)
        {
            std::vector<float> v ((size_t) n);
            for (int i = 0; i < n; ++i)
                v[(size_t) i] = (float) (0.5 * std::sin (2.0 * 3.14159265358979 * hz * i / rate));
            return v;
        };
        auto worst = [] (const std::vector<float>& a, const std::vector<float>& b, size_t edge)
        {
            double w = 0.0;
            for (size_t i = edge; i + edge < std::min (a.size(), b.size()); ++i)
                w = std::max (w, (double) std::abs (a[i] - b[i]));
            return w;
        };

        for (const auto& [from, to] : { std::pair { 44100.0, 48000.0 }, { 48000.0, 44100.0 },
                                        { 96000.0, 48000.0 }, { 48000.0, 96000.0 },
                                        { 192000.0, 48000.0 }, { 48000.0, 88200.0 } })
        {
            const auto out = convertRate (sine (1000.0, from, (int) from), from, to);
            const auto name = std::to_string ((int) from) + " to " + std::to_string ((int) to);
            check (out.size() == (size_t) to, name + ": one second stays one second");
            check (worst (out, sine (1000.0, to, (int) to), 400) < 1e-3,
                   name + ": the tone keeps its pitch, level and position");
        }

        const auto alias = convertRate (sine (30000.0, 96000.0, 96000), 96000.0, 48000.0);
        double loudest = 0.0;
        for (size_t i = 400; i + 400 < alias.size(); ++i)
            loudest = std::max (loudest, (double) std::abs (alias[i]));
        check (loudest < 1e-3, "what 48 kHz cannot hold is removed, not folded back");

        // 480 whole cycles, so the end meets the start exactly.
        const auto loop = convertRate (sine (480.0, 48000.0, 48000), 48000.0, 44100.0, true);
        check (worst (loop, sine (480.0, 44100.0, 44100), 0) < 1e-3,
               "a loop stays seamless across the join");

        const std::vector<float> same { 0.1f, 0.2f, 0.3f };
        check (convertRate (same, 48000.0, 48000.0) == same, "the same rate changes nothing");
        check (convertRate ({}, 44100.0, 48000.0).empty(), "and nothing stays nothing");
    }

    std::cout << "\n" << (checks - failures) << "/" << checks << " passed\n";
    return failures ? 1 : 0;
}
