/*
    TestSync.cpp - following a clock from outside: a DAW's transport, notes from
    a DAW, and Ableton Link between two programs.

    Built without any graphics module, like the versions it is made for.
*/

#include <chrono>
#include <cmath>
#include <iostream>
#include <thread>

#include "DigitaktCore.h"
#include "LinkSync.h"
#include "SequencerEngine.h"
#include "Web/HttpServer.h"

static int checks = 0, failures = 0;
static void check (bool ok, const std::string& what)
{
    ++checks;
    if (! ok) { ++failures; std::cout << "FAIL  " << what << "\n"; }
}

namespace
{
    constexpr double rate = 48000.0;

    /** An engine with a click in slots 1 and 2, and a way to run it. */
    struct Rig
    {
        SamplePool pool;
        PluginRack rack;
        SequencerEngine engine { pool, rack };
        dtk::PatternKit kit = dtk::blankPatternKit();
        dtk::PatternEditor edit { kit };
        dtk::Groove groove;
        std::vector<float> out;
        juce::MidiBuffer notes;                 // M tracks, at absolute times
        double quarter = 0.0;

        Rig()
        {
            pool.setSlot (1, { 1.0f, 0.0f, 0.0f, 0.0f }, "one");
            pool.setSlot (2, { 0.5f, 0.0f, 0.0f, 0.0f }, "two");
            for (int t = 0; t < 8; ++t) edit.setSampleSlot (t, 1);
            edit.setLength (16);
            edit.setTempo (90.0);               // the DAW runs at another one
            engine.setGain (1.0f);
            engine.prepare (rate, 512);
        }
        void publish() { engine.updateFromPattern (kit, groove); }

        void block (int n, bool playing, double bpm, const juce::MidiBuffer* in = nullptr)
        {
            std::vector<float> l ((size_t) n), r ((size_t) n);
            float* ch[] = { l.data(), r.data() };
            SequencerEngine::HostPosition at { playing, bpm, quarter };
            engine.syncToHost (&at, n);
            engine.setHostMidi (in);
            engine.audioDeviceIOCallbackWithContext (nullptr, 0, ch, 2, n, {});
            notes.addEvents (engine.midiTrackNotes(), 0, -1, (int) out.size());
            out.insert (out.end(), l.begin(), l.end());
            if (playing) quarter += n * bpm / 60.0 / rate;
        }
        std::vector<int> hits() const
        {
            std::vector<int> h;
            for (int i = 0; i < (int) out.size(); ++i) if (out[(size_t) i] > 0.1f) h.push_back (i);
            return h;
        }
    };

    bool near (int a, double b, double tolerance = 1.5) { return std::abs (a - b) <= tolerance; }
}

int main()
{
    const juce::ScopedJuceInitialiser_GUI juceUp;

    {
        // 120 BPM: a step is 6000 samples, whatever the pattern's own tempo.
        Rig r;
        r.edit.setTrig (0, 0, true);
        r.edit.setTrig (0, 4, true);
        r.publish();
        for (int i = 0; i < 400; ++i) r.block (480, true, 120.0);     // two passes
        const auto h = r.hits();
        check (h.size() == 4, "two passes of two trigs, got " + std::to_string (h.size()));
        const double want[] = { 0, 24000, 96000, 120000 };
        for (size_t i = 0; i < h.size() && i < 4; ++i)
            check (near (h[i], want[i]), "hit at " + std::to_string (h[i]));
        check (r.engine.hostTempo() == 120.0, "the DAW's tempo is in force");
    }
    {
        // Odd block sizes and a long song: no drift, nothing doubled or lost.
        Rig r;
        for (int s = 0; s < 16; ++s) r.edit.setTrig (0, s, true);
        r.publish();
        const int sizes[] = { 512, 1, 333, 64, 1024, 127 };
        for (int i = 0; r.out.size() < rate * 60; ++i) r.block (sizes[i % 6], true, 133.7);
        const double step = rate * 60.0 / 133.7 / 4.0;
        const auto h = r.hits();
        check (std::abs ((double) h.size() - r.out.size() / step) < 1.5, "every step once");
        double worst = 0.0;
        for (size_t i = 0; i < h.size(); ++i) worst = std::max (worst, std::abs (h[i] - i * step));
        check (worst < 2.0, "after a minute still on time, worst " + std::to_string (worst));
    }
    {
        // Starting in the middle of the song, between two steps.
        Rig r;
        r.edit.setTrig (0, 6, true);
        r.publish();
        r.quarter = 4.0 * 5 + 1.3;                  // bar 6, a bit after step 6
        for (int i = 0; i < 30; ++i) r.block (512, true, 120.0);
        const auto h = r.hits();
        check (h.size() == 1 && near (h[0], (1.5 - 1.3) * 24000.0),
               "step 7 sounds where the song has it");
    }
    {
        // The DAW loops one bar: the jump back restarts the pattern there.
        Rig r;
        r.edit.setLength (32);
        r.edit.setTrig (0, 0, true);
        r.edit.setTrig (0, 16, true);
        r.publish();
        for (int lap = 0; lap < 3; ++lap)
        {
            r.quarter = 0.0;
            for (int i = 0; i < 200; ++i) r.block (480, true, 120.0);
        }
        const auto h = r.hits();
        check (h.size() == 3 && near (h[1], 96000.0) && near (h[2], 192000.0),
               "a one-bar loop plays bar 1 each time");
    }
    {
        // Pre-roll: nothing before the song starts.
        Rig r;
        r.edit.setTrig (0, 0, true);
        r.publish();
        r.quarter = -1.0;
        for (int i = 0; i < 60; ++i) r.block (480, true, 120.0);
        const auto h = r.hits();
        check (h.size() == 1 && near (h[0], 24000.0), "step 1 waits for the song's beginning");
    }
    {
        // Stop and go on.
        Rig r;
        for (int s = 0; s < 16; ++s) r.edit.setTrig (0, s, true);
        r.publish();
        for (int i = 0; i < 20; ++i) r.block (480, true, 120.0);
        const auto before = r.hits().size();
        for (int i = 0; i < 50; ++i) r.block (480, false, 120.0);
        check (r.hits().size() == before && ! r.engine.isPlaying(), "stops with the DAW");
        r.engine.start();
        for (int i = 0; i < 50; ++i) r.block (480, false, 120.0);
        check (r.hits().size() > before, "and can still be played by hand while the DAW stands still");
        r.block (480, true, 120.0);
        check (r.engine.currentStep() == (int) (r.quarter * 4.0) % 16, "until the DAW takes over again");
    }
    {
        // A track's own length is counted from the song's beginning.
        Rig r;
        r.edit.setTrig (0, 0, true);
        r.groove.tracks[0].length = 3;
        r.publish();
        r.quarter = 4.0;                            // step 17: 16 % 3 = 1
        for (int i = 0; i < 30; ++i) r.block (512, true, 120.0);
        const auto h = r.hits();
        check (! h.empty() && near (h[0], 12000.0), "multirhythms start at the right place");
    }
    {
        // Notes from the DAW, at their own sample.
        Rig r;
        r.edit.setSampleSlot (1, 2);
        r.publish();
        juce::MidiBuffer in;
        in.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 127), 100);
        in.addEvent (juce::MidiMessage::noteOn (2, 60, (juce::uint8) 127), 301);
        r.block (512, false, 120.0, &in);
        const auto h = r.hits();
        check (h.size() == 2 && h[0] == 100 && h[1] == 301, "channels 1 and 2 play T1 and T2 on time");
        check (std::abs (r.out[301] - 0.5f) < 0.01f, "with the track's own sample");
        r.block (512, false, 120.0);
        check (r.hits().size() == 2, "and only once");
    }
    {
        // What M1-M8 play goes out on channels 9-16.
        Rig r;
        r.edit.setTrig (8, 0, true);
        r.edit.setNote (8, 0, 48);
        r.edit.setTrig (15, 2, true);
        r.publish();
        for (int i = 0; i < 60; ++i) r.block (480, true, 120.0);
        int on9 = 0, off9 = 0, on16 = -1;
        for (const auto m : r.notes)
        {
            const auto msg = m.getMessage();
            if (msg.getChannel() == 9 && msg.isNoteOn() && msg.getNoteNumber() == 48) ++on9;
            if (msg.getChannel() == 9 && msg.isNoteOff()) ++off9;
            if (msg.getChannel() == 16 && msg.isNoteOn()) on16 = m.samplePosition;
        }
        check (on9 == 1 && off9 == 1, "M1's note starts and ends");
        check (near (on16, 12000.0), "M8's note has its own time");
    }

    {
        // The web version's door.
        auto request = [] (const char* text)
        {
            HttpRequest r;
            check (HttpServer::parseHead (juce::String (text), r), "request is understood");
            return r;
        };
        const juce::StringArray names { "localhost", "127.0.0.1" };
        auto r = request ("GET /a%20b?rev=3&name=x%26y HTTP/1.1\r\nHost: localhost:8052");
        check (r.path == "/a b" && r.query["rev"] == "3" && r.query["name"] == "x&y", "path and query");
        check (HttpServer::allowed (r, names, 8052), "the page itself may read");
        check (! HttpServer::allowed (request ("GET / HTTP/1.1\r\nHost: evil.example:8052"), names, 8052),
               "another name for this machine may not");
        check (! HttpServer::allowed (request ("GET / HTTP/1.1"), names, 8052), "nor no name at all");
        check (! HttpServer::allowed (request ("POST /do HTTP/1.1\r\nHost: localhost:8052"), names, 8052),
               "a plain form cannot change anything");
        check (! HttpServer::allowed (request ("POST /do HTTP/1.1\r\nHost: localhost:8052\r\nX-Digitakt: 1\r\nOrigin: http://evil.example"),
                                      names, 8052), "nor can another site");
        check (HttpServer::allowed (request ("POST /do HTTP/1.1\r\nHost: localhost:8052\r\nX-Digitakt: 1\r\nOrigin: http://localhost:8052"),
                                    names, 8052), "the page can");
        HttpRequest bad;
        check (! HttpServer::parseHead ("HELLO", bad) && ! HttpServer::parseHead ("GET evil HTTP/1.1", bad),
               "nonsense is refused");
    }

    if (LinkSync::available())
    {
        // Two programs on this machine, each with its own audio thread.
        struct Player
        {
            Rig rig;
            LinkSync link;
            std::atomic<bool> run { true };
            std::vector<std::pair<double, int>> steps;      // when, which
            std::thread thread;

            Player()
            {
                rig.publish();
                rig.engine.setExternalClock (&link);
                link.clockAboutToStart (rate, 0.0);
            }
            void go()
            {
                thread = std::thread ([this]
                {
                    std::vector<float> l (480), r (480);
                    float* ch[] = { l.data(), r.data() };
                    const auto start = std::chrono::steady_clock::now();
                    int last = -1;
                    for (int64_t n = 0; run.load(); ++n)
                    {
                        std::this_thread::sleep_until (start + std::chrono::microseconds (n * 10000));
                        rig.engine.audioDeviceIOCallbackWithContext (nullptr, 0, ch, 2, 480, {});
                        const int s = rig.engine.currentStep();
                        if (s != last) steps.push_back ({ juce::Time::getMillisecondCounterHiRes(), s });
                        last = s;
                    }
                });
            }
            void end() { run.store (false); thread.join(); }
        };
        auto pause = [] (int ms) { std::this_thread::sleep_for (std::chrono::milliseconds (ms)); };

        Player a, b;
        a.go(); b.go();
        a.link.setEnabled (true, 126.0);
        a.link.requestPlay (true);
        pause (400);
        check (a.rig.engine.isPlaying(), "alone, Play starts at once");
        check (std::abs (a.link.tempo() - 126.0) < 0.01, "at the pattern's tempo");

        // Link gives way to the older session, but sessions less than half a
        // second apart count as equally old and one of them wins by chance.
        pause (1000);
        b.link.setEnabled (true, 90.0);
        for (int i = 0; i < 60 && b.link.peers() == 0; ++i) pause (100);
        if (b.link.peers() == 0)
            std::cout << "note: no multicast here, the two Link programs did not meet\n";
        else
        {
            // Being seen comes first; joining takes Link a moment of measuring.
            int waited = 0;
            while (std::abs (b.link.tempo() - 126.0) > 0.01 && waited < 5000) { pause (50); waited += 50; }
            check (std::abs (b.link.tempo() - 126.0) < 0.01 && std::abs (a.link.tempo() - 126.0) < 0.01,
                   "a newcomer takes over the tempo, not the other way round: "
                   + std::to_string (a.link.tempo()) + " and " + std::to_string (b.link.tempo()));
            std::cout << "joined after " << waited << " ms\n";
            check (! b.rig.engine.isPlaying(), "and does not start by itself");

            b.link.requestPlay (true);
            pause (4500);
            // Every step 1 of b should fall on one of a's.
            double worst = 0.0;
            int found = 0;
            for (const auto& [t, s] : b.steps)
                if (s == 0)
                {
                    double nearest = 1.0e9;
                    for (const auto& [u, v] : a.steps) if (v == 0) nearest = std::min (nearest, std::abs (t - u));
                    worst = std::max (worst, nearest);
                    ++found;
                }
            check (found >= 1 && worst < 25.0, "both play their step 1 together, "
                   + std::to_string (worst) + " ms apart in " + std::to_string (found));

            b.link.setTempo (140.0);
            pause (400);
            check (std::abs (a.link.tempo() - 140.0) < 0.01, "a tempo change reaches the other");
            check (std::abs (a.rig.engine.hostTempo() - 140.0) < 0.01, "and its engine");

            b.link.requestPlay (false);
            pause (300);
            check (! b.rig.engine.isPlaying() && a.rig.engine.isPlaying(), "Stop is private");
            a.link.setStartStopSync (true);
            b.link.setStartStopSync (true);
            pause (300);
            a.link.requestPlay (false);
            pause (500);
            a.link.requestPlay (true);
            pause (3000);
            check (b.rig.engine.isPlaying(), "unless both share it");
        }
        a.end(); b.end();
        a.rig.engine.setExternalClock (nullptr);
        b.rig.engine.setExternalClock (nullptr);
    }

    std::cout << "\n" << (checks - failures) << "/" << checks << " checks passed\n";
    return failures == 0 ? 0 : 1;
}
