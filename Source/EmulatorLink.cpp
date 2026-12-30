#include "EmulatorLink.h"

#include <cmath>

#include "AppFolder.h"
#include "Log.h"

//== installation ==============================================================
juce::File EmulatorLink::folder()
{
    const auto other = juce::SystemStats::getEnvironmentVariable ("DIGITAKT_EMULATOR", {});
    return other.isNotEmpty() ? juce::File (other) : appFolder().getChildFile ("emulator");
}

static juce::File python()
{
   #if JUCE_WINDOWS
    return EmulatorLink::folder().getChildFile ("venv/Scripts/python.exe");
   #else
    return EmulatorLink::folder().getChildFile ("venv/bin/python");
   #endif
}

bool EmulatorLink::installed()
{
    return python().exists() && folder().getChildFile ("bridge/bridge.py").existsAsFile();
}

bool EmulatorLink::ready()
{
    return installed() && folder().getChildFile ("data/ready").existsAsFile();   // bridge.py writes it
}

juce::StringArray EmulatorLink::command (const juce::StringArray& arguments)
{
    juce::StringArray c { python().getFullPathName(),
                          folder().getChildFile ("bridge/bridge.py").getFullPathName(),
                          "--digiemu", folder().getChildFile ("digiemu").getFullPathName(),
                          "--home",    folder().getChildFile ("data").getFullPathName() };
    c.addArray (arguments);
    return c;
}

//== sending ===================================================================
struct EmulatorLink::Out : MidiOut
{
    explicit Out (EmulatorLink& l) : link (l) {}
    void sendMessageNow (const juce::MidiMessage& m) override
        { link.queue (m.getRawData(), m.getRawDataSize(), 0.0); }
    void sendBlockOfMessages (const juce::MidiBuffer& b, double startMs, double rate) override
    {
        for (const auto m : b)
            link.queue (m.data, m.numBytes, startMs + 1000.0 * m.samplePosition / rate);
    }
    int patience() const override { return 4; }     // a MIDI cable's speed
    EmulatorLink& link;
};

std::unique_ptr<MidiOut> EmulatorLink::createOutput() { return std::make_unique<Out> (*this); }

void EmulatorLink::queue (const juce::uint8* data, int size, double dueMs)
{
    // Before it runs there is nobody to play for, and a clock that had piled
    // up until then would only confuse the instrument.
    if (state() != State::running) return;
    const juce::ScopedLock sl (sendLock);
    outgoing.push_back ({ dueMs, { data, data + size } });
}

bool EmulatorLink::flush (juce::StreamingSocket& s)
{
    std::vector<Pending> now;
    {
        const juce::ScopedLock sl (sendLock);
        now.swap (outgoing);
    }
    juce::MemoryOutputStream out;
    const double t = juce::Time::getMillisecondCounterHiRes();
    for (const auto& p : now)
    {
        const bool quit = p.bytes.empty();
        out.writeByte (quit ? 'Q' : 'M');
        out.writeInt (quit ? 0 : 4 + (int) p.bytes.size());
        if (quit) continue;
        out.writeInt ((int) (1000.0 * juce::jlimit (0.0, 2000.0, p.dueMs - t)));
        out.write (p.bytes.data(), p.bytes.size());
    }
    const int size = (int) out.getDataSize();
    const bool ok = size == 0 || s.write (out.getData(), size) == size;
    if (quitting.load() && ! now.empty()) sentQuit.store (true);
    return ok;
}

//== receiving =================================================================
void EmulatorLink::Parser::add (const juce::uint8* data, int size,
                                const std::function<void (const juce::MidiMessage&)>& deliver)
{
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    for (int i = 0; i < size; ++i)
    {
        const auto b = data[i];
        if (b >= 0xF8) { deliver (juce::MidiMessage (b, now)); continue; }   // may be anywhere

        if (inSysEx)
        {
            if (b < 0x80) { sysex.push_back (b); continue; }
            inSysEx = false;
            if (b == 0xF7)
            {
                sysex.push_back (b);
                deliver (juce::MidiMessage (sysex.data(), (int) sysex.size(), now));
                continue;
            }
            // Cut short by another message, which is read below.
        }
        if (b == 0xF0) { inSysEx = true; sysex.assign (1, b); status = 0; continue; }
        if (b >= 0x80)
        {
            message.assign (1, b);
            status = b < 0xF0 ? b : (juce::uint8) 0;
        }
        else
        {
            if (message.empty())
            {
                if (status == 0) continue;      // data that belongs to nothing
                message.assign (1, status);     // running status
            }
            message.push_back (b);
        }
        if ((int) message.size() >= juce::MidiMessage::getMessageLengthFromFirstByte (message[0]))
        {
            if (message[0] != 0xF7)
                deliver (juce::MidiMessage (message.data(), (int) message.size(), now));
            message.clear();
        }
    }
}

void EmulatorLink::frame (char kind, const juce::uint8* data, int size)
{
    if (kind == 'M')
        parser.add (data, size, [this] (const juce::MidiMessage& m) { if (onMidi) onMidi (m); });
    else if (kind == 'S')
    {
        const auto s = juce::JSON::parse (juce::String::fromUTF8 ((const char*) data, size));
        const auto name = s["state"].toString(), more = s["text"].toString();
        if (name == "failed")        set (State::failed, more);
        else if (name == "running")  set (State::running, more);
        else if (name == "stopped")  set (State::off, {});
        else                         set (State::starting, more);
    }
    else if (kind == 'A')
    {
        const int frames = size / 4;
        const auto* pcm = data;
        fifo.write (juce::jmin (frames, fifo.getFreeSpace())).forEach ([&] (int i)
        {
            left[(size_t) i]  = (float) (juce::int16) juce::ByteOrder::littleEndianShort (pcm) / 32768.0f;
            right[(size_t) i] = (float) (juce::int16) juce::ByteOrder::littleEndianShort (pcm + 2) / 32768.0f;
            pcm += 4;
        });
    }
}

//== running ===================================================================
EmulatorLink::EmulatorLink() : juce::Thread ("emulated Digitakt"),
                               left ((size_t) fifoSize), right ((size_t) fifoSize) {}

EmulatorLink::~EmulatorLink()
{
    shutdown();
}

void EmulatorLink::shutdown()
{
    onState = nullptr;
    stop();
    // Give the request to quit a moment to go out. The other side then saves
    // on its own time; closing the connection asks for the same.
    for (int i = 0; i < 50 && isThreadRunning() && ! sentQuit.load(); ++i) juce::Thread::sleep (2);
    stopThread (3000);
    cancelPendingUpdate();
}

void EmulatorLink::set (State s, const juce::String& t)
{
    {
        const juce::ScopedLock sl (textLock);
        said = t;
    }
    current.store (s);
    DTK_LOG ("emulator", juce::String (s == State::off ? "off" : s == State::running ? "running"
                                       : s == State::failed ? "failed" : "starting") + " " + t);
    triggerAsyncUpdate();
}

int EmulatorLink::listen (const juce::String& expected)
{
    stopThread (3000);
    token = expected;
    quitting.store (false);
    sentQuit.store (false);
    {
        const juce::ScopedLock sl (sendLock);
        outgoing.clear();
    }
    server = std::make_unique<juce::StreamingSocket>();
    if (! server->createListener (0, "127.0.0.1")) return 0;
    const int port = server->getBoundPort();
    set (State::starting, {});
    startThread (juce::Thread::Priority::high);
    return port;
}

bool EmulatorLink::start (juce::String& error)
{
    if (active() && ! quitting.load()) return true;
    if (! installed()) { error = "The emulator is not installed. Run ./build.sh emulator"; return false; }
    if (! ready())     { error = "The emulator has no operating system yet: Tools > Set Up Emulated Digitakt"; return false; }

    const auto secret = juce::String::toHexString (juce::Random::getSystemRandom().nextInt64());
    const int port = listen (secret);
    if (port == 0) { error = "No connection could be opened for the emulator"; set (State::off, {}); return false; }

    juce::StringArray arguments { "--connect", juce::String (port), "--token", secret };
   #if JUCE_LINUX || JUCE_BSD
    if (juce::SystemStats::getEnvironmentVariable ("DISPLAY", {}).isEmpty()) arguments.add ("--headless");
   #endif
    // No streams: a pipe nobody reads would stop it. It ends by itself.
    program = std::make_unique<juce::ChildProcess>();
    if (! program->start (command (arguments), 0))
    {
        error = "The emulator could not be started";
        signalThreadShouldExit();
        set (State::failed, error);
        return false;
    }
    return true;
}

void EmulatorLink::stop()
{
    if (! active()) return;
    quitting.store (true);
    const juce::ScopedLock sl (sendLock);
    outgoing.push_back ({});
}

void EmulatorLink::run()
{
    std::unique_ptr<juce::StreamingSocket> s;
    const auto started = juce::Time::getMillisecondCounter();
    while (s == nullptr)
    {
        if (threadShouldExit()) return;
        if (quitting.load()) { set (State::off, {}); return; }
        if (juce::Time::getMillisecondCounter() - started > 30000
            || (program != nullptr && ! program->isRunning()))
        {
            set (State::failed, "The emulator did not start. Its log is " 
                                + folder().getChildFile ("data/bridge.log").getFullPathName());
            return;
        }
        if (server->waitUntilReady (true, 100) == 1) s.reset (server->waitForNextConnection());
    }
    server->close();

    std::vector<juce::uint8> in, part (65536);
    bool known = false, open = true;
    while (open && ! threadShouldExit())
    {
        const int r = s->waitUntilReady (true, 2);
        if (r < 0) break;
        if (r > 0)
        {
            const int n = s->read (part.data(), (int) part.size(), false);
            if (n <= 0) break;
            in.insert (in.end(), part.begin(), part.begin() + n);
        }
        size_t at = 0;
        while (in.size() - at >= 5)
        {
            const auto size = juce::ByteOrder::littleEndianInt (in.data() + at + 1);
            if (size > (1u << 20)) { open = false; break; }
            if (in.size() - at < 5 + size) break;
            const char kind = (char) in[at];
            const auto* data = in.data() + at + 5;
            if (known) frame (kind, data, (int) size);
            // Any program of this computer could have connected.
            else if (kind == 'H' && juce::String::fromUTF8 ((const char*) data, (int) size) == token) known = true;
            else { open = false; break; }
            at += 5 + size;
        }
        in.erase (in.begin(), in.begin() + (std::ptrdiff_t) at);
        if (open && ! flush (*s)) break;
    }
    flush (*s);
    s->close();
    if (active()) set (quitting.load() ? State::off : State::failed,
                       quitting.load() ? juce::String() : juce::String ("The emulator ended unexpectedly."));
}

//== audio thread ==============================================================
void EmulatorLink::addTo (float* const* out, int channels, int samples, double rate, float gain)
{
    // It is rendered in lumps and by another clock than the sound card's. A
    // little is kept in stock, and played a trace faster or slower so that the
    // stock stays the same.
    constexpr double stock = 0.06 * 48000.0;
    const int have = fifo.getNumReady();
    if (! flowing)
    {
        if (state() != State::running || have < (int) stock + samples * 2) return;
        flowing = true;
        fill = have;
        fraction = 0.0;
    }
    if (have > 5 * (int) stock + samples * 2)       // far behind: catch up
    {
        fifo.finishedRead (have - (int) stock - samples * 2);
        fill = fifo.getNumReady();
    }
    fill += 0.02 * (have - fill);
    const double step = 48000.0 / rate
        * (1.0 + juce::jlimit (-0.004, 0.004, 0.004 * (fill - stock - samples) / stock));
    const int needed = (int) (fraction + step * samples) + 2;
    if (fifo.getNumReady() < needed)
    {
        flowing = false;
        ++dry;
        return;
    }
    int a, an, b, bn;
    fifo.prepareToRead (needed, a, an, b, bn);
    auto place = [&] (int i) { return (size_t) (i < an ? a + i : b + i - an); };
    double p = fraction;
    for (int n = 0; n < samples; ++n, p += step)
    {
        const int i = (int) p;
        const float f = (float) (p - i);
        const auto x = place (i), y = place (i + 1);
        const float l = gain * (left[x] + f * (left[y] - left[x]));
        const float r = gain * (right[x] + f * (right[y] - right[x]));
        if (channels == 1) { if (out[0] != nullptr) out[0][n] += 0.5f * (l + r); continue; }
        if (channels > 0 && out[0] != nullptr) out[0][n] += l;
        if (channels > 1 && out[1] != nullptr) out[1][n] += r;
    }
    fraction = p - std::floor (p);
    fifo.finishedRead ((int) p);
}

//== setting it up =============================================================
void EmulatorSetup::start (const juce::File& syx, bool yes,
                           std::function<void (const juce::String&)> progress,
                           std::function<void (int, const juce::String&)> finished)
{
    if (busy()) return;
    arguments = { "--setup", syx.getFullPathName() };
    if (yes) arguments.add ("--yes");
    onProgress = std::move (progress);
    onFinished = std::move (finished);
    startThread();
}

void EmulatorSetup::run()
{
    juce::ChildProcess p;
    juce::String all, line;
    int code = -1;
    if (p.start (EmulatorLink::command (arguments)))
    {
        char buffer[512];
        // Reading waits for output, of which there is some every few seconds.
        for (int n; (n = p.readProcessOutput (buffer, sizeof (buffer))) > 0;)
        {
            if (threadShouldExit()) { p.kill(); return; }
            line += juce::String::fromUTF8 (buffer, n).replaceCharacter ('\r', '\n');
            for (int e; (e = line.indexOfChar ('\n')) >= 0; line = line.substring (e + 1))
                if (const auto l = line.substring (0, e).trim(); l.isNotEmpty())
                {
                    all << l << "\n";
                    DTK_LOG ("emulator", l);
                    juce::MessageManager::callAsync ([f = onProgress, l] { if (f) f (l); });
                }
        }
        p.waitForProcessToFinish (5000);
        code = (int) p.getExitCode();
    }
    juce::MessageManager::callAsync ([f = onFinished, code, all] { if (f) f (code, all); });
}
