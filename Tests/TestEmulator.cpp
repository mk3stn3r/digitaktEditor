/*
    The emulated Digitakt: its processor against results worked out by hand from
    the manual, its +Drive against one written by digiemu, and its place in the
    editor.

    Elektron's operating system cannot come with the tests. With
    DIGITAKT_OS=/path/to/Digitakt_OS1.53.syx they also start it, load a sample,
    play it, and fetch a pattern.
*/

#include <cmath>
#include <cstdio>
#include <functional>
#include <vector>

#include <juce_audio_formats/juce_audio_formats.h>

#include "Digiemu/Drive.h"
#include "DigitaktCore.h"
#include "DigitaktMidi.h"
#include "EmulatorLink.h"
#include "EmulatorSend.h"

static int passed = 0, failed = 0;
static void check (bool ok, const char* what)
{
    (ok ? passed : failed)++;
    if (! ok) std::printf ("  FAILED: %s\n", what);
}

static void pump (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); }
static bool until (std::function<bool()> done, int ms = 3000)
{
    for (int t = 0; t < ms; t += 5) { if (done()) return true; pump (5); }
    return done();
}

//==============================================================================
namespace
{
    struct NoBus : digiemu::Bus
    {
        uint32_t read (uint32_t, int) override { return 0; }
        void write (uint32_t, uint32_t, int) override {}
        int acknowledge (int) override { return 0; }
    };

    struct Bench
    {
        NoBus bus;
        std::vector<uint8_t> memory = std::vector<uint8_t> (65536 + 64);
        std::unique_ptr<digiemu::Cpu> cpu = std::make_unique<digiemu::Cpu>();
        Bench() { cpu->bus = &bus; cpu->mapPage (0, memory.data()); }

        /** Runs these words from 0x1000 until the STOP behind them. */
        digiemu::Cpu& run (std::vector<uint16_t> code)
        {
            code.insert (code.end(), { 0x4e72, 0x2700 });
            for (size_t i = 0; i < code.size(); ++i) cpu->store16 (0x1000 + 2 * (uint32_t) i, code[i]);
            cpu->clearCode();
            cpu->stopped = cpu->halted = false;
            cpu->r[15] = 0x8000;
            cpu->pc = 0x1000;
            cpu->run (100000);
            return *cpu;
        }
        uint32_t ccr() const { return cpu->sr() & 31; }
    };
}

static void processor()
{
    std::printf ("Processor\n");
    Bench b;
    auto& r = b.cpu->r;

    b.run ({ 0x707f, 0x5280, 0x42c1 });                                         // moveq #127,d0; addq.l #1,d0; move ccr,d1
    check (r[0] == 128 && (r[1] & 31) == 0, "127 + 1");
    r[1] = 0x7fffffff;
    b.run ({ 0x5281, 0x42c0 });
    check (r[1] == 0x80000000u && (r[0] & 31) == 0x0a, "an overflow sets N and V");
    r[2] = 1; r[3] = 2;
    b.run ({ 0x9483, 0x42c0 });                                                 // sub.l d3,d2
    check (r[2] == 0xffffffffu && (r[0] & 31) == 0x19, "a borrow sets X, N and C");

    r[0] = 100;
    b.run ({ 0x7200, 0xd280, 0x5380, 0x66fa });                                 // sums 100..1 in a loop
    check (r[1] == 5050, "a loop");
    b.run ({ 0x4eb9, 0x0000, 0x100a, 0x7205, 0x6004, 0x7407, 0x4e75 });         // jsr over a branch
    check (r[1] == 5 && r[2] == 7 && r[15] == 0x8000, "a subroutine");

    r[0] = 0x12345678;
    b.run ({ 0x02c0 }); check (r[0] == 0x78563412, "byterev");
    r[0] = 0x00010000;
    b.run ({ 0x04c0 }); check (r[0] == 15, "ff1");
    r[4] = 0xfffffff9u; r[5] = 2;
    b.run ({ 0x4c45, 0x4804 }); check (r[4] == 0xfffffffdu, "-7 / 2 is -3");
    r[4] = 0xfffffff9u;
    b.run ({ 0x4c45, 0x4806 }); check (r[4] == 0xfffffff9u && r[6] == 0xffffffffu, "and leaves -1");

    r[8] = 0x2000;
    for (int i = 0; i < 8; ++i) r[i] = 0x1000u * (uint32_t) i;
    b.run ({ 0x48d0, 0x00ff, 0x4281, 0x4282, 0x4cd0, 0x0006 });                 // movem out, two cleared, those back
    check (r[1] == 0 && r[2] == 0x1000 && b.cpu->load32 (0x201c) == 0x7000, "movem");

    // The multiply-accumulate unit as the sound uses it: signed fractions.
    r[0] = 0xa0; r[1] = 0x40000000; r[2] = 0x40000000;
    b.run ({ 0xa900, 0xa13c, 0, 0, 0xa202, 0x0800, 0xa183 });                   // 0.5 * 0.5
    check (r[3] == 0x20000000, "0.5 * 0.5 is 0.25");
    r[1] = 0x80000000u;
    b.run ({ 0xa13c, 0, 0, 0xa202, 0x0800, 0xa183 });
    check (r[3] == 0xc0000000u, "-1 * 0.5 is -0.5");
    b.run ({ 0xa13c, 0x7fff, 0xffff, 0xa401, 0x0900, 0xa181 });                 // minus a product: 1 - (0.5 * -1)
    check (r[1] == 0x7fffffff, "what does not fit stays at the limit");

    b.cpu->vbr = 0;
    b.cpu->store32 (4 * 33, 0x3000);
    b.cpu->store16 (0x3000, 0x7e09); b.cpu->store16 (0x3002, 0x4e73);           // moveq #9,d7; rte
    r[7] = 0;
    b.run ({ 0x4e41, 0x5287 });                                                 // trap #1; addq.l #1,d7
    check (r[7] == 10 && r[15] == 0x8000, "a trap and back");
    b.run ({ 0x4afc });
    check (b.cpu->halted && b.cpu->haltVector == 4, "an illegal instruction without a handler stops it");
}

static uint32_t crc (const std::vector<uint8_t>& d)
{
    uint32_t c = 0xffffffffu;
    for (const auto b : d) { c ^= b; for (int i = 0; i < 8; ++i) c = c >> 1 ^ (c & 1 ? 0xedb88320u : 0); }
    return ~c;
}

static void drive()
{
    std::printf ("+Drive\n");
    const juce::TemporaryFile t (".card");
    const auto path = t.getFile().getFullPathName().toStdString();
    juce::uint64 stamp = 0;
    {
        digiemu::Card c;
        c.open (path);
        digiemu::Drive d (c);
        check (c.isEmpty() && ! d.isFormatted(), "a new one is empty");
        d.format();
        check (d.isFormatted() && d.list (digiemu::Drive::root).size() == 4, "it gets its folders");
        for (const auto* n : { "kick 2", "Kick 10", "snare", "a10b", "A9", "kick 2" })
        {
            std::vector<int16_t> s (30000 + 1000 * std::strlen (n));
            for (size_t i = 0; i < s.size(); ++i) s[i] = (int16_t) (i * 7919);
            d.addSample (n, s, 48000);
        }
        std::vector<uint8_t> all (64u << 20);
        c.read (0x1c0000ull * 512, all.data(), all.size());
        check (crc (all) == 0x231d5037u, "with six samples it is the same, byte for byte, as one written by digiemu");
        c.flush();
        stamp = c.stamp();
    }
    digiemu::Card c;
    c.open (path);
    digiemu::Drive d (c);
    const auto files = d.list (digiemu::Drive::incoming);
    check (c.stamp() == stamp && files.size() == 8 && files[7].name == "kick 2-2", "it is all there again, a name taken twice with a number");
    const auto file = d.read (files[2].inode);
    check (file.size() == 64 + 72000 + 16 && file[66] == 0x1e && file[67] == 0xef, "a sample reads back");
    digiemu::Card copy;
    const auto all = c.contents();
    copy.setContents (all.data(), all.size());
    check (digiemu::Drive (copy).list (digiemu::Drive::incoming).size() == 8, "and travels without a file");
}

static void parser()
{
    std::printf ("Bytes to messages\n");
    EmulatorLink::Parser p;
    std::vector<juce::MidiMessage> got;
    auto add = [&] (std::vector<juce::uint8> b)
        { p.add (b.data(), (int) b.size(), [&] (const juce::MidiMessage& m) { got.push_back (m); }); };

    add ({ 0x90, 60 }); check (got.empty(), "half a note is not a note");
    add ({ 100, 61, 101 });
    check (got.size() == 2 && got[1].isNoteOn() && got[1].getNoteNumber() == 61, "running status");
    got.clear();
    add ({ 0xB0, 0xF8, 7, 90 });
    check (got.size() == 2 && got[0].isMidiClock() && got[1].isController(), "a clock inside a message");
    got.clear();
    add ({ 0xF0, 1, 2, 0xF8, 3, 0xF7 });
    check (got.size() == 2 && got[0].isMidiClock() && got[1].isSysEx() && got[1].getSysExDataSize() == 3,
           "a clock inside a SysEx");
    got.clear();
    add ({ 5, 6 }); check (got.empty(), "no running status after a SysEx");
    add ({ 0xF0, 1, 2, 0xC0, 9 });
    check (got.size() == 1 && got[0].isProgramChange(), "a SysEx cut short is dropped");
}

static void withoutOs()
{
    std::printf ("Without an operating system\n");
    EmulatorLink l;
    juce::String error;
    check (! EmulatorLink::ready() && ! l.start (error) && error.isNotEmpty(), "it does not start and says why");
    const juce::TemporaryFile t (".syx");
    t.getFile().replaceWithText ("hello");
    check (EmulatedDigitakt::addOs (t.getFile()).failed(), "any other file is refused");
    const juce::uint8 other[] = { 0xf0, 0, 0x20, 0x3c, 0x14, 0, 0, 0, 0, 0, 0xf7 };
    t.getFile().replaceWithData (other, sizeof other);
    check (EmulatedDigitakt::addOs (t.getFile()).getErrorMessage().contains ("another"), "so is another instrument's OS");
    DigitaktMidi m;
    check (DigitaktMidi::indexOfEmulator (m.withEmulator ({})) < 0, "and it is not among the ports");
    check (EmulatedDigitakt::osFolder() == juce::File() && EmulatedDigitakt::findOs ({}).empty(), "no folder is set");
    const auto place = t.getFile().getParentDirectory().getNonexistentChildFile ("os", "");
    place.createDirectory();
    place.getChildFile ("big.syx").replaceWithText (juce::String::repeatedString ("x", 400000));
    EmulatedDigitakt::setOsFolder (place);
    check (EmulatedDigitakt::osFolder() == place && EmulatedDigitakt::findOs (place).empty(), "a folder is remembered, and other files in it do not count");
    EmulatedDigitakt::takeOsFromFolder();
    check (! EmulatedDigitakt::hasOs() && EmulatedDigitakt::currentOs().build.isEmpty(), "nothing is taken from it");
    if (const auto os = juce::SystemStats::getEnvironmentVariable ("DIGITAKT_OS", {}); os.isNotEmpty())
    {
        juce::File (os).copyFileTo (place.getChildFile ("Digitakt OS.SYX"));
        const auto all = EmulatedDigitakt::findOs (place);
        check (all.size() == 1 && all[0].version.startsWith ("1."), "an OS is found");
        EmulatedDigitakt::takeOsFromFolder();
        check (EmulatedDigitakt::hasOs() && EmulatedDigitakt::currentOs().build == all[0].build, "and taken");
    }
    EmulatedDigitakt::setOsFolder ({});
    place.deleteRecursively();
}

static void withOs (const juce::File& syx)
{
    std::printf ("With an operating system\n");
    using State = EmulatorLink::State;
    EmulatorSetup setup;
    juce::String problem ("?");
    setup.start (syx, {}, [&] (const juce::String& p) { problem = p; });
    check (until ([&] { return problem != "?"; }, 60000) && problem.isEmpty(), "it is set up");
    if (problem.isNotEmpty()) { std::printf ("  %s\n", problem.toRawUTF8()); return; }

    const juce::TemporaryFile wav (".wav");
    {
        juce::WavAudioFormat f;
        std::unique_ptr<juce::AudioFormatWriter> w (f.createWriterFor (wav.getFile().createOutputStream().release(), 44100.0, 2, 24, {}, 0));
        juce::AudioBuffer<float> b (2, 44100);
        for (int i = 0; i < 44100; ++i) for (int c = 0; c < 2; ++c) b.setSample (c, i, 0.8f * (float) std::sin (i * 1000.0 * juce::MathConstants<double>::twoPi / 44100.0));
        w->writeFromAudioSampleBuffer (b, 0, 44100);
    }

    EmulatorLink l;
    juce::String error;
    std::vector<juce::MidiMessage> got;
    juce::CriticalSection lock;
    l.onMidi = [&] (const juce::MidiMessage& m) { const juce::ScopedLock sl (lock); got.push_back (m); };
    check (l.start (error) && until ([&] { return l.state() == State::running; }, 60000), "it runs");

    juce::String told;
    l.instrument.addSamples ({ wav.getFile() }, [&] (const juce::String& t) { told = t; });
    check (until ([&] { return told.isNotEmpty(); }, 60000) && told.startsWith ("One sample"), "a sample is loaded");

    auto out = l.createOutput();
    const juce::uint8 request[] = { 0x00, 0x20, 0x3c, 0x0a, 0, 0x60, 1, 1, 0, 0, 0, 0, 5 };
    out->sendMessageNow (juce::MidiMessage::createSysExMessage (request, sizeof request));
    const auto dump = [&] { const juce::ScopedLock sl (lock); for (auto& m : got) if (m.isSysEx() && m.getRawDataSize() > 10000) return true; return false; };
    check (until (dump, 15000), "it answers a request");
    {
        const juce::ScopedLock sl (lock);
        for (auto& m : got)
            if (m.isSysEx() && m.getRawDataSize() > 10000)
            {
                const auto all = dtk::parseSysExFile (dtk::Bytes (m.getRawData(), m.getRawData() + m.getRawDataSize()));
                check (all.size() == 1 && all[0].patternKit.has_value(), "with a pattern");
            }
    }

    // Played by the editor: what it sends, the Digitakt does in the same block.
    struct Sink : MidiSink
    {
        MidiOut* to = nullptr;
        void sendBlock (const juce::MidiBuffer& b, double rate) override { to->sendBlockOfMessages (b, 0.0, rate); }
    } sink;
    sink.to = out.get();
    SamplePool pool;
    PluginRack rack;
    SequencerEngine engine (pool, rack);
    engine.prepare (48000.0, 480);
    engine.setMidiSink (&sink);
    engine.setExternalAudio (&l);
    std::vector<float> left (480), right (480), heard;
    float* const both[] = { left.data(), right.data() };
    const auto play = [&] (double seconds)
    {
        for (int i = 0; i < (int) (seconds * 100.0); ++i)
        {
            engine.audioDeviceIOCallbackWithContext (nullptr, 0, both, 2, 480, {});
            heard.insert (heard.end(), left.begin(), left.end());
        }
    };
    const auto press = [&] (std::initializer_list<int> keys)
    {
        for (const int k : keys)
        {
            if (k == 0) { play (1.5); continue; }
            l.instrument.key (k, true);  play (0.1);
            l.instrument.key (k, false); play (0.4);
        }
    };
    using namespace digiemu;
    press ({ keyGlobal, keyDown, keyYes, keyDown, keyYes, keyDown, keyYes, keyRight, keyDown, keyDown, keyYes, keyYes, 0, keyNo, keyNo, keyNo, keyNo });
    out->sendMessageNow (juce::MidiMessage::controllerEvent (1, 19, 1));        // SAMP of track 1
    play (0.5);

    auto pattern = dtk::blankPatternKit (9);
    dtk::PatternEditor ed (pattern);
    ed.setLength (16);
    ed.setTempo (150.0);
    ed.setTrig (0, 0, true);
    engine.updateFromPattern (pattern);
    SequencerEngine::RemoteConfig all;
    all.enabled = all.clockWhenStopped = all.sendMidiTracks = true;
    engine.setRemoteConfig (all);
    const auto screen = [&] { EmulatedDigitakt::Picture now; l.instrument.picture (now); return now; };
    const auto lit = [&] (int key) { return (screen().leds[(size_t) Digitakt::ledOf (key)] >> 8 & 255) > 60; };

    const auto before = screen().screen;
    play (2.0);
    check (screen().screen != before, "its tempo changes to the editor's before anything plays");
    check (lit (keyStop), "it is stopped");
    heard.clear();
    engine.start();
    play (1.0);
    check (! lit (keyStop) && l.playing(), "it starts with the editor");
    size_t first = 0;
    while (first < heard.size() && std::abs (heard[first]) < 0.02f) ++first;
    std::printf ("  (heard %.1f ms after the editor's first step)\n", (double) first / 48.0);
    check (first < 48 * 4, "and is heard with the editor's own samples");
    engine.stop();
    play (0.5);
    check (lit (keyStop) && ! l.playing(), "and stops with it");

    engine.setRemoteConfig ({});
    engine.start();
    play (0.9);
    check (lit (keyStop), "left alone it does nothing");
    engine.setRemoteConfig (all);
    play (0.2);
    check (lit (keyStop), "coming in the middle it waits");
    play (0.9);
    check (! lit (keyStop), "for the first step");
    engine.stop();
    play (0.5);
    std::printf ("  (%d blocks took too long)\n", l.overruns());

    // A pattern goes over with its samples, into a running Digitakt.
    engine.setRemoteConfig ({});
    const auto voice = [] (double hz, int length)
    {
        std::vector<float> v ((size_t) length);
        for (size_t i = 0; i < v.size(); ++i) v[i] = 0.8f * (float) std::sin ((double) i * hz * juce::MathConstants<double>::twoPi / 48000.0);
        return v;
    };
    pool.setSlot (40, voice (600.0, 20000), "six hundred");
    pool.setSlot (41, voice (900.0, 20000), "nine hundred");
    auto tune = dtk::blankPatternKit (9);
    dtk::PatternEditor te (tune);
    te.setLength (16);
    te.setSampleSlot (0, 40);
    te.setTrig (0, 0, true);
    te.setTrig (0, 8, true);
    dtk::SampleLockLane::set (tune, 0, 8, 41);
    dtk::SampleLockLane::set (tune, 1, 3, 99);
    check (emulatorSend::slotName (0) == "A01" && emulatorSend::slotName (127) == "H16", "slots have their names");
    const auto slots = emulatorSend::slotsOf (tune);
    const auto has = [&] (int slot) { return std::find (slots.begin(), slots.end(), slot) != slots.end(); };
    check (has (40) && has (41) && has (99) && ! has (0), "the slots a pattern uses, with those of its locks");

    const auto send = [&] (int index, int& seconds)
    {
        auto plan = emulatorSend::plan (dtk::makePatternKitDump (tune, index), pool);
        check (plan.samples.size() == 2 && plan.missing >= 1 && plan.dumps.size() == 1, "two samples go with it, and some slots are empty");
        juce::String said = "?";
        l.instrument.take (std::move (plan.samples), std::move (plan.dumps), [&] (const juce::String& t) { said = t; });
        // In real time, as at a sound card.
        for (seconds = 0; said == "?" && seconds < 3000; ++seconds) { play (0.01); pump (8); }
        return said;
    };
    int took = 0;
    check (send (4, took).isEmpty(), "it is taken");
    std::printf ("  (a pattern and two samples took %.1f s)\n", 0.01 * took);
    const auto fundamental = [&] (double hz, size_t from, size_t n)
    {
        double a = 0, b = 0;
        for (size_t i = from; i < from + n && i < heard.size(); ++i) { a += heard[i] * std::cos ((double) i * hz * juce::MathConstants<double>::twoPi / 48000.0); b += heard[i] * std::sin ((double) i * hz * juce::MathConstants<double>::twoPi / 48000.0); }
        return 2.0 * std::hypot (a, b) / (double) n;
    };
    // To that pattern: hold PTN, step 5.
    const auto listen = [&] (int step)
    {
        l.instrument.key (keyPtn, true);           play (0.1);
        l.instrument.key (keyStep1 + step, true);  play (0.1);
        l.instrument.key (keyStep1 + step, false); play (0.1);
        l.instrument.key (keyPtn, false);          play (0.5);
        press ({ keyStop, keyStop });
        l.instrument.key (keyPlay, true);  play (0.02);
        heard.clear();
        l.instrument.key (keyPlay, false); play (3.0);
        press ({ keyStop, keyStop });
    };
    listen (4);
    double most6 = 0, most9 = 0;
    for (size_t at = 0; at + 4800 < heard.size(); at += 2400) { most6 = juce::jmax (most6, fundamental (600.0, at, 4800)); most9 = juce::jmax (most9, fundamental (900.0, at, 4800)); }
    std::printf ("  (600 Hz %.3f, 900 Hz %.3f)\n", most6, most9);
    check (most6 > 0.03 && most9 > 0.03, "and plays both of its samples");

    const auto files = [&] { return l.instrument.taking(); };
    check (! files(), "it is done with that");
    const auto time = took;
    check (send (4, took).isEmpty() && took <= time, "a second time there is less to do");

    // It waits in SYSEX RECEIVE, where it takes no settings.
    press ({ keyGlobal, keyDown, keyDown, keyDown, keyDown, keyYes });
    pool.setSlot (41, voice (700.0, 20000), "seven hundred");
    press ({ keyDown, keyYes, keyYes, keyYes });
    check (send (5, took).isEmpty(), "it is led out of a menu that is in the way");
    press ({ keyNo, keyNo, keyNo, keyNo, keyNo });
    listen (5);
    double most7 = 0;
    for (size_t at = 0; at + 4800 < heard.size(); at += 2400) most7 = juce::jmax (most7, fundamental (700.0, at, 4800));
    check (most7 > 0.03, "and has the new sample then");

    EmulatedDigitakt::Picture p;
    check (l.instrument.picture (p), "there is something on its screen");
    l.shutdown();

    EmulatorLink again;
    const auto t = juce::Time::getMillisecondCounter();
    again.start (error);
    check (until ([&] { return again.state() == State::running; }, 20000) && juce::Time::getMillisecondCounter() - t < 2500, "the next time it goes on where it was");
}

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    const auto home = juce::File::createTempFile ("emulator");
   #if JUCE_WINDOWS
    _putenv_s ("DIGITAKT_EMULATOR", home.getFullPathName().toRawUTF8());
   #else
    setenv ("DIGITAKT_EMULATOR", home.getFullPathName().toRawUTF8(), 1);
   #endif
    processor();
    drive();
    parser();
    withoutOs();
    if (const auto os = juce::SystemStats::getEnvironmentVariable ("DIGITAKT_OS", {}); os.isNotEmpty())
        withOs (juce::File::getCurrentWorkingDirectory().getChildFile (os));
    home.deleteRecursively();
    std::printf ("%d/%d passed\n", passed, passed + failed);
    return failed == 0 ? 0 : 1;
}
