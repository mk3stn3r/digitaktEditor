/*
    LinkSync.h - Ableton Link: a shared tempo, beat and, if wanted, transport
    with Live and every other Link program on the network.

    The engine sees Link the way it sees a DAW: as an outside clock that says
    where the song is. Play waits for the next bar of the session, so patterns
    in different programs share their downbeat.

    Built with DTK_ABLETON_LINK=0 (the plugin, whose DAW already does this) the
    class exists but is never available.
*/

#pragma once

#include <memory>

#include "SequencerEngine.h"

class LinkSync : public SequencerEngine::ExternalClock
{
public:
    LinkSync();
    ~LinkSync() override;

    static bool available();

    //== any thread but the audio thread ======================================
    /** `tempo` opens the session if nobody else is there; otherwise the
        session's tempo is taken over. */
    void setEnabled (bool, double tempo);
    bool enabled() const;

    /** Shares play and stop too, with programs that have it switched on. */
    void setStartStopSync (bool);
    bool startStopSync() const;

    int    peers() const;
    double tempo() const;
    void   setTempo (double bpm);

    /** Starts at the next bar of the session, or stops. */
    void requestPlay (bool);
    /** Playing, or waiting for the bar. */
    bool playing() const;

    //== audio thread =========================================================
    void clockAboutToStart (double sampleRate, double latencySeconds) override;
    bool clockPosition (int numSamples, SequencerEngine::HostPosition&) override;

    static constexpr double beatsPerBar = 4.0;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
