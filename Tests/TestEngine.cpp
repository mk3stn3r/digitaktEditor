/*  Tests for the offline sample sequencer.

    The audio callback can be driven directly with scratch buffers, so step
    timing, voice triggering, sample-lock overrides, transposition, velocity
    and gating are all testable without a sound card - and without ears.
*/

#include "SequencerEngine.h"
#include "SamplePool.h"
#include "PluginRack.h"
#include "Groove.h"
#include "DigitaktCore.h"

#include <cmath>
#include <iostream>
#include <vector>

/** Captures the engine's remote-control MIDI instead of sending it anywhere. */
struct CapturingSink : MidiSink
{
    struct Event { double seconds; juce::MidiMessage message; };
    std::vector<Event> events;
    double elapsed = 0.0;

    void sendBlock (const juce::MidiBuffer& buffer, double sampleRate) override
    {
        for (const auto meta : buffer)
            events.push_back ({ elapsed + meta.samplePosition / sampleRate,
                                meta.getMessage() });
    }

    /** Called by the test harness between blocks to keep absolute time. */
    void advance (int numSamples, double sampleRate)
        { elapsed += numSamples / sampleRate; }

    int count (bool (*pred) (const juce::MidiMessage&)) const
    {
        int n = 0;
        for (const auto& e : events) if (pred (e.message)) ++n;
        return n;
    }
    void clear() { events.clear(); elapsed = 0.0; }
};

static bool isClock (const juce::MidiMessage& m) { return m.isMidiClock(); }
static bool isStart (const juce::MidiMessage& m) { return m.isMidiStart(); }
static bool isStop  (const juce::MidiMessage& m) { return m.isMidiStop(); }
static bool isNoteOn (const juce::MidiMessage& m) { return m.isNoteOn(); }
static bool isNoteOff (const juce::MidiMessage& m) { return m.isNoteOff(); }

static int failures = 0, checks = 0;

static void check (bool ok, const juce::String& what)
{
    ++checks;
    if (ok) std::cout << "  PASS  " << what << "\n";
    else  { std::cout << "  FAIL  " << what << "\n"; ++failures; }
}

/** A flat DC sample, so the level in the output identifies which slot fired. */
static void loadFlat (SamplePool& pool, int slot, float value, int frames)
{
    pool.setSlot (slot, std::vector<float> ((size_t) frames, value),
                  "flat" + juce::String (slot));
}


/** Collects everything the engine offers a recorder, so the stems can be
    checked against the master they are supposed to add up to. */
struct CollectingTap : SequencerEngine::AudioTap
{
    std::vector<std::vector<float>> stems;   // one per bus channel
    std::vector<float> master;
    std::vector<float> input;
    int stemChannels { 0 };

    void captureBlock (const float* const* s, int numStemChannels,
                       const float* const* m, int masterChannels,
                       const float* const* in, int inputChannels,
                       int numSamples) override
    {
        stemChannels = numStemChannels;
        if ((int) stems.size() < numStemChannels) stems.resize ((size_t) numStemChannels);

        for (int ch = 0; ch < numStemChannels; ++ch)
            for (int i = 0; i < numSamples; ++i)
                stems[(size_t) ch].push_back (s[ch][i]);

        if (masterChannels > 0 && m[0] != nullptr)
            for (int i = 0; i < numSamples; ++i) master.push_back (m[0][i]);

        if (inputChannels > 0 && in != nullptr && in[0] != nullptr)
            for (int i = 0; i < numSamples; ++i) input.push_back (in[0][i]);
    }
};

/** Renders `numSamples` through the engine and returns the mono output. */
static std::vector<float> render (SequencerEngine& engine, int numSamples,
                                  int blockSize = 512, CapturingSink* sink = nullptr)
{
    std::vector<float> out;
    out.reserve ((size_t) numSamples);

    std::vector<float> left ((size_t) blockSize), right ((size_t) blockSize);
    float* channels[2] = { left.data(), right.data() };
    juce::AudioIODeviceCallbackContext ctx;

    int done = 0;
    while (done < numSamples)
    {
        const int n = juce::jmin (blockSize, numSamples - done);
        engine.audioDeviceIOCallbackWithContext (nullptr, 0, channels, 2, n, ctx);
        for (int i = 0; i < n; ++i) out.push_back (left[(size_t) i]);
        if (sink != nullptr) sink->advance (n, 48000.0);
        done += n;
    }
    return out;
}

static float peakBetween (const std::vector<float>& x, int from, int to)
{
    float p = 0.0f;
    for (int i = juce::jmax (0, from); i < juce::jmin ((int) x.size(), to); ++i)
        p = juce::jmax (p, std::abs (x[(size_t) i]));
    return p;
}

/** First index at or after `from` where the signal rises above `threshold`. */
static int firstOnset (const std::vector<float>& x, float threshold, int from = 0)
{
    for (int i = from; i < (int) x.size(); ++i)
        if (std::abs (x[(size_t) i]) > threshold) return i;
    return -1;
}

int main()
{
    // 120 BPM sixteenths at 48 kHz = 6000 samples per step.
    constexpr int stepSamples = 6000;

    // --- slot numbering ------------------------------------------------------
    {
        // A sample slot value is a direct index with 0 meaning "off", so
        // usable slots are 1 to 127. Getting this wrong would play the sample
        // next door to the one the pattern asks for.
        SamplePool pool;
        check (! SamplePool::isUsableSlot (0), "slot 0 is the 'off' entry");
        check (SamplePool::isUsableSlot (1) && SamplePool::isUsableSlot (127),
               "slots 1 to 127 are usable");
        check (! SamplePool::isUsableSlot (128), "there is no slot 128");

        loadFlat (pool, 1, 0.5f, 100);
        check (pool.audioForSlot (1) != nullptr, "slot 1 holds what was put there");
        check (pool.audioForSlot (0) == nullptr, "slot 0 never holds audio");
        check (pool.audioForSlot (2) == nullptr, "and nothing leaked into slot 2");
        check (pool.numLoaded() == 1, "one slot reports as loaded");

        pool.setSlot (0, std::vector<float> (100, 1.0f), "nope");
        check (pool.audioForSlot (0) == nullptr && pool.numLoaded() == 1,
               "writing to slot 0 is refused");

        check (pool.firstFreeSlot() == 2, "the first free slot skips what is used");
    }

    // --- silence when nothing is loaded -------------------------------------
    {
        SamplePool pool;
        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);
        engine.setGain (1.0f);

        auto pk = dtk::blankPatternKit (9);
        dtk::PatternEditor ed (pk);
        ed.setTrig (0, 0, true);
        engine.updateFromPattern (pk);
        engine.start();

        const auto out = render (engine, stepSamples * 4);
        check (peakBetween (out, 0, (int) out.size()) == 0.0f,
               "an empty pool plays silence rather than crashing");
    }

    // --- a trig fires the track's kit sample --------------------------------
    {
        SamplePool pool;
        loadFlat (pool, 5, 0.5f, 2000);

        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);
        engine.setGain (1.0f);

        auto pk = dtk::blankPatternKit (9);
        pk.kit.sounds[0].sampleSlot = 5;
        dtk::PatternEditor ed (pk);
        ed.setLength (16);
        ed.setTrig (0, 0, true);
        ed.setVelocity (0, 0, 127);
        engine.updateFromPattern (pk);
        engine.start();

        const auto out = render (engine, stepSamples * 2);
        check (std::abs (peakBetween (out, 0, 1000) - 0.5f) < 0.01f,
               "a trig plays the track's kit sample at full velocity");
        check (peakBetween (out, 3000, stepSamples) == 0.0f,
               "and stops when the sample runs out");
    }

    // --- step timing --------------------------------------------------------
    {
        SamplePool pool;
        loadFlat (pool, 5, 0.5f, 1000);

        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);
        engine.setGain (1.0f);

        auto pk = dtk::blankPatternKit (9);
        pk.kit.sounds[0].sampleSlot = 5;
        dtk::PatternEditor ed (pk);
        ed.setLength (16);
        ed.setTempo (120.0);
        for (int s : { 0, 4, 8, 12 })
        {
            ed.setTrig (0, s, true);
            ed.setVelocity (0, s, 127);
        }
        engine.updateFromPattern (pk);
        engine.start();

        const auto out = render (engine, stepSamples * 16);

        bool timingOk = true;
        for (int beat = 0; beat < 4; ++beat)
        {
            const int expected = beat * 4 * stepSamples;
            const int onset = firstOnset (out, 0.1f, expected - 2);
            if (onset < 0 || std::abs (onset - expected) > 2) timingOk = false;
        }
        check (timingOk, "four-on-the-floor lands within 2 samples of each beat");

        // Using an odd block size must not shift the grid.
        SequencerEngine e2 (pool, rack);
        e2.audioDeviceAboutToStart (nullptr);
        e2.setGain (1.0f);
        e2.updateFromPattern (pk);
        e2.start();
        const auto odd = render (e2, stepSamples * 8, 337);
        check (std::abs (firstOnset (odd, 0.1f, 4 * stepSamples - 2)
                         - 4 * stepSamples) <= 2,
               "timing is independent of the audio block size");
    }

    // --- velocity, transposition, gating ------------------------------------
    {
        SamplePool pool;
        loadFlat (pool, 5, 1.0f, 48000);

        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);
        engine.setGain (1.0f);

        auto pk = dtk::blankPatternKit (9);
        pk.kit.sounds[0].sampleSlot = 5;
        dtk::PatternEditor ed (pk);
        ed.setLength (16);
        ed.setTrig (0, 0, true);
        ed.setVelocity (0, 0, 64);
        engine.updateFromPattern (pk);
        engine.start();

        const auto out = render (engine, 2000);
        check (std::abs (peakBetween (out, 0, 1000) - 64.0f / 127.0f) < 0.01f,
               "velocity scales the output level");
    }

    {
        // A one-second sample at note 72 is an octave up, so it should run out
        // in half the time.
        SamplePool pool;
        loadFlat (pool, 5, 0.5f, 48000);

        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);
        engine.setGain (1.0f);

        auto pk = dtk::blankPatternKit (9);
        pk.kit.sounds[0].sampleSlot = 5;
        dtk::PatternEditor ed (pk);
        ed.setLength (64);
        ed.setTrig (0, 0, true);
        ed.setNote (0, 0, 72);
        engine.updateFromPattern (pk);
        engine.start();

        const auto out = render (engine, 48000);
        check (peakBetween (out, 23000, 23500) > 0.1f
               && peakBetween (out, 25000, 48000) == 0.0f,
               "note 72 plays an octave up, finishing in half the time");
    }

    {
        // LEN gates the voice: 2 steps of a much longer sample.
        SamplePool pool;
        loadFlat (pool, 5, 0.5f, 48000);

        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);
        engine.setGain (1.0f);

        auto pk = dtk::blankPatternKit (9);
        pk.kit.sounds[0].sampleSlot = 5;
        dtk::PatternEditor ed (pk);
        ed.setLength (64);
        ed.setTrig (0, 0, true);
        ed.setStepLength (0, 0, 2);
        engine.updateFromPattern (pk);
        engine.start();

        const auto out = render (engine, stepSamples * 4);
        check (peakBetween (out, 0, stepSamples) > 0.1f
               && peakBetween (out, 2 * stepSamples + 200, 3 * stepSamples) == 0.0f,
               "a length lock gates the voice after that many steps");
    }

    // --- the sample sequencer: a p-lock overrides the kit sample -------------
    {
        SamplePool pool;
        loadFlat (pool, 5, 0.25f, 1000);    // the track's kit sample
        loadFlat (pool, 9, 0.75f, 1000);    // the locked sample

        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);
        engine.setGain (1.0f);

        auto pk = dtk::blankPatternKit (9);
        pk.kit.sounds[0].sampleSlot = 5;
        dtk::PatternEditor ed (pk);
        ed.setLength (16);
        ed.setTempo (120.0);
        for (int s : { 0, 4 }) { ed.setTrig (0, s, true); ed.setVelocity (0, s, 127); }
        ed.setSampleLock (0, 4, 9);          // step 4 fires slot 9 instead
        engine.updateFromPattern (pk);
        engine.start();

        const auto out = render (engine, stepSamples * 8);
        const float first = peakBetween (out, 0, 900);
        const float second = peakBetween (out, 4 * stepSamples, 4 * stepSamples + 900);

        check (std::abs (first - 0.25f) < 0.01f,
               "an unlocked step plays the track's kit sample");
        check (std::abs (second - 0.75f) < 0.01f,
               "a sample-locked step plays the locked slot instead");
    }

    // --- looping and one-shot -----------------------------------------------
    {
        SamplePool pool;
        loadFlat (pool, 5, 0.5f, 500);

        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);
        engine.setGain (1.0f);

        auto pk = dtk::blankPatternKit (9);
        pk.kit.sounds[0].sampleSlot = 5;
        dtk::PatternEditor ed (pk);
        ed.setLength (4);                    // a very short pattern
        ed.setTempo (120.0);
        ed.setTrig (0, 0, true);
        ed.setVelocity (0, 0, 127);
        engine.updateFromPattern (pk);

        engine.setLooping (true);
        engine.start();
        auto out = render (engine, stepSamples * 12);
        check (firstOnset (out, 0.1f, 4 * stepSamples - 2) > 0
               && firstOnset (out, 0.1f, 8 * stepSamples - 2) > 0,
               "a looping pattern retriggers every cycle");
        check (engine.isPlaying(), "and keeps playing");

        engine.stop();
        engine.setLooping (false);
        engine.start();
        out = render (engine, stepSamples * 12);
        check (! engine.isPlaying(), "a non-looping pattern stops at the end");
        check (peakBetween (out, 5 * stepSamples, 12 * stepSamples) == 0.0f,
               "and makes no sound past the pattern length");
    }

    // --- MIDI tracks have no samples ----------------------------------------
    {
        SamplePool pool;
        loadFlat (pool, 5, 0.5f, 1000);

        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);
        engine.setGain (1.0f);

        auto pk = dtk::blankPatternKit (9);
        dtk::PatternEditor ed (pk);
        ed.setLength (16);
        ed.setTrig (9, 0, true);             // a MIDI track
        engine.updateFromPattern (pk);
        engine.start();

        const auto out = render (engine, stepSamples * 2);
        check (peakBetween (out, 0, (int) out.size()) == 0.0f,
               "a trig on a MIDI track produces no audio");
    }

    // --- a track pointed at slot 0 is off ------------------------------------
    {
        SamplePool pool;
        loadFlat (pool, 1, 0.5f, 1000);

        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);
        engine.setGain (1.0f);

        auto pk = dtk::blankPatternKit (9);
        pk.kit.sounds[0].sampleSlot = 0;     // "off" on the instrument
        dtk::PatternEditor ed (pk);
        ed.setLength (16);
        ed.setTrig (0, 0, true);
        engine.updateFromPattern (pk);
        engine.start();

        const auto out = render (engine, stepSamples * 2);
        check (peakBetween (out, 0, (int) out.size()) == 0.0f,
               "a track whose sample slot is 0 makes no sound");
    }

    // --- auditioning a slot --------------------------------------------------
    {
        SamplePool pool;
        loadFlat (pool, 7, 0.6f, 2000);

        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);
        engine.setGain (1.0f);

        engine.triggerAudition (7);
        const auto out = render (engine, 4000);
        check (std::abs (peakBetween (out, 0, 1500) - 0.6f) < 0.01f,
               "auditioning plays a slot without the transport running");
        check (! engine.isPlaying(), "and does not start the sequencer");
    }

    // --- editing while playing -----------------------------------------------
    {
        SamplePool pool;
        loadFlat (pool, 5, 0.5f, 1000);

        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);
        engine.setGain (1.0f);

        auto pk = dtk::blankPatternKit (9);
        pk.kit.sounds[0].sampleSlot = 5;
        dtk::PatternEditor ed (pk);
        ed.setLength (16);
        ed.setTrig (0, 0, true);
        engine.updateFromPattern (pk);
        engine.start();

        render (engine, 1000);

        // Publish new snapshots repeatedly, as the UI does while editing.
        for (int i = 0; i < 20; ++i)
        {
            ed.setTrig (0, (i % 15) + 1, true);
            engine.updateFromPattern (pk);
            render (engine, 700);
        }
        check (engine.isPlaying(), "editing while playing does not stop or crash it");
    }

    // --- remote control: clock, transport and notes --------------------------
    {
        SamplePool pool;
        PluginRack rack;
        SequencerEngine engine (pool, rack);
        CapturingSink sink;
        engine.setMidiSink (&sink);
        engine.audioDeviceAboutToStart (nullptr);

        SequencerEngine::RemoteConfig cfg;
        cfg.enabled = true;
        cfg.firstTrackChannel = 1;
        engine.setRemoteConfig (cfg);

        auto pk = dtk::blankPatternKit (9);
        dtk::PatternEditor ed (pk);
        ed.setLength (16);
        ed.setTempo (120.0);
        ed.setTrig (0, 0, true);
        ed.setNote (0, 0, 48);
        ed.setVelocity (0, 0, 100);
        ed.setTrig (2, 4, true);             // a different track
        engine.updateFromPattern (pk);

        engine.start();
        // Just short of a full bar: landing exactly on the loop point would
        // wrap and fire step 0 a second time, which is correct behaviour but
        // makes the counts below ambiguous.
        render (engine, stepSamples * 16 - 200, 512, &sink);

        check (sink.count (isStart) == 1, "starting sends exactly one MIDI start");

        // One bar of sixteenths is 4 quarter notes, so 96 clocks at 24 ppqn.
        const int clocks = sink.count (isClock);
        check (clocks == 96,
               "one bar produces exactly 96 MIDI clocks (24 ppqn), got "
                   + juce::String (clocks));

        // Clock spacing should be even: 120 BPM / 24 ppqn = 20.833 ms.
        double worstJitter = 0.0;
        double previous = -1.0;
        for (const auto& e : sink.events)
        {
            if (! e.message.isMidiClock()) continue;
            if (previous >= 0.0)
                worstJitter = juce::jmax (worstJitter,
                                          std::abs ((e.seconds - previous) - 0.0208333));
            previous = e.seconds;
        }
        check (worstJitter < 0.0005,
               "clock spacing is even to under half a millisecond");

        check (sink.count (isNoteOn) == 2, "each trig sends one note on");

        // The note must carry the step's pitch and velocity on the track's channel.
        bool noteOk = false, channelOk = false;
        for (const auto& e : sink.events)
        {
            if (! e.message.isNoteOn()) continue;
            if (e.message.getNoteNumber() == 48 && e.message.getVelocity() == 100
                && e.message.getChannel() == 1)
                noteOk = true;
            if (e.message.getNoteNumber() == 60 && e.message.getChannel() == 3)
                channelOk = true;
        }
        check (noteOk, "a note carries the step's pitch and velocity");
        check (channelOk, "track 3 sends on channel 3 with the track default note");

        check (sink.count (isNoteOff) >= 2, "every note is released");

        // An instrument that comes in the middle starts with the next pass.
        cfg.enabled = false;
        engine.setRemoteConfig (cfg);
        sink.clear();
        render (engine, stepSamples * 4, 512, &sink);
        check (sink.events.empty(), "switched off, nothing goes out");
        cfg.enabled = true;
        engine.setRemoteConfig (cfg);
        render (engine, stepSamples * 2, 512, &sink);
        check (sink.count (isStart) == 0 && sink.count (isClock) > 0, "switched on in the middle it gets the clock first");
        render (engine, stepSamples * 16, 512, &sink);
        bool together = false;
        double started = -1.0;
        for (const auto& e : sink.events)
        {
            if (e.message.isMidiStart()) started = e.seconds;
            if (e.message.isNoteOn() && e.message.getChannel() == 1) together = started >= 0.0 && std::abs (e.seconds - started) < 0.0001;
        }
        check (sink.count (isStart) == 1 && together, "and its start with the first step");

        // The tempo is there before anything plays.
        engine.stop();
        render (engine, 512, 512, &sink);
        sink.clear();
        render (engine, 48000, 512, &sink);
        check (sink.events.empty(), "no clock while it is stopped");
        cfg.clockWhenStopped = true;
        engine.setRemoteConfig (cfg);
        render (engine, 48000, 512, &sink);
        check (std::abs (sink.count (isClock) - 48) <= 1 && sink.count (isStart) == 0, "unless that is wanted: 48 a second at 120");
        sink.clear();
        engine.start();
        render (engine, stepSamples * 16 - 200, 512, &sink);
        check (sink.count (isStart) == 1 && std::abs (sink.count (isClock) - 96) <= 1, "and a start as ever");
        cfg.clockWhenStopped = false;
        engine.setRemoteConfig (cfg);
        engine.stop();
        render (engine, 512, 512, &sink);
        sink.clear();

        sink.clear();
        engine.stop();
        render (engine, 2048, 512, &sink);
        check (sink.count (isStop) == 1, "stopping sends one MIDI stop");
    }

    // --- remote off means silence on the wire --------------------------------
    {
        SamplePool pool;
        PluginRack rack;
        SequencerEngine engine (pool, rack);
        CapturingSink sink;
        engine.setMidiSink (&sink);
        engine.audioDeviceAboutToStart (nullptr);
        engine.setRemoteConfig (SequencerEngine::RemoteConfig {});   // disabled

        auto pk = dtk::blankPatternKit (9);
        dtk::PatternEditor ed (pk);
        ed.setLength (16);
        ed.setTrig (0, 0, true);
        engine.updateFromPattern (pk);
        engine.start();
        render (engine, stepSamples * 4, 512, &sink);

        check (sink.events.empty(),
               "with remote disabled the editor sends no MIDI at all");
    }

    // --- the channel base shifts every track ---------------------------------
    {
        SamplePool pool;
        PluginRack rack;
        SequencerEngine engine (pool, rack);
        CapturingSink sink;
        engine.setMidiSink (&sink);
        engine.audioDeviceAboutToStart (nullptr);

        SequencerEngine::RemoteConfig cfg;
        cfg.enabled = true;
        cfg.sendClock = false;
        cfg.firstTrackChannel = 9;
        engine.setRemoteConfig (cfg);

        auto pk = dtk::blankPatternKit (9);
        dtk::PatternEditor ed (pk);
        ed.setLength (16);
        ed.setTrig (0, 0, true);
        ed.setTrig (7, 0, true);            // track 8 -> channel 16
        engine.updateFromPattern (pk);
        engine.start();
        render (engine, stepSamples * 2, 512, &sink);

        bool ch9 = false, ch16 = false;
        for (const auto& e : sink.events)
        {
            if (! e.message.isNoteOn()) continue;
            if (e.message.getChannel() == 9)  ch9 = true;
            if (e.message.getChannel() == 16) ch16 = true;
        }
        check (ch9 && ch16, "the channel base shifts every track together");
        check (sink.count (isClock) == 0, "clock can be turned off independently");
    }

    // --- a retrig releases the previous note ---------------------------------
    {
        SamplePool pool;
        PluginRack rack;
        SequencerEngine engine (pool, rack);
        CapturingSink sink;
        engine.setMidiSink (&sink);
        engine.audioDeviceAboutToStart (nullptr);

        SequencerEngine::RemoteConfig cfg;
        cfg.enabled = true;
        cfg.sendClock = false;
        engine.setRemoteConfig (cfg);

        auto pk = dtk::blankPatternKit (9);
        dtk::PatternEditor ed (pk);
        ed.setLength (16);
        for (int s = 0; s < 8; ++s)
        {
            ed.setTrig (0, s, true);
            ed.setStepLength (0, s, 8);     // gates deliberately longer than a step
        }
        engine.updateFromPattern (pk);
        engine.start();
        render (engine, stepSamples * 10, 512, &sink);

        // Track monophony means offs must keep pace with ons, or the
        // instrument is left holding notes down.
        const int ons = sink.count (isNoteOn), offs = sink.count (isNoteOff);
        check (ons == 8 && offs >= 7,
               "overlapping trigs on one track still release: " + juce::String (ons)
                   + " on, " + juce::String (offs) + " off");
    }

    // --- stopping releases everything ----------------------------------------
    {
        SamplePool pool;
        PluginRack rack;
        SequencerEngine engine (pool, rack);
        CapturingSink sink;
        engine.setMidiSink (&sink);
        engine.audioDeviceAboutToStart (nullptr);

        SequencerEngine::RemoteConfig cfg;
        cfg.enabled = true;
        cfg.sendClock = false;
        engine.setRemoteConfig (cfg);

        auto pk = dtk::blankPatternKit (9);
        dtk::PatternEditor ed (pk);
        ed.setLength (16);
        ed.setTrig (0, 0, true);
        ed.setStepLength (0, 0, 60);        // a very long gate
        engine.updateFromPattern (pk);
        engine.start();
        render (engine, stepSamples, 512, &sink);

        const int beforeStop = sink.count (isNoteOff);
        engine.stop();
        render (engine, 1024, 512, &sink);

        check (sink.count (isNoteOff) > beforeStop,
               "stopping releases notes still held, leaving no stuck note");
    }

    // --- remote only, with local audio off -----------------------------------
    {
        SamplePool pool;
        loadFlat (pool, 5, 0.5f, 2000);

        PluginRack rack;
        SequencerEngine engine (pool, rack);
        CapturingSink sink;
        engine.setMidiSink (&sink);
        engine.audioDeviceAboutToStart (nullptr);
        engine.setGain (1.0f);

        SequencerEngine::RemoteConfig cfg;
        cfg.enabled = true;
        cfg.sendClock = false;
        engine.setRemoteConfig (cfg);
        engine.setLocalAudioEnabled (false);

        auto pk = dtk::blankPatternKit (9);
        pk.kit.sounds[0].sampleSlot = 5;
        dtk::PatternEditor ed (pk);
        ed.setLength (16);
        ed.setTrig (0, 0, true);
        engine.updateFromPattern (pk);
        engine.start();

        const auto out = render (engine, stepSamples, 512, &sink);
        check (peakBetween (out, 0, (int) out.size()) == 0.0f,
               "local audio off makes no sound locally");
        check (sink.count (isNoteOn) == 1, "but the trig still goes to the instrument");
    }

    // --- a trig with no local sample still drives the instrument -------------
    {
        SamplePool pool;                     // deliberately empty
        PluginRack rack;
        SequencerEngine engine (pool, rack);
        CapturingSink sink;
        engine.setMidiSink (&sink);
        engine.audioDeviceAboutToStart (nullptr);

        SequencerEngine::RemoteConfig cfg;
        cfg.enabled = true;
        cfg.sendClock = false;
        engine.setRemoteConfig (cfg);

        auto pk = dtk::blankPatternKit (9);
        dtk::PatternEditor ed (pk);
        ed.setLength (16);
        ed.setTrig (0, 0, true);
        engine.updateFromPattern (pk);
        engine.start();
        render (engine, stepSamples, 512, &sink);

        check (sink.count (isNoteOn) == 1,
               "an empty local pool does not stop the instrument being played");
    }

    // --- MIDI tracks drive the plugin rack -----------------------------------
    {
        SamplePool pool;
        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);

        auto pk = dtk::blankPatternKit (9);
        dtk::PatternEditor ed (pk);
        ed.setLength (16);
        ed.setTempo (120.0);
        ed.setTrig (8, 0, true);            // M1
        ed.setNote (8, 0, 64);
        ed.setVelocity (8, 0, 90);
        ed.setTrig (10, 0, true);           // M3
        ed.setNote (10, 0, 55);
        engine.updateFromPattern (pk);
        engine.start();

        // One block only, so the queued MIDI is still the first step's.
        render (engine, 256);

        int m1Notes = 0, m3Notes = 0, otherSlots = 0;
        int m1Note = -1, m1Vel = -1, m3Note = -1;
        for (int slot = 0; slot < PluginRack::numSlots; ++slot)
        {
            for (const auto meta : rack.pendingMidi (slot))
            {
                const auto m = meta.getMessage();
                if (! m.isNoteOn()) continue;
                if (slot == 0) { ++m1Notes; m1Note = m.getNoteNumber(); m1Vel = m.getVelocity(); }
                else if (slot == 2) { ++m3Notes; m3Note = m.getNoteNumber(); }
                else ++otherSlots;
            }
        }

        check (m1Notes == 1 && m3Notes == 1,
               "a trig on a MIDI track reaches that track's instrument slot");
        check (otherSlots == 0, "and no other slot receives it");
        check (m1Note == 64 && m1Vel == 90,
               "the note carries the step's pitch and velocity");
        check (m3Note == 55, "MIDI track 3 maps to rack slot 3");
    }

    // --- audio tracks must not leak into the rack ----------------------------
    {
        SamplePool pool;
        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);

        auto pk = dtk::blankPatternKit (9);
        dtk::PatternEditor ed (pk);
        ed.setLength (16);
        for (int t = 0; t < 8; ++t) ed.setTrig (t, 0, true);
        engine.updateFromPattern (pk);
        engine.start();
        render (engine, 256);

        int total = 0;
        for (int slot = 0; slot < PluginRack::numSlots; ++slot)
            for (const auto meta : rack.pendingMidi (slot))
                if (meta.getMessage().isNoteOn()) ++total;

        check (total == 0, "audio-track trigs never reach the plugin rack");
    }

    // --- plugin notes are released ------------------------------------------
    {
        SamplePool pool;
        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);

        auto pk = dtk::blankPatternKit (9);
        dtk::PatternEditor ed (pk);
        ed.setLength (16);
        ed.setTempo (120.0);
        ed.setTrig (8, 0, true);
        engine.updateFromPattern (pk);
        engine.start();

        // Step through a whole step in small blocks, counting note-offs; the
        // gate is one step when no length lock is set.
        int offs = 0;
        for (int i = 0; i < 20; ++i)
        {
            render (engine, 512);
            for (const auto meta : rack.pendingMidi (0))
                if (meta.getMessage().isNoteOff()) ++offs;
        }
        check (offs >= 1, "a plugin note is released when its gate ends");
    }

    // --- an empty rack is harmless -------------------------------------------
    {
        SamplePool pool;
        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);
        engine.setGain (1.0f);

        auto pk = dtk::blankPatternKit (9);
        dtk::PatternEditor ed (pk);
        ed.setLength (16);
        for (int t = 8; t < 16; ++t) ed.setTrig (t, 0, true);
        engine.updateFromPattern (pk);
        engine.start();

        const auto out = render (engine, stepSamples * 4);
        check (peakBetween (out, 0, (int) out.size()) == 0.0f,
               "MIDI trigs with no instrument loaded stay silent and do not crash");
    }

    // --- live MIDI in from the Digitakt drives the instruments ---------------
    {
        SamplePool pool;
        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);
        engine.setExternalMidiInput (true, 9);      // M1 on channel 9

        // Timestamps are what MidiMessageCollector schedules against.
        const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
        auto stamped = [&] (juce::MidiMessage m) { m.setTimeStamp (now); return m; };

        engine.handleExternalMidi (stamped (juce::MidiMessage::noteOn (9, 60, (juce::uint8) 100)));
        engine.handleExternalMidi (stamped (juce::MidiMessage::noteOn (11, 67, (juce::uint8) 80)));
        engine.handleExternalMidi (stamped (juce::MidiMessage::controllerEvent (9, 74, 99)));
        engine.handleExternalMidi (stamped (juce::MidiMessage::noteOn (1, 40, (juce::uint8) 100)));

        render (engine, 2048);

        check (engine.externalMessagesRouted (0) == 2,
               "channel 9 reaches M1's slot, notes and CC alike");
        check (engine.externalMessagesRouted (2) == 1,
               "channel 11 reaches M3's slot");
        check (engine.externalMessagesRouted (1) == 0, "and nothing else does");

        // Channel 1 is an audio track on the Digitakt, outside the M1-M8 range.
        int outOfRange = 0;
        for (int s2 = 0; s2 < PluginRack::numSlots; ++s2)
            outOfRange += engine.externalMessagesRouted (s2);
        check (outOfRange == 3, "a channel below the base is ignored, not wrapped");
    }

    {
        SamplePool pool;
        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);
        engine.setExternalMidiInput (false, 9);

        const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
        auto m = juce::MidiMessage::noteOn (9, 60, (juce::uint8) 100);
        m.setTimeStamp (now);
        engine.handleExternalMidi (m);
        render (engine, 2048);

        check (engine.externalMessagesRouted (0) == 0,
               "with live input off, nothing is routed");
    }

    {
        // The channel base is configurable because the Digitakt's MIDI track
        // channels are set per track on the machine.
        SamplePool pool;
        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);
        engine.setExternalMidiInput (true, 1);

        const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
        auto m = juce::MidiMessage::noteOn (8, 60, (juce::uint8) 100);
        m.setTimeStamp (now);
        engine.handleExternalMidi (m);
        render (engine, 2048);

        check (engine.externalMessagesRouted (7) == 1,
               "with base channel 1, channel 8 lands on M8");
    }

    // --- plugin and sample audio are independently mutable -------------------
    {
        SamplePool pool;
        loadFlat (pool, 5, 0.5f, 4000);
        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);
        engine.setGain (1.0f);

        auto pk = dtk::blankPatternKit (9);
        pk.kit.sounds[0].sampleSlot = 5;
        dtk::PatternEditor ed (pk);
        ed.setLength (16);
        ed.setTrig (0, 0, true);
        engine.updateFromPattern (pk);

        // Muting only the plugins must leave the sample tracks audible - the
        // resampling workflow needs the opposite too.
        engine.setPluginAudioEnabled (false);
        engine.setLocalAudioEnabled (true);
        engine.start();
        auto out = render (engine, 2000);
        check (peakBetween (out, 0, 1000) > 0.1f,
               "muting the instruments leaves the sample tracks audible");

        engine.stop();
        engine.setLocalAudioEnabled (false);
        engine.start();
        out = render (engine, 2000);
        check (peakBetween (out, 0, (int) out.size()) == 0.0f,
               "muting the sample tracks silences them for a clean resample");
    }

    // --- groove: swing actually moves the hit -------------------------------
    {
        SamplePool pool;
        loadFlat (pool, 5, 0.5f, 1000);
        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);
        engine.setGain (1.0f);

        auto pk = dtk::blankPatternKit (9);
        pk.kit.sounds[0].sampleSlot = 5;
        dtk::PatternEditor ed (pk);
        ed.setLength (16);
        ed.setTempo (120.0);
        ed.setTrig (0, 0, true);      // even step: never swung
        ed.setTrig (0, 1, true);      // odd step: swung
        ed.setVelocity (0, 0, 127);
        ed.setVelocity (0, 1, 127);

        // Straight first, as a reference.
        engine.updateFromPattern (pk, dtk::Groove {});
        engine.start();
        auto straight = render (engine, stepSamples * 4);
        const int straightOdd = firstOnset (straight, 0.1f, stepSamples - 2);
        engine.stop();
        render (engine, 512);

        // Now the same pattern at maximum swing.
        dtk::Groove g;
        g.swing = 75.0;
        engine.updateFromPattern (pk, g);
        engine.start();
        auto swung = render (engine, stepSamples * 4);
        const int swungEven = firstOnset (swung, 0.1f, 0);
        const int swungOdd = firstOnset (swung, 0.1f, stepSamples - 2);

        check (std::abs (straightOdd - stepSamples) <= 2,
               "without swing the odd step lands on the grid");
        check (swungEven <= 2, "swing leaves the downbeat exactly where it was");

        // 75% swing = half a step late. stepSamples/2 = 3000.
        const int expected = stepSamples + stepSamples / 2;
        check (std::abs (swungOdd - expected) <= 64,
               "the swung step lands half a step late (" + juce::String (swungOdd)
                   + " vs " + juce::String (expected) + ")");
    }

    // --- groove is sample-accurate regardless of buffer size -----------------
    {
        SamplePool pool;
        loadFlat (pool, 5, 0.5f, 1000);
        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);
        engine.setGain (1.0f);

        auto pk = dtk::blankPatternKit (9);
        pk.kit.sounds[0].sampleSlot = 5;
        dtk::PatternEditor ed (pk);
        ed.setLength (16);
        ed.setTempo (120.0);
        ed.setTrig (0, 1, true);
        ed.setVelocity (0, 1, 127);

        dtk::Groove g;
        g.swing = 75.0;

        engine.updateFromPattern (pk, g);
        engine.start();
        const auto small = render (engine, stepSamples * 3, 64);
        const int a = firstOnset (small, 0.1f, stepSamples - 2);
        engine.stop();
        render (engine, 512);

        engine.updateFromPattern (pk, g);
        engine.start();
        const auto odd = render (engine, stepSamples * 3, 337);
        const int b = firstOnset (odd, 0.1f, stepSamples - 2);

        check (std::abs (a - b) <= 2,
               "a swung hit lands in the same place at 64 and 337 sample blocks");
    }

    // --- a per-track shift moves only that track -----------------------------
    {
        SamplePool pool;
        loadFlat (pool, 5, 0.5f, 600);
        loadFlat (pool, 6, 0.5f, 600);
        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);
        engine.setGain (1.0f);

        auto pk = dtk::blankPatternKit (9);
        pk.kit.sounds[0].sampleSlot = 5;
        pk.kit.sounds[1].sampleSlot = 6;
        dtk::PatternEditor ed (pk);
        ed.setLength (16);
        ed.setTempo (120.0);
        ed.setTrig (0, 0, true);
        ed.setVelocity (0, 0, 127);

        dtk::Groove g;
        g.tracks[0].timingShiftMs = 20.0;      // 20 ms at 48 kHz = 960 samples

        engine.updateFromPattern (pk, g);
        engine.start();
        const auto out = render (engine, stepSamples * 2);
        const int onset = firstOnset (out, 0.1f, 0);

        check (std::abs (onset - 960) <= 64,
               "a 20 ms track shift delays the hit by about 960 samples, got "
                   + juce::String (onset));
    }

    // --- probability ---------------------------------------------------------
    {
        SamplePool pool;
        loadFlat (pool, 5, 0.5f, 1000);
        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);
        engine.setGain (1.0f);

        auto pk = dtk::blankPatternKit (9);
        pk.kit.sounds[0].sampleSlot = 5;
        dtk::PatternEditor ed (pk);
        ed.setLength (16);
        ed.setTempo (120.0);
        ed.setTrig (0, 0, true);
        ed.setVelocity (0, 0, 127);

        dtk::Groove g;
        g.tracks[0].setProbability (0, 0.0);

        engine.updateFromPattern (pk, g);
        engine.start();
        const auto out = render (engine, stepSamples * 2);

        check (peakBetween (out, 0, (int) out.size()) == 0.0f,
               "a step at probability 0 never sounds");
    }

    {
        SamplePool pool;
        loadFlat (pool, 5, 0.5f, 1000);
        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);
        engine.setGain (1.0f);

        auto pk = dtk::blankPatternKit (9);
        pk.kit.sounds[0].sampleSlot = 5;
        dtk::PatternEditor ed (pk);
        ed.setLength (16);
        ed.setTempo (120.0);
        ed.setTrig (0, 0, true);
        ed.setVelocity (0, 0, 127);

        dtk::Groove g;
        g.tracks[0].setProbability (0, 1.0);

        engine.updateFromPattern (pk, g);
        engine.start();
        const auto out = render (engine, stepSamples * 2);

        check (peakBetween (out, 0, 1000) > 0.1f,
               "a step at probability 1 always sounds");
    }

    // --- groove also shapes what goes out over MIDI --------------------------
    {
        SamplePool pool;
        PluginRack rack;
        SequencerEngine engine (pool, rack);
        CapturingSink sink;
        engine.setMidiSink (&sink);
        engine.audioDeviceAboutToStart (nullptr);

        SequencerEngine::RemoteConfig cfg;
        cfg.enabled = true;
        cfg.sendClock = false;
        engine.setRemoteConfig (cfg);

        auto pk = dtk::blankPatternKit (9);
        dtk::PatternEditor ed (pk);
        ed.setLength (16);
        ed.setTempo (120.0);
        ed.setTrig (0, 1, true);

        dtk::Groove g;
        g.swing = 75.0;
        engine.updateFromPattern (pk, g);
        engine.start();
        render (engine, stepSamples * 3, 512, &sink);

        double noteAt = -1.0;
        for (const auto& e : sink.events)
            if (e.message.isNoteOn() && noteAt < 0.0) noteAt = e.seconds;

        // Step 1 at 120 BPM is 0.125 s; swung it should be ~0.1875 s.
        check (noteAt > 0.17 && noteAt < 0.21,
               "the note sent to the instrument is swung too, not just the "
               "local audio (" + juce::String (noteAt, 4) + " s)");
    }

    // --- recording taps -----------------------------------------------------
    {
        // The invariant the whole stem feature rests on: what the tracks
        // produce, added together, is the master. If that ever stops being
        // true the stems are a different mix from the one that was heard.
        SamplePool pool;
        loadFlat (pool, 5, 0.5f, 4000);
        loadFlat (pool, 6, 0.25f, 4000);

        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);
        engine.setGain (1.0f);

        auto pk = dtk::blankPatternKit (9);
        pk.kit.sounds[0].sampleSlot = 5;
        pk.kit.sounds[1].sampleSlot = 6;
        dtk::PatternEditor ed (pk);
        ed.setLength (16);
        ed.setTempo (120.0);
        ed.setTrig (0, 0, true);  ed.setVelocity (0, 0, 127);
        ed.setTrig (1, 0, true);  ed.setVelocity (1, 0, 127);
        ed.setTrig (0, 4, true);  ed.setVelocity (0, 4, 127);

        CollectingTap tap;
        engine.setAudioTap (&tap);
        engine.updateFromPattern (pk);
        engine.start();

        const auto out = render (engine, stepSamples * 8);
        engine.setAudioTap (nullptr);

        check (! tap.master.empty(), "the tap receives the master");
        check (tap.stemChannels == 2 * SequencerEngine::numTracks,
               "with two bus channels for every track");
        check (tap.master.size() == out.size(),
               "and one sample of it per sample rendered");

        double worst = 0.0;
        for (size_t i = 0; i < tap.master.size(); ++i)
        {
            double sum = 0.0;
            for (int t = 0; t < SequencerEngine::numTracks; ++t)
                sum += tap.stems[(size_t) (2 * t)][i];
            worst = juce::jmax (worst, std::abs (sum - (double) tap.master[i]));
        }
        check (worst < 1.0e-6, "and the stems add back up to it, sample for sample");

        // Each track's sound is on its own bus and nowhere else.
        float t0 = 0.0f, t1 = 0.0f, t2 = 0.0f;
        for (size_t i = 0; i < tap.master.size(); ++i)
        {
            t0 = juce::jmax (t0, std::abs (tap.stems[0][i]));
            t1 = juce::jmax (t1, std::abs (tap.stems[2][i]));
            t2 = juce::jmax (t2, std::abs (tap.stems[4][i]));
        }
        check (t0 > 0.4f && t0 < 0.6f, "track 1's own sample is on track 1's bus");
        check (t1 > 0.2f && t1 < 0.3f, "track 2's quieter one is on track 2's");
        check (t2 == 0.0f, "and a track that never fired stays silent");

        // Both channels of a bus carry the same thing for a sample voice,
        // which is exactly what those voices send to the master.
        bool paired = true;
        for (size_t i = 0; i < tap.master.size(); ++i)
            if (std::abs (tap.stems[0][i] - tap.stems[1][i]) > 1.0e-9f) paired = false;
        check (paired, "a sample voice fills both sides of its bus alike");
    }

    {
        // Arming a recorder must not change a single sample of what is heard.
        auto runOnce = [] (bool withTap)
        {
            SamplePool pool;
            loadFlat (pool, 5, 0.5f, 4000);

            PluginRack rack;
            SequencerEngine engine (pool, rack);
            engine.audioDeviceAboutToStart (nullptr);
            engine.setGain (1.0f);

            auto pk = dtk::blankPatternKit (9);
            pk.kit.sounds[0].sampleSlot = 5;
            dtk::PatternEditor ed (pk);
            ed.setLength (16);
            ed.setTempo (120.0);
            for (int st = 0; st < 16; st += 3)
                { ed.setTrig (0, st, true); ed.setVelocity (0, st, 100 + st); }

            CollectingTap tap;
            if (withTap) engine.setAudioTap (&tap);
            engine.updateFromPattern (pk);
            engine.start();
            auto out = render (engine, stepSamples * 16);
            engine.setAudioTap (nullptr);
            return out;
        };

        const auto plain = runOnce (false);
        const auto tapped = runOnce (true);

        check (plain.size() == tapped.size(), "the same length either way");

        bool identical = plain.size() == tapped.size();
        for (size_t i = 0; i < plain.size() && identical; ++i)
            if (plain[i] != tapped[i]) identical = false;
        check (identical,
               "and the master is bit-identical with a recorder attached");
    }

    {
        // An audition is you listening, not part of the arrangement: it
        // belongs in the master and in no stem.
        SamplePool pool;
        loadFlat (pool, 7, 0.4f, 8000);

        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);
        engine.setGain (1.0f);

        auto pk = dtk::blankPatternKit (9);
        engine.updateFromPattern (pk);

        CollectingTap tap;
        engine.setAudioTap (&tap);
        engine.triggerAudition (7, 60, 1.0f);
        render (engine, 4000);
        engine.setAudioTap (nullptr);

        float masterPeak = 0.0f, stemPeak = 0.0f;
        for (float v : tap.master) masterPeak = juce::jmax (masterPeak, std::abs (v));
        for (const auto& ch : tap.stems)
            for (float v : ch) stemPeak = juce::jmax (stemPeak, std::abs (v));

        check (masterPeak > 0.3f, "an audition is heard on the master");
        check (stemPeak == 0.0f, "but is recorded into no track's stem");
    }

    {
        // The device's input has to reach the tap, or there is nothing to
        // sample the instrument with.
        SamplePool pool;
        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);

        auto pk = dtk::blankPatternKit (9);
        engine.updateFromPattern (pk);

        CollectingTap tap;
        engine.setAudioTap (&tap);

        std::vector<float> inL (512, 0.3f), inR (512, 0.3f);
        const float* ins[2] = { inL.data(), inR.data() };
        std::vector<float> outL (512), outR (512);
        float* outs[2] = { outL.data(), outR.data() };
        juce::AudioIODeviceCallbackContext ctx;

        engine.audioDeviceIOCallbackWithContext (ins, 2, outs, 2, 512, ctx);
        engine.setAudioTap (nullptr);

        check (tap.input.size() == 512, "the input arrives at the tap");
        bool right = ! tap.input.empty();
        for (float v : tap.input) if (std::abs (v - 0.3f) > 1.0e-9f) right = false;
        check (right, "unchanged, so it can be sampled as it came in");
    }

    {
        // Steps 65-128 have to be heard, in time, and then loop to step 1.
        SamplePool pool;
        loadFlat (pool, 5, 0.5f, 200);
        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);
        engine.setGain (1.0f);

        auto pk = dtk::blankPatternKit (9);
        pk.kit.sounds[0].sampleSlot = 5;
        dtk::PatternEditor ed (pk);
        ed.setLength (128);
        ed.setTempo (120.0);
        for (int st : { 0, 64, 127 }) { ed.setTrig (0, st, true); ed.setVelocity (0, st, 127); }
        engine.updateFromPattern (pk);
        engine.start();
        const auto out = render (engine, stepSamples * 130);

        std::vector<int> onsets;
        for (size_t i = 0; i < out.size(); ++i)
            if (std::abs (out[i]) > 0.1f && (onsets.empty() || (int) i - onsets.back() > 1000))
                onsets.push_back ((int) i);

        const int want[] = { 0, 64, 127, 128 };
        bool right = onsets.size() == 4;
        for (size_t i = 0; i < onsets.size() && right; ++i)
            right = std::abs (onsets[i] - want[i] * (int) stepSamples) <= 2;
        check (right, "a 128-step pattern plays steps 1, 65 and 128, then loops");
    }

    {
        // Multirhythm: T1 follows the 16-step pattern, T2 loops every 12, T3
        // every 5. Each has one trig on its first step.
        SamplePool pool;
        for (int slot : { 5, 6, 7 }) loadFlat (pool, slot, 0.3f, 200);
        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);
        engine.setGain (1.0f);

        auto pk = dtk::blankPatternKit (9);
        dtk::PatternEditor ed (pk);
        ed.setLength (16);
        ed.setTempo (120.0);
        for (int t = 0; t < 3; ++t)
        {
            pk.kit.sounds[(size_t) t].sampleSlot = 5 + t;
            ed.setTrig (t, 0, true);
            ed.setVelocity (t, 0, 127);
        }
        dtk::Groove g;
        g.tracks[1].length = 12;
        g.tracks[2].length = 5;

        auto hits = [&] (int steps)
        {
            CollectingTap tap;
            engine.setAudioTap (&tap);
            render (engine, stepSamples * steps);
            engine.setAudioTap (nullptr);
            std::vector<std::vector<int>> out (3);
            for (int t = 0; t < 3; ++t)
                for (int s = 0; s < steps; ++s)
                {
                    const size_t at = (size_t) (s * (int) stepSamples + 100);
                    if (std::abs (tap.stems[(size_t) (2 * t)][at]) > 0.1f) out[(size_t) t].push_back (s);
                }
            return out;
        };

        engine.updateFromPattern (pk, g);
        engine.start();
        const auto h = hits (50);
        check (h[0] == std::vector<int> ({ 0, 16, 32, 48 }), "a track without its own length follows the pattern");
        check (h[1] == std::vector<int> ({ 0, 12, 24, 36, 48 }), "a 12-step track drifts through it and meets it at step 49");
        check (h[2] == std::vector<int> ({ 0, 5, 10, 15, 20, 25, 30, 35, 40, 45 }), "and a 5-step one is never cut back at the pattern's end");

        // A new pattern starts all tracks from the top. 50 steps in, the next
        // change is at 64, which is 14 steps away.
        engine.queuePattern (pk, g);
        const auto after = hits (14 + 13);
        check (after[1].back() == 14 + 12 && after[2][after[2].size() - 3] == 14 + 0,
               "changing pattern starts every track from step 1 again");
    }

    // The emulated Digitakt's sound.
    {
        struct Steady : SequencerEngine::ExternalAudio
        {
            void addTo (float* const* out, int channels, int samples, double, float g) override
                { for (int c = 0; c < channels; ++c) for (int i = 0; i < samples; ++i) out[c][i] += 0.5f * g; }
        } steady;
        SamplePool pool;
        PluginRack rack;
        SequencerEngine engine (pool, rack);
        engine.audioDeviceAboutToStart (nullptr);
        engine.setGain (0.5f);
        engine.setExternalAudio (&steady);
        CollectingTap tap;
        engine.setAudioTap (&tap);
        const auto out = render (engine, 1024);
        check (std::abs (out[1000] - 0.25f) < 1e-6f, "sound from outside plays, also while stopped, at the master volume");
        check (tap.master.size() >= 1000 && std::abs (tap.master[900] - 0.25f) < 1e-6f, "and is recorded with the master");
        engine.setExternalAudio (nullptr);
        engine.setAudioTap (nullptr);
    }

    std::cout << "\n" << (checks - failures) << "/" << checks << " passed\n";
    return failures ? 1 : 0;
}
