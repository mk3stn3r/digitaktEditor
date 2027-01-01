#include "Session.h"

#include "../EmulatorSend.h"

#include "../Log.h"
#include "../PatternRenderer.h"
#include "../Recorder.h"
#include "../SampleProcessing.h"

namespace
{
    juce::String two (int n) { return juce::String (n).paddedLeft ('0', 2); }

    juce::File stepsFile (const juce::File& syx)
        { return syx.getSiblingFile (syx.getFileName() + ".steps"); }

    dtk::Bytes bytesOf (const juce::File& f)
    {
        juce::MemoryBlock mb;
        if (! f.loadFileAsData (mb)) return {};
        const auto* p = static_cast<const uint8_t*> (mb.getData());
        return { p, p + mb.getSize() };
    }
}

Session::Session()
{
    engine.setMidiSink (&sink);
    engine.setExternalAudio (&midi.emulator);
    EmulatedDigitakt::takeOsFromFolder();
    midi.emulator.onState = [this] { emulatorChanged(); };
    midi.setListener (this);
    requester.setListener (this);

    live.pattern     = [this] { return editor.get(); };
    live.groove      = [this]() -> dtk::Groove& { return grooveState; };
    live.aboutToEdit = [this] { history.breakCoalescing(); aboutToEdit(); };
    live.edited      = [this] { edited(); };

    std::unique_ptr<juce::XmlElement> device;
    sound = SoundSettings::load (SoundSettings::file(), device);
    engine.setGain (sound.gain);
    engine.setExternalClock (&link);
    show (1);
    link.setStartStopSync (sound.linkStartStop);
    if (sound.link) link.setEnabled (true, editor->tempo());
}

Session::~Session()
{
    if (audioOpen) devices.removeAudioCallback (&engine);
    engine.setMidiSink (nullptr);
    engine.setExternalAudio (nullptr);
    sink.output.store (nullptr);
    midi.setListener (nullptr);
    requester.setListener (nullptr);
}

//== document ==================================================================
dtk::ElkDump* Session::dump()
{
    return active >= 0 && active < (int) dumps.size() ? &dumps[(size_t) active] : nullptr;
}

Session::Snapshot Session::capture()
{
    Snapshot s;
    s.groove = grooveState;
    if (auto* d = dump(); d != nullptr && d->patternKit.has_value())
    {
        s.pattern = d->patternKit->toBytes();
        s.extraSteps = d->patternKit->extraSteps;
        if (! d->patternKit->second.empty()) s.second = d->patternKit->second.front().toBytes();
    }
    return s;
}

void Session::apply (const Snapshot& s)
{
    auto* d = dump();
    if (d == nullptr || s.pattern.empty()) return;
    auto restored = dtk::PatternKit::fromBytes (s.pattern, d->device);
    if (! s.second.empty())
    {
        restored.second.push_back (dtk::PatternKit::fromBytes (s.second, d->device));
        restored.extraSteps = s.extraSteps;
    }
    editor.reset();                       // it refers to what is replaced here
    d->patternKit = std::move (restored);
    d->refreshContent();
    editor = std::make_unique<dtk::PatternEditor> (*d->patternKit);
    grooveState = s.groove;
    edited();
}

void Session::aboutToEdit() { if (editor != nullptr) history.recordBeforeChange (capture()); }

void Session::edited()
{
    dirty = bankDirty = true;
    ++changes;
    refreshEngine();
}

void Session::undo()
{
    if (auto s = history.undo (capture())) { apply (*s); live.newUndoStep(); say ("Undo."); }
    else say ("Nothing to undo.");
}

void Session::redo()
{
    if (auto s = history.redo (capture())) { apply (*s); live.newUndoStep(); say ("Redo."); }
    else say ("Nothing to redo.");
}

void Session::refreshEngine()
{
    if (editor == nullptr) return;
    if (switchAtLoop) engine.queuePattern (editor->patternKit(), grooveState);
    else              engine.updateFromPattern (editor->patternKit(), grooveState);
}

/** Makes loaded data the document. Whatever was open is gone afterwards. */
bool Session::take (std::vector<dtk::ElkDump> fresh, const juce::String& what)
{
    int index = -1;
    for (size_t i = 0; i < fresh.size() && index < 0; ++i)
        if (fresh[i].patternKit.has_value()) index = (int) i;
    if (index < 0) { say (what + " contains no pattern.", true); return false; }

    live.end();
    editor.reset();
    dumps = std::move (fresh);
    active = index;
    auto& kit = *dumps[(size_t) index].patternKit;
    const bool each = dtk::takeTrackLengths (kit, grooveState);
    editor = std::make_unique<dtk::PatternEditor> (*dumps[(size_t) index].patternKit);
    history.clear();
    dirty = bankDirty = fromBank = false;
    ++changes;
    refreshEngine();
    say (what + " loaded." + (each ? " Its tracks have lengths of their own." : "")
              + (kit.pattern.hasOtherSpeeds() ? " Its SCALE is not 1x: the Digitakt plays it at another speed." : ""));
    return true;
}

void Session::newPattern()
{
    grooveState = {};
    currentFile = juce::File();
    take ({ dtk::makePatternKitDump (dtk::blankPatternKit(), bankNumber - 1) }, "New pattern");
}

bool Session::open (const juce::File& file)
{
    if (! file.existsAsFile()) { say ("There is no file " + file.getFullPathName(), true); return false; }

    if (file.hasFileExtension ("json"))
    {
        auto loaded = patternjson::read (file.loadFileAsString());
        if (! loaded.kit.has_value())
        {
            say (file.getFileName() + ": " + loaded.error, true);
            return false;
        }
        auto notes = loaded.notes;
        notes.addArray (restoreSamples (loaded));
        grooveState = loaded.groove;
        currentFile = juce::File();
        const auto device = loaded.kit->pattern.version.device;
        take ({ dtk::makePatternKitDump (*loaded.kit, loaded.slot, device) }, file.getFileName());
        if (! notes.isEmpty()) say (file.getFileName() + ": " + notes.joinIntoString ("; "), true);
        return true;
    }

    try
    {
        auto parsed = dtk::parseSysExFile (bytesOf (file));
        std::string error;
        if (const auto steps = stepsFile (file); steps.existsAsFile())
            dtk::readSecondHalves (steps.loadFileAsString().toStdString(), parsed, error);
        dtk::Groove g;
        dtk::Groove::loadFrom (dtk::Groove::sidecarPathFor (file.getFullPathName().toStdString()), g);

        const auto before = grooveState;
        grooveState = g;
        if (! take (std::move (parsed), file.getFileName())) { grooveState = before; return false; }
        currentFile = file;
        if (! error.empty()) say (juce::String (error) + ", so some of steps 65-128 are missing.", true);
        return true;
    }
    catch (const std::exception& e)
    {
        say (file.getFileName() + ": " + e.what(), true);
        return false;
    }
}

bool Session::saveSyx (const juce::File& file)
{
    auto* d = dump();
    if (d == nullptr) return false;
    d->refreshContent();

    const auto bytes = dtk::buildSysExFile (dumps);
    if (! file.replaceWithData (bytes.data(), bytes.size()))
        { say ("Could not write " + file.getFullPathName(), true); return false; }
    currentFile = file;

    const auto groovePath = dtk::Groove::sidecarPathFor (file.getFullPathName().toStdString());
    const bool grooveOk = grooveState.isDefault() ? (juce::File (groovePath).deleteFile(), true)
                                                  : grooveState.saveTo (groovePath);
    const auto text = dtk::writeSecondHalves (dumps);
    const auto steps = stepsFile (file);
    const bool stepsOk = text.empty() ? (! steps.exists() || steps.deleteFile())
                                      : steps.replaceWithText (juce::String (text));
    if (! grooveOk || ! stepsOk)
    {
        // Half a save is not a save, so the pattern stays marked as changed.
        say ("Wrote " + file.getFileName() + ", but not the "
             + (grooveOk ? "steps 65-128" : "groove") + " beside it.", true);
        return false;
    }
    dirty = false;
    say ("Wrote " + file.getFullPathName());
    return true;
}

juce::String Session::importMidi (const juce::File& file)
{
    if (editor == nullptr) return {};
    aboutToEdit();
    juce::String error;
    const auto result = importMidiFile (file, *editor, {}, error);
    if (error.isNotEmpty()) { say (file.getFileName() + ": " + error, true); return {}; }
    edited();
    say (file.getFileName() + " imported.");
    return result.summary();
}

bool Session::exportMidi (const juce::File& file, const dtk::gmidi::Options& options)
{
    const auto rendered = dtk::gmidi::renderToMidi (editor->patternKit(), grooveState, options);
    if (rendered.notesWritten == 0) { say ("The chosen tracks have no trigs.", true); return false; }
    const auto bytes = dtk::gmidi::writeSmf (rendered, file.getFileNameWithoutExtension().toStdString());
    if (! file.replaceWithData (bytes.data(), bytes.size()))
        { say ("Could not write " + file.getFullPathName(), true); return false; }
    say ("Wrote " + file.getFileName() + " - " + juce::String (rendered.notesWritten) + " notes, "
         + juce::String (rendered.seconds(), 2) + " s");
    return true;
}

int Session::defaultRepetitions() const
{
    return editor == nullptr ? 1 : juce::jmax (1, grooveState.passesUntilAligned (editor->length(), 16));
}

bool Session::exportWav (const juce::File& file, bool loop, int repetitions)
{
    dtk::RenderOptions options;
    options.sampleRate = SamplePool::rate;
    options.repetitions = juce::jlimit (1, 64, repetitions);
    options.mode = loop ? dtk::RenderOptions::Mode::loop : dtk::RenderOptions::Mode::tail;

    // The renderer adds nothing of its own, so shaping is applied first.
    std::vector<std::vector<float>> shaped ((size_t) SamplePool::numSlots);
    for (int s = SamplePool::firstUsableSlot; s <= SamplePool::lastUsableSlot; ++s)
        if (const auto* raw = pool.rawSamples (s))
            shaped[(size_t) s] = dtk::processSlot (*raw, pool.processing (s), SamplePool::rate);
    auto provider = [&shaped] (int s) -> const std::vector<float>*
    {
        return s < 0 || s >= (int) shaped.size() || shaped[(size_t) s].empty()
             ? nullptr : &shaped[(size_t) s];
    };

    const auto result = dtk::renderPattern (editor->patternKit(), grooveState, nullptr, provider, options);
    if (result.trigsPlaced == 0 || result.samples.empty())
        { say ("Nothing to render - no trig plays a loaded sample.", true); return false; }

    auto samples = dtk::rec::convertRate (result.samples, SamplePool::rate, sound.exportRate, loop);
    float peak = 0.0f;
    for (const float v : samples) peak = juce::jmax (peak, std::abs (v));
    if (peak > 1.0f) for (auto& v : samples) v *= 0.995f / peak;

    file.deleteFile();
    auto stream = std::unique_ptr<juce::FileOutputStream> (file.createOutputStream());
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> writer (stream == nullptr ? nullptr
        : wav.createWriterFor (stream.get(), sound.exportRate, 1, sound.wavBits, {}, 0));
    if (writer == nullptr) { say ("Could not write " + file.getFullPathName(), true); return false; }
    stream.release();
    const float* channel = samples.data();
    if (! writer->writeFromFloatArrays (&channel, 1, (int) samples.size()))
        { say ("Writing the WAV failed.", true); return false; }

    juce::String note = "Wrote " + file.getFileName() + " - " + juce::String (result.seconds(), 2)
                      + " s, " + juce::String (sound.exportRate) + " Hz, "
                      + juce::String (sound.wavBits) + " bit";
    if (result.wasLimited())
        note << ", turned down " << juce::String (-juce::Decibels::gainToDecibels (result.limiterGain), 1)
             << " dB to fit";
    say (note);
    return true;
}

//== patterns 01-99 ============================================================
juce::File Session::folder()
{
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
              .getChildFile ("Digitakt Patterns");
}

juce::File Session::fileFor (int n) { return folder().getChildFile ("pattern-" + two (n) + ".json"); }

void Session::selectNumber (int n)
{
    n = juce::jlimit (1, 99, n);
    if (n == bankNumber) return;
    if (dump() != nullptr)
    {
        live.end();
        editor.reset();
        parked[bankNumber] = { std::move (dumps), grooveState, currentFile, dirty, bankDirty, fromBank };
        dumps.clear();
        active = -1;
    }
    show (n);
}

void Session::show (int n)
{
    bankNumber = n;
    // While playing, the new pattern comes in when the current one ends.
    const juce::ScopedValueSetter<bool> atLoop (switchAtLoop, engine.isPlaying());

    if (auto it = parked.find (n); it != parked.end())
    {
        auto p = std::move (it->second);
        parked.erase (it);
        grooveState = p.groove;
        currentFile = p.currentFile;
        take (std::move (p.dumps), "Pattern " + two (n));
        dirty = p.dirty; bankDirty = p.bankDirty; fromBank = p.fromBank;
        if (currentUnsaved()) say ("Pattern " + two (n) + " - with your unsaved changes.");
        return;
    }
    if (const auto f = fileFor (n); f.existsAsFile())
    {
        if (open (f)) { fromBank = true; return; }
        const auto why = status;
        newPattern();
        say ("Could not load " + why + ". The file is untouched.", true);
        return;
    }
    newPattern();
    say ("Pattern " + two (n) + " is empty.");
}

Session::BankInfo Session::info (int n) const
{
    BankInfo i;
    i.stored = fileFor (n).existsAsFile();
    if (n == bankNumber) i.unsaved = currentUnsaved();
    else if (auto it = parked.find (n); it != parked.end())
        i.unsaved = unsaved (it->second.dirty, it->second.bankDirty, it->second.dumps.size());
    return i;
}

bool Session::wouldReplaceAnother() const { return fileFor (bankNumber).existsAsFile() && ! fromBank; }

juce::String Session::asJson()
{
    patternjson::Context context;
    context.number = bankNumber;
    if (const auto* d = dump()) context.slot = d->index;
    context.sample = [this] (int s) -> patternjson::SampleRef
    {
        if (! SamplePool::isUsableSlot (s) || pool.slot (s).empty()) return {};
        const auto& held = pool.slot (s);
        return { held.name, held.source == juce::File() ? juce::String()
                                                        : held.source.getFullPathName() };
    };
    context.instrument = [] (int) { return juce::String(); };
    return patternjson::write (editor->patternKit(), grooveState, context);
}

juce::MemoryBlock Session::serialised (bool json)
{
    if (json)
    {
        const auto text = asJson();
        return { text.toRawUTF8(), text.getNumBytesAsUTF8() };
    }
    auto out = dumps;
    if (active >= 0 && active < (int) out.size())
    {
        auto& d = out[(size_t) active];
        d.refreshContent();
        d = dtk::withTrackLengths (std::move (d), grooveState);
    }
    const auto bytes = dtk::buildSysExFile (out);
    return { bytes.data(), bytes.size() };
}

bool Session::saveNumber()
{
    if (editor == nullptr) return false;
    if (const auto made = folder().createDirectory(); made.failed())
        { say (made.getErrorMessage(), true); return false; }

    if (! fileFor (bankNumber).replaceWithText (
            asJson(), false, false, "\n"))
        { say ("Could not write " + fileFor (bankNumber).getFullPathName(), true); return false; }
    bankDirty = false;
    fromBank = true;
    ++changes;
    say ("Saved " + fileFor (bankNumber).getFullPathName());
    return true;
}

juce::StringArray Session::unsavedNumbers() const
{
    juce::StringArray list;
    for (int n = 1; n <= 99; ++n) if (info (n).unsaved) list.add (two (n));
    return list;
}

juce::StringArray Session::restoreSamples (const patternjson::Loaded& loaded)
{
    juce::StringArray missing, notes;
    for (const auto& [slot, ref] : loaded.samples)
    {
        if (! SamplePool::isUsableSlot (slot) || ref.name.isEmpty()) continue;
        if (pool.slot (slot).empty())
        {
            juce::String error;
            if (! juce::File::isAbsolutePath (ref.file)
                || ! pool.loadFromFile (slot, juce::File (ref.file), error))
                missing.add (juce::String (slot) + " (" + ref.name + ")");
        }
        else if (pool.slot (slot).name != ref.name)
            notes.add ("slot " + juce::String (slot) + " holds " + pool.slot (slot).name
                       + ", not " + ref.name);
    }
    if (! missing.isEmpty()) notes.add ("samples to load again: " + missing.joinIntoString (", "));
    return notes;
}

//== sound =====================================================================
void Session::openAudio()
{
    std::unique_ptr<juce::XmlElement> saved;
    SoundSettings::load (SoundSettings::file(), saved);
    audioError = devices.initialise (0, 2, saved.get(), true);

    auto* d = devices.getCurrentAudioDevice();
    if (d == nullptr) { if (audioError.isEmpty()) audioError = "no audio device was found"; return; }

    if (saved == nullptr && d->getAvailableSampleRates().contains (48000.0)
        && juce::roundToInt (d->getCurrentSampleRate()) != 48000)
    {
        auto setup = devices.getAudioDeviceSetup();
        setup.sampleRate = 48000.0;             // what the Digitakt runs at
        devices.setAudioDeviceSetup (setup, false);
    }
    devices.addAudioCallback (&engine);
    audioOpen = true;
}

juce::String Session::audioDescription() const
{
    if (auto* d = devices.getCurrentAudioDevice())
        return d->getName() + ", " + juce::String (juce::roundToInt (d->getCurrentSampleRate()))
             + " Hz, " + juce::String (d->getCurrentBufferSizeSamples()) + " samples";
    return "none";
}

juce::String Session::setAudio (const juce::String& output, double rate, int buffer)
{
    auto setup = devices.getAudioDeviceSetup();
    setup.outputDeviceName = output;
    setup.sampleRate = rate;
    setup.bufferSize = buffer;
    const auto error = devices.setAudioDeviceSetup (setup, true);
    if (devices.getCurrentAudioDevice() != nullptr && ! audioOpen)
    {
        devices.addAudioCallback (&engine);
        audioOpen = true;
        audioError.clear();
    }
    return error;
}

void Session::saveSettings()
{
    sound.gain = engine.getGain();
    // Without a new choice here, the one made in the window stays.
    std::unique_ptr<juce::XmlElement> device = devices.createStateXml();
    if (device == nullptr) SoundSettings::load (SoundSettings::file(), device);
    if (! sound.save (SoundSettings::file(), std::move (device)))
        say ("Could not save the settings.", true);
}

void Session::togglePlay()
{
    if (engine.isPlaying())
    {
        if (link.enabled()) link.requestPlay (false);
        else                engine.stop();
        say ("Stopped.");
        return;
    }
    if (! audioOpen)
    {
        say ("No audio output (" + audioError + ") - see File > Settings.", true);
        return;
    }
    refreshEngine();
    if (link.enabled())
    {
        link.requestPlay (true);
        say (link.peers() > 0 ? "Starts with the next bar of the Link session."
                              : "Playing. No other Link program is on the network yet.");
        return;
    }
    engine.start();
    say (pool.numLoaded() == 0 ? "Playing, but no samples are loaded - F7 loads some."
                               : "Playing at " + juce::String (tempo(), 1) + " BPM.");
}

void Session::play()
{
    if (live.mode() != LiveRecorder::Mode::off)
    {
        live.end();
        say (LiveRecorder::describe (LiveRecorder::Mode::off));
    }
    if (! engine.isPlaying()) togglePlay();
}

void Session::stop()
{
    if (engine.isPlaying()) togglePlay();
    else if (link.enabled()) link.requestPlay (false);      // it may be waiting for the bar
    live.end();
}

void Session::record (LiveRecorder::Mode mode)
{
    if (editor == nullptr) return;
    if (live.mode() == mode) { play(); return; }
    if (! engine.isPlaying() && live.mode() == LiveRecorder::Mode::off) togglePlay();
    if (! audioOpen) return;                                // it has said so
    live.begin (mode);
    say (LiveRecorder::describe (mode));
}

void Session::pad (int track)
{
    if (editor == nullptr || track < 0 || track > 7) return;
    const auto& t = editor->patternKit().pattern.tracks[(size_t) track];
    engine.playLive (track, t.defaultNote(), t.defaultVelocity(), juce::Time::getMillisecondCounterHiRes());
}

void Session::regular()
{
    engine.takeWrapped();
    stopEmulatorIfAlone();
    const auto was = live.mode();
    live.service();
    if (live.mode() != was) ++changes;
}

void Session::setLink (bool on)
{
    engine.stop();
    link.setEnabled (on, editor->tempo());
    sound.link = on;
    saveSettings();
    say (on ? "Ableton Link is on. The tempo is shared, and Play waits for the next bar."
            : "Ableton Link is off.");
}

void Session::setLinkStartStop (bool on)
{
    link.setStartStopSync (on);
    sound.linkStartStop = on;
    saveSettings();
}

double Session::tempo() const
{
    // Link works in microseconds per beat, so 133 comes back as 132.99995.
    return link.enabled() ? std::round (link.tempo() * 100.0) / 100.0 : editor != nullptr ? editor->tempo() : 120.0;
}

void Session::setTempo (double bpm)
{
    bpm = juce::jlimit (30.0, 300.0, bpm);
    if (link.enabled()) { link.setTempo (bpm); return; }
    aboutToEdit();
    editor->setTempo (bpm);
    edited();
}

bool Session::loadSample (int slot, const juce::File& file)
{
    juce::String error;
    if (! pool.loadFromFile (slot, file, error)) { say (error, true); return false; }
    poolChanged();
    say (file.getFileName() + " is in slot " + juce::String (slot) + ".");
    return true;
}

//== Digitakt ==================================================================
void Session::refreshPorts()
{
    const auto newOut = midi.outputDevices(), newIn = midi.inputDevices();
    if (newOut == outputs && newIn == inputs) return;

    outputs = newOut;
    inputs = newIn;
    if (midi.emulatorOpen())            // a real one plugged in does not cut it off
    {
        outputIndex = DigitaktMidi::indexOfEmulator (outputs);
        inputIndex = DigitaktMidi::indexOfEmulator (inputs);
        return;
    }
    outputIndex = inputIndex = -1;
    sink.output.store (nullptr);
    requester.setOutput (nullptr);
    midi.closeOutput();
    midi.closeInput();
    midi.closeRawPort();
    if (const int o = DigitaktMidi::indexOfDigitakt (outputs); o >= 0) openOutput (o);
    if (const int i = DigitaktMidi::indexOfDigitakt (inputs);  i >= 0) openInput (i);
}

/** It goes on where it was switched off, which may have been while playing. One
    that stands still must not get a stop: it would be paused by that, and keep
    a pattern change for the next start. */
void Session::stopEmulatorIfAlone()
{
    if (emulatorCheck == 0 || juce::Time::getMillisecondCounter() < emulatorCheck) return;
    emulatorCheck = 0;
    if (auto* o = midi.rawOutput(); o != nullptr && midi.emulatorOpen() && midi.emulator.playing() && ! engine.isPlaying())
        o->sendMessageNow (juce::MidiMessage::midiStop());
}

juce::String Session::switchEmulatorOn()
{
    if (midi.emulatorOpen()) return {};
    refreshPorts();
    const int i = DigitaktMidi::indexOfEmulator (outputs);
    if (i < 0)
        return DigitaktMidi::indexOfDigitakt (outputs) >= 0 ? "A real Digitakt is connected; the emulated one is for when there is none."
                                                            : "The emulated Digitakt needs the OS file from elektron.se first.";
    openOutput (i);
    return midi.emulatorOpen() ? juce::String() : status;
}

void Session::emulatorChanged()
{
    using State = EmulatorLink::State;
    const auto state = midi.emulator.state();
    const auto text = midi.emulator.text();
    if (state == State::starting) say ("Starting the emulated Digitakt... " + text);
    if (state == State::running)  say ("The emulated Digitakt is running: " + text + ". It follows this transport.");
    if (state == State::running && ! emulatorRan)       // it plays along at once
    {
        if (! emulatorJoined)
        {
            emulatorJoined = true;
            beforeEmulator = engine.remoteConfig();
            auto c = beforeEmulator;
            c.enabled = c.sendClock = c.clockWhenStopped = c.sendTransport = c.sendNotes = c.sendMidiTracks = true;
            engine.setRemoteConfig (c);
        }
        engine.rejoinRemote();
        emulatorCheck = juce::Time::getMillisecondCounter() + 500;
    }
    emulatorRan = state == State::running;
    if ((state == State::off || state == State::failed) && emulatorJoined)
    {
        emulatorJoined = false;
        engine.setRemoteConfig (beforeEmulator);
    }
    if (state == State::failed)   say ("The emulated Digitakt stopped: " + text, true);
    if (state == State::off)      say ("The emulated Digitakt is off.");
    if (! midi.emulator.active() && midi.emulatorOpen())     // its window was closed
    {
        openInput (-1);
        openOutput (-1);
    }
}

void Session::openOutput (int index)
{
    const bool emulator = juce::isPositiveAndBelow (index, outputs.size())
                       && DigitaktMidi::isEmulator (outputs[index]);
    if (emulator && midi.emulatorOpen()) return;
    if (midi.emulatorOpen()) openInput (-1);
    sink.output.store (nullptr);
    requester.setOutput (nullptr);
    midi.closeOutput();
    midi.closeRawPort();
    outputIndex = -1;
    if (! juce::isPositiveAndBelow (index, outputs.size())) return;
    if (! midi.openOutput (outputs[index].identifier))
        { say ("Could not open " + outputs[index].name, true); return; }

    outputIndex = index;
    sink.output.store (midi.rawOutput());
    requester.setOutput (midi.rawOutput());
    if (emulator)                       // both directions, and its sound here
    {
        openInput (DigitaktMidi::indexOfEmulator (inputs));
        return;
    }
    // Dumps are too big for the sequencer port to confirm, so they get their own.
    if (outputs[index].name.containsIgnoreCase ("digitakt")
        || outputs[index].name.containsIgnoreCase ("elektron"))
    {
        juce::String error;
        midi.openRawPortAutomatically (error);
    }
    say ("MIDI output: " + outputs[index].name);
}

void Session::openInput (int index)
{
    if (juce::isPositiveAndBelow (index, inputs.size()) && DigitaktMidi::isEmulator (inputs[index])
        && ! midi.emulatorOpen())
    {
        openOutput (DigitaktMidi::indexOfEmulator (outputs));       // comes back here
        return;
    }
    midi.closeInput();
    inputIndex = -1;
    if (! juce::isPositiveAndBelow (index, inputs.size())) return;
    if (midi.openInput (inputs[index].identifier)) inputIndex = index;
    else say ("Could not open " + inputs[index].name, true);
}

void Session::requestPattern (int slot)
{
    say ("Requesting pattern " + juce::String (slot + 1) + "...");
    requester.requestPattern (slot);
}

void Session::requestProject()
{
    say ("Requesting the whole project - this can take a minute...");
    requester.requestWholeProject();
}

void Session::dumpsArriving (int count, const juce::String& latest)
{
    say ("Receiving... " + juce::String (count) + " message(s), latest " + latest);
}

void Session::dumpsComplete (std::vector<dtk::ElkDump> received)
{
    currentFile = juce::File();
    grooveState = {};
    const auto count = received.size();
    if (take (std::move (received), "Download"))
        say ("Downloaded " + juce::String ((int) count) + " message(s). " + status);
}

void Session::startReceiving()
{
    if (! midi.inputOpen()) { say ("Choose a MIDI input first: File > Settings.", true); return; }
    midi.beginReceive();
    say ("Listening - on the Digitakt: SETTINGS > SYSEX DUMP > SYSEX SEND. Ctrl+R loads it.");
}

void Session::stopReceiving()
{
    midi.endReceive();
    const auto data = midi.capturedBytes();
    if (data.empty()) { say ("Nothing was received.", true); return; }
    try
    {
        auto parsed = dtk::parseSysExFile (data);
        currentFile = juce::File();
        grooveState = {};
        take (std::move (parsed), "Received dump");
    }
    catch (const std::exception& e) { say (juce::String ("Received something unreadable: ") + e.what(), true); }
}

void Session::dumpReceived (const dtk::ElkDump& d)
{
    say ("Received " + juce::String (d.typeName()) + " for slot " + juce::String (d.index)
         + ". Ctrl+R loads it.");
}

void Session::receiveProgress (int bytes)
{
    if (midi.isReceiving()) say ("Receiving... " + juce::String (bytes) + " bytes");
}

bool Session::send (bool secondHalf)
{
    auto* d = dump();
    if (d == nullptr) return false;
    d->refreshContent();
    if (midi.emulatorOpen())        // both halves and the samples at once
    {
        if (midi.emulator.instrument.taking()) { say ("The emulated Digitakt is still taking the last one."); return true; }
        auto plan = emulatorSend::plan (dtk::withTrackLengths (*d, grooveState), pool);
        const auto what = plan.pattern.replaceSection (0, 1, "P") + " " + plan.withSamples();
        say ("Sending " + plan.pattern + " " + plan.withSamples() + "...");
        midi.emulator.instrument.take (std::move (plan.samples), std::move (plan.dumps), [this, alive = std::weak_ptr<int> (living), what] (const juce::String& problem)
        {
            if (alive.expired()) return;
            if (problem.isNotEmpty()) say ("Sending failed: " + problem, true);
            else say (what + (what.startsWith ("Patterns") ? " are" : " is") + " sent. Save the project on the Digitakt to keep it.");
            ++changes;
        });
        return true;
    }
    juce::String error, via;
    const bool ok = secondHalf
        ? midi.send (dtk::makePatternKitDump (d->patternKit->secondHalfForDevice(),
                                              juce::jmin (127, d->index + 1), d->device), error, &via)
        : midi.send (dtk::withTrackLengths (*d, grooveState), error, &via);
    const bool lost = grooveState.anyTrackLengths() && ! dtk::canCarryTrackLengths (*d->patternKit);
    say (ok ? (secondHalf ? "Steps 65-128" : "The pattern") + juce::String (" went out via ") + via
                  + (lost ? ". Swing, chance and track lengths are not part of it."
                          : ". Swing and chance are not part of it.")
            : "Sending failed: " + error, ! ok);
    return ok;
}

void Session::setMidiTracksOut (bool on)
{
    auto c = engine.remoteConfig();
    c.sendMidiTracks = on;
    engine.setRemoteConfig (c);
}

void Session::setDriveDigitakt (bool on)
{
    auto c = engine.remoteConfig();
    c.enabled = on;
    engine.setRemoteConfig (c);
}
