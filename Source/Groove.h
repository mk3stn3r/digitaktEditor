/*
    Groove.h - swing, timing shift and step probability.

    Ported from Boutique's GrooveTiming.swift and the probability handling in
    its AudioEngine / PatternExporter.

    The single most useful idea in that code is that **one function computes the
    delay, and both the live scheduler and the offline renderer call it**. Any
    other arrangement lets an exported file drift away from what you heard.

    ---------------------------------------------------------------------------
    Where this data lives, and why it is not in the .syx
    ---------------------------------------------------------------------------
    The Digitakt has swing and trig conditions of its own, but the byte offsets
    for them inside a pattern dump are not identified - they sit in the
    per-step arrays this project still carries verbatim as `unk_*`. Writing a
    guess into a pattern would corrupt it.

    So these settings are the editor's own, stored in a sidecar file beside the
    .syx. The dump itself stays byte-exact, which is the property the whole
    project rests on. They affect local playback and what Drive sends over MIDI
    to the instrument - not what the instrument stores.

    If the offsets are ever identified (the Probe view exists for exactly that),
    this becomes a mapping rather than a rewrite.
*/

#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace dtk
{

/** Which tracks silence which.

    Boutique separates a full retrigger from a choke, because its tracks
    pre-schedule a whole sub-pattern that a full stop would flush. Each track
    here owns exactly one voice and schedules nothing ahead, so both collapse
    to "stop that track's voice" and the distinction has nothing to bite on. */
enum class CutGroup { off, own, group1, group2, group3, group4 };

const char* cutGroupName (CutGroup);

/** Settings the editor keeps alongside a pattern. */
struct Groove
{
    static constexpr int maxTracks = 16;
    static constexpr int maxSteps = 128;

    /** 50 = straight, 75 = maximum swing. Matches Boutique's range. */
    static constexpr double straightSwing = 50.0;
    static constexpr double maxSwing = 75.0;
    static constexpr double maxShiftMs = 60.0;
    static constexpr int maxRestart = 1024;

    struct Track
    {
        /** nullopt = follow the pattern's swing. */
        std::optional<double> swingOverride;
        /** Steps before this track starts over; 0 = follow the pattern.

            Tracks with their own length are never pulled back to step 1 at
            the end of the pattern, so a 12-step track against a 16-step
            pattern drifts and meets it again after three passes. This is what
            the instrument does in PER TRACK mode with M.LEN set to INF. */
        int length { 0 };
        /** Shifts every column of this track, not just the swung ones. */
        double timingShiftMs { 0.0 };
        /** Per-step trigger probability, 1.0 = always. */
        std::vector<double> probability;
        /** `own` matches the instrument: a track cuts itself and nothing else. */
        CutGroup cutGroup { CutGroup::own };

        double probabilityAt (int step) const
        {
            if (step < 0 || step >= (int) probability.size()) return 1.0;
            return probability[(size_t) step];
        }

        void setProbability (int step, double p);
        bool isDefault() const;
    };

    double swing { straightSwing };
    std::array<Track, maxTracks> tracks;
    /** All tracks start over after so many steps, whatever their lengths; 0 =
        never. M.LEN on the instrument. */
    int restart { 0 };
    /** The instrument's PER TRACK switch was on in a pattern from there. Kept
        so that the pattern goes back the way it came. */
    bool perTrack { false };

    bool isDefault() const;
    void clear() { *this = Groove {}; }

    //== track lengths =======================================================
    /** The step a track plays. `patternStep` is the position in the pattern,
        `sinceStart` counts steps without ever wrapping. Live playback, WAV and
        MIDI export all ask here, so they cannot disagree. */
    static int stepFor (const Groove&, int track, int patternStep, int64_t sinceStart,
                        int patternLength);
    /** The same from loose numbers, for the audio thread. */
    static int stepFor (int trackLength, int restart, int patternStep, int64_t sinceStart,
                        int patternLength);

    int  trackLength (int track, int patternLength) const;
    bool anyTrackLengths() const;

    /** Passes of the pattern until every track starts together again, or 0
        when that is further away than `limit`. */
    int passesUntilAligned (int patternLength, int limit = 9999) const;

    //== the shared math =====================================================
    /** Delay of a track's trigger at this step, in seconds.

        Swing applies to odd columns only; the track shift applies to all of
        them. Clamped to 90% of a step so an event cannot cross into the next
        one and arrive out of order. Only ever a delay: the step grid itself
        stays straight, which is what keeps the playhead honest. */
    static double trackDelay (const Groove&, int trackIndex, int stepIndex,
                              double stepDurationSeconds);

    /** The same maths from loose scalars.

        The audio thread holds swing and shift as plain numbers in its
        snapshot rather than a Groove object, so that it never touches a
        container. `trackDelay` is written in terms of this, which is what
        keeps the live scheduler and the renderer in agreement. */
    static double delayFor (double swing, double shiftMs, int stepIndex,
                            double stepDurationSeconds);

    /** Effective swing for a track, after the override. */
    static double effectiveSwing (const Groove&, int trackIndex);

    static double clampSwing (double s)
        { return s < straightSwing ? straightSwing : (s > maxSwing ? maxSwing : s); }
    static double clampShift (double ms)
        { return ms < 0.0 ? 0.0 : (ms > maxShiftMs ? maxShiftMs : ms); }
    static double clampProbability (double p)
        { return p < 0.0 ? 0.0 : (p > 1.0 ? 1.0 : p); }

    //== sidecar =============================================================
    /** The sidecar path for a pattern file: "x.syx" -> "x.syx.groove". */
    static std::string sidecarPathFor (const std::string& patternPath);

    std::string serialise() const;
    /** Returns false when the text is not a sidecar this build understands;
        unknown keys are ignored so a newer file still loads what it can. */
    static bool parse (const std::string& text, Groove& out);

    bool saveTo (const std::string& path) const;
    static bool loadFrom (const std::string& path, Groove& out);
};

/** Rolls probability for every step once, up front.

    Both the live engine and the renderer take their decisions from one of
    these, which is what stops a trig from firing while the cut that was
    computed for it says otherwise. Live builds a fresh one each pass; an
    export builds one per repetition and keeps it, so a rendered file is one
    take rather than a different roll in every subsystem. */
class ProbabilityRolls
{
public:
    /** `seed` of 0 asks for a non-deterministic roll. */
    ProbabilityRolls (const Groove&, int numTracks, int numSteps,
                      uint64_t seed = 0,
                      int64_t firstStep = 0);

    bool fires (int track, int step) const;

private:
    std::array<std::array<bool, Groove::maxSteps>, Groove::maxTracks> decisions {};
};

} // namespace dtk
