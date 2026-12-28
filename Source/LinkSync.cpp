#if DTK_ABLETON_LINK
 // Before anything of JUCE's: Link brings asio, which is particular about the
 // order of system headers.
 #include <ableton/Link.hpp>
 #include <ableton/link/HostTimeFilter.hpp>
#endif

#include "LinkSync.h"

#include <chrono>

#if DTK_ABLETON_LINK

struct LinkSync::Impl
{
    ableton::Link link { 120.0 };
    ableton::link::HostTimeFilter<ableton::Link::Clock> filter;

    enum Request { none, start, stop };
    std::atomic<int>  request { none };
    std::atomic<bool> running { false };

    double samplesSeen { 0.0 }, rate { 48000.0 };
    std::chrono::microseconds latency { 0 };
};

LinkSync::LinkSync() : impl (std::make_unique<Impl>()) {}
LinkSync::~LinkSync() = default;

bool LinkSync::available() { return true; }

void LinkSync::setEnabled (bool on, double bpm)
{
    if (on == enabled()) return;
    impl->request.store (Impl::none);
    impl->running.store (false);
    if (on)
    {
        auto state = impl->link.captureAppSessionState();
        state.setTempo (bpm, impl->link.clock().micros());
        state.setIsPlaying (false, impl->link.clock().micros());
        impl->link.commitAppSessionState (state);
    }
    impl->link.enable (on);
}

bool LinkSync::enabled() const              { return impl->link.isEnabled(); }
void LinkSync::setStartStopSync (bool b)    { impl->link.enableStartStopSync (b); }
bool LinkSync::startStopSync() const        { return impl->link.isStartStopSyncEnabled(); }
int  LinkSync::peers() const                { return (int) impl->link.numPeers(); }
double LinkSync::tempo() const              { return impl->link.captureAppSessionState().tempo(); }

void LinkSync::setTempo (double bpm)
{
    auto state = impl->link.captureAppSessionState();
    state.setTempo (bpm, impl->link.clock().micros());
    impl->link.commitAppSessionState (state);
}

void LinkSync::requestPlay (bool on) { impl->request.store (on ? Impl::start : Impl::stop); }

bool LinkSync::playing() const
{
    const int r = impl->request.load();
    return r == Impl::start || (r == Impl::none && impl->running.load());
}

void LinkSync::clockAboutToStart (double sampleRate, double latencySeconds)
{
    impl->rate = sampleRate;
    impl->samplesSeen = 0.0;
    impl->filter.reset();
    impl->latency = std::chrono::microseconds ((long long) (latencySeconds * 1.0e6));
}

bool LinkSync::clockPosition (int numSamples, SequencerEngine::HostPosition& out)
{
    // The filter wants to see every block, enabled or not.
    const auto now = impl->filter.sampleTimeToHostTime (impl->samplesSeen) + impl->latency;
    impl->samplesSeen += numSamples;
    if (! impl->link.isEnabled()) return false;

    auto state = impl->link.captureAudioSessionState();
    bool changed = false;

    const int request = impl->request.exchange (Impl::none);
    if (request != Impl::none)
    {
        state.setIsPlaying (request == Impl::start, now);
        impl->running.store (false);         // a second Play starts over
        changed = true;
    }

    if (! impl->running.load() && state.isPlaying())
    {
        // Alone this is beat 0 at once; in company it is the next bar.
        state.requestBeatAtStartPlayingTime (0.0, beatsPerBar);
        impl->running.store (true);
        changed = true;
    }
    else if (impl->running.load() && ! state.isPlaying())
        impl->running.store (false);

    if (changed) impl->link.commitAudioSessionState (state);

    out.playing = impl->running.load();
    out.bpm = state.tempo();
    out.quarterNotes = state.beatAtTime (now, beatsPerBar);
    return true;
}

#else

struct LinkSync::Impl {};
LinkSync::LinkSync() = default;
LinkSync::~LinkSync() = default;
bool LinkSync::available() { return false; }
void LinkSync::setEnabled (bool, double) {}
bool LinkSync::enabled() const { return false; }
void LinkSync::setStartStopSync (bool) {}
bool LinkSync::startStopSync() const { return false; }
int  LinkSync::peers() const { return 0; }
double LinkSync::tempo() const { return 120.0; }
void LinkSync::setTempo (double) {}
void LinkSync::requestPlay (bool) {}
bool LinkSync::playing() const { return false; }
void LinkSync::clockAboutToStart (double, double) {}
bool LinkSync::clockPosition (int, SequencerEngine::HostPosition&) { return false; }

#endif
