#include "LiveRecorder.h"

juce::String LiveRecorder::describe (Mode m)
{
    if (m == Mode::off) return "Recording is off. The pattern plays on.";
    return juce::String (m == Mode::record ? "Recording: a track you play starts over empty."
                                           : "Overdub: what you play is added.")
         + " Play: keys 1-8 or MIDI.";
}

void LiveRecorder::route (SequencerEngine& engine, const juce::MidiMessage& m, bool fromDigitakt, int selected)
{
    if (! m.isNoteOnOrOff()) return;
    const int fromT1 = m.getChannel() - engine.remoteConfig().firstTrackChannel;
    const int fromM1 = m.getChannel() - engine.externalMidiBaseChannel();
    const bool isM = fromM1 >= 0 && fromM1 < SequencerEngine::numMidiTracks;

    int track = selected, note = m.getNoteNumber();
    bool sound = ! fromDigitakt;                    // it has played it itself
    if (fromDigitakt)
    {
        // Its trig keys, with TRIG KEY DST on INT+EXT: from the factory they go
        // out on the auto channel, where the note is the track. With OUTPUT CH
        // on TRK CH each has its own channel, and its pitch.
        if (m.getChannel() == digitaktAutoChannel && note < SequencerEngine::numTracks)
            { track = note; note = -1; }
        else if (fromT1 >= 0 && fromT1 < SequencerEngine::numAudioTracks) track = fromT1;
        else if (isM) track = SequencerEngine::numAudioTracks + fromM1;
        else return;
    }
    else if (isM && engine.externalMidiEnabled())   // it plays that instrument already
    {
        track = SequencerEngine::numAudioTracks + fromM1;
        sound = false;
    }
    engine.playLive (track, note, m.isNoteOn() ? m.getVelocity() : 0,
                     juce::Time::getMillisecondCounterHiRes(), sound, fromDigitakt);
}

void LiveRecorder::begin (Mode m)
{
    if (m == Mode::off) { end(); return; }
    service();                                      // may find that it has ended
    if (now == Mode::off)
    {
        engine.setCatching (true);
        waiting.clear();
        for (auto& h : held) h = {};
        seenPlaying = false;
        last = 0;
    }
    now = m;
    std::fill (std::begin (touched), std::end (touched), false);
    undoTaken = false;
}

void LiveRecorder::newUndoStep()
{
    undoTaken = false;
    for (auto& h : held) h = {};
}

void LiveRecorder::takeNotes()
{
    SequencerEngine::PlayedNote n;
    while (engine.takePlayed (n)) waiting.push_back (n);
}

void LiveRecorder::service()
{
    if (now == Mode::off) return;
    // Link starts it later, so not playing yet does not mean it has stopped.
    if (! engine.isPlaying()) { if (seenPlaying) end(); return; }
    seenPlaying = true;
    last = juce::jmax (last, engine.stepsSinceStart());
    takeNotes();

    size_t done = 0;
    while (done < waiting.size() && (waiting[done].velocity == 0 || waiting[done].at <= last))
        write (waiting[done++]);
    waiting.erase (waiting.begin(), waiting.begin() + (std::ptrdiff_t) done);
    if (std::exchange (changed, false)) edited();
}

void LiveRecorder::end()
{
    if (now == Mode::off) return;
    takeNotes();
    engine.setCatching (false);
    for (const auto& n : waiting) write (n);
    waiting.clear();
    for (int t = 0; t < SequencerEngine::numTracks; ++t) letGo (t, (double) last + 0.45);      // somewhere in this step
    now = Mode::off;
    if (std::exchange (changed, false)) edited();
}

/** A key on M1-M8 came up: now the note has a length. */
void LiveRecorder::letGo (int track, double when)
{
    auto& h = held[track];
    auto* p = pattern();
    if (! std::exchange (h.down, false) || p == nullptr) return;
    const int most = juce::jmin (127, groove().trackLength (track, p->length()));
    p->setStepLength (track, h.step, juce::jlimit (1, juce::jmax (1, most), juce::roundToInt (when - h.since)));
    changed = true;
}

void LiveRecorder::write (const SequencerEngine::PlayedNote& n)
{
    auto* p = pattern();
    if (p == nullptr || n.track >= p->numTracks()) return;
    auto& h = held[n.track];
    if (n.velocity == 0)
    {
        if (h.down && h.note == n.note) letGo (n.track, n.when);
        return;
    }

    auto& g = groove();
    const int step = dtk::Groove::stepFor (g, n.track, n.step, n.at, p->length());
    const auto& track = p->patternKit().pattern.tracks[(size_t) n.track];
    const auto there = p->get (n.track, step);
    const bool isMidi = n.track >= SequencerEngine::numAudioTracks;

    // A Digitakt with the same pattern plays M1-M8 back at us. That is the
    // pattern itself and nothing new.
    if (n.fromDigitakt && isMidi && there.trig && there.note.value_or (track.defaultNote()) == n.note) return;

    if (! std::exchange (undoTaken, true)) aboutToEdit();
    letGo (n.track, n.when);

    auto& gt = g.tracks[(size_t) n.track];
    if (now == Mode::record && ! std::exchange (touched[n.track], true))
    {
        p->clearTrack (n.track);
        gt.probability.clear();
    }
    else if (! there.trig && gt.probabilityAt (step) < 1.0) gt.setProbability (step, 1.0);

    // Values that are the track's own anyway stay the track's.
    auto unless = [] (int value, int usual) { return value == usual ? std::nullopt : std::optional<int> (value); };
    p->setTrig (n.track, step, true);
    p->setNote (n.track, step, n.note < 0 ? std::nullopt : unless (n.note, track.defaultNote()));
    p->setVelocity (n.track, step, unless (n.velocity, track.defaultVelocity()));
    p->setStepLength (n.track, step, std::nullopt);
    if (isMidi) h = { true, step, n.note, n.when };
    changed = true;
}
