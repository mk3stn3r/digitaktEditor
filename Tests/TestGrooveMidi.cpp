/*  Tests for rendering the groove into MIDI notes.

    Two things are pinned here. First, that a note lands on the tick that
    matches the sample the audio renderer puts it on - if those two ever drift
    apart, the exported file stops describing the thing you heard. Second,
    that the bytes of the file are a real type-1 MIDI file, which the suite
    checks by parsing them back rather than by trusting the writer.
*/

#include "GrooveMidi.h"
#include "PatternRenderer.h"

#include <algorithm>
#include <utility>
#include <cmath>
#include <iostream>
#include <map>
#include <string>

using namespace dtk;

static int failures = 0, checks = 0;

static void check (bool ok, const std::string& what)
{
    ++checks;
    if (ok) std::cout << "  PASS  " << what << "\n";
    else  { std::cout << "  FAIL  " << what << "\n"; ++failures; }
}

static bool close (double a, double b, double tol = 1e-6)
{
    return std::fabs (a - b) < tol;
}

//== a minimal reader, so the writer is never its own judge ==================

struct ParsedNote { int64_t tick, length; int channel, note, velocity; };

struct ParsedFile
{
    bool ok { false };
    std::string why;
    int format { 0 }, numTracks { 0 }, ppq { 0 };
    double tempo { 0.0 };
    std::vector<std::string> trackNames;
    std::vector<ParsedNote> notes;
};

static uint32_t readBE32 (const std::vector<uint8_t>& b, size_t& p)
{
    uint32_t v = ((uint32_t) b[p] << 24) | ((uint32_t) b[p + 1] << 16)
               | ((uint32_t) b[p + 2] << 8) | (uint32_t) b[p + 3];
    p += 4; return v;
}

static uint16_t readBE16 (const std::vector<uint8_t>& b, size_t& p)
{
    uint16_t v = (uint16_t) (((uint16_t) b[p] << 8) | (uint16_t) b[p + 1]);
    p += 2; return v;
}

static uint32_t readVlq (const std::vector<uint8_t>& b, size_t& p)
{
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i)
    {
        const uint8_t byte = b[p++];
        v = (v << 7) | (uint32_t) (byte & 0x7f);
        if ((byte & 0x80) == 0) break;
    }
    return v;
}

static ParsedFile parseSmf (const std::vector<uint8_t>& b)
{
    ParsedFile f;
    size_t p = 0;

    if (b.size() < 14) { f.why = "too short"; return f; }
    if (! (b[0] == 'M' && b[1] == 'T' && b[2] == 'h' && b[3] == 'd'))
        { f.why = "no MThd"; return f; }

    p = 4;
    const uint32_t headerLen = readBE32 (b, p);
    if (headerLen != 6) { f.why = "header length"; return f; }

    f.format = readBE16 (b, p);
    f.numTracks = readBE16 (b, p);
    f.ppq = readBE16 (b, p);

    // Note-ons waiting for their matching note-off, keyed by channel+note.
    for (int t = 0; t < f.numTracks; ++t)
    {
        if (p + 8 > b.size()) { f.why = "truncated before MTrk"; return f; }
        if (! (b[p] == 'M' && b[p + 1] == 'T' && b[p + 2] == 'r' && b[p + 3] == 'k'))
            { f.why = "no MTrk"; return f; }
        p += 4;

        const uint32_t len = readBE32 (b, p);
        const size_t end = p + len;
        if (end > b.size()) { f.why = "chunk runs past the file"; return f; }

        int64_t tick = 0;
        uint8_t running = 0;
        std::map<int, std::pair<int64_t, int>> open;   // key -> (tick, velocity)

        while (p < end)
        {
            tick += (int64_t) readVlq (b, p);
            if (p >= end) break;

            uint8_t status = b[p];
            if (status & 0x80) { ++p; running = status; }
            else status = running;

            if (status == 0xff)
            {
                const uint8_t meta = b[p++];
                const uint32_t mlen = readVlq (b, p);

                if (meta == 0x03)
                    f.trackNames.push_back (std::string (
                        (const char*) &b[p], (size_t) mlen));

                if (meta == 0x51 && mlen == 3)
                {
                    const uint32_t us = ((uint32_t) b[p] << 16)
                                      | ((uint32_t) b[p + 1] << 8)
                                      | (uint32_t) b[p + 2];
                    if (us > 0) f.tempo = 60000000.0 / (double) us;
                }
                p += mlen;
                continue;
            }

            if (status == 0xf0 || status == 0xf7)
                { const uint32_t n = readVlq (b, p); p += n; continue; }

            const uint8_t high = status & 0xf0;
            const int channel = (status & 0x0f) + 1;

            if (high == 0xc0 || high == 0xd0) { p += 1; continue; }

            const uint8_t d1 = b[p];
            const uint8_t d2 = b[p + 1];
            p += 2;

            const int key = channel * 1000 + d1;

            if (high == 0x90 && d2 > 0)
            {
                open[key] = { tick, (int) d2 };
            }
            else if (high == 0x80 || (high == 0x90 && d2 == 0))
            {
                auto it = open.find (key);
                if (it != open.end())
                {
                    f.notes.push_back ({ it->second.first,
                                         tick - it->second.first,
                                         channel, (int) d1, it->second.second });
                    open.erase (it);
                }
            }
        }

        if (! open.empty()) { f.why = "a note was never released"; return f; }
        p = end;
    }

    f.ok = true;
    return f;
}

//== helpers ==================================================================

static PatternKit makeKit (int lengthSteps = 16, double tempo = 120.0)
{
    auto pk = blankPatternKit (9);
    PatternEditor ed (pk);
    ed.setLength (lengthSteps);
    ed.setTempo (tempo);
    return pk;
}

int main()
{
    using namespace dtk::gmidi;

    std::cout << "\n== micro timing ==\n";
    {
        // The table the instrument itself follows: one unit is 1/384 of a
        // whole note, which is 1/24 of a sixteenth step.
        const auto half = microTimingForSwing (75.0);
        check (half.units == 12, "75 % swing is 12 micro-timing units");
        check (half.asFraction() == "+1/32", "which the device writes as +1/32");
        check (close (half.exactSwing, 75.0), "and it is exact");
        check (close (half.errorPercent, 0.0), "so there is nothing left over");

        const auto one = microTimingForSwing (50.0 + 50.0 / 24.0);
        check (one.units == 1, "the smallest nudge is one unit");
        check (one.asFraction() == "+1/384", "written +1/384");

        const auto straight = microTimingForSwing (50.0);
        check (straight.units == 0 && straight.asFraction() == "0",
               "straight time needs no nudge at all");

        // 54.17 % is on the grid, 55 % is not: the gap between settings is
        // 50/24 of a percent, and the report has to admit the difference.
        const auto onGrid = microTimingForSwing (54.1666667);
        check (onGrid.units == 2 && std::fabs (onGrid.errorPercent) < 0.001,
               "54.17 % lands exactly on the second setting");

        const auto offGrid = microTimingForSwing (55.0);
        check (offGrid.units == 2, "55 % rounds to that same setting");
        check (offGrid.errorPercent > 0.8 && offGrid.errorPercent < 0.84,
               "and reports the 0.83 % it could not express");

        // The nudge stops one unit short of the next step, so swing can never
        // be asked to move a trig onto its neighbour.
        const auto far = microTimingForSwing (100.0);
        check (far.units == maxMicroUnits && far.clamped,
               "an impossible swing clamps to the device's limit and says so");

        // A shift only becomes units once a step has a duration.
        const auto shift = microTimingForShift (31.25, 125.0);
        check (shift.units == 6, "a 31.25 ms shift of a 125 ms step is a quarter of it");
        const auto noStep = microTimingForShift (10.0, 0.0);
        check (noStep.units == 0, "and with no step length it stays at zero");
    }

    std::cout << "\n== note placement ==\n";
    {
        auto pk = makeKit();
        PatternEditor ed (pk);
        ed.setTrig (0, 0, true);
        ed.setTrig (0, 1, true);
        ed.setVelocity (0, 0, 100);
        ed.setVelocity (0, 1, 100);

        Groove g;
        g.swing = 75.0;

        Options o;
        o.ppq = 960;
        o.noteLengthSteps = 0.5;

        const auto r = renderToMidi (pk, g, o);
        check (r.notesWritten == 2, "both trigs are written");
        check (r.events[0].startTick == 0, "the on-beat stays on the beat");

        // A sixteenth is 240 ticks at 960 ppq; 75 % swing is half a step late.
        check (r.events[1].startTick == 360,
               "the off-beat is pushed exactly half a step late");

        // The same instant the audio renderer uses, arrived at independently.
        const double tickSeconds = (double) r.events[1].startTick
                                 / (double) r.ppq * 60.0 / r.tempo;
        check (close (tickSeconds, 0.1875, 1e-9),
               "which is 0.1875 s - the same instant the audio renderer picks");
        check ((int64_t) std::llround (tickSeconds * 48000.0) == 9000,
               "and so the same sample frame, 9000");

        Options straight = o;
        straight.bakeGroove = false;
        const auto plain = renderToMidi (pk, g, straight);
        check (plain.events[1].startTick == 240,
               "with the groove left out the grid is straight again");
    }

    {
        // A per-track shift moves every step of that track, on-beats included.
        auto pk = makeKit();
        PatternEditor ed (pk);
        ed.setTrig (1, 0, true);
        ed.setTrig (1, 4, true);

        Groove g;
        // A quarter of a 125 ms step at 120 BPM. Note that Groove caps a
        // shift at 60 ms, so half a step is not actually reachable here -
        // asking for 62.5 would quietly come back as 60.
        g.tracks[1].timingShiftMs = 31.25;

        Options o;
        const auto r = renderToMidi (pk, g, o);
        check (r.events.size() == 2, "two trigs on the shifted track");
        check (r.events[0].startTick == 60, "the first is pushed a quarter of a step");
        check (r.events[1].startTick == 240 * 4 + 60, "and so is the fifth");

        Groove tooFar;
        tooFar.tracks[1].timingShiftMs = 500.0;
        const auto capped = renderToMidi (pk, tooFar, o);
        check (capped.events[0].startTick == 115,
               "and a shift past the 60 ms cap is held at the cap, not let through");
    }

    std::cout << "\n== channels, lengths, repeats ==\n";
    {
        auto pk = makeKit();
        PatternEditor ed (pk);
        for (int t = 0; t < 3; ++t) ed.setTrig (t, 0, true);

        Groove g;
        Options o;
        const auto r = renderToMidi (pk, g, o);

        check (r.events[0].channel == 1 && r.events[1].channel == 2
               && r.events[2].channel == 3,
               "tracks go out on consecutive channels from the first");

        Options shifted = o;
        shifted.firstTrackChannel = 9;
        const auto r2 = renderToMidi (pk, g, shifted);
        check (r2.events[0].channel == 9 && r2.events[2].channel == 11,
               "and follow the first channel when it is moved");

        Options wrapped = o;
        wrapped.firstTrackChannel = 15;
        const auto r3 = renderToMidi (pk, g, wrapped);
        check (r3.events[0].channel == 15 && r3.events[2].channel == 1,
               "wrapping past 16 comes back to 1 rather than going out of range");
    }

    {
        // A note must not outstay its step: on a monophonic track the next
        // trig would be swallowed when the instrument records this.
        auto pk = makeKit();
        PatternEditor ed (pk);
        ed.setTrig (0, 0, true);
        ed.setTrig (0, 1, true);

        Groove g;
        Options o;
        o.noteLengthSteps = 4.0;            // deliberately far too long

        const auto r = renderToMidi (pk, g, o);
        check (r.events[0].lengthTicks == 239,
               "a note is clipped to just short of the next trig");
        check (r.notesClipped == 1, "and the clipping is reported");
        check (r.events[1].lengthTicks == 960,
               "while the last note keeps the length it was given");
    }

    {
        // Nothing to clip against on another track: the two are independent.
        auto pk = makeKit();
        PatternEditor ed (pk);
        ed.setTrig (0, 0, true);
        ed.setTrig (1, 1, true);

        Groove g;
        Options o;
        o.noteLengthSteps = 4.0;
        const auto r = renderToMidi (pk, g, o);
        check (r.notesClipped == 0, "a trig on another track never clips this one");
    }

    {
        auto pk = makeKit();
        PatternEditor ed (pk);
        ed.setTrig (0, 0, true);

        Groove g;
        Options o;
        o.repetitions = 3;
        const auto r = renderToMidi (pk, g, o);
        check (r.notesWritten == 3, "three repetitions write the trig three times");
        check (r.events[1].startTick == 240 * 16,
               "the second repetition starts one pattern later");
        check (r.totalTicks == 240 * 16 * 3,
               "and the file is three patterns long");

        Options counted = o;
        counted.countInBar = true;
        const auto c = renderToMidi (pk, g, counted);
        check (c.events[0].startTick == 240 * 16,
               "a count-in bar pushes everything back by one bar");
        check (c.totalTicks == 240 * 16 * 4, "and lengthens the file by one");
    }

    std::cout << "\n== probability ==\n";
    {
        auto pk = makeKit();
        PatternEditor ed (pk);
        for (int s = 0; s < 16; ++s) ed.setTrig (0, s, true);

        Groove g;
        for (int s = 0; s < 16; ++s) g.tracks[0].setProbability (s, 0.0);

        Options o;
        o.seed = 12345;
        const auto none = renderToMidi (pk, g, o);
        check (none.notesWritten == 0 && none.notesLostToProbability == 16,
               "trigs that never fire are left out and counted");

        Options keep = o;
        keep.resolveProbability = false;
        const auto all = renderToMidi (pk, g, keep);
        check (all.notesWritten == 16,
               "unless the dice are left unrolled, and then every trig is written");

        for (int s = 0; s < 16; ++s) g.tracks[0].setProbability (s, 0.5);
        const auto a = renderToMidi (pk, g, o);
        const auto b = renderToMidi (pk, g, o);
        check (a.notesWritten == b.notesWritten,
               "a fixed seed writes the same take twice");
    }

    std::cout << "\n== the file itself ==\n";
    {
        auto pk = makeKit();
        PatternEditor ed (pk);
        ed.setTrig (0, 0, true);
        ed.setTrig (0, 1, true);
        ed.setTrig (2, 4, true);
        ed.setNote (2, 4, 67);
        ed.setVelocity (2, 4, 90);

        Groove g;
        g.swing = 75.0;

        Options o;
        const auto r = renderToMidi (pk, g, o);
        const auto bytes = writeSmf (r, "swing test");

        const auto f = parseSmf (bytes);
        check (f.ok, std::string ("the written bytes parse back as MIDI")
                     + (f.ok ? "" : " - " + f.why));
        check (f.format == 1, "it is a type-1 file");
        check (f.ppq == 960, "with the ppq it was asked for");
        check (f.numTracks == 3, "one chunk per used track, plus the tempo map");
        check (close (f.tempo, 120.0, 0.01), "and the pattern's tempo in it");

        check ((int) f.notes.size() == 3, "every note survives the round trip");

        const ParsedNote* swung = nullptr;
        for (const auto& n : f.notes) if (n.tick == 360) swung = &n;
        check (swung != nullptr, "the swung note is at tick 360 in the file too");

        const ParsedNote* locked = nullptr;
        for (const auto& n : f.notes) if (n.note == 67) locked = &n;
        check (locked != nullptr && locked->velocity == 90 && locked->channel == 3,
               "a note lock keeps its pitch, velocity and channel");

        // 2 high bits and a 1-byte tail: a delta of 360 is a real test of the
        // variable-length encoding, which is where naive writers fail.
        check (locked != nullptr && locked->tick == 240 * 4,
               "a delta over 127 ticks is encoded correctly");
    }

    {
        // Long deltas, many tracks: the encoding has to hold up at size.
        auto pk = makeKit (64);
        PatternEditor ed (pk);
        for (int t = 0; t < 8; ++t)
            for (int s = 0; s < 64; s += 7) ed.setTrig (t, s, true);

        Groove g;
        g.swing = 61.5;
        for (int t = 0; t < 8; ++t) g.tracks[(size_t) t].timingShiftMs = t * 3.0;

        Options o;
        o.repetitions = 4;
        const auto r = renderToMidi (pk, g, o);
        const auto f = parseSmf (writeSmf (r, "big"));

        check (f.ok, std::string ("a dense multi-track file parses back")
                     + (f.ok ? "" : " - " + f.why));
        check ((int) f.notes.size() == r.notesWritten,
               "with every one of its notes intact");
        check (f.numTracks == 9, "eight tracks and the tempo map");

        bool ordered = true;
        for (const auto& e : r.events) if (e.startTick < 0) ordered = false;
        check (ordered, "and no note is placed before the start of the file");
    }

    {
        // An empty pattern is a real case: the file must still be valid.
        auto pk = makeKit();
        Groove g;
        Options o;
        const auto r = renderToMidi (pk, g, o);
        const auto f = parseSmf (writeSmf (r, "empty"));
        check (r.notesWritten == 0, "an empty pattern writes no notes");
        check (f.ok && f.numTracks == 1,
               "and still produces a valid file with just the tempo map");
    }

    std::cout << "\n== played out of a port ==\n";
    {
        auto pk = makeKit();
        PatternEditor ed (pk);
        ed.setTrig (0, 0, true);
        ed.setTrig (0, 1, true);

        Groove g;
        g.swing = 75.0;

        Options o;
        o.noteLengthSteps = 0.5;
        const auto r = renderToMidi (pk, g, o);
        const auto msgs = toTimedMessages (r);

        check (msgs.size() == 4, "two notes become two strikes and two releases");
        check (msgs[0].noteOn && close (msgs[0].seconds, 0.0),
               "the first strike is at the start");

        // 360 ticks at 960 ppq and 120 BPM is 0.1875 s.
        const auto* swung = &msgs[0];
        for (const auto& m : msgs) if (m.noteOn && m.seconds > 0.0) { swung = &m; break; }
        check (close (swung->seconds, 0.1875, 1e-9),
               "and the swung strike is at 0.1875 s, as in the file");

        bool ascending = true;
        for (size_t i = 1; i < msgs.size(); ++i)
            if (msgs[i].seconds < msgs[i - 1].seconds) ascending = false;
        check (ascending, "the list is in time order");
    }

    {
        // The ordering that matters: a release landing at the same instant as
        // the next strike must be sent first, or it silences the new note.
        auto pk = makeKit();
        PatternEditor ed (pk);
        ed.setTrig (0, 0, true);
        ed.setTrig (0, 1, true);

        Groove g;
        Options o;
        o.noteLengthSteps = 1.0;          // runs exactly into the next trig

        const auto r = renderToMidi (pk, g, o);
        const auto msgs = toTimedMessages (r);

        // Clipping leaves one tick of daylight, so they are not simultaneous -
        // check the ordering holds anyway, which is what protects the trig.
        int firstStrikeAfterStart = -1, releaseBefore = -1;
        for (int i = 0; i < (int) msgs.size(); ++i)
        {
            if (! msgs[(size_t) i].noteOn && releaseBefore < 0) releaseBefore = i;
            if (msgs[(size_t) i].noteOn && msgs[(size_t) i].seconds > 0.0
                && firstStrikeAfterStart < 0)
                firstStrikeAfterStart = i;
        }
        check (releaseBefore >= 0 && firstStrikeAfterStart > releaseBefore,
               "the first note is released before the second one strikes");

        // And directly: force a tie and confirm the sort still puts off first.
        Result tied;
        tied.ppq = 960; tied.tempo = 120.0;
        tied.events.push_back ({ 0, 1, 60, 100, 0, 240, 0, 0 });
        tied.events.push_back ({ 0, 1, 60, 100, 240, 240, 1, 0 });
        const auto tiedMsgs = toTimedMessages (tied);
        check (tiedMsgs.size() == 4, "a tie produces four messages");
        check (! tiedMsgs[1].noteOn && tiedMsgs[2].noteOn,
               "and at the shared instant the release is sent before the strike");
    }

    std::cout << "\n== tracks with their own length ==\n";
    {
        auto pk = makeKit();
        PatternEditor ed (pk);
        ed.setTrig (0, 0, true);
        ed.setTrig (1, 0, true);
        ed.setNote (1, 0, 64);
        pk.kit.sounds[0].sampleSlot = 5;
        pk.kit.sounds[1].sampleSlot = 5;

        Groove g;
        check (g.passesUntilAligned (16) == 1, "without them every pass is the same");
        g.tracks[1].length = 12;
        check (g.passesUntilAligned (16) == 3, "12 against 16 comes round after 3 passes");

        Options o;
        o.repetitions = 3;
        const auto r = renderToMidi (pk, g, o);
        std::vector<int64_t> steps;
        for (const auto& e : r.events) if (e.track == 1) steps.push_back (e.startTick / 240);
        check (steps == std::vector<int64_t> ({ 0, 12, 24, 36 }), "the MIDI export drifts the same way");
        bool notes = true;
        for (const auto& e : r.events) if (e.track == 1 && e.note != 64) notes = false;
        check (notes, "each repeat keeping the step's own note");

        std::vector<float> click (64, 0.4f);
        RenderOptions ro;
        ro.repetitions = 3;
        const auto wav = renderPattern (pk, g, nullptr,
            [&] (int s) { return s == 5 ? &click : nullptr; }, ro);
        check (wav.trigsPlaced == 7, "and so does the WAV export");

        g.tracks[1].setProbability (0, 0.5);
        g.tracks[1].length = 1;
        o.repetitions = 1;
        o.seed = 7;
        int fired = 0;
        for (const auto& e : renderToMidi (pk, g, o).events) if (e.track == 1) ++fired;
        check (fired > 0 && fired < 16, "chance is rolled afresh each time a short track comes round");

        Groove back;
        check (Groove::parse (g.serialise(), back) && back.tracks[1].length == 1
               && back.tracks[0].length == 0 && ! back.isDefault(), "lengths survive the .groove file");
    }

    std::cout << "\n== it agrees with the audio renderer ==\n";
    {
        // The one that matters: both paths read the same groove, so a note in
        // the file must sit on the sample the render puts the hit on.
        std::vector<float> click (64, 1.0f);
        auto provider = [&click] (int slot) -> const std::vector<float>*
            { return slot == 5 ? &click : nullptr; };

        auto pk = makeKit();
        pk.kit.sounds[0].sampleSlot = 5;
        PatternEditor ed (pk);
        for (int s = 0; s < 16; ++s) { ed.setTrig (0, s, true); ed.setVelocity (0, s, 127); }

        Groove g;
        g.swing = 66.0;
        g.tracks[0].timingShiftMs = 7.0;

        RenderOptions ro;
        ro.sampleRate = 48000.0;
        ro.maxTailSeconds = 0.5;
        const auto audio = renderPattern (pk, g, nullptr, provider, ro);

        Options mo;
        const auto mid = renderToMidi (pk, g, mo);

        // Find each onset in the audio and compare it with the note's tick.
        std::vector<int64_t> onsets;
        bool quiet = true;
        for (size_t i = 0; i < audio.samples.size(); ++i)
        {
            if (quiet && audio.samples[i] > 0.5f) { onsets.push_back ((int64_t) i); quiet = false; }
            else if (! quiet && audio.samples[i] <= 0.5f) quiet = true;
        }

        check (onsets.size() == mid.events.size(),
               "the render and the file hold the same number of hits");

        int64_t worst = 0;
        const size_t n = std::min (onsets.size(), mid.events.size());
        for (size_t i = 0; i < n; ++i)
        {
            const double secs = (double) mid.events[i].startTick
                              / (double) mid.ppq * 60.0 / mid.tempo;
            const int64_t frame = (int64_t) std::llround (secs * 48000.0);
            worst = std::max<int64_t> (worst, std::llabs (frame - onsets[i]));
        }

        // A MIDI file is a grid of ticks, and at 960 ppq and 120 BPM one tick
        // is 0.52 ms - about 25 samples. A shift given in milliseconds lands
        // on the nearest tick, so the two can differ by up to half of one.
        // What must not happen is drift: the error has to stay bounded by that
        // half tick however far into the pattern a hit falls.
        const double tickFrames = 60.0 / mid.tempo / (double) mid.ppq * 48000.0;
        check (worst <= (int64_t) std::ceil (tickFrames / 2.0) + 1,
               "every hit agrees to within half a MIDI tick");
        check (worst > 0, "and that rounding really is present, not assumed away");

        // The grid the file is written on is far finer than the one the
        // instrument can store, so nothing is lost on the way in.
        const double deviceUnitFrames = tickFrames * 10.0;   // 1/384 note = 10 ticks
        check (deviceUnitFrames > tickFrames * 4.0,
               "the file's grid is finer than the device's own nudge grid");
    }

    std::cout << "\n" << (checks - failures) << "/" << checks << " passed\n";
    return failures ? 1 : 0;
}
