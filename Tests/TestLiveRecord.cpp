/*
    TestLiveRecord.cpp - playing into the pattern: which step a note gets, what
    Record and Overdub do with what is there, and that nothing sounds twice.
*/

#include <iostream>

#include "LiveRecorder.h"

static int checks = 0, failures = 0;
static void check (bool ok, const char* what)
{
    ++checks;
    if (! ok) { ++failures; std::cout << "FAIL  " << what << "\n"; }
}

namespace
{
    using Mode = LiveRecorder::Mode;
    constexpr double rate = 48000.0;
    constexpr int stepSamples = 6000;           // at 120 BPM
    constexpr int blockSize = 100;

    struct Rig
    {
        SamplePool pool;
        PluginRack rack;
        SequencerEngine engine { pool, rack };
        LiveRecorder live { engine };
        dtk::PatternKit kit = dtk::blankPatternKit();
        dtk::PatternEditor edit { kit };
        dtk::Groove groove;
        int undos = 0, edits = 0, clicks = 0;
        int64_t time = 0;

        Rig()
        {
            pool.setSlot (1, { 1.0f, 0.0f, 0.0f, 0.0f }, "click");
            for (int t = 0; t < 8; ++t) edit.setSampleSlot (t, 1);
            edit.setLength (16);
            edit.setTempo (120.0);
            engine.setGain (1.0f);
            engine.prepare (rate, 512);
            live.pattern = [this] { return &edit; };
            live.groove = [this]() -> dtk::Groove& { return groove; };
            live.aboutToEdit = [this] { ++undos; };
            live.edited = [this] { ++edits; publish(); };
        }
        void publish() { engine.updateFromPattern (kit, groove); }
        void start (Mode m) { publish(); engine.start(); time = 0; live.begin (m); }

        void block (const juce::MidiBuffer* host = nullptr)
        {
            float l[blockSize], r[blockSize];
            float* out[] = { l, r };
            engine.setHostMidi (host);
            engine.audioDeviceIOCallbackWithContext (nullptr, 0, out, 2, blockSize, {});
            for (float v : l) clicks += v > 0.1f;
            time += blockSize;
            live.service();
        }
        void runTo (double step) { while ((double) time < step * stepSamples) block(); }

        void play (int track, double step, int note = 60, int velocity = 100, bool device = false)
        {
            runTo (step);
            engine.playLive (track, note, velocity, juce::Time::getMillisecondCounterHiRes(), ! device, device);
        }
        bool on (int track, int step) const { return edit.get (track, step).trig; }
        int count (int track) const
        {
            int n = 0;
            for (int i = 0; i < 128; ++i) n += on (track, i);
            return n;
        }
    };

    void steps()
    {
        std::cout << "Which step a note gets\n";
        Rig r;
        r.start (Mode::overdub);
        r.play (0, 0.0);
        r.play (0, 2.3);
        r.play (1, 3.7);
        r.runTo (3.9);
        check (r.on (0, 0), "a note with the start is on step 1");
        check (r.on (0, 2), "a late note goes back to its step");
        check (! r.on (1, 4), "an early one waits until its step has gone by");
        r.runTo (4.2);
        check (r.on (1, 4), "and is then on the step it was meant for");
        r.play (2, 15.8);
        r.runTo (17.0);
        check (r.on (2, 0) && r.count (2) == 1, "just before the end belongs to step 1");
        check (r.undos == 1, "a take is one step of undo");

        Rig once;
        once.start (Mode::overdub);
        once.play (1, 3.7);
        once.runTo (8.0);
        check (once.clicks == 1, "an early note does not sound a second time");
        once.runTo (21.0);
        check (once.clicks == 2, "with the next pass it does");
    }

    void modes()
    {
        std::cout << "Record and overdub\n";
        auto filled = []
        {
            auto r = std::make_unique<Rig>();
            for (int s : { 1, 5, 9 }) { r->edit.setTrig (0, s, true); r->edit.setTrig (1, s, true); }
            r->groove.tracks[0].setProbability (3, 0.25);
            return r;
        };
        auto a = filled();
        a->start (Mode::overdub);
        a->play (0, 3.0);
        a->runTo (5.0);
        check (a->count (0) == 4 && a->count (1) == 3, "overdub adds");
        check (a->groove.tracks[0].probabilityAt (3) > 0.99, "a played note has no old chance");

        auto b = filled();
        b->start (Mode::record);
        b->runTo (2.0);
        check (b->count (0) == 3 && b->undos == 0, "record alone changes nothing");
        b->play (0, 3.0);
        b->play (0, 7.0);
        b->runTo (8.0);
        check (b->on (0, 3) && b->on (0, 7) && b->count (0) == 2, "the played track starts over empty");
        check (b->count (1) == 3, "the others stay");
        b->play (0, 16.0 + 11.0);
        b->runTo (16.0 + 12.0);
        check (b->count (0) == 3, "the next pass adds to it");

        b->live.begin (Mode::record);
        b->play (0, 16.0 + 13.0);
        b->runTo (16.0 + 14.0);
        check (b->count (0) == 1 && b->undos == 2, "a second take starts over, with its own undo");

        b->play (1, 16.0 + 14.9);
        b->engine.stop();
        b->block();
        check (b->live.mode() == Mode::off, "stopping the pattern ends it");
        const int before = b->edits;
        b->engine.playLive (2, 60, 100, juce::Time::getMillisecondCounterHiRes());
        b->block();
        check (b->edits == before && b->count (2) == 0, "nothing is written afterwards");

        auto c = filled();
        c->start (Mode::overdub);
        c->play (2, 3.7);
        c->block();
        c->live.end();
        check (c->on (2, 4) && c->live.mode() == Mode::off, "ending writes what still waits");
        c->runTo (6.0);
        check (c->engine.isPlaying(), "and the pattern plays on");
    }

    void values()
    {
        std::cout << "Note, velocity, length\n";
        Rig r;
        r.edit.setSampleLock (0, 4, 7);
        r.edit.setTrig (0, 4, true);
        r.start (Mode::overdub);
        r.play (0, 1.0);
        r.play (8, 2.0, 67, 80);
        r.play (0, 4.0, 72, 33);
        r.play (8, 5.1, 67, 0);                     // let go
        r.runTo (6.0);
        const auto plain = r.edit.get (0, 1), high = r.edit.get (0, 4), midi = r.edit.get (8, 2);
        check (plain.trig && ! plain.note && ! plain.velocity && ! plain.length, "the track's own values are not locked");
        check (high.note == 72 && high.velocity == 33, "others are");
        check (high.sampleLock == 7, "the step keeps its sample");
        check (midi.note == 67 && midi.velocity == 80 && midi.length == 3, "a MIDI track's note has its length");
        r.play (9, 7.0, 50);
        r.runTo (10.0);
        r.engine.stop();
        r.block();
        check (r.edit.get (9, 7).length.value_or (0) == 3, "a held one ends with the recording");
    }

    void timing()
    {
        std::cout << "Swing and track lengths\n";
        Rig r;
        r.groove.swing = 75.0;                      // every second step is half a step late
        r.start (Mode::overdub);
        r.play (0, 1.6);
        r.runTo (3.0);
        check (r.on (0, 1) && r.count (0) == 1, "with swing, the late step is nearer");

        Rig t;
        t.groove.tracks[0].length = 5;
        t.start (Mode::overdub);
        t.play (0, 7.0);
        t.play (1, 7.1);
        t.runTo (9.0);
        check (t.on (0, 2) && t.on (1, 7), "a track of 5 steps gets its own step");
    }

    void sources()
    {
        std::cout << "Where notes come from\n";
        Rig r;
        r.edit.setTrig (8, 2, true);
        r.edit.setVelocity (8, 2, 40);
        r.start (Mode::record);
        r.play (8, 2.0, r.kit.pattern.tracks[8].defaultNote(), 100, true);
        r.runTo (3.0);
        check (r.undos == 0 && r.edit.get (8, 2).velocity == 40, "a Digitakt playing the same pattern changes nothing");

        auto send = [&r] (int channel, bool device, int selected)
            { LiveRecorder::route (r.engine, juce::MidiMessage::noteOn (channel, 60, (juce::uint8) 100), device, selected); };
        r.runTo (4.0);
        send (3, true, 0);                          // T3
        send (10, true, 0);                         // M2
        send (1, false, 5);                         // a keyboard, T6 selected
        const int clicks = r.clicks;
        r.runTo (5.0);
        check (r.on (2, 4) && r.on (9, 4), "a Digitakt plays the track of the channel");
        check (r.on (5, 4) && r.count (0) == 0, "a keyboard plays the selected one");
        check (r.clicks == clicks + 1, "only the keyboard is made to sound here");

        LiveRecorder::route (r.engine, juce::MidiMessage::noteOn (14, 6, (juce::uint8) 100), true, 0);
        LiveRecorder::route (r.engine, juce::MidiMessage::noteOn (14, 60, (juce::uint8) 100), true, 0);
        r.runTo (6.0);
        check (r.on (6, 5) && ! r.edit.get (6, 5).note, "trig keys on the auto channel name the track");
        check (r.on (13, 5), "M6 has the same channel, but not such low notes");

        juce::MidiBuffer host;
        host.addEvent (juce::MidiMessage::noteOn (4, 60, (juce::uint8) 100), 10);
        r.runTo (7.0);
        r.block (&host);
        r.runTo (8.0);
        check (r.on (3, 7), "notes from a DAW are recorded too");
    }
}

int main()
{
    juce::ScopedJuceInitialiser_GUI juceUp;
    steps();
    modes();
    values();
    timing();
    sources();
    std::cout << checks - failures << "/" << checks << " passed\n";
    return failures == 0 ? 0 : 1;
}
