/*
    LiveRecorder.h - writes what is played by hand into the pattern.

    The engine hears the notes and knows the step each one belongs to; this
    puts them there. A note is written only once its step has gone by: one
    played a little early would otherwise sound twice, by hand and then from
    the pattern. Everything here is for the message thread, except `route`.

    Record:  a track starts over empty with the first note played on it.
             What nobody plays stays as it was.
    Overdub: the notes join what is there.

    A take is one step of undo.
*/

#pragma once

#include <functional>
#include <vector>

#include "DigitaktCore.h"
#include "Groove.h"
#include "SequencerEngine.h"

class LiveRecorder
{
public:
    enum class Mode { off, record, overdub };

    explicit LiveRecorder (SequencerEngine& e) : engine (e) {}

    /** The pattern on screen, and what to call around a change of it. */
    std::function<dtk::PatternEditor*()> pattern;
    std::function<dtk::Groove&()> groove;
    std::function<void()> aboutToEdit, edited;

    Mode mode() const noexcept { return now; }

    /** Starts a take, or a new one in the middle of another. */
    void begin (Mode);
    /** To be called regularly. Ends by itself when the pattern stops. */
    void service();
    /** Writes what is still waiting and ends. Before the pattern goes away. */
    void end();
    /** After an undo: what comes next is a new step of it. */
    void newUndoStep();

    /** Any thread: a note from a MIDI input goes to its track. From a Digitakt
        that is the one its key was for; any other keyboard plays `selected`. */
    static constexpr int digitaktAutoChannel = 14;      // as it is from the factory
    static void route (SequencerEngine&, const juce::MidiMessage&, bool fromDigitakt, int selected);

    static juce::String describe (Mode);

private:
    void takeNotes();
    void write (const SequencerEngine::PlayedNote&);
    void letGo (int track, double when);

    struct Held { bool down { false }; int step { 0 }, note { 0 }; double since { 0.0 }; };

    SequencerEngine& engine;
    Mode now { Mode::off };
    std::vector<SequencerEngine::PlayedNote> waiting;
    bool touched[SequencerEngine::numTracks] {};
    Held held[SequencerEngine::numTracks];
    bool undoTaken { false }, seenPlaying { false }, changed { false };
    int64_t last { 0 };
};
