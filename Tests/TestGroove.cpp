/*  Tests for the undo history and the groove/probability math.

    Both are JUCE-free, so this target builds and runs in a second and the
    maths can be pinned exactly rather than listened to.
*/

#include "Groove.h"
#include "TrackLengths.h"
#include "UndoHistory.h"

#include <cmath>
#include <cstdio>
#include <iostream>
#include <string>

using namespace dtk;

static int failures = 0, checks = 0;

static bool same16 (const PatternKit& pk) { return ! pk.pattern.hasTrackLengths() && pk.pattern.length() == 16; }

static void check (bool ok, const std::string& what)
{
    ++checks;
    if (ok) std::cout << "  PASS  " << what << "\n";
    else  { std::cout << "  FAIL  " << what << "\n"; ++failures; }
}

static bool close (double a, double b, double tol = 1e-9)
{
    return std::fabs (a - b) < tol;
}

int main()
{
    // 120 BPM sixteenths: a step is 0.125 s.
    constexpr double stepDur = 0.125;

    // --- swing ---------------------------------------------------------------
    {
        Groove g;
        check (g.isDefault(), "a fresh groove is default");
        check (close (Groove::trackDelay (g, 0, 0, stepDur), 0.0),
               "straight swing delays nothing on an even step");
        check (close (Groove::trackDelay (g, 0, 1, stepDur), 0.0),
               "straight swing delays nothing on an odd step either");

        g.swing = 75.0;
        check (close (Groove::trackDelay (g, 0, 0, stepDur), 0.0),
               "swing leaves even steps alone");
        check (close (Groove::trackDelay (g, 0, 1, stepDur), stepDur * 0.5),
               "maximum swing pushes an odd step halfway to the next");
        check (close (Groove::trackDelay (g, 0, 3, stepDur), stepDur * 0.5),
               "and every other odd step the same way");

        g.swing = 62.5;    // halfway
        check (close (Groove::trackDelay (g, 0, 1, stepDur), stepDur * 0.25),
               "swing scales linearly between straight and maximum");
    }

    // --- swing is clamped, not trusted --------------------------------------
    {
        Groove g;
        g.swing = 1000.0;
        check (close (Groove::trackDelay (g, 0, 1, stepDur), stepDur * 0.5),
               "an absurd swing value clamps to the maximum");

        g.swing = -50.0;
        check (close (Groove::trackDelay (g, 0, 1, stepDur), 0.0),
               "a negative swing clamps to straight - never a negative delay");
    }

    // --- per-track override and shift ---------------------------------------
    {
        Groove g;
        g.swing = 50.0;
        g.tracks[2].swingOverride = 75.0;

        check (close (Groove::trackDelay (g, 0, 1, stepDur), 0.0),
               "a track without an override follows the pattern");
        check (close (Groove::trackDelay (g, 2, 1, stepDur), stepDur * 0.5),
               "a track with an override uses its own swing");

        g.tracks[3].timingShiftMs = 10.0;
        check (close (Groove::trackDelay (g, 3, 0, stepDur), 0.010),
               "a timing shift moves even steps too");
        check (close (Groove::trackDelay (g, 3, 1, stepDur), 0.010),
               "and odd steps, on top of any swing");

        // Shift and swing add.
        g.tracks[4].swingOverride = 75.0;
        g.tracks[4].timingShiftMs = 10.0;
        check (close (Groove::trackDelay (g, 4, 1, stepDur), stepDur * 0.5 + 0.010),
               "swing and shift add together");
    }

    // --- an event must never cross into the next step ------------------------
    {
        Groove g;
        g.swing = 75.0;
        g.tracks[0].timingShiftMs = 60.0;      // 60 ms on a 125 ms step

        const double d = Groove::trackDelay (g, 0, 1, stepDur);
        check (close (d, stepDur * 0.9),
               "swing plus a large shift clamps to 90% of the step");
        check (d < stepDur,
               "so an event can never land on or after the following step");

        // A very fast grid: the clamp has to hold there too.
        const double fast = 0.01;              // 10 ms steps
        check (Groove::trackDelay (g, 0, 1, fast) < fast,
               "the clamp holds at high tempo and fine resolution");
    }

    {
        Groove g;
        check (close (Groove::trackDelay (g, 0, 1, 0.0), 0.0),
               "a zero step duration yields no delay rather than dividing by it");
        check (close (Groove::trackDelay (g, 99, 1, stepDur), 0.0),
               "an out-of-range track index is refused, not indexed");
    }

    // --- probability ---------------------------------------------------------
    {
        Groove g;
        ProbabilityRolls always (g, 16, 64, 1234);
        bool all = true;
        for (int t = 0; t < 16; ++t)
            for (int s = 0; s < 64; ++s)
                if (! always.fires (t, s)) all = false;
        check (all, "with no probability set, every step fires");
    }

    {
        Groove g;
        g.tracks[0].setProbability (4, 0.0);
        ProbabilityRolls rolls (g, 16, 64, 1234);
        check (! rolls.fires (0, 4), "probability 0 never fires");
        check (rolls.fires (0, 5), "and leaves its neighbours alone");
        check (rolls.fires (1, 4), "and other tracks alone");
    }

    {
        // A 50% step over many rolls should land near half. Loose bounds: this
        // is checking the roll happens at all, not the quality of the RNG.
        Groove g;
        g.tracks[0].setProbability (0, 0.5);

        int fired = 0;
        const int runs = 2000;
        for (int i = 0; i < runs; ++i)
            if (ProbabilityRolls (g, 1, 1, (uint64_t) (i + 1)).fires (0, 0)) ++fired;

        check (fired > runs / 4 && fired < (runs * 3) / 4,
               "a 50% step fires roughly half the time (" + std::to_string (fired)
                   + "/" + std::to_string (runs) + ")");
    }

    {
        // The same seed must give the same take, or an export would not match
        // the cut decisions computed alongside it.
        Groove g;
        for (int s = 0; s < 16; ++s) g.tracks[0].setProbability (s, 0.5);

        ProbabilityRolls a (g, 2, 16, 99), b (g, 2, 16, 99);
        bool same = true;
        for (int s = 0; s < 16; ++s)
            if (a.fires (0, s) != b.fires (0, s)) same = false;
        check (same, "the same seed reproduces the same take exactly");
    }

    {
        Groove g;
        g.tracks[0].setProbability (0, 5.0);
        check (close (g.tracks[0].probabilityAt (0), 1.0),
               "a probability above 1 clamps");
        g.tracks[0].setProbability (1, -3.0);
        check (close (g.tracks[0].probabilityAt (1), 0.0),
               "and below 0 clamps");
        check (close (g.tracks[0].probabilityAt (999), 1.0),
               "a step beyond the array reads as always-fires");
    }

    // --- sidecar round trip --------------------------------------------------
    {
        Groove g;
        g.swing = 61.5;
        g.tracks[0].swingOverride = 70.0;
        g.tracks[2].timingShiftMs = 23.5;
        g.tracks[3].setProbability (0, 0.75);
        g.tracks[3].setProbability (7, 0.25);

        const auto text = g.serialise();

        Groove back;
        check (Groove::parse (text, back), "a written sidecar parses back");
        check (close (back.swing, 61.5), "pattern swing survives");
        check (back.tracks[0].swingOverride.has_value()
               && close (*back.tracks[0].swingOverride, 70.0),
               "a track override survives");
        check (! back.tracks[1].swingOverride.has_value(),
               "a track without an override stays without one");
        check (close (back.tracks[2].timingShiftMs, 23.5), "a timing shift survives");
        check (close (back.tracks[3].probabilityAt (0), 0.75)
               && close (back.tracks[3].probabilityAt (7), 0.25)
               && close (back.tracks[3].probabilityAt (3), 1.0),
               "per-step probability survives, including the gaps between");
    }

    {
        Groove g;
        check (g.serialise().find ("track.") == std::string::npos,
               "a default groove writes no track lines at all");
    }

    {
        Groove out;
        check (! Groove::parse ("just some text\nkey=value\n", out),
               "a file without the header is refused");
        check (out.isDefault(), "and leaves the result at its defaults");
    }

    {
        // A newer sidecar with keys this build does not know must still load
        // the parts it does, rather than failing outright.
        const std::string future =
            "# digitakt-editor groove sidecar v1\n"
            "swing=70\n"
            "somethingNew=42\n"
            "track.0.futureField=hello\n"
            "track.0.shiftMs=5\n"
            "track.999.shiftMs=9\n";

        Groove out;
        check (Groove::parse (future, out), "a sidecar with unknown keys still parses");
        check (close (out.swing, 70.0) && close (out.tracks[0].timingShiftMs, 5.0),
               "and the fields this build knows are read");
    }

    {
        check (Groove::sidecarPathFor ("/tmp/beat.syx") == "/tmp/beat.syx.groove",
               "the sidecar sits beside the pattern file");
    }

    // --- undo history --------------------------------------------------------
    {
        using History = UndoHistory<int>;
        History h;

        check (! h.canUndo() && ! h.canRedo(), "a fresh history has nothing to undo");

        // Each record is the state BEFORE the change.
        auto t0 = History::Clock::now();
        h.recordBeforeChange (1, t0);
        auto t1 = t0 + std::chrono::seconds (1);
        h.recordBeforeChange (2, t1);
        auto t2 = t1 + std::chrono::seconds (1);
        h.recordBeforeChange (3, t2);

        check (h.canUndo() && h.undoDepth() == 3, "three separate edits are three steps");

        auto u = h.undo (4);
        check (u.has_value() && *u == 3, "undo returns the state before the last edit");
        u = h.undo (3);
        check (u.has_value() && *u == 2, "and walks back in order");
        check (h.canRedo(), "undoing enables redo");

        auto r = h.redo (2);
        check (r.has_value() && *r == 3, "redo walks forward again");
    }

    {
        // Coalescing: a drag is one step, not eighty.
        using History = UndoHistory<int>;
        History h;
        auto t = History::Clock::now();

        h.recordBeforeChange (0, t);
        for (int i = 1; i < 80; ++i)
            h.recordBeforeChange (i, t + std::chrono::milliseconds (i));

        check (h.undoDepth() == 1, "a fast burst of changes collapses into one step");

        auto u = h.undo (99);
        check (u.has_value() && *u == 0,
               "and undoing it returns the state from before the whole gesture");
    }

    {
        using History = UndoHistory<int>;
        History h;
        auto t = History::Clock::now();

        h.recordBeforeChange (0, t);
        h.recordBeforeChange (1, t + std::chrono::milliseconds (500));
        check (h.undoDepth() == 2,
               "a change after the window is its own step");
    }

    {
        // A new edit after undoing must drop the redo branch.
        using History = UndoHistory<int>;
        History h;
        auto t = History::Clock::now();
        h.recordBeforeChange (1, t);
        h.undo (2);
        check (h.canRedo(), "redo is available after an undo");

        h.recordBeforeChange (5, t + std::chrono::seconds (5));
        check (! h.canRedo(), "a new edit discards the redo branch");
    }

    {
        // The limit must drop the oldest, not refuse the newest.
        using History = UndoHistory<int>;
        History h (10);
        auto t = History::Clock::now();
        for (int i = 0; i < 50; ++i)
            h.recordBeforeChange (i, t + std::chrono::seconds (i));

        check (h.undoDepth() == 10, "the history stops growing at its limit");
        auto u = h.undo (999);
        check (u.has_value() && *u == 49, "and the newest step is the one kept");
    }

    {
        using History = UndoHistory<int>;
        History h;
        auto t = History::Clock::now();
        h.recordBeforeChange (1, t);
        h.clear();
        check (! h.canUndo() && ! h.canRedo(), "clearing empties both stacks");
    }

    {
        // Undo must end the coalescing window, or the next edit would merge
        // into a gesture the user has already stepped out of.
        using History = UndoHistory<int>;
        History h;
        auto t = History::Clock::now();
        h.recordBeforeChange (1, t);
        h.undo (2);
        h.recordBeforeChange (3, t + std::chrono::milliseconds (10));
        check (h.undoDepth() == 1,
               "an edit straight after an undo is recorded, not coalesced away");
    }

    // Lengths per track, between the Digitakt's fields and the groove.
    {
        auto pk = blankPatternKit (10);
        std::vector<int> n (16, 16);
        n[4] = 10; n[6] = 12;
        pk.pattern.setTrackLengths (n, 0);
        const auto original = makePatternKitDump (pk, 0);
        check (pk.pattern.hasTrackLengths() && pk.pattern.length() == 16 && pk.pattern.masterLength() == 0,
               "the longest track is the pattern's length, M.LEN is INF");

        Groove g;
        g.swing = 60.0;
        check (takeTrackLengths (pk, g) && g.tracks[4].length == 10 && g.tracks[6].length == 12
               && g.tracks[0].length == 0 && g.restart == 0 && same16 (pk), "they move into the groove");
        check (g.swing == 60.0, "which keeps the rest");
        check (withTrackLengths (makePatternKitDump (pk, 0), g).toBytes() == original.toBytes(),
               "and go back byte for byte");

        g.tracks[4].length = 7;
        g.restart = 128;
        const auto sent = withTrackLengths (makePatternKitDump (pk, 0), g);
        const auto& p = sent.patternKit->pattern;
        check (p.trackLength (4) == 7 && p.trackLength (0) == 16 && p.masterLength() == 128, "changes go along");
        check (sent.content == sent.patternKit->toBytes(), "in what is really sent");

        auto plain = blankPatternKit (9);
        const auto before = makePatternKitDump (plain, 0).toBytes();
        Groove none;
        check (! takeTrackLengths (plain, none) && none.isDefault()
               && withTrackLengths (makePatternKitDump (plain, 0), none).toBytes() == before,
               "a pattern without them stays as it is");
        auto equal = blankPatternKit (9);
        equal.pattern.setTrackLengths (std::vector<int> (16, 64), 0);
        const auto was = makePatternKitDump (equal, 0).toBytes();
        Groove e;
        takeTrackLengths (equal, e);
        check (! e.anyTrackLengths() && withTrackLengths (makePatternKitDump (equal, 0), e).toBytes() == was,
               "PER TRACK with equal lengths stays PER TRACK");
        check (! canCarryTrackLengths (blankPatternKit (8)), "an older format has no place for them");

        // M.LEN
        check (Groove::stepFor (12, 0, 0, 128, 16) == 8 && Groove::stepFor (12, 128, 0, 128, 16) == 0
               && Groove::stepFor (12, 128, 0, 127, 16) == 7, "a restart brings a track back to its first step");
        check (Groove::stepFor (0, 0, 5, 99, 16) == 5 && Groove::stepFor (0, 24, 8, 24, 16) == 0,
               "those that follow the pattern, too");
        Groove m;
        m.tracks[1].length = 12;
        check (m.passesUntilAligned (16) == 3, "without one, three passes");
        m.restart = 32;
        check (m.passesUntilAligned (16) == 2, "with one every 32 steps, two");
        m.restart = 24;
        check (m.passesUntilAligned (16) == 3, "every 24 steps, three: the pattern has to end there as well");
        m.restart = 64;
        check (m.passesUntilAligned (16) == 4, "every 64, four: after three it is cut short");
        m.restart = 96;
        check (m.passesUntilAligned (16) == 3, "every 96, three: that is twice round");
        m.tracks[1].length = 7;
        m.restart = 64;
        m.perTrack = true;
        Groove back;
        check (m.passesUntilAligned (16, 5) == 4, "also where the lengths alone would take too long");
        check (Groove::parse (m.serialise(), back) && back.restart == 64 && back.perTrack && ! back.isDefault(),
               "the sidecar keeps both");
    }

    std::cout << "\n" << (checks - failures) << "/" << checks << " passed\n";
    return failures ? 1 : 0;
}
