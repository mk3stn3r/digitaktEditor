#include "EmulatorLink.h"

#include <cmath>

#include "Log.h"

//== sending ===================================================================
struct EmulatorLink::Out : MidiOut
{
    explicit Out (EmulatorLink& l) : link (l) {}
    void sendMessageNow (const juce::MidiMessage& m) override
        { link.queue (m.getRawData(), m.getRawDataSize(), 0.0); }
    /** Only the sequencer uses this, on the audio thread and right before
        addTo is called for the same block. */
    void sendBlockOfMessages (const juce::MidiBuffer& b, double, double) override
        { if (link.state() == State::running) link.fromSequencer.addEvents (b, 0, -1, 0); }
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

//== bytes to messages =========================================================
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

//== running ===================================================================
EmulatorLink::EmulatorLink() : juce::Thread ("emulated Digitakt"), left (8192), right (8192)
{
    fromSequencer.ensureSize (8192);
    input.ensureSize (8192);
    output.ensureSize (8192);
    instrument.addChangeListener (this);
}

EmulatorLink::~EmulatorLink() { shutdown(); }

void EmulatorLink::shutdown()
{
    onState = nullptr;
    instrument.removeChangeListener (this);
    stopThread (3000);
    instrument.switchOffAndWait();
}

EmulatorLink::State EmulatorLink::state() const noexcept
{
    switch (instrument.state())
    {
        case EmulatedDigitakt::State::running:  return State::running;
        case EmulatedDigitakt::State::starting: return State::starting;
        case EmulatedDigitakt::State::failed:   return State::failed;
        case EmulatedDigitakt::State::off:      break;
    }
    return State::off;
}

void EmulatorLink::changeListenerCallback (juce::ChangeBroadcaster*)
{
    const auto s = state();
    DTK_LOG ("emulator", juce::String (s == State::off ? "off" : s == State::running ? "running"
                                       : s == State::failed ? "failed" : "starting") + " " + text());
    if (s == State::running && ! isThreadRunning()) startThread (juce::Thread::Priority::high);
    if (s == State::off || s == State::failed) signalThreadShouldExit();
    if (onState) onState();
}

bool EmulatorLink::start (juce::String& error)
{
    if (! ready()) { error = "The emulated Digitakt has no operating system yet: Tools > Set Up Emulated Digitakt"; return false; }
    {
        const juce::ScopedLock sl (sendLock);
        outgoing.clear();
    }
    stopThread (3000);
    instrument.switchOn();
    return true;
}

bool EmulatorLink::playing()
{
    EmulatedDigitakt::Picture p;
    instrument.picture (p);
    return state() == State::running && (p.leds[(size_t) digiemu::Digitakt::ledOf (digiemu::keyStop)] & 0xffu) < 60u;
}

void EmulatorLink::stop()
{
    signalThreadShouldExit();
    instrument.switchOff();
}

void EmulatorLink::takeQueued (juce::MidiBuffer& to, double now, int samples, double rate)
{
    size_t kept = 0;
    for (auto& p : outgoing)
    {
        const double at = (p.dueMs - now) * 0.001 * rate;
        if (at < samples) to.addEvent (p.bytes.data(), (int) p.bytes.size(), juce::jlimit (0, samples - 1, (int) at));
        else { if (&outgoing[kept] != &p) outgoing[kept] = std::move (p); ++kept; }
    }
    outgoing.resize (kept);
}

void EmulatorLink::deliver()
{
    std::vector<juce::MidiMessage> now;
    { const juce::ScopedLock sl (saidLock); now.swap (saidQueue); }
    for (const auto& m : now) if (onMidi) onMidi (m);
}

/** Hands on what the instrument says. Without a sound card it also plays it, by
    the time and with nobody listening. */
void EmulatorLink::run()
{
    constexpr int block = 480;
    std::vector<float> l ((size_t) block), r ((size_t) block);
    float* const out[] = { l.data(), r.data() };
    juce::MidiBuffer in, back;
    double clock = juce::Time::getMillisecondCounterHiRes();

    while (! threadShouldExit())
    {
        deliver();
        const auto now = juce::Time::getMillisecondCounterHiRes();
        const bool heard = juce::Time::getMillisecondCounter() - lastAsked.load() < 300;
        if (heard || clock > now) { wait (1); continue; }
        clock = juce::jmax (clock, now - 200.0) + 10.0;

        in.clear();
        {
            const juce::ScopedLock sl (sendLock);
            takeQueued (in, now, block, 48000.0);
        }
        instrument.process (out, 2, nullptr, 0, block, 48000.0, in, back);
        for (const auto m : back)
            if (onMidi) onMidi (juce::MidiMessage (m.data, m.numBytes, 0.001 * (now + m.samplePosition / 48.0)));
    }
}

//== audio thread ==============================================================
void EmulatorLink::addTo (float* const* out, int channels, int samples, double rate, float gain)
{
    lastAsked.store (juce::Time::getMillisecondCounter());
    if (state() != State::running || samples <= 0) { fromSequencer.clear(); return; }

    const double now = juce::Time::getMillisecondCounterHiRes();
    input.clear();
    if (sendLock.tryEnter())
    {
        takeQueued (input, now, samples, rate);
        sendLock.exit();
    }
    input.addEvents (fromSequencer, 0, samples, 0);
    fromSequencer.clear();

    if (left.size() < (size_t) samples) { left.resize ((size_t) samples); right.resize ((size_t) samples); }
    float* const to[] = { left.data(), right.data() };
    instrument.process (to, 2, nullptr, 0, samples, rate, input, output);

    if (channels == 1)
    {
        if (out[0] != nullptr)
            for (const auto* from : to) juce::FloatVectorOperations::addWithMultiply (out[0], from, 0.5f * gain, samples);
    }
    else
        for (int c = 0; c < juce::jmin (2, channels); ++c)
            if (out[c] != nullptr) juce::FloatVectorOperations::addWithMultiply (out[c], to[c], gain, samples);

    for (const auto m : output) said.emplace_back (m.data, m.numBytes, 0.001 * now + m.samplePosition / rate);
    if (! said.empty() && saidLock.tryEnter())
    {
        saidQueue.insert (saidQueue.end(), said.begin(), said.end());
        saidLock.exit();
        said.clear();
    }
    if (juce::Time::getMillisecondCounterHiRes() - now > 1000.0 * samples / rate) ++late;
}

//== setting it up =============================================================
void EmulatorSetup::start (const juce::File& syx, std::function<void (const juce::String&)> progress,
                           std::function<void (const juce::String&)> finished)
{
    if (const auto r = EmulatedDigitakt::addOs (syx); r.failed()) { finished (r.getErrorMessage()); return; }
    onProgress = std::move (progress);
    onFinished = std::move (finished);
    // It is tried once with nothing kept, which also prepares later starts.
    trial = std::make_unique<EmulatedDigitakt> (EmulatedDigitakt::Keeping::hostState);
    trial->addChangeListener (this);
    trial->switchOn();
}

void EmulatorSetup::changeListenerCallback (juce::ChangeBroadcaster*)
{
    if (trial == nullptr) return;
    const auto s = trial->state();
    const auto t = trial->text();
    if (s == EmulatedDigitakt::State::starting) { if (onProgress && t.isNotEmpty()) onProgress (t); return; }
    if (s == EmulatedDigitakt::State::off) return;
    const auto f = std::move (onFinished);
    juce::MessageManager::callAsync ([old = std::shared_ptr<EmulatedDigitakt> (trial.release())] {});
    if (f) f (s == EmulatedDigitakt::State::running ? juce::String() : t);
}
