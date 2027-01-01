#include "SequencerEngine.h"

#if JUCE_LINUX
 #include <sched.h>
#endif

/** Puts the calling thread ahead of everything ordinary, so that drawing or a
    file being written cannot make the sound drop out. JUCE does not on Linux.
    Without permission (see "Raspberry Pi" in the README) nothing changes. */
static void raiseAudioPriority()
{
   #if JUCE_LINUX
    sched_param p {};
    p.sched_priority = 20;
    // Threads a hosted plugin starts from here must not inherit it.
    sched_setscheduler (0, SCHED_RR | SCHED_RESET_ON_FORK, &p);
   #endif
}

#include <cmath>
#include <utility>

void SequencerEngine::queuePattern (const dtk::PatternKit& pk,
                                    const dtk::Groove& groove)
{
    buildSnapshot (pk, groove);
    queuedSnapshot.store (writeSnapshot);
    queued.store (true);
}

void SequencerEngine::updateFromPattern (const dtk::PatternKit& pk,
                                         const dtk::Groove& groove)
{
    buildSnapshot (pk, groove);
    liveSnapshot.store (writeSnapshot);

    // An explicit update supersedes anything waiting for the loop point.
    queued.store (false);
    queuedSnapshot.store (-1);
}

void SequencerEngine::buildSnapshot (const dtk::PatternKit& pk,
                                     const dtk::Groove& groove)
{
    // Write into a buffer the audio thread is not reading, then publish it.
    // With four buffers and a single writer, a reader would have to be four
    // updates behind to see a torn snapshot, which cannot happen at UI rates.
    writeSnapshot = (liveSnapshot.load() + 1) % numSnapshots;
    auto& s = snapshots[writeSnapshot];

    s.tempo  = pk.pattern.tempo();
    s.length = juce::jlimit (1, maxSteps, pk.totalLength());

    s.restart = juce::jmax (0, groove.restart);

    for (int t = 0; t < numTracks; ++t)
    {
        s.trackSwing[t]   = dtk::Groove::effectiveSwing (groove, t);
        s.trackShiftMs[t] = t < dtk::Groove::maxTracks
                                ? groove.tracks[(size_t) t].timingShiftMs : 0.0;
        s.trackLength[t]  = t < dtk::Groove::maxTracks
                                ? juce::jlimit (0, maxSteps, groove.tracks[(size_t) t].length) : 0;
        s.cutGroup[t]     = t < dtk::Groove::maxTracks
                                ? groove.tracks[(size_t) t].cutGroup
                                : dtk::CutGroup::own;
    }

    const int steps = juce::jmin (pk.totalSteps(), maxSteps);
    static const std::string note ("note"), velocity ("velocity"), length ("length");

    for (int t = 0; t < numTracks; ++t)
    {
        // Audio tracks play the sample pool; MIDI tracks feed the plugin rack.
        // Both need their step data, so neither is skipped here.
        const bool haveTrack = t < (int) pk.pattern.tracks.size();
        const bool audio = haveTrack && pk.isAudioTrack (t);
        const int trackSlot = (audio && t < (int) pk.kit.sounds.size())
                                  ? pk.kit.sounds[(size_t) t].sampleSlot : 0;
        if (t < numAudioTracks) s.trackSlot[t] = trackSlot;

        for (int i = 0; i < maxSteps; ++i)
        {
            StepData d;
            if (haveTrack && i < steps)
            {
                const auto& tr = pk.pattern.tracks[(size_t) t];
                d.trig = pk.trigAt (t, i);
                if (d.trig)
                {
                    d.note     = pk.lockAt (t, note, i).value_or (tr.defaultNote());
                    d.velocity = pk.lockAt (t, velocity, i).value_or (tr.defaultVelocity());
                    d.length   = pk.lockAt (t, length, i).value_or (0);
                    // A sample p-lock overrides the track's kit sample. MIDI
                    // tracks have no sample, so the slot stays 0 for them.
                    d.slot     = audio
                        ? pk.sampleLockAt (t, i).value_or (trackSlot)
                        : 0;
                    d.probability = t < dtk::Groove::maxTracks
                        ? (float) groove.tracks[(size_t) t].probabilityAt (i)
                        : 1.0f;
                }
            }
            s.steps[t][i] = d;
        }
    }
}

void SequencerEngine::start()
{
    stepIndex.store (0);
    sinceStart.store (0);
    samplesUntilNextStep = 0.0;
    samplesUntilNextClock = 0.0;
    pendingStart.store (true);
    relocate.store (true);      // while a DAW runs, join it where it is
    playing.store (true);
}

void SequencerEngine::stop()
{
    playing.store (false);
    pendingStop.store (true);
}

void SequencerEngine::handleExternalMidi (const juce::MidiMessage& m)
{
    if (! externalMidi.load()) return;
    externalCollector.addMessageToQueue (m);
}

void SequencerEngine::setExternalMidiInput (bool enabled, int baseChannel)
{
    externalBase.store (juce::jlimit (1, 16, baseChannel));
    externalMidi.store (enabled);
    if (! enabled)
        for (auto& n : externalRouted) n.store (0);
}

int SequencerEngine::externalMessagesRouted (int slot) const
{
    if (slot < 0 || slot >= numMidiTracks) return 0;
    return externalRouted[slot].load();
}

void SequencerEngine::setMidiSink (MidiSink* s)
{
    const juce::SpinLock::ScopedLockType sl (remoteLock);
    sink = s;
}

void SequencerEngine::setRemoteConfig (RemoteConfig c)
{
    c.firstTrackChannel = juce::jlimit (1, 16, c.firstTrackChannel);
    const juce::SpinLock::ScopedLockType sl (remoteLock);
    // An instrument only starts at the front of its pattern, so one that is
    // connected in the middle has to wait for that.
    if (c.enabled && ! remote.enabled) remoteJoin.store (true);
    remote = c;
}

SequencerEngine::RemoteConfig SequencerEngine::remoteConfig() const
{
    const juce::SpinLock::ScopedLockType sl (remoteLock);
    return remote;
}

SequencerEngine::RemoteConfig SequencerEngine::currentRemote() const
{
    // The audio thread must not wait on the message thread; a missed update
    // costs one block of stale settings, which is inaudible.
    const juce::SpinLock::ScopedTryLockType sl (remoteLock);
    if (! sl.isLocked()) return RemoteConfig {};
    return remote;
}

void SequencerEngine::emitNoteOn (int track, const StepData& d,
                                  double samplesPerStep, int offset, bool byHand)
{
    const auto cfg = currentRemote();
    // What is played by hand is in no pattern over there, so it always goes.
    if (! cfg.enabled || ! (cfg.sendNotes || byHand)) return;

    const int channel = cfg.firstTrackChannel + track;
    if (channel > 16) return;              // track would fall off the end

    // Each Digitakt track is monophonic, so a retrig must release the last
    // note or the instrument is left holding it.
    if (activeMidiNote[track] >= 0) emitNoteOff (track, offset);

    const int note = juce::jlimit (0, 127, d.note);
    const auto vel = (juce::uint8) juce::jlimit (1, 127, d.velocity);
    midiOut.addEvent (juce::MidiMessage::noteOn (channel, note, vel), offset);

    activeMidiNote[track] = note;
    midiGateLeft[track] = d.length > 0 ? d.length * samplesPerStep : samplesPerStep;
}

void SequencerEngine::emitNoteOff (int track, int offset)
{
    if (activeMidiNote[track] < 0) return;

    const auto cfg = currentRemote();
    const int channel = cfg.firstTrackChannel + track;
    if (channel <= 16)
        midiOut.addEvent (juce::MidiMessage::noteOff (channel, activeMidiNote[track]),
                          offset);

    activeMidiNote[track] = -1;
    midiGateLeft[track] = -1.0;
}

void SequencerEngine::allNotesOff (int offset)
{
    for (int t = 0; t < numAudioTracks; ++t) emitNoteOff (t, offset);
    for (int t = 0; t < numMidiTracks; ++t) emitPluginNoteOff (t, offset);
}

void SequencerEngine::emitPluginNoteOn (int midiTrack, const StepData& d,
                                        double samplesPerStep, int offset)
{
    if (midiTrack < 0 || midiTrack >= numMidiTracks) return;

    // The Digitakt's MIDI tracks are sequenced one note per step here, so a
    // retrig releases the held note before starting the next.
    if (pluginNote[midiTrack] >= 0) emitPluginNoteOff (midiTrack, offset);

    const int note = juce::jlimit (0, 127, d.note);
    rack.addNoteOn (midiTrack, note, d.velocity, offset);
    trackMidi.addEvent (juce::MidiMessage::noteOn (9 + midiTrack, note,
                            (juce::uint8) juce::jlimit (1, 127, d.velocity)), offset);

    pluginNote[midiTrack] = note;
    pluginGateLeft[midiTrack] = d.length > 0 ? d.length * samplesPerStep
                                             : samplesPerStep;
}

void SequencerEngine::emitPluginNoteOff (int midiTrack, int offset)
{
    if (midiTrack < 0 || midiTrack >= numMidiTracks) return;
    if (pluginNote[midiTrack] < 0) return;

    rack.addNoteOff (midiTrack, pluginNote[midiTrack], offset);
    trackMidi.addEvent (juce::MidiMessage::noteOff (9 + midiTrack, pluginNote[midiTrack]),
                        offset);
    pluginNote[midiTrack] = -1;
    pluginGateLeft[midiTrack] = -1.0;
}

void SequencerEngine::triggerAudition (int slot, int note, float velocity)
{
    auditionNote.store (note);
    auditionVelocity.store (velocity);
    auditionSlot.store (slot);             // picked up by the audio thread
}

void SequencerEngine::audioDeviceAboutToStart (juce::AudioIODevice* device)
{
    newAudioThread.store (true);
    prepare (device != nullptr ? device->getCurrentSampleRate() : 48000.0,
             device != nullptr ? device->getCurrentBufferSizeSamples() : 0);
    outputDelay.store (device != nullptr ? device->getOutputLatencyInSamples() / sampleRate : 0.0);
    if (clock != nullptr)
        clock->clockAboutToStart (sampleRate, device != nullptr
            ? device->getOutputLatencyInSamples() / sampleRate : 0.0);
}

void SequencerEngine::prepare (double newRate, int blockSize)
{
    sampleRate = newRate > 0.0 ? newRate : 48000.0;
    publishedRate.store (sampleRate);
    hostRunning = false;
    trackMidi.ensureSize (2048);

    // Sized here, on the message thread, so the audio thread never allocates
    // when a recording starts. Two channels per track: the sample voices put
    // the same value in both, the hosted instruments put their real stereo
    // there, and either way the stems add back up to the master.
    const int maxBlock = blockSize > 0 ? blockSize : 2048;
    stemBuses.setSize (2 * numTracks, juce::jmax (1024, maxBlock * 2), false, true, true);
    stemBuses.clear();
    samplesUntilNextStep = 0.0;
    samplesUntilNextClock = 0.0;
    for (auto& p : pending) p.active = false;
    for (auto& v : voices) v.reset();
    auditionVoice.reset();
    for (int t = 0; t < numAudioTracks; ++t)
    {
        activeMidiNote[t] = -1;
        midiGateLeft[t] = -1.0;
    }
    for (int t = 0; t < numMidiTracks; ++t)
    {
        pluginNote[t] = -1;
        pluginGateLeft[t] = -1.0;
    }
    rack.prepare (sampleRate, blockSize > 0 ? blockSize : 512);
    externalCollector.reset (sampleRate);
}

void SequencerEngine::audioDeviceStopped()
{
    playing.store (false);
    pendingStop.store (true);
    rack.releaseResources();
    for (auto& v : voices) v.reset();
    auditionVoice.reset();
}

void SequencerEngine::startVoice (Voice& v, const SamplePool::Audio& audio,
                                  int note, float velocity, double gateSamples)
{
    v.audio = audio;
    v.position = 0.0;
    // 60 is the Digitakt's original-pitch note, as in the track defaults.
    v.increment = std::pow (2.0, (double) (note - 60) / 12.0)
                    * (SamplePool::rate / sampleRate);
    v.gain = velocity;
    v.gateSamplesLeft = gateSamples;
    v.active = true;
}

bool SequencerEngine::rollFires (float probability)
{
    if (probability >= 1.0f) return true;     // the common case costs nothing
    if (probability <= 0.0f) return false;

    // xorshift64*: no allocation, no locks, good enough to decide a trig.
    rngState ^= rngState >> 12;
    rngState ^= rngState << 25;
    rngState ^= rngState >> 27;
    const double r = (double) ((rngState * 0x2545F4914F6CDD1Dull) >> 11)
                   / (double) (1ull << 53);
    return r < (double) probability;
}

void SequencerEngine::fireStep (int step, int sampleOffset)
{
    if (step == 0 && remoteJoin.load())
    {
        const auto cfg = currentRemote();
        if (cfg.enabled && remoteJoin.exchange (false) && cfg.sendTransport)
        {
            midiOut.addEvent (juce::MidiMessage::midiStart(), sampleOffset);
            samplesUntilNextClock = 0.0;        // its first one comes with the step
        }
    }

    const auto& s = snapshots[liveSnapshot.load()];
    const double samplesPerStep = sampleRate * 60.0 / tempoOf (s) / 4.0;
    const double stepSeconds = samplesPerStep / juce::jmax (1.0, sampleRate);

    for (int t = 0; t < numTracks; ++t)
    {
        // Swing below still goes by `step`: the off-beats belong to the
        // pattern's grid, whatever length a track has.
        const int own = dtk::Groove::stepFor (s.trackLength[t], s.restart, step,
                                              sinceStart.load(), s.length);
        const auto& d = s.steps[t][own];
        if (! d.trig) continue;

        // A lost roll is simply not a trig: nothing fires, nothing is cut.
        if (! rollFires (d.probability)) continue;

        const double delaySec = dtk::Groove::delayFor (s.trackSwing[t],
                                                       s.trackShiftMs[t],
                                                       step, stepSeconds);
        const double delaySamples = delaySec * sampleRate;

        if (delaySamples < 1.0)
        {
            pending[t].active = false;
            firePendingTrigNow (t, d, sampleOffset, samplesPerStep);
            continue;
        }

        // Hold it until its delay elapses. The render loop shortens its
        // chunks to land on the event, so this stays sample-accurate rather
        // than snapping to a block boundary.
        pending[t].active = true;
        pending[t].samplesUntil = delaySamples;
        pending[t].data = d;
    }
}

void SequencerEngine::firePendingTrig (int track, int sampleOffset)
{
    const auto& s = snapshots[liveSnapshot.load()];
    const double samplesPerStep = sampleRate * 60.0 / tempoOf (s) / 4.0;
    firePendingTrigNow (track, pending[track].data, sampleOffset, samplesPerStep);
}

void SequencerEngine::applyCutGroup (int track)
{
    const auto& s = snapshots[liveSnapshot.load()];
    const auto group = s.cutGroup[track];

    // `own` and `off` reach no further than this track, which already stole
    // its own voice by starting a new one.
    if (group == dtk::CutGroup::own || group == dtk::CutGroup::off) return;

    for (int other = 0; other < numAudioTracks; ++other)
    {
        if (other == track) continue;
        if (s.cutGroup[other] != group) continue;
        voices[other].reset();        // closed hat silencing the open one
    }
}

void SequencerEngine::firePendingTrigNow (int t, const StepData& d,
                                          int sampleOffset, double samplesPerStep)
{
    if (t >= numAudioTracks)
    {
        emitPluginNoteOn (t - numAudioTracks, d, samplesPerStep, sampleOffset);
        return;
    }

    // The instrument plays its own sample for the track, so a trig is
    // worth sending even when the local pool has nothing in that slot.
    emitNoteOn (t, d, samplesPerStep, sampleOffset);

    // The cut runs even when this track has nothing to play locally: on the
    // instrument the trig still sounds, so the choke still belongs.
    applyCutGroup (t);

    if (d.slot <= 0 || ! localAudio.load()) return;

    auto audio = pool.audioForSlot (d.slot);
    if (audio == nullptr) return;            // slot is empty locally

    const double gate = d.length > 0 ? d.length * samplesPerStep : -1.0;
    startVoice (voices[t], audio, d.note,
                juce::jlimit (0.0f, 1.0f, (float) d.velocity / 127.0f), gate);
}

void SequencerEngine::advanceStep (int sampleOffset)
{
    const auto& s = snapshots[liveSnapshot.load()];
    int next = stepIndex.load() + 1;
    sinceStart.fetch_add (1);

    if (next >= s.length)
    {
        if (! looping.load())
        {
            playing.store (false);
            pendingStop.store (true);
            return;
        }
        next = 0;

        // The loop point is the only place a chain may change pattern.
        if (queued.exchange (false))
        {
            const int staged = queuedSnapshot.exchange (-1);
            if (staged >= 0) liveSnapshot.store (staged);
            sinceStart.store (0);       // a new pattern starts from its top
        }
        wrapped.store (true);
    }
    stepIndex.store (next);
    fireStep (next, sampleOffset);
}

//== following a DAW ==========================================================
void SequencerEngine::syncToHost (const HostPosition* host, int numSamples)
{
    if (host == nullptr || ! host->playing)
    {
        // The DAW stopping stops the pattern. A pattern that was started here,
        // with the DAW standing still, is left alone.
        if (hostRunning) { hostRunning = false; stop(); }
        tempoOverride.store (host != nullptr && host->bpm > 0.0 ? host->bpm : 0.0);
        return;
    }

    const double bpm = juce::jmax (30.0, host->bpm);
    tempoOverride.store (bpm);

    const double samplesPerStep = sampleRate * 60.0 / bpm / 4.0;
    const double songSteps = host->quarterNotes * 4.0;

    const bool rejoin = relocate.exchange (false);
    if (rejoin || ! hostRunning || std::abs (host->quarterNotes - expectedQuarter) > 0.01)
    {
        locate (songSteps, samplesPerStep);
        hostRunning = true;
    }
    else if (playing.load())
    {
        // The song position is the truth. Following it every block keeps
        // rounding and tempo changes from adding up over a long song.
        const double ideal = (std::floor (songSteps + 1.0e-6) + 1.0 - songSteps) * samplesPerStep;
        if (std::abs (ideal - samplesUntilNextStep) < samplesPerStep * 0.25)
            samplesUntilNextStep = ideal;
    }

    expectedQuarter = host->quarterNotes + numSamples * bpm / (60.0 * sampleRate);
}

/** Puts the sequence where the song is, landing on the next step to come. */
void SequencerEngine::locate (double songSteps, double samplesPerStep)
{
    const auto& s = snapshots[liveSnapshot.load()];
    for (auto& p : pending) p.active = false;
    allNotesOff (0);

    // The first step at or after this point. Before the song starts (a
    // pre-roll) that is step 1.
    const int64_t next = juce::jmax ((int64_t) 0, (int64_t) std::ceil (songSteps - 1.0e-6));
    const double wait = ((double) next - songSteps) * samplesPerStep;

    if (! looping.load() && next >= s.length) { playing.store (false); return; }

    samplesUntilNextClock = 0.0;
    if (wait < 0.5)
    {
        sinceStart.store (next);
        stepIndex.store ((int) (next % s.length));
        samplesUntilNextStep = 0.0;               // fires as the block begins
    }
    else
    {
        // One step back, so that running out of samples advances onto it.
        sinceStart.store (next - 1);
        stepIndex.store (next == 0 ? -1 : (int) ((next - 1) % s.length));
        samplesUntilNextStep = wait;
    }

    if (! playing.exchange (true)) pendingStart.store (true);
    pendingStop.store (false);
}

void SequencerEngine::playFromHost (const juce::MidiMessage& m, int offset)
{
    const int channel = m.getChannel();
    if (channel >= 1 && m.isNoteOnOrOff())
        catchNote (channel - 1, m.getNoteNumber(), m.isNoteOn() ? m.getVelocity() : 0, 0.0, false);
    if (channel > numAudioTracks)
    {
        rack.addMessage (channel - numAudioTracks - 1, m, offset);
        return;
    }
    if (channel < 1 || ! m.isNoteOn() || ! localAudio.load()) return;

    const int track = channel - 1;
    const auto& s = snapshots[liveSnapshot.load()];
    applyCutGroup (track);
    if (auto audio = pool.audioForSlot (s.trackSlot[track]))
        startVoice (voices[track], audio, m.getNoteNumber(), m.getFloatVelocity(), -1.0);
}

//== played by hand ============================================================
void SequencerEngine::playLive (int track, int note, int velocity, double ms, bool sound, bool fromDigitakt)
{
    if (track < 0 || track >= numTracks) return;
    const juce::SpinLock::ScopedLockType sl (liveLock);
    if (numLive < maxLive)
        liveIn[numLive++] = { track, juce::jlimit (-1, 127, note), juce::jlimit (0, 127, velocity), ms, sound, fromDigitakt };
}

void SequencerEngine::setCatching (bool on) noexcept
{
    catching.store (on);
    PlayedNote old;
    if (on) while (takePlayed (old)) {}
}

bool SequencerEngine::takePlayed (PlayedNote& n)
{
    const auto r = playedFifo.read (1);
    if (r.blockSize1 == 0) return false;
    n = played[r.startIndex1];
    return true;
}

/** Audio thread, as a block begins. */
void SequencerEngine::playLiveNotes (double samplesPerStep)
{
    LiveNote now[maxLive];
    int n = 0;
    {
        const juce::SpinLock::ScopedTryLockType sl (liveLock);
        if (! sl.isLocked()) return;                    // with the next block then
        n = std::exchange (numLive, 0);
        std::copy (liveIn, liveIn + n, now);
    }
    if (n == 0) return;

    const auto& s = snapshots[liveSnapshot.load()];
    const double ms = juce::Time::getMillisecondCounterHiRes();
    for (int i = 0; i < n; ++i)
    {
        const auto& l = now[i];
        // One plays along with what one hears, which left here a while ago.
        const double ago = juce::jlimit (0.0, 1.0, (ms - l.ms) * 0.001) + outputDelay.load();
        catchNote (l.track, l.note, l.velocity, ago * sampleRate, l.fromDigitakt);
        if (! l.sound) continue;

        if (l.track >= numAudioTracks)
        {
            const auto velocity = (juce::uint8) l.velocity;
            rack.addMessage (l.track - numAudioTracks, l.velocity > 0 ? juce::MidiMessage::noteOn (1, l.note, velocity)
                                                                      : juce::MidiMessage::noteOff (1, l.note), 0);
        }
        else if (l.velocity > 0)
        {
            StepData d;
            d.note = l.note;
            d.velocity = l.velocity;
            emitNoteOn (l.track, d, samplesPerStep, 0, true);
            applyCutGroup (l.track);
            if (! localAudio.load()) continue;
            if (auto audio = pool.audioForSlot (s.trackSlot[l.track]))
                startVoice (voices[l.track], audio, l.note, (float) l.velocity / 127.0f, -1.0);
        }
    }
}

/** Finds the step a note was meant for: the one that sounds nearest to it,
    with the track's swing and shift. */
void SequencerEngine::catchNote (int track, int note, int velocity, double samplesAgo, bool fromDigitakt)
{
    if (! catching.load() || ! playing.load() || track < 0 || track >= numTracks) return;

    const auto& s = snapshots[liveSnapshot.load()];
    const double samplesPerStep = sampleRate * 60.0 / tempoOf (s) / 4.0;
    const double stepSeconds = samplesPerStep / sampleRate;
    const auto since = sinceStart.load();
    const int index = stepIndex.load();

    PlayedNote p;
    p.track = track;
    p.note = note;
    p.velocity = velocity;
    p.fromDigitakt = fromDigitakt;
    p.when = (double) since - samplesAgo / samplesPerStep
           + (samplesUntilNextStep > 0.0 ? 1.0 - samplesUntilNextStep / samplesPerStep : 0.0);

    auto inPattern = [&] (int64_t at)
    {
        const auto i = ((int64_t) index + at - since) % s.length;
        return (int) (i < 0 ? i + s.length : i);
    };
    p.step = inPattern (0);                 // just before the start means step 1
    double nearest = 1.0e9;
    const auto here = (int64_t) std::floor (p.when);
    for (auto at = juce::jmax ((int64_t) 0, here - 1); at <= here + 1; ++at)
    {
        if (! looping.load() && at >= s.length) break;
        const int step = inPattern (at);
        const double off = std::abs ((double) at - p.when + dtk::Groove::delayFor (
                               s.trackSwing[track], s.trackShiftMs[track], step, stepSeconds) / stepSeconds);
        if (off < nearest) { nearest = off; p.at = at; p.step = step; }
    }

    const auto w = playedFifo.write (1);
    if (w.blockSize1 > 0) played[w.startIndex1] = p;
}

void SequencerEngine::setAudioTap (AudioTap* t)
{
    {
        const juce::SpinLock::ScopedLockType sl (tapLock);
        tap = t;
    }
    tapActive.store (t != nullptr);
}

void SequencerEngine::audioDeviceIOCallbackWithContext (
    const float* const* inputChannelData, int numInputChannels,
    float* const* outputChannelData,
    int numOutputChannels, int numSamples,
    const juce::AudioIODeviceCallbackContext&)
{
    // Fading tails of hosted plugins reach numbers so small that some
    // processors handle them a hundred times slower.
    const juce::ScopedNoDenormals noDenormals;
    if (newAudioThread.exchange (false)) raiseAudioPriority();

    for (int ch = 0; ch < numOutputChannels; ++ch)
        if (outputChannelData[ch] != nullptr)
            juce::FloatVectorOperations::clear (outputChannelData[ch], numSamples);

    if (clock != nullptr)
    {
        HostPosition at;
        syncToHost (clock->clockPosition (numSamples, at) ? &at : nullptr, numSamples);
    }

    const bool collecting = tapActive.load()
                         && stemBuses.getNumSamples() >= numSamples;
    if (collecting)
        for (int ch = 0; ch < stemBuses.getNumChannels(); ++ch)
            juce::FloatVectorOperations::clear (stemBuses.getWritePointer (ch),
                                                numSamples);

    // Pick up an audition request without blocking the message thread.
    const int audition = auditionSlot.exchange (-1);
    if (audition > 0)
        if (auto audio = pool.audioForSlot (audition))
            startVoice (auditionVoice, audio, auditionNote.load(),
                        auditionVelocity.load(), -1.0);

    const auto& snap = snapshots[liveSnapshot.load()];
    const double samplesPerStep =
        sampleRate * 60.0 / tempoOf (snap) / 4.0;
    // 24 pulses per quarter note is the MIDI clock rate, so six per sixteenth.
    const double samplesPerClock = samplesPerStep / 6.0;

    const auto cfg = currentRemote();
    midiOut.clear();
    trackMidi.clear();
    rack.beginBlock();

    // Played in from a DAW. Each note starts a new chunk below, so it sounds
    // at its own sample rather than at the start of the block.
    const auto* notesIn = std::exchange (hostMidi, nullptr);
    static const juce::MidiBuffer noNotes;
    const auto& liveNotes = notesIn != nullptr ? *notesIn : noNotes;
    auto liveNote = liveNotes.cbegin();

    // Live MIDI from the instrument, dispatched to the hosted plugins by
    // channel. This runs whether or not the transport is playing, so the
    // Digitakt's MIDI tracks can drive the plugins on their own.
    if (externalMidi.load())
    {
        juce::MidiBuffer incoming;
        externalCollector.removeNextBlockOfMessages (incoming, numSamples);

        const int base = externalBase.load();
        for (const auto meta : incoming)
        {
            const auto m = meta.getMessage();
            const int channel = m.getChannel();
            if (channel <= 0) continue;                  // not a channel message

            const int slot = channel - base;
            if (slot < 0 || slot >= numMidiTracks) continue;

            rack.addMessage (slot, m, juce::jlimit (0, numSamples - 1,
                                                    meta.samplePosition));
            externalRouted[slot].fetch_add (1);
        }
    }

    // The start goes out with the first step, see fireStep.
    if (pendingStart.exchange (false)) remoteJoin.store (true);
    if (pendingStop.exchange (false))
    {
        // A delayed trig that never fired must not survive the stop.
        for (auto& p : pending) p.active = false;
        allNotesOff (0);
        if (cfg.enabled && cfg.sendTransport)
            midiOut.addEvent (juce::MidiMessage::midiStop(), 0);
    }

    playLiveNotes (samplesPerStep);

    const float masterGain = gain.load();
    int offset = 0;

    while (offset < numSamples)
    {
        int block = numSamples - offset;

        while (liveNote != liveNotes.cend() && (*liveNote).samplePosition <= offset)
        {
            playFromHost ((*liveNote).getMessage(), offset);
            ++liveNote;
        }
        if (liveNote != liveNotes.cend())
            block = juce::jmin (block, juce::jmax (1, (*liveNote).samplePosition - offset));

        if (playing.load())
        {
            if (samplesUntilNextStep <= 0.0)
            {
                // The very first step of a run fires here rather than in
                // start(), so it lands on a buffer boundary with a valid rate.
                fireStep (stepIndex.load(), offset);
                samplesUntilNextStep = samplesPerStep;
            }

            // Any trig whose groove delay has run out fires now.
            for (int t = 0; t < numTracks; ++t)
            {
                if (! pending[t].active || pending[t].samplesUntil > 0.0) continue;
                pending[t].active = false;
                firePendingTrig (t, offset);
            }

            block = juce::jmin (block, (int) std::ceil (samplesUntilNextStep));

            // Shorten the chunk so it ends exactly on the next pending trig.
            // Without this a swung hit would snap to a block boundary, and
            // the groove would coarsen as the buffer size grew.
            for (int t = 0; t < numTracks; ++t)
                if (pending[t].active)
                    block = juce::jmin (block, (int) std::ceil (pending[t].samplesUntil));

            block = juce::jmax (1, block);
        }

        auto renderVoice = [&] (Voice& v, int bus)
        {
            if (! v.active || v.audio == nullptr) return;

            const auto* src = v.audio->getReadPointer (0);
            const double end = (double) (v.audio->getNumSamples() - 1);
            const float level = v.gain * masterGain;

            auto mix = [&] (int at, const float* from, float by, int n)
            {
                for (int ch = 0; ch < numOutputChannels; ++ch)
                    if (outputChannelData[ch] != nullptr)
                        juce::FloatVectorOperations::addWithMultiply (
                            outputChannelData[ch] + offset + at, from, by, n);
                if (collecting && bus >= 0)
                    for (int side = 0; side < 2; ++side)
                        juce::FloatVectorOperations::addWithMultiply (
                            stemBuses.getWritePointer (2 * bus + side, offset + at), from, by, n);
            };

            // How far this chunk goes: to its end, or the end of the gate.
            int frames = block;
            if (v.gateSamplesLeft >= 0.0)
                frames = (int) juce::jmin ((double) block, std::ceil (v.gateSamplesLeft));

            int done = 0;
            if (juce::exactlyEqual (v.increment, 1.0)
                && juce::exactlyEqual (v.position, std::floor (v.position)))
            {
                // Original pitch at the sample's own rate, which is what most
                // steps are: no interpolation, so it runs in one sweep.
                done = (int) juce::jlimit (0.0, (double) frames, end - v.position);
                mix (0, src + (int) v.position, level, done);
                v.position += done;
            }
            else
            {
                float part[256];
                while (done < frames && v.position < end)
                {
                    const int most = juce::jmin (frames - done, (int) std::size (part));
                    int n = 0;
                    double position = v.position;
                    for (; n < most && position < end; ++n)
                    {
                        const int i0 = (int) position;
                        const float frac = (float) (position - (double) i0);
                        part[n] = src[i0] + frac * (src[i0 + 1] - src[i0]);
                        position += v.increment;
                    }
                    v.position = position;
                    mix (done, part, level, n);
                    done += n;
                }
            }

            if (v.gateSamplesLeft >= 0.0) v.gateSamplesLeft = juce::jmax (0.0, v.gateSamplesLeft - done);
            if (done < block || juce::exactlyEqual (v.gateSamplesLeft, 0.0)) v.reset();
        };

        // Muting the sample tracks takes effect at once, including on voices
        // already sounding. Letting them ring would put a tail into whatever
        // the Digitakt is recording.
        if (localAudio.load())
        {
            for (int t = 0; t < numAudioTracks; ++t) renderVoice (voices[t], t);

            // An audition belongs to no track, so it reaches the master and
            // no stem: it is you listening, not part of the arrangement.
            renderVoice (auditionVoice, -1);
        }

        // MIDI clock runs on its own subdivision of the step grid.
        if ((playing.load() || cfg.clockWhenStopped) && cfg.enabled && cfg.sendClock)
        {
            double remaining = (double) block;
            double at = (double) offset;
            while (samplesUntilNextClock <= remaining)
            {
                at += samplesUntilNextClock;
                remaining -= samplesUntilNextClock;
                midiOut.addEvent (juce::MidiMessage::midiClock(),
                                  juce::jlimit (0, numSamples - 1, (int) at));
                samplesUntilNextClock = samplesPerClock;
            }
            samplesUntilNextClock -= remaining;
        }

        // Release remote notes whose gate has run out.
        for (int t = 0; t < numAudioTracks; ++t)
        {
            if (activeMidiNote[t] < 0 || midiGateLeft[t] < 0.0) continue;
            midiGateLeft[t] -= (double) block;
            if (midiGateLeft[t] <= 0.0)
                emitNoteOff (t, juce::jmin (numSamples - 1, offset + block - 1));
        }

        // Same for the notes held by the hosted instruments.
        for (int t = 0; t < numMidiTracks; ++t)
        {
            if (pluginNote[t] < 0 || pluginGateLeft[t] < 0.0) continue;
            pluginGateLeft[t] -= (double) block;
            if (pluginGateLeft[t] <= 0.0)
                emitPluginNoteOff (t, juce::jmin (numSamples - 1, offset + block - 1));
        }

        if (playing.load())
        {
            samplesUntilNextStep -= (double) block;

            for (int t = 0; t < numTracks; ++t)
                if (pending[t].active)
                    pending[t].samplesUntil -= (double) block;

            if (samplesUntilNextStep <= 0.0)
            {
                advanceStep (juce::jmin (numSamples - 1, offset + block));
                samplesUntilNextStep += samplesPerStep;
            }
        }
        offset += block;
    }

    // Plugins run once for the whole callback, after every note event for the
    // block has been queued at its correct sample offset.
    rack.renderAndMix (outputChannelData, numOutputChannels, numSamples,
                       pluginAudio.load() ? masterGain : 0.0f,
                       collecting ? &stemBuses : nullptr,
                       2 * numAudioTracks);

    if (cfg.sendMidiTracks) midiOut.addEvents (trackMidi, 0, -1, 0);

    if (! midiOut.isEmpty())
    {
        const juce::SpinLock::ScopedTryLockType sl (remoteLock);
        if (sl.isLocked() && sink != nullptr)
            sink->sendBlock (midiOut, sampleRate);
    }

    // After the MIDI, which the emulated Digitakt plays in this same block.
    if (auto* e = external.load())
        e->addTo (outputChannelData, numOutputChannels, numSamples, sampleRate, masterGain);

    // Last, so the tap sees the master exactly as it leaves here - plugins
    // mixed in, gain applied, nothing left to happen to it.
    if (collecting)
    {
        const juce::SpinLock::ScopedTryLockType sl (tapLock);
        if (sl.isLocked() && tap != nullptr)
            tap->captureBlock (stemBuses.getArrayOfReadPointers(),
                               stemBuses.getNumChannels(),
                               outputChannelData, numOutputChannels,
                               inputChannelData, numInputChannels,
                               numSamples);
    }
}
