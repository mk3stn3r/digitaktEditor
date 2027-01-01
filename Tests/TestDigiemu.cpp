/*
    TestDigiemu.cpp - treats digiemu.vst3 like a DAW does.

        TestDigiemu <digiemu.vst3>

    With DIGITAKT_OS=/path/to/Digitakt_OS1.53.syx it also plays, and with
    DIGITAKT_OS2 set to another version it changes from one to the other.
*/

#include <cmath>
#include <iostream>

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>

#include "Digiemu/EmulatedDigitakt.h"

static int checks = 0, failures = 0;
static void check (bool ok, const juce::String& what)
{
    ++checks;
    if (! ok) { ++failures; std::cout << "FAIL  " << what << "\n"; }
}

static void pump (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); }
template <typename F> static bool until (F done, int ms)
{
    for (int t = 0; t < ms; t += 20) { if (done()) return true; pump (20); }
    return done();
}

struct Transport : juce::AudioPlayHead
{
    bool playing = false;
    double bpm = 120.0, quarter = 0.0;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo p;
        p.setBpm (bpm);
        p.setPpqPosition (quarter);
        p.setPpqPositionOfLastBarStart (4.0 * std::floor (quarter / 4.0));
        p.setIsPlaying (playing);
        p.setTimeSignature (TimeSignature { 4, 4 });
        return p;
    }
};

struct Host
{
    Transport transport;
    std::unique_ptr<juce::AudioPluginInstance> plugin;
    double rate;
    int block;
    std::vector<float> heard;
    double busy = 0.0, worst = 0.0;

    Host (const juce::File& file, double r, int b) : rate (r), block (b)
    {
        juce::VST3PluginFormat format;
        juce::OwnedArray<juce::PluginDescription> found;
        format.findAllTypesForFile (found, file.getFullPathName());
        check (found.size() == 1 && found[0]->isInstrument && found[0]->name == "digiemu", "the file holds one instrument");
        if (found.isEmpty()) return;
        juce::String error;
        plugin = format.createInstanceFromDescription (*found[0], rate, block, error);
        check (plugin != nullptr, "it loads: " + error);
        if (plugin != nullptr) { plugin->setPlayHead (&transport); plugin->prepareToPlay (rate, block); }
    }
    ~Host() { if (plugin != nullptr) plugin->releaseResources(); }

    void run (double seconds, juce::MidiBuffer midi = {})
    {
        juce::AudioBuffer<float> b (juce::jmax (2, plugin->getTotalNumOutputChannels(), plugin->getTotalNumInputChannels()), block);
        heard.clear();
        busy = worst = 0.0;
        const int n = (int) (seconds * rate / block);
        for (int i = 0; i < n; ++i)
        {
            b.clear();
            const auto t = juce::Time::getMillisecondCounterHiRes();
            plugin->processBlock (b, midi);
            const auto took = (juce::Time::getMillisecondCounterHiRes() - t) / (1000.0 * block / rate);
            busy += took / n;
            worst = juce::jmax (worst, took);
            midi.clear();
            if (transport.playing) transport.quarter += block * transport.bpm / 60.0 / rate;
            heard.insert (heard.end(), b.getReadPointer (0), b.getReadPointer (0) + block);
        }
    }
    float loudest() const { float m = 0; for (const auto v : heard) m = juce::jmax (m, std::abs (v)); return m; }
    double firstSound() const { for (size_t i = 0; i < heard.size(); ++i) if (std::abs (heard[i]) > 0.02f) return 1000.0 * (double) i / rate; return -1.0; }
};

/** A state like one a DAW has saved, with a sample loaded into the project. */
static juce::MemoryBlock withSample()
{
    const juce::TemporaryFile wav ("tone.wav");
    {
        juce::WavAudioFormat f;
        std::unique_ptr<juce::AudioFormatWriter> w (f.createWriterFor (wav.getFile().createOutputStream().release(), 48000.0, 1, 16, {}, 0));
        juce::AudioBuffer<float> b (1, 24000);
        for (int i = 0; i < 24000; ++i) b.setSample (0, i, 0.85f * (float) (std::exp (-i / 6000.0) * std::sin (i * 440.0 * juce::MathConstants<double>::twoPi / 48000.0)));
        w->writeFromAudioSampleBuffer (b, 0, 24000);
    }
    EmulatedDigitakt d (EmulatedDigitakt::Keeping::hostState);
    d.switchOn();
    check (until ([&] { return d.state() == EmulatedDigitakt::State::running; }, 60000), "it starts: " + d.text());
    bool done = false;
    d.addSamples ({ wav.getFile() }, [&] (const juce::String&) { done = true; });
    until ([&] { return done; }, 60000);

    std::vector<float> l (480), r (480);
    float* const out[] = { l.data(), r.data() };
    juce::MidiBuffer in, back;
    const auto play = [&] (double seconds) { for (int i = 0; i < (int) (seconds * 100); ++i) { d.process (out, 2, nullptr, 0, 480, 48000.0, in, back, true); in.clear(); } };
    using namespace digiemu;
    for (const int k : std::initializer_list<int> { keyGlobal, keyDown, keyYes, keyDown, keyYes, keyDown, keyYes, keyRight, keyDown, keyDown, keyYes, keyYes, 0, keyNo, keyNo, keyNo, keyNo })
    {
        if (k == 0) { play (1.5); continue; }
        d.key (k, true);  play (0.1);
        d.key (k, false); play (0.4);
    }
    in.addEvent (juce::MidiMessage::controllerEvent (1, 19, 1), 0);     // SAMP of track 1
    play (1.0);

    juce::MemoryBlock state, all;
    d.getState (state);
    juce::MemoryOutputStream o (all, false);
    o.writeInt (0x444b4531); o.writeFloat (1.0f); o.writeBool (true);
    o.write (state.getData(), state.getSize());
    o.flush();

    // JUCE as a host keeps a VST3's state in an envelope of its own.
    juce::XmlElement xml ("VST3PluginState");
    xml.createNewChildElement ("IComponent")->addTextElement (all.toBase64Encoding());
    juce::MemoryBlock wrapped;
    juce::AudioProcessor::copyXmlToBinary (xml, wrapped);
    return wrapped;
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc < 2) return 2;
    const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (argv[1]);
    const auto home = juce::File::createTempFile ("digiemu");
   #if JUCE_WINDOWS
    _putenv_s ("DIGITAKT_EMULATOR", home.getFullPathName().toRawUTF8());
   #else
    setenv ("DIGITAKT_EMULATOR", home.getFullPathName().toRawUTF8(), 1);
   #endif

    {
        Host h (file, 48000.0, 512);
        if (h.plugin != nullptr)
        {
            pump (300);
            h.run (1.0);
            check (h.loudest() == 0.0f, "without an operating system it is silent");
        }
    }

    const auto os = juce::SystemStats::getEnvironmentVariable ("DIGITAKT_OS", {});
    if (os.isNotEmpty() && failures == 0)
    {
        check (EmulatedDigitakt::addOs (juce::File::getCurrentWorkingDirectory().getChildFile (os)).wasOk(), "the OS is taken");
        const auto state = withSample();
        std::cout << "a state has " << state.getSize() / 1024 << " KB\n";
        juce::MemoryBlock again;
        for (const double rate : { 48000.0, 44100.0, 96000.0 })
            for (const int block : { 64, 512 })
            {
                Host h (file, rate, block);
                h.plugin->setStateInformation (state.getData(), (int) state.getSize());
                h.run (0.1);
                pump (1500);
                h.run (0.5);
                h.transport.quarter = 2.0;
                h.transport.playing = true;
                h.run (3.0);
                const auto first = h.firstSound() - 1000.0 * h.plugin->getLatencySamples() / rate;
                std::cout << rate << " Hz, blocks of " << block << ": " << juce::roundToInt (100.0 * h.busy) << " % of the time, at most "
                          << juce::roundToInt (100.0 * h.worst) << " %; first sound " << juce::roundToInt (first) << " ms\n";
                check (h.loudest() > 0.05f, "it plays what was saved");
                // The DAW starts in the middle of a bar; the next one begins after a second.
                check (std::abs (first - 1000.0) < 12.0, "and begins with the next bar");
                h.transport.playing = false;
                h.run (1.0);
                h.run (1.0);
                check (h.loudest() < 0.02f, "it stops with the DAW");
                if (again.getSize() == 0) h.plugin->getStateInformation (again);
            }
        check (again.getSize() > 1000, "it can be saved again");
        Host h (file, 48000.0, 512), other (file, 48000.0, 512);
        h.plugin->setStateInformation (again.getData(), (int) again.getSize());
        h.run (0.1);
        pump (3000);
        h.run (0.5);
        h.transport.playing = true;
        h.run (1.0);
        check (h.loudest() > 0.05f, "and plays after that");
        other.transport.playing = true;
        other.run (1.0);
        check (other.loudest() < 0.02f, "a second one has a project of its own");
    }
    if (const auto second = juce::SystemStats::getEnvironmentVariable ("DIGITAKT_OS2", {}); os.isNotEmpty() && second.isNotEmpty() && failures == 0)
    {
        using State = EmulatedDigitakt::State;
        const auto running = [] (EmulatedDigitakt& d) { return until ([&] { return d.state() == State::running; }, 60000); };
        juce::MemoryBlock saved;
        EmulatedDigitakt first (EmulatedDigitakt::Keeping::hostState);
        first.switchOn();
        check (running (first), "the first OS runs");
        const auto before = first.text();
        first.getState (saved);
        check (EmulatedDigitakt::addOs (juce::File::getCurrentWorkingDirectory().getChildFile (second)).wasOk(), "a second OS is taken");

        EmulatedDigitakt again (EmulatedDigitakt::Keeping::hostState);
        again.setState (saved.getData(), saved.getSize());
        pump (50);
        check (running (again) && again.text() == before, "a saved project keeps the OS it was made with");
        again.changeOs();
        pump (50);
        check (running (again) && again.text() != before, "until it is told to change");
        again.getState (saved);
        const auto after = again.text();
        again.setState (saved.getData(), saved.getSize());
        pump (50);
        check (running (again) && again.text() == after, "and then keeps the new one");
        std::cout << before << " -> " << after << "\n";
        EmulatedDigitakt fresh (EmulatedDigitakt::Keeping::hostState);
        fresh.switchOn();
        check (running (fresh) && fresh.text() == after, "a new one has the newest");
    }
    home.deleteRecursively();
    std::cout << checks - failures << "/" << checks << " passed\n";
    return failures == 0 ? 0 : 1;
}
