/*
    EmulatedDigitakt.cpp

    SPDX-License-Identifier: GPL-3.0-or-later
*/

#include "EmulatedDigitakt.h"

#include <algorithm>

#include <juce_audio_formats/juce_audio_formats.h>

#include "../AppFolder.h"
#include "Drive.h"

using digiemu::Digitakt;

namespace
{
    // What is kept: this, the OS's build, the card's stamp, and then packed the
    // session and, for hosts, the card.
    constexpr char stateMagic[] = "DTKEMU";
    constexpr int stateFormat = 1;          // another one when Machine::sync changes

    juce::File osFile()      { return EmulatedDigitakt::folder().getChildFile ("Digitakt_OS.syx"); }
    /** Every OS that was added stays, for the projects of DAWs made with it. */
    juce::File osOfBuild (const juce::String& build)
        { return EmulatedDigitakt::folder().getChildFile ("Digitakt_OS_" + juce::File::createLegalFileName (build) + ".syx"); }
    juce::File cardFile()    { return EmulatedDigitakt::folder().getChildFile ("plusdrive.card"); }
    juce::File sessionFile() { return EmulatedDigitakt::folder().getChildFile ("session.state"); }
    juce::File factoryFile() { return EmulatedDigitakt::folder().getChildFile ("factory.state"); }

    std::vector<uint8_t> bytesOf (const juce::File& f)
    {
        juce::MemoryBlock b;
        f.loadFileAsData (b);
        const auto* p = static_cast<const uint8_t*> (b.getData());
        return { p, p + b.getSize() };
    }

    struct GaveUp {};

    /** The build a saved state belongs to. */
    juce::String buildOf (const juce::MemoryBlock& saved)
    {
        juce::MemoryInputStream i (saved, false);
        if (i.readString() != stateMagic) return {};
        i.readInt();
        return i.readString();
    }

    void keepOs (const juce::File& f)
    {
        try
        {
            const auto to = osOfBuild (juce::String (digiemu::OsFile::read (bytesOf (f)).build));
            if (! to.existsAsFile()) f.copyFileTo (to);
        }
        catch (const std::exception&) {}
    }

    bool isOwnRate (double rate) { return std::abs (rate - Digitakt::sampleRate) < 0.01; }
}

juce::File EmulatedDigitakt::folder()
{
    const auto other = juce::SystemStats::getEnvironmentVariable ("DIGITAKT_EMULATOR", {});
    return other.isNotEmpty() ? juce::File (other) : appFolder().getChildFile ("digitakt");
}

bool EmulatedDigitakt::hasOs() { return osFile().existsAsFile(); }

juce::Result EmulatedDigitakt::addOs (const juce::File& f)
{
    try { digiemu::OsFile::read (bytesOf (f)); }
    catch (const std::exception& e) { return juce::Result::fail (e.what()); }
    if (const auto r = folder().createDirectory(); r.failed()) return r;
    if (hasOs()) keepOs (osFile());
    if (f != osFile() && ! f.copyFileTo (osFile())) return juce::Result::fail ("The file could not be copied to " + folder().getFullPathName());
    keepOs (osFile());
    factoryFile().deleteFile();
    return juce::Result::ok();
}

EmulatedDigitakt::Os EmulatedDigitakt::currentOs()
{
    if (hasOs())
        try
        {
            const auto os = digiemu::OsFile::read (bytesOf (osFile()));
            return { osFile(), juce::String (os.version), juce::String (os.build) };
        }
        catch (const std::exception&) {}
    return {};
}

juce::Time EmulatedDigitakt::osChangedAt() { return hasOs() ? osFile().getLastModificationTime() : juce::File().getLastModificationTime(); }

juce::File EmulatedDigitakt::osFolder()
{
    const auto path = folder().getChildFile ("os-folder.txt").loadFileAsString().trim();
    return juce::File::isAbsolutePath (path) ? juce::File (path) : juce::File();
}

void EmulatedDigitakt::setOsFolder (const juce::File& f)
{
    const auto note = folder().getChildFile ("os-folder.txt");
    if (f == juce::File()) { note.deleteFile(); return; }
    if (folder().createDirectory().wasOk()) note.replaceWithText (f.getFullPathName());
}

std::vector<EmulatedDigitakt::Os> EmulatedDigitakt::findOs (const juce::File& where)
{
    std::vector<Os> all;
    if (! where.isDirectory()) return all;
    int looked = 0;
    for (const auto& e : juce::RangedDirectoryIterator (where, false, "*", juce::File::findFiles))
    {
        const auto f = e.getFile();
        // An OS has more than a megabyte. Patterns and sounds are far smaller.
        if (! f.hasFileExtension ("syx") || f.getSize() < 300000 || f.getSize() > 8000000 || ++looked > 50) continue;
        try
        {
            const auto os = digiemu::OsFile::read (bytesOf (f));
            all.push_back ({ f, juce::String (os.version), juce::String (os.build) });
        }
        catch (const std::exception&) {}
    }
    std::sort (all.begin(), all.end(), [] (const Os& a, const Os& b) { return a.build != b.build ? a.build > b.build : a.file.getFileName() < b.file.getFileName(); });
    return all;
}

void EmulatedDigitakt::takeOsFromFolder()
{
    if (hasOs()) return;
    if (const auto all = findOs (osFolder()); ! all.empty()) addOs (all.front().file);
}

juce::File EmulatedDigitakt::whereToLook()
{
    const auto f = osFolder();
    return f.isDirectory() ? f : juce::File::getSpecialLocation (juce::File::userHomeDirectory);
}

bool EmulatedDigitakt::hasSession() { return hasOs() && sessionFile().existsAsFile(); }

juce::String EmulatedDigitakt::aboutChangingOs()
{
    return "The Digitakt starts again from its +Drive for this. Projects and samples stay, but what you have changed "
           "since you last saved the project on the Digitakt is lost.\n\nGo on?";
}

//==============================================================================
EmulatedDigitakt::EmulatedDigitakt (Keeping k) : juce::Thread ("Digitakt"), keeping (k)
{
    message.reserve (65536);
    startThread();
}

EmulatedDigitakt::~EmulatedDigitakt()
{
    removeAllChangeListeners();
    switchOffAndWait();
    stopThread (20000);
}

void EmulatedDigitakt::say (State s, const juce::String& t)
{
    { const juce::ScopedLock sl (textLock); said = t; }
    current.store (s);
    sendChangeMessage();
}

void EmulatedDigitakt::job (std::function<void()> f)
{
    { const juce::ScopedLock sl (jobLock); jobs.push_back (std::move (f)); }
    notify();
}

void EmulatedDigitakt::run()
{
    while (! threadShouldExit())
    {
        std::function<void()> next;
        {
            const juce::ScopedLock sl (jobLock);
            if (! jobs.empty()) { next = std::move (jobs.front()); jobs.pop_front(); }
        }
        if (next) { next(); continue; }

        if (crash.exchange (false)) say (State::failed, "The Digitakt's OS has crashed. Switch it off and on.");

        // When something was saved on the Digitakt, it goes to the disk once
        // the OS has been done with it for a few seconds.
        if (keeping == Keeping::files && state() == State::running)
        {
            const auto now = juce::Time::getMillisecondCounter();
            const auto writes = cardWrites.load();
            if (writes != writesSeen) { writesSeen = writes; writesSince = now; }
            else if (writes != writesKept && now - writesSince > 4000)
            {
                writesKept = writes;
                digiemu::Card* card = nullptr;
                std::vector<digiemu::Card::Change> changes;
                {
                    const juce::ScopedLock sl (engineLock);
                    if (engine != nullptr) { card = &engine->machine->card; changes = card->takeChanges(); }
                }
                // Only this thread ever takes the engine away.
                try { if (card != nullptr) card->store (changes); }
                catch (const std::exception& e) { say (State::running, e.what()); }
            }
        }
        // Nobody plays it: no sound card, or a DAW that has stopped its audio.
        // The panel is to go on working all the same.
        if (state() == State::running && juce::Time::getMillisecondCounter() - lastPlayed.load() > 300) playSilently();
        else wait (200);
    }
}

void EmulatedDigitakt::playSilently()
{
    constexpr int block = 480;
    std::vector<float> l ((size_t) block), r ((size_t) block);
    float* const out[] = { l.data(), r.data() };
    const juce::MidiBuffer in;
    juce::MidiBuffer back;
    const auto began = juce::Time::getMillisecondCounterHiRes();
    for (int i = 0; i < 20 && ! threadShouldExit(); ++i)
    {
        const auto before = lastPlayed.load();
        process (out, 2, nullptr, 0, block, (double) Digitakt::sampleRate, in, back);
        lastPlayed.store (before);              // this does not count
        const auto ahead = began + 10.0 * (i + 1) - juce::Time::getMillisecondCounterHiRes();
        if (ahead > 1.0) juce::Thread::sleep ((int) ahead);
    }
}

//== power =====================================================================
void EmulatedDigitakt::switchOn()
{
    if (state() == State::running || state() == State::starting) return;
    ++wish;
    say (State::starting, {});
    job ([this] { start(); });
}

void EmulatedDigitakt::changeOs()
{
    if (state() == State::running || state() == State::starting) switchOffAndWait();
    newestOs = true;
    switchOn();
}

void EmulatedDigitakt::switchOff()
{
    ++wish;
    job ([this]
    {
        std::unique_ptr<Digitakt> d;
        {
            const juce::ScopedLock sl (engineLock);
            d = std::move (engine);
        }
        juce::String problem;
        if (d != nullptr && ! d->crashed())
        {
            try
            {
                if (keeping == Keeping::hostState) waitingState = pack (*d, true);
                else
                {
                    d->machine->card.flush();
                    juce::TemporaryFile t (sessionFile());
                    const auto b = pack (*d, false);
                    if (! t.getFile().replaceWithData (b.getData(), b.getSize()) || ! t.overwriteTargetFileWithTemporary())
                        problem = "The session could not be saved in " + folder().getFullPathName();
                }
            }
            catch (const std::exception& e) { problem = e.what(); }
        }
        d.reset();
        filesLock.reset();
        say (problem.isEmpty() ? State::off : State::failed, problem);
    });
}

void EmulatedDigitakt::switchOffAndWait()
{
    if (! isThreadRunning()) return;
    juce::WaitableEvent done;
    switchOff();
    job ([&done] { done.signal(); });
    done.wait (30000);
}

/** On the worker. Ends with an instrument that runs, or says why not. */
void EmulatedDigitakt::start()
{
    const int mine = wish.load();
    try
    {
        {
            const juce::ScopedLock sl (engineLock);
            engine.reset();
        }
        if (! hasOs()) { say (State::failed, "The Digitakt needs its operating system, a file from elektron.se."); return; }
        say (State::starting, {});
        std::unique_ptr<Digitakt> d;
        juce::MemoryBlock saved;
        { const juce::ScopedLock sl (engineLock); saved = waitingState; }
        os = digiemu::OsFile::read (bytesOf (osFile()));
        // A DAW's project goes on with the OS it was saved with.
        if (const auto build = buildOf (saved); ! newestOs.load() && build.isNotEmpty() && build != juce::String (os.build))
            if (const auto other = osOfBuild (build); other.existsAsFile()) os = digiemu::OsFile::read (bytesOf (other));
        const auto name = "Digitakt OS " + juce::String (os.version);

        if (keeping == Keeping::files) d = fromFiles();
        else if (saved.getSize() > 0)
        {
            d = std::make_unique<Digitakt>();
            if (! restore (*d, saved.getData(), saved.getSize(), true)) d = boot (std::move (d), "Starting the Digitakt");
        }
        else d = factory();
        if (mine != wish.load()) return;
        exchange (std::move (d));
        newestOs = false;
        say (State::running, name);
    }
    catch (const GaveUp&) {}
    catch (const std::exception& e)
    {
        filesLock.reset();
        say (State::failed, e.what());
    }
}

void EmulatedDigitakt::exchange (std::unique_ptr<Digitakt> d)
{
    { const juce::ScopedLock sl (eventLock); events.clear(); }
    writesSeen = writesKept = d->machine->card.writes;
    cardWrites.store (writesSeen);
    const juce::ScopedLock sl (engineLock);
    engine = std::move (d);
}

std::unique_ptr<Digitakt> EmulatedDigitakt::boot (std::unique_ptr<Digitakt> d, const juce::String& what)
{
    const int mine = wish.load();
    int shownPercent = -1;
    const bool ok = d->start (os, [&] (double done)
    {
        if (const int p = (int) (done * 20) * 5; p != shownPercent) { shownPercent = p; say (State::starting, what + ", " + juce::String (p) + " %"); }
        return mine == wish.load() && ! threadShouldExit();
    });
    if (! ok) throw GaveUp();
    return d;
}

/** One that has just been switched on for the first time. */
std::unique_ptr<Digitakt> EmulatedDigitakt::factory()
{
    auto d = std::make_unique<Digitakt>();
    juce::MemoryBlock b;
    if (factoryFile().loadFileAsData (b) && b.getSize() > 0)
    {
        try { if (restore (*d, b.getData(), b.getSize(), true)) return d; }
        catch (const std::exception&) {}
        d = std::make_unique<Digitakt>();
    }
    d = boot (std::move (d), "Starting the Digitakt for the first time");
    juce::TemporaryFile t (factoryFile());
    b = pack (*d, true);
    if (t.getFile().replaceWithData (b.getData(), b.getSize())) t.overwriteTargetFileWithTemporary();
    return d;
}

std::unique_ptr<Digitakt> EmulatedDigitakt::fromFiles()
{
    filesLock = std::make_unique<juce::InterProcessLock> ("digitakt-" + juce::String::toHexString (folder().getFullPathName().hashCode64()));
    if (! filesLock->enter (3000)) { filesLock.reset(); throw std::runtime_error ("It is already running in another window."); }

    auto d = std::make_unique<Digitakt>();
    auto& card = d->machine->card;
    card.open (cardFile().getFullPathName().toStdString());
    if (card.isEmpty())
    {
        auto f = factory();
        const auto all = f->machine->card.contents();
        card.setContents (all.data(), all.size());
        card.flush();
        d->load (os, f->save());
        return d;
    }
    juce::MemoryBlock b;
    if (sessionFile().loadFileAsData (b))
    {
        try { if (restore (*d, b.getData(), b.getSize(), false)) return d; }
        catch (const std::exception&)
        {
            d = std::make_unique<Digitakt>();
            d->machine->card.open (cardFile().getFullPathName().toStdString());
        }
    }
    return boot (std::move (d), "Starting the Digitakt");
}

//== keeping ===================================================================
juce::MemoryBlock EmulatedDigitakt::pack (Digitakt& d, bool withCard)
{
    juce::MemoryBlock b;
    juce::MemoryOutputStream o (b, false);
    o.writeString (stateMagic);
    o.writeInt (stateFormat);
    o.writeString (os.build);
    o.writeString (os.version);
    o.writeInt64 (withCard ? 0 : (juce::int64) d.machine->card.stamp());
    juce::GZIPCompressorOutputStream z (o, 1);
    const auto session = d.save();
    z.writeInt64 ((juce::int64) session.size());
    z.write (session.data(), session.size());
    if (withCard)
    {
        const auto card = d.machine->card.contents();
        z.writeInt64 ((juce::int64) card.size());
        z.write (card.data(), card.size());
    }
    z.flush();
    o.flush();
    return b;
}

bool EmulatedDigitakt::restore (Digitakt& d, const void* data, size_t size, bool withCard)
{
    juce::MemoryInputStream i (data, size, false);
    if (i.readString() != stateMagic) throw std::runtime_error ("This is not a saved state of the emulated Digitakt.");
    const int format = i.readInt();
    const auto build = i.readString();
    i.readString();
    const auto stamp = (juce::uint64) i.readInt64();

    juce::GZIPDecompressorInputStream z (i);
    const auto part = [&z]
    {
        const auto n = z.readInt64();
        if (n < 0 || n > ((juce::int64) 3 << 30)) throw std::runtime_error ("The saved state is damaged.");
        std::vector<uint8_t> v ((size_t) n);
        for (size_t at = 0; at < v.size();)
        {
            const int got = z.read (v.data() + at, (int) juce::jmin<size_t> (v.size() - at, 1 << 24));
            if (got <= 0) throw std::runtime_error ("The saved state is cut off.");
            at += (size_t) got;
        }
        return v;
    };
    const auto session = part();
    if (withCard) { const auto card = part(); d.machine->card.setContents (card.data(), card.size()); }

    // What was in the memory is only good together with the same OS and the
    // same card. Without it, the Digitakt starts from what is on its +Drive.
    if (format != stateFormat || build != juce::String (os.build)) return false;
    if (! withCard && stamp != d.machine->card.stamp()) return false;
    d.load (os, session);
    return true;
}

void EmulatedDigitakt::getState (juce::MemoryBlock& out)
{
    const juce::ScopedLock sl (engineLock);
    if (engine != nullptr && ! engine->crashed()) out = pack (*engine, true);
    else out = waitingState;
}

void EmulatedDigitakt::setState (const void* data, size_t size)
{
    { const juce::ScopedLock sl (engineLock); waitingState.replaceAll (data, size); }
    ++wish;
    say (State::starting, {});
    job ([this] { start(); });
}

//== samples ===================================================================
namespace
{
    /** Any audio file as the Digitakt wants it: mono, 48 kHz, 16 bits. */
    std::vector<int16_t> readSample (juce::AudioFormatManager& formats, const juce::File& f)
    {
        std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (f));
        if (r == nullptr) throw std::runtime_error ("not an audio file that can be read");
        const auto most = (juce::int64) (r->sampleRate * 60 * 12);
        if (r->lengthInSamples <= 0) throw std::runtime_error ("there is no sound in it");
        if (r->lengthInSamples > most) throw std::runtime_error ("longer than the Digitakt's memory");
        const int n = (int) r->lengthInSamples;
        juce::AudioBuffer<float> b ((int) juce::jmin (2u, r->numChannels), n + 400);
        b.clear();
        r->read (&b, 0, n, 0, true, true);
        if (b.getNumChannels() > 1) { b.addFrom (0, 0, b, 1, 0, n); b.applyGain (0, 0, n, 0.5f); }

        const auto ratio = r->sampleRate / Digitakt::sampleRate;
        const int length = (int) std::ceil (n / ratio);
        std::vector<float> out ((size_t) length);
        if (isOwnRate (r->sampleRate)) std::copy_n (b.getReadPointer (0), length, out.begin());
        else
        {
            // The interpolator is late by its length; that much is thrown away.
            juce::Interpolators::WindowedSinc s;
            const int late = (int) std::lround (s.getBaseLatency() / ratio);
            std::vector<float> all ((size_t) (length + late));
            s.process (ratio, b.getReadPointer (0), all.data(), length + late, n + 400, 0);
            std::copy_n (all.begin() + late, length, out.begin());
        }
        std::vector<int16_t> pcm (out.size());
        for (size_t i = 0; i < out.size(); ++i) pcm[i] = (int16_t) juce::roundToInt (juce::jlimit (-1.0f, 1.0f, out[i]) * 32767.0f);
        return pcm;
    }
}

void EmulatedDigitakt::addSamples (const juce::Array<juce::File>& files, std::function<void (const juce::String&)> done)
{
    job ([this, files, after = std::move (done)]
    {
        const auto tell = [&after] (const juce::String& t) { juce::MessageManager::callAsync ([then = after, t] { if (then) then (t); }); };
        if (state() != State::running) { tell ("The Digitakt has to be running."); return; }

        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        struct Ready { juce::String name; std::vector<int16_t> pcm; };
        std::vector<Ready> ready;
        juce::StringArray problems;
        for (const auto& f : files)
        {
            try { ready.push_back ({ f.getFileNameWithoutExtension(), readSample (formats, f) }); }
            catch (const std::exception& e) { problems.add (f.getFileName() + ": " + e.what()); }
        }
        size_t added = 0;
        if (! ready.empty())
        {
            std::vector<Digitakt::NewSample> samples;
            for (const auto& r : ready) samples.push_back ({ r.name.toStdString(), &r.pcm });
            std::vector<digiemu::Drive::Sample> places;
            try
            {
                if (place (samples, places)) added = samples.size();
                else problems.add ("The Digitakt is busy with its +Drive. Try it again in a moment.");
            }
            catch (const std::exception& e) { problems.add (e.what()); }
        }
        juce::String t;
        if (added > 0) t << (added == 1 ? juce::String ("One sample is") : juce::String ((int) added) + " samples are")
                         << " now on the +Drive, in the folder \"incoming\" (GLOBAL > SAMPLES).";
        if (! problems.isEmpty()) t << (t.isEmpty() ? "" : "\n\n") << "Left out:\n" << problems.joinIntoString ("\n");
        tell (t);
    });
}

//== a pattern with its samples ================================================
/*  The settings of a project hold the list of its 128 sample slots. The
    Digitakt takes them at any time, except while it waits for something else in
    SYSEX RECEIVE, and loads what is new in the list. */
namespace
{
    constexpr std::array<juce::uint8, 6> dumpHead { 0xf0, 0x00, 0x20, 0x3c, 0x0a, 0x00 };
    constexpr juce::uint8 settingsDump = 0x54, settingsRequest = 0x64;
    constexpr size_t settingsSize = 2560, slotBytes = 16;

    std::vector<juce::uint8> unpack (const std::vector<juce::uint8>& m)
    {
        std::vector<juce::uint8> out;
        for (size_t i = 10; i + 5 < m.size(); i += 8)
            for (size_t k = 1; k < 8 && i + k + 5 < m.size(); ++k) out.push_back ((juce::uint8) (m[i + k] | ((m[i] >> (7 - k) & 1) << 7)));
        return out;
    }

    std::vector<juce::uint8> repack (const std::vector<juce::uint8>& head, const std::vector<juce::uint8>& data)
    {
        std::vector<juce::uint8> m (head.begin(), head.begin() + 10);
        for (size_t i = 0; i < data.size(); i += 7)
        {
            const auto n = juce::jmin<size_t> (7, data.size() - i), top = m.size();
            m.push_back (0);
            for (size_t k = 0; k < n; ++k)
            {
                m[top] = (juce::uint8) (m[top] | (data[i + k] >> 7) << (6 - k));
                m.push_back (data[i + k] & 127);
            }
        }
        unsigned sum = 0;
        for (size_t i = 10; i < m.size(); ++i) sum += m[i];
        const auto count = (unsigned) m.size() - 10 + 5;
        for (const auto v : { sum >> 7, sum, count >> 7, count }) m.push_back ((juce::uint8) (v & 127));
        m.push_back (0xf7);
        return m;
    }
}

void EmulatedDigitakt::letPass (int ms)
{
    const auto until = juce::Time::getMillisecondCounter() + (juce::uint32) ms;
    while (! threadShouldExit() && state() == State::running && juce::Time::getMillisecondCounter() < until)
    {
        if (juce::Time::getMillisecondCounter() - lastPlayed.load() > 300) playSilently();
        else juce::Thread::sleep (5);
    }
}

bool EmulatedDigitakt::place (const std::vector<Digitakt::NewSample>& samples, std::vector<digiemu::Drive::Sample>& places)
{
    for (int tries = 0; tries < 40 && state() == State::running && ! threadShouldExit(); ++tries)
    {
        {
            const juce::ScopedLock sl (engineLock);
            if (engine != nullptr && engine->addSamples (samples, places)) return true;
        }
        letPass (100);
    }
    return false;
}

void EmulatedDigitakt::tellDigitakt (const std::vector<juce::uint8>& m)
{
    const juce::ScopedLock sl (talkLock);
    toSay.insert (toSay.end(), m.begin(), m.end());
}

std::vector<juce::uint8> EmulatedDigitakt::askForSettings()
{
    {
        const juce::ScopedLock sl (talkLock);
        expecting = true;
        answer.clear();
        toSay.insert (toSay.end(), dumpHead.begin(), dumpHead.end());
        constexpr juce::uint8 rest[] = { settingsRequest, 1, 1, 0, 0, 0, 0, 5, 0xf7 };
        toSay.insert (toSay.end(), std::begin (rest), std::end (rest));
    }
    for (int t = 0; t < 300 && state() == State::running; ++t)
    {
        letPass (10);
        const juce::ScopedLock sl (talkLock);
        if (! expecting) return std::move (answer);
    }
    const juce::ScopedLock sl (talkLock);
    expecting = false;
    throw std::runtime_error ("The Digitakt does not answer. Is it in the middle of something?");
}

void EmulatedDigitakt::setSlots (const std::vector<SlotSample>& samples, const std::vector<digiemu::Drive::Sample>& places)
{
    size_t list = 0;
    const auto read = [&]
    {
        auto m = askForSettings();
        auto raw = unpack (m);
        raw.resize (juce::jmin (raw.size(), settingsSize));
        // Known since the first OS, where it began a byte earlier.
        if (raw.size() < settingsSize || raw[0] != 0 || raw[1] != 0 || raw[2] != 0 || raw[3] > 8)
            throw std::runtime_error ("The project's settings have a format that is not known.");
        list = raw[3] == 0 ? 69 : 70;
        return std::make_pair (std::move (m), std::move (raw));
    };
    const auto enter = [&] (std::vector<juce::uint8>& raw)
    {
        bool changed = false;
        for (size_t i = 0; i < samples.size(); ++i)
        {
            std::array<juce::uint8, slotBytes> e {};
            const juce::uint32 words[] = { places[i].inode, places[i].hash, places[i].size, 0 };
            for (size_t k = 0; k < slotBytes; ++k) e[k] = (juce::uint8) (words[k / 4] >> (24 - 8 * (k % 4)));
            const auto at = raw.begin() + (std::ptrdiff_t) (list + (size_t) samples[i].slot * slotBytes);
            if (std::equal (e.begin(), e.end() - 4, at)) continue;
            std::copy (e.begin(), e.end(), at);
            changed = true;
        }
        return changed;
    };

    for (int tries = 0; tries < 8; ++tries)
    {
        auto now = read();
        if (! enter (now.second)) return;
        // It waits for a pattern or a sound: NO leads out of there.
        if (tries > 0)
        {
            key (digiemu::keyNo, true);   letPass (80);
            key (digiemu::keyNo, false);  letPass (250);
        }
        tellDigitakt (repack (now.first, now.second));
        letPass (400);
    }
    throw std::runtime_error ("The Digitakt does not take the samples into its project. Leave the menu it is in and send again.");
}

void EmulatedDigitakt::take (std::vector<SlotSample> samples, std::vector<std::vector<juce::uint8>> dumps, std::function<void (const juce::String&)> done)
{
    ++takes;
    job ([this, all = std::move (samples), patterns = std::move (dumps), after = std::move (done)]
    {
        juce::String problem;
        try
        {
            if (state() != State::running) throw std::runtime_error ("The Digitakt has to be running.");
            if (! all.empty())
            {
                std::vector<Digitakt::NewSample> samplesHere;
                for (const auto& s : all) samplesHere.push_back ({ s.name.toStdString(), &s.pcm });
                std::vector<digiemu::Drive::Sample> places;
                if (! place (samplesHere, places)) throw std::runtime_error ("The Digitakt is busy with its +Drive. Try it again in a moment.");
                setSlots (all, places);
            }
            for (const auto& d : patterns)
            {
                tellDigitakt (d);
                // So fast MIDI is here, and a moment to write it down.
                letPass ((int) (d.size() * 1000 / (3125 * 8)) + 300);
            }
            if (state() != State::running) throw std::runtime_error ("The Digitakt was switched off.");
        }
        catch (const std::exception& e) { problem = e.what(); }
        --takes;
        juce::MessageManager::callAsync ([after, problem] { if (after) after (problem); });
    });
}

//== looking ===================================================================
bool EmulatedDigitakt::picture (Picture& p) const
{
    const juce::ScopedLock sl (pictureLock);
    if (p.number == shown.number) return false;
    p = shown;
    return true;
}

//== playing ===================================================================
int EmulatedDigitakt::latency (double rate)
{
    return isOwnRate (rate) ? 0 : juce::roundToInt (100.0 * rate / Digitakt::sampleRate);
}

void EmulatedDigitakt::process (float* const* out, int channels, const float* const* in, int inChannels, int samples, double rate,
                                const juce::MidiBuffer& midiIn, juce::MidiBuffer& midiOut, bool wait)
{
    lastPlayed.store (juce::Time::getMillisecondCounter());
    midiOut.clear();
    for (int c = 0; c < channels; ++c) if (out[c] != nullptr) juce::FloatVectorOperations::clear (out[c], samples);

    // Others hold the lock for milliseconds at most, except to save.
    bool have = engineLock.tryEnter();
    if (! have)
    {
        const auto until = juce::Time::getHighResolutionTicks()
                         + (wait ? juce::Time::getHighResolutionTicksPerSecond() * 10 : (juce::int64) (0.5 * samples / rate * (double) juce::Time::getHighResolutionTicksPerSecond()));
        while (! have && juce::Time::getHighResolutionTicks() < until) { juce::Thread::yield(); have = engineLock.tryEnter(); }
    }
    if (! have) return;
    struct Leave { juce::CriticalSection& l; ~Leave() { l.exit(); } } leave { engineLock };
    if (engine == nullptr || engine->crashed()) return;
    auto& d = *engine;

    if (eventLock.tryEnter())
    {
        for (const auto& e : events) if (e.knob) d.turn (e.number, e.value); else d.key (e.number, e.value != 0);
        events.clear();
        eventLock.exit();
    }

    if (std::abs (rate - lastRate) > 0.01)
    {
        lastRate = rate;
        for (int c = 0; c < 2; ++c) { stock[c].clear(); inStock[c].clear(); resampler[c].reset(); inResampler[c].reset(); }
    }
    const bool straight = isOwnRate (rate);
    const double ratio = Digitakt::sampleRate / rate;
    const int had = (int) stock[0].size();
    const int frames = straight ? samples : juce::jmax (0, (int) std::ceil (samples * ratio) + 2 - had);

    if (in != nullptr && inChannels > 0)
    {
        if (straight) d.feedInput (in[0], in[juce::jmin (1, inChannels - 1)], samples);
        else if (frames > 0)
        {
            for (int c = 0; c < 2; ++c)
            {
                const auto* x = in[juce::jmin (c, inChannels - 1)];
                auto& s = inStock[c];
                s.insert (s.end(), x, x + samples);
                scratch[c].assign ((size_t) frames, 0.0f);
                if ((double) s.size() >= frames / ratio + 1)
                {
                    const int used = inResampler[c].process (1.0 / ratio, s.data(), scratch[c].data(), frames, (int) s.size(), 0);
                    s.erase (s.begin(), s.begin() + juce::jmin (used, (int) s.size()));
                }
            }
            d.feedInput (scratch[0].data(), scratch[1].data(), frames);
        }
    }

    if (talkLock.tryEnter())
    {
        if (! toSay.empty()) d.midiIn (toSay.data(), toSay.size());
        toSay.clear();
        talkLock.exit();
    }
    for (const auto m : midiIn)
        d.midiIn (m.data, (size_t) m.numBytes, juce::jlimit (0, juce::jmax (0, frames - 1), (int) (m.samplePosition * ratio)));

    bool ok = true;
    if (straight)
        ok = d.process (channels > 0 ? out[0] : nullptr, channels > 1 ? out[1] : nullptr, samples);
    else
    {
        if (frames > 0)
        {
            for (auto& s : stock) s.resize ((size_t) (had + frames));
            ok = d.process (stock[0].data() + had, stock[1].data() + had, frames);
        }
        for (int c = 0; c < 2; ++c)
        {
            auto& s = stock[c];
            float* to = c < channels ? out[c] : nullptr;
            if (to == nullptr) { scratch[c].resize ((size_t) samples); to = scratch[c].data(); }
            const int used = resampler[c].process (ratio, s.data(), to, samples, (int) s.size(), 0);
            s.erase (s.begin(), s.begin() + juce::jmin (used, (int) s.size()));
        }
    }
    if (! ok) crash.store (true);
    const float g = volume.load();
    for (int c = 0; c < juce::jmin (2, channels); ++c) if (out[c] != nullptr) juce::FloatVectorOperations::multiply (out[c], g, samples);

    for (const auto& b : d.midiOut)
    {
        // A dump comes in over many blocks; a clock may be in the middle of it.
        const int at = juce::jlimit (0, juce::jmax (0, samples - 1), (int) (b.frame / ratio));
        if (b.byte >= 0xf8) { midiOut.addEvent (&b.byte, 1, at); continue; }
        if (b.byte >= 0x80 && b.byte != 0xf7)
        {
            message.clear();
            runningStatus = b.byte < 0xf0 ? b.byte : (juce::uint8) 0;
        }
        else if (message.empty())
        {
            if (runningStatus == 0) continue;
            message.push_back (runningStatus);
        }
        if (message.size() < 1u << 20) message.push_back (b.byte);
        const bool sysex = message[0] == 0xf0;
        if (sysex ? b.byte == 0xf7 : (int) message.size() >= juce::MidiMessage::getMessageLengthFromFirstByte (message[0]))
        {
            bool ours = false;
            if (message.size() > 20 && message[6] == settingsDump && std::equal (dumpHead.begin(), dumpHead.end(), message.begin()))
            {
                const juce::ScopedLock sl (talkLock);
                if (std::exchange (expecting, false)) { answer = message; ours = true; }
            }
            if (! ours) midiOut.addEvent (message.data(), (int) message.size(), at);
            message.clear();
        }
    }
    cardWrites.store (d.machine->card.writes);

    if (d.pictures != seen && pictureLock.tryEnter())
    {
        seen = d.pictures;
        for (int y = 0; y < 64; ++y) for (int x = 0; x < 128; ++x) shown.screen[(size_t) y][(size_t) x] = d.pixel (x, y) ? 1 : 0;
        for (int i = 0; i < Digitakt::numLeds; ++i) shown.leds[(size_t) i] = d.led (i);
        ++shown.number;
        pictureLock.exit();
    }
}
