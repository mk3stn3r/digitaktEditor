/*
    GrooveMidi.h - the groove, rendered into MIDI notes.

    The swing, the per-track shift and the trig probability all live in the
    .groove sidecar, because the bytes that would hold them inside a Digitakt
    dump have never been identified. That is fine for local playback, and fine
    for driving the instrument live, but it leaves the groove stranded: it
    cannot be uploaded, and it cannot be saved into a pattern.

    This is the way out. Instead of trying to write timing the dump format will
    not accept, it writes the timing into the notes themselves - every trig
    placed at the tick it actually sounds, swing and shift already applied. The
    result is an ordinary type-1 MIDI file, which can be played into the
    Digitakt's live recording, dropped into a DAW, or read by anything.

    Two decisions are worth stating, because they are what makes the output
    usable rather than merely correct:

      * The ticks come from the same Groove::delayFor the audio renderer and
        the live engine use. A note in the file is at the tick that matches the
        sample in the render. One piece of arithmetic, three consumers.

      * Notes are clipped to the gap before the next trig on their own track.
        Digitakt audio tracks are monophonic, and when live recording an
        overlapping note can erase the trig before it. A note that outstays its
        step is not expressive here, it is destructive.

    The file is written byte by byte rather than through a library, so the
    bytes are testable - and a MIDI file that a test can read back is a MIDI
    file a sequencer can read.
*/

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "DigitaktCore.h"
#include "Groove.h"

namespace dtk::gmidi
{

/** The Digitakt nudges a trig in units of 1/384 of a whole note. A sixteenth
    step is 24 of them, so one unit is 1/24 of a step and the nudge reaches 23
    units - everything up to, but not including, the next step. */
constexpr int microUnitsPerStep = 24;
constexpr int maxMicroUnits     = 23;

/** What a given swing amount becomes if it is entered on the instrument by
    hand instead of played in. The device's grid is coarse: one unit is 50/24
    of a percent, so most swing values land between two of its settings. */
struct MicroTiming
{
    int    units { 0 };            // in 1/384 notes, as the device displays
    double exactSwing { 50.0 };    // the swing those units actually produce
    double errorPercent { 0.0 };   // requested swing minus the above
    bool   clamped { false };      // asked for more nudge than the device has

    /** "+1/32" - the device's own way of writing `units`. */
    std::string asFraction() const;
};

MicroTiming microTimingForSwing (double swingPercent);

/** The same, for a per-track shift in milliseconds, which only becomes a
    number of units once the tempo says how long a step is. */
MicroTiming microTimingForShift (double shiftMs, double stepMs);

struct NoteEvent
{
    int     track { 0 };          // 0-15, as the editor numbers them
    int     channel { 1 };        // 1-16
    int     note { 60 };
    int     velocity { 100 };
    int64_t startTick { 0 };
    int64_t lengthTicks { 1 };
    int     step { 0 };           // where it came from, for the report
    int     repetition { 0 };
};

struct Options
{
    /** Ticks per quarter note. The default is a multiple of 96, so every
        micro-timing unit the Digitakt can express is a whole number of ticks
        and nothing is rounded on the way out. */
    int ppq { 960 };

    int repetitions { 1 };
    int firstTrackChannel { 1 };

    /** Off writes the straight grid, which is what you want if you are going
        to let the instrument apply its own swing. */
    bool bakeGroove { true };

    /** On, the dice are rolled here and only the surviving trigs are written,
        so the file matches one particular take. Off writes every trig. */
    bool resolveProbability { true };
    uint64_t seed { 0 };

    /** Note length for a trig with no length lock, in steps. */
    double noteLengthSteps { 0.5 };

    bool includeAudioTracks { true };
    bool includeMidiTracks { true };

    /** Prepends one empty bar, to give you time to arm the instrument. */
    bool countInBar { false };
};

struct Result
{
    std::vector<NoteEvent> events;       // sorted by tick, then track
    int     notesWritten { 0 };
    int     notesLostToProbability { 0 };
    int     notesClipped { 0 };          // shortened to protect the next trig
    double  tempo { 120.0 };
    int     ppq { 960 };
    int     patternSteps { 16 };
    int64_t totalTicks { 0 };

    /** What the swing in force would become on the instrument's own grid. */
    MicroTiming patternSwing;
    bool    anyTrackOverridesSwing { false };

    double seconds() const;
};

Result renderToMidi (const PatternKit&, const Groove&, const Options&);

/** The finished type-1 file. `name` becomes the sequence name. */
std::vector<uint8_t> writeSmf (const Result&, const std::string& name);

/** One message, at a time in seconds from the start.

    Playing the notes out of a port needs the same list the file needs, only
    flattened and in wall-clock seconds. Keeping it here rather than inside the
    playback thread means the ordering - and in particular that a note is
    released before the next one on that channel strikes - is pinned by the
    tests instead of being judged by ear on hardware. */
struct TimedMessage
{
    double seconds { 0.0 };
    bool   noteOn { true };
    int    channel { 1 };
    int    note { 60 };
    int    velocity { 100 };
};

std::vector<TimedMessage> toTimedMessages (const Result&);

} // namespace dtk::gmidi
