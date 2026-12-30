/*
    The editor's end of the emulated Digitakt, against a stand-in for
    Tools/emulator/bridge.py. That one is tested by its own test_bridge.py.
*/

#include <cmath>
#include <cstdio>
#include <functional>
#include <vector>

#include "DigitaktCore.h"
#include "DigitaktMidi.h"
#include "EmulatorLink.h"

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

/** The other end. */
struct Bridge
{
    juce::StreamingSocket s;
    std::vector<juce::uint8> in;

    bool connect (int port) { return s.connect ("127.0.0.1", port, 2000); }
    void send (char kind, const void* data, int size)
    {
        juce::MemoryOutputStream o;
        o.writeByte (kind); o.writeInt (size); o.write (data, (size_t) size);
        s.write (o.getData(), (int) o.getDataSize());
    }
    void text (char kind, const char* t) { send (kind, t, (int) std::strlen (t)); }

    struct Frame { char kind = 0; juce::uint32 delay = 0; std::vector<juce::uint8> data; };
    Frame next (int ms = 1000)
    {
        juce::uint8 b[4096];
        for (int t = 0; t < ms; t += 5)
        {
            if (in.size() >= 5)
            {
                const auto n = juce::ByteOrder::littleEndianInt (in.data() + 1);
                if (in.size() >= 5 + n)
                {
                    Frame f;
                    f.kind = (char) in[0];
                    size_t from = 5;
                    if (f.kind == 'M') { f.delay = juce::ByteOrder::littleEndianInt (in.data() + 5); from = 9; }
                    f.data.assign (in.begin() + (std::ptrdiff_t) from, in.begin() + 5 + (std::ptrdiff_t) n);
                    in.erase (in.begin(), in.begin() + 5 + (std::ptrdiff_t) n);
                    return f;
                }
            }
            if (s.waitUntilReady (true, 5) == 1)
            {
                const int n = s.read (b, sizeof b, false);
                if (n <= 0) return {};
                in.insert (in.end(), b, b + n);
            }
            pump (1);
        }
        return {};
    }
};

using State = EmulatorLink::State;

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

static void link()
{
    std::printf ("The connection\n");
    EmulatorLink l;
    int changes = 0;
    l.onState = [&] { ++changes; };
    juce::CriticalSection lock;
    std::vector<juce::MidiMessage> got;
    l.onMidi = [&] (const juce::MidiMessage& m) { const juce::ScopedLock sl (lock); got.push_back (m); };
    auto count = [&] { const juce::ScopedLock sl (lock); return got.size(); };

    {
        const int port = l.listen ("right");
        Bridge b;
        check (port > 0 && b.connect (port), "it listens");
        b.text ('H', "wrong");
        b.text ('S', R"({"state":"running","text":"x"})");
        check (until ([&] { return l.state() == State::failed; }), "a wrong token is turned away");
    }

    const int port = l.listen ("right");
    Bridge b;
    check (b.connect (port), "it listens again");
    b.text ('H', "right");
    auto out = l.createOutput();
    out->sendMessageNow (juce::MidiMessage::midiClock());       // before it runs: nobody there
    b.text ('S', R"({"state":"building","text":"40%"})");
    check (until ([&] { return l.text() == "40%"; }) && l.state() == State::starting, "it tells how far it is");
    b.text ('S', R"({"state":"running","text":"Digitakt 1.53"})");
    check (until ([&] { return l.state() == State::running; }), "it runs");
    check (changes > 0 && l.text() == "Digitakt 1.53", "and says what");

    out->sendMessageNow (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100));
    auto f = b.next();
    check (f.kind == 'M' && f.delay == 0 && f.data == std::vector<juce::uint8> ({ 0x90, 60, 100 }),
           "a note goes over at once, and nothing older with it");

    juce::MidiBuffer block;
    block.addEvent (juce::MidiMessage::midiClock(), 0);
    block.addEvent (juce::MidiMessage::midiClock(), 4800);
    out->sendBlockOfMessages (block, juce::Time::getMillisecondCounterHiRes() + 50.0, 48000.0);
    const auto f1 = b.next(), f2 = b.next();
    check (std::abs ((int) f2.delay - (int) f1.delay - 100000) < 3 && f1.delay > 20000 && f1.delay <= 50000,
           "a block keeps its times");

    std::vector<juce::uint8> dump (31000, 0x55);
    out->sendMessageNow (juce::MidiMessage::createSysExMessage (dump.data(), (int) dump.size()));
    f = b.next();
    check (f.data.size() == 31002 && f.data.front() == 0xF0 && f.data.back() == 0xF7, "a pattern dump goes over whole");
    for (size_t i = 0; i < f.data.size(); i += 700)
        b.send ('M', f.data.data() + i, (int) juce::jmin ((size_t) 700, f.data.size() - i));
    check (until ([&] { return count() == 1; }) && got[0].getSysExDataSize() == 31000, "and comes back in pieces");

    // Sound: lumps of a slightly fast 48 kHz clock into a 44.1 kHz sound card.
    std::printf ("Sound\n");
    double phase = 0.0;
    auto lump = [&] (int frames)
    {
        juce::MemoryOutputStream o;
        for (int i = 0; i < frames; ++i, phase += 2.0 * juce::MathConstants<double>::pi * 1000.0 / 48000.0)
        {
            o.writeShort ((short) (16000 * std::sin (phase)));
            o.writeShort ((short) (-8000 * std::sin (phase)));
        }
        b.send ('A', o.getData(), (int) o.getDataSize());
    };
    std::vector<float> l1, r1;
    float left[441], right[441];
    float* chans[] = { left, right };
    double owed = 0.0;
    for (int ms = 0; ms < 6000; ms += 10)
    {
        if (ms % 20 == 0)
        {
            owed += 960 * 1.001;
            const int n = (int) owed;
            owed -= n;
            lump (n);
            juce::Thread::sleep (3);
        }
        std::fill (left, left + 441, 0.25f);
        std::fill (right, right + 441, 0.0f);
        l.addTo (chans, 2, 441, 44100.0, 0.5f);
        l1.insert (l1.end(), left, left + 441);
        r1.insert (r1.end(), right, right + 441);
    }
    check (l.underruns() == 0, "six seconds without a gap");
    check (std::abs (l1[0] - 0.25f) < 1e-6f, "it is silent until there is a little in stock");
    float peak = 0.0f, other = 0.0f, jump = 0.0f;
    int crossings = 0;
    for (size_t i = 44100; i < l1.size(); ++i)
    {
        peak  = juce::jmax (peak, l1[i] - 0.25f);
        other = juce::jmax (other, r1[i]);
        jump  = juce::jmax (jump, std::abs (l1[i] - l1[i - 1]));
        if (l1[i - 1] < 0.25f && l1[i] >= 0.25f) ++crossings;
    }
    check (std::abs (peak - 0.244f) < 0.01f, "the volume applies, and it adds to what is there");
    check (std::abs (other - 0.122f) < 0.01f, "left is left");
    check (jump < 0.25f * 2.0f * 3.1416f * 1000.0f / 44100.0f * 1.1f, "no clicks");
    check (std::abs (crossings / ((l1.size() - 44100) / 44100.0) - 1001.0) < 3.0, "the pitch stays");

    for (int i = 0; i < 4; ++i) l.addTo (chans, 2, 441, 44100.0, 1.0f);
    for (int i = 0; i < 40; ++i) l.addTo (chans, 2, 441, 44100.0, 1.0f);
    std::fill (left, left + 441, 0.0f);
    l.addTo (chans, 2, 441, 44100.0, 1.0f);
    check (l.underruns() == 1 && left[200] == 0.0f, "when nothing comes it goes silent");

    std::printf ("The end\n");
    l.stop();
    check (b.next().kind == 'Q', "stopping asks it to quit");
    check (l.active(), "and waits for it");
    b.text ('S', R"({"state":"stopped","text":""})");
    b.s.close();
    check (until ([&] { return l.state() == State::off; }), "then it is off");

    Bridge c;
    c.connect (l.listen ("t"));
    c.text ('H', "t");
    c.text ('S', R"({"state":"running","text":""})");
    until ([&] { return l.state() == State::running; });
    c.s.close();
    check (until ([&] { return l.state() == State::failed; }), "a crash is noticed");

    Bridge d;
    d.connect (l.listen ("t"));
    d.text ('H', "t");
    d.text ('S', R"({"state":"running","text":""})");
    until ([&] { return l.state() == State::running; });
    l.shutdown();
    check (d.next().kind == 'Q', "closing the editor asks it to quit, too");
}

#if ! JUCE_WINDOWS
static void ports()
{
    std::printf ("The list of ports\n");
    const auto dir = juce::File::createTempFile ("emulator");
    dir.createDirectory();
    ::setenv ("DIGITAKT_EMULATOR", dir.getFullPathName().toRawUTF8(), 1);

    DigitaktMidi m;
    using Infos = juce::Array<juce::MidiDeviceInfo>;
    Infos keys, real;
    keys.add ({ "Some Keyboard", "1" });
    real.add ({ "Some Keyboard", "1" });
    real.add ({ "Elektron Digitakt MIDI 1", "2" });
    check (m.withEmulator (keys).size() == 1, "not installed: not listed");
    dir.getChildFile ("venv/bin/python").create();
    dir.getChildFile ("bridge/bridge.py").create();
    check (EmulatorLink::installed() && m.withEmulator (keys).size() == 1, "without an operating system: not listed");
    juce::String error;
    check (! m.emulator.start (error) && error.contains ("Set Up"), "starting it says what is missing");
    dir.getChildFile ("data/ready").create();
    const auto with = m.withEmulator (keys);
    check (DigitaktMidi::indexOfEmulator (with) == 1, "set up: listed");
    check (DigitaktMidi::indexOfDigitakt (with) < 0, "but never taken for a real one");
    check (m.withEmulator (real).size() == 2, "a real Digitakt takes its place");
    m.offerEmulator = false;
    check (m.withEmulator (keys).size() == 1, "not offered in a plugin");
    dir.deleteRecursively();
}
#endif

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    parser();
    link();
   #if ! JUCE_WINDOWS
    ports();
   #endif
    std::printf ("%d checks passed, %d failed\n", passed, failed);
    return failed == 0 ? 0 : 1;
}
