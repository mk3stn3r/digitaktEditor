#include "GrooveMidi.h"

#include <cstdlib>
#include <algorithm>
#include <cmath>

namespace dtk::gmidi
{

namespace
{
    /** Greatest common divisor, so a nudge is shown the way the instrument
        shows it: 12/384 appears as 1/32, not as 12/384. */
    int gcdOf (int a, int b)
    {
        a = std::abs (a); b = std::abs (b);
        while (b != 0) { const int t = a % b; a = b; b = t; }
        return a == 0 ? 1 : a;
    }

    constexpr int microDenominator = 384;   // of a whole note

    /** One quarter note holds 96 micro-timing units, so a tick count per unit
        is exact whenever ppq is a multiple of 96. */
    double ticksPerMicroUnit (int ppq) { return (double) ppq / 96.0; }
}

std::string MicroTiming::asFraction() const
{
    if (units == 0) return "0";

    const int d = gcdOf (units, microDenominator);
    const int n = std::abs (units) / d;
    const int den = microDenominator / d;

    std::string out = units < 0 ? "-" : "+";
    out += std::to_string (n);
    out += "/";
    out += std::to_string (den);
    return out;
}

MicroTiming microTimingForSwing (double swingPercent)
{
    MicroTiming m;

    // Swing is "how far into the gap the off-beat sits": 50 % is halfway
    // between, meaning no delay, and 75 % puts it a full half-step late.
    const double stepFraction = (swingPercent - Groove::straightSwing)
                              / Groove::straightSwing;

    const double wanted = stepFraction * (double) microUnitsPerStep;
    long rounded = std::lround (wanted);

    if (rounded > maxMicroUnits)  { rounded = maxMicroUnits;  m.clamped = true; }
    if (rounded < -maxMicroUnits) { rounded = -maxMicroUnits; m.clamped = true; }

    m.units = (int) rounded;
    m.exactSwing = Groove::straightSwing
                 + (double) m.units / (double) microUnitsPerStep
                   * Groove::straightSwing;
    m.errorPercent = swingPercent - m.exactSwing;
    return m;
}

MicroTiming microTimingForShift (double shiftMs, double stepMs)
{
    MicroTiming m;
    if (stepMs <= 0.0) return m;

    const double wanted = shiftMs / stepMs * (double) microUnitsPerStep;
    long rounded = std::lround (wanted);

    if (rounded > maxMicroUnits)  { rounded = maxMicroUnits;  m.clamped = true; }
    if (rounded < -maxMicroUnits) { rounded = -maxMicroUnits; m.clamped = true; }

    m.units = (int) rounded;

    // Expressed as the swing that would place an off-beat in the same spot,
    // so the two readings in the report are in the same currency.
    m.exactSwing = Groove::straightSwing
                 + (double) m.units / (double) microUnitsPerStep
                   * Groove::straightSwing;
    m.errorPercent = (shiftMs / stepMs * (double) microUnitsPerStep
                      - (double) m.units)
                   / (double) microUnitsPerStep * Groove::straightSwing;
    return m;
}

double Result::seconds() const
{
    if (ppq <= 0 || tempo <= 0.0) return 0.0;
    return (double) totalTicks / (double) ppq * 60.0 / tempo;
}

Result renderToMidi (const PatternKit& pk, const Groove& groove,
                     const Options& options)
{
    Result result;

    result.ppq = options.ppq > 0 ? options.ppq : 960;
    result.tempo = std::max (30.0, pk.pattern.tempo());
    result.patternSteps = std::max (1, pk.totalLength());

    const int reps = std::max (1, options.repetitions);
    const int ppq = result.ppq;

    // A sixteenth step, in ticks. Exact for any sane ppq.
    const int64_t stepTicks = (int64_t) ppq / 4;
    const double stepSeconds = 60.0 / result.tempo / 4.0;
    const double stepMs = stepSeconds * 1000.0;

    const int64_t patternTicks = stepTicks * (int64_t) result.patternSteps;
    const int64_t countIn = options.countInBar ? stepTicks * 16 : 0;

    const int stepsAvailable = pk.pattern.tracks.empty() ? 0 : pk.totalSteps();

    const int numTracks = (int) pk.pattern.tracks.size();

    result.patternSwing = microTimingForSwing (
        options.bakeGroove ? groove.swing : Groove::straightSwing);

    for (int t = 0; t < numTracks && t < Groove::maxTracks; ++t)
        if (groove.tracks[(size_t) t].swingOverride.has_value())
            result.anyTrackOverridesSwing = true;

    for (int rep = 0; rep < reps; ++rep)
    {
        // The same per-repetition roll the audio renderer uses, so a file and
        // a render made with one seed describe the same take.
        const uint64_t repSeed = options.seed != 0
            ? options.seed + (uint64_t) rep * (uint64_t) 0x9E3779B9 : 0;
        const ProbabilityRolls rolls (groove, Groove::maxTracks,
                                      Groove::maxSteps, repSeed,
                                      (int64_t) rep * result.patternSteps);

        const int64_t repOffset = countIn + (int64_t) rep * patternTicks;

        for (int t = 0; t < numTracks; ++t)
        {
            const bool audio = pk.isAudioTrack (t);
            if (audio && ! options.includeAudioTracks) continue;
            if (! audio && ! options.includeMidiTracks) continue;

            const auto& track = pk.pattern.tracks[(size_t) t];

            for (int step = 0; step < result.patternSteps
                               && step < stepsAvailable; ++step)
            {
                const int own = Groove::stepFor (groove, t, step,
                                                  (int64_t) rep * result.patternSteps + step,
                                                  result.patternSteps);
                if (own >= stepsAvailable || ! pk.trigAt (t, own)) continue;

                if (options.resolveProbability && ! rolls.fires (t, step))
                {
                    ++result.notesLostToProbability;
                    continue;
                }

                double delaySeconds = 0.0;
                if (options.bakeGroove)
                    delaySeconds = Groove::delayFor (
                        Groove::effectiveSwing (groove, t),
                        t < Groove::maxTracks
                            ? groove.tracks[(size_t) t].timingShiftMs : 0.0,
                        step, stepSeconds);

                // Seconds to ticks through the tempo, not through the step
                // count: a shift in milliseconds is not a whole step.
                const int64_t delayTicks = (int64_t) std::llround (
                    delaySeconds / stepSeconds * (double) stepTicks);

                NoteEvent e;
                e.track = t;
                e.channel = ((options.firstTrackChannel - 1 + t) % 16) + 1;
                e.note = pk.lockAt (t, "note", own).value_or (track.defaultNote());
                e.velocity = pk.lockAt (t, "velocity", own)
                                  .value_or (track.defaultVelocity());
                e.startTick = repOffset + (int64_t) step * stepTicks + delayTicks;
                e.step = own;
                e.repetition = rep;

                const auto lengthLock = pk.lockAt (t, "length", own);
                const double lengthSteps = lengthLock.has_value() && *lengthLock > 0
                    ? (double) *lengthLock
                    : std::max (0.01, options.noteLengthSteps);
                e.lengthTicks = std::max<int64_t> (
                    1, (int64_t) std::llround (lengthSteps * (double) stepTicks));

                e.note = std::clamp (e.note, 0, 127);
                e.velocity = std::clamp (e.velocity, 1, 127);

                result.events.push_back (e);
            }
        }
    }

    std::sort (result.events.begin(), result.events.end(),
               [] (const NoteEvent& a, const NoteEvent& b)
               {
                   if (a.startTick != b.startTick) return a.startTick < b.startTick;
                   return a.track < b.track;
               });

    // Clip each note to the gap before the next one on its own track. An
    // audio track is monophonic, and a note that runs past its neighbour can
    // swallow the trig after it when the instrument records this.
    for (size_t i = 0; i < result.events.size(); ++i)
    {
        auto& e = result.events[i];

        for (size_t j = i + 1; j < result.events.size(); ++j)
        {
            if (result.events[j].track != e.track) continue;

            const int64_t gap = result.events[j].startTick - e.startTick - 1;
            if (gap >= 1 && e.lengthTicks > gap)
            {
                e.lengthTicks = gap;
                ++result.notesClipped;
            }
            break;
        }
    }

    result.notesWritten = (int) result.events.size();

    int64_t end = countIn + (int64_t) reps * patternTicks;
    for (const auto& e : result.events)
        end = std::max (end, e.startTick + e.lengthTicks);
    result.totalTicks = end;

    (void) stepMs;
    (void) ticksPerMicroUnit;
    return result;
}

std::vector<TimedMessage> toTimedMessages (const Result& result)
{
    std::vector<TimedMessage> out;

    const double ticksPerSecond = (double) result.ppq * result.tempo / 60.0;
    if (ticksPerSecond <= 0.0) return out;

    out.reserve (result.events.size() * 2);

    for (const auto& e : result.events)
    {
        out.push_back ({ (double) e.startTick / ticksPerSecond, true,
                         e.channel, e.note, e.velocity });
        out.push_back ({ (double) (e.startTick + e.lengthTicks) / ticksPerSecond,
                         false, e.channel, e.note, 0 });
    }

    // At one instant the release has to come first. If a note-on for the same
    // pitch is sent before the previous note-off, the off silences the note
    // that just started and the trig is lost - on a monophonic track that is
    // the difference between a groove and a gap.
    std::stable_sort (out.begin(), out.end(),
                      [] (const TimedMessage& a, const TimedMessage& b)
                      {
                          if (a.seconds < b.seconds) return true;
                          if (b.seconds < a.seconds) return false;
                          return (! a.noteOn) && b.noteOn;
                      });

    return out;
}

//== the file =================================================================

namespace
{
    void pushBE32 (std::vector<uint8_t>& out, uint32_t v)
    {
        out.push_back ((uint8_t) (v >> 24));
        out.push_back ((uint8_t) (v >> 16));
        out.push_back ((uint8_t) (v >> 8));
        out.push_back ((uint8_t) v);
    }

    void pushBE16 (std::vector<uint8_t>& out, uint16_t v)
    {
        out.push_back ((uint8_t) (v >> 8));
        out.push_back ((uint8_t) v);
    }

    /** MIDI's variable-length quantity: seven bits per byte, high bit set on
        every byte but the last. */
    void pushVlq (std::vector<uint8_t>& out, uint32_t value)
    {
        uint8_t buffer[5];
        int count = 0;

        buffer[count++] = (uint8_t) (value & 0x7f);
        value >>= 7;
        while (value > 0)
        {
            buffer[count++] = (uint8_t) ((value & 0x7f) | 0x80);
            value >>= 7;
        }

        while (count > 0) out.push_back (buffer[--count]);
    }

    void pushText (std::vector<uint8_t>& out, uint8_t metaType,
                   const std::string& text)
    {
        pushVlq (out, 0);
        out.push_back (0xff);
        out.push_back (metaType);
        pushVlq (out, (uint32_t) text.size());
        out.insert (out.end(), text.begin(), text.end());
    }

    void closeTrack (std::vector<uint8_t>& out)
    {
        pushVlq (out, 0);
        out.push_back (0xff);
        out.push_back (0x2f);
        out.push_back (0x00);
    }

    /** Wraps a finished body in its MTrk chunk. */
    void appendChunk (std::vector<uint8_t>& file, const std::vector<uint8_t>& body)
    {
        file.push_back ('M'); file.push_back ('T');
        file.push_back ('r'); file.push_back ('k');
        pushBE32 (file, (uint32_t) body.size());
        file.insert (file.end(), body.begin(), body.end());
    }

    struct RawEvent
    {
        int64_t tick;
        int     order;          // note-off before note-on at the same tick
        uint8_t status, data1, data2;
    };
}

std::vector<uint8_t> writeSmf (const Result& result, const std::string& name)
{
    // One chunk per track that actually has notes, plus the tempo map. A file
    // full of empty tracks is harder to work with, not more complete.
    std::vector<int> tracksUsed;
    for (const auto& e : result.events)
        if (std::find (tracksUsed.begin(), tracksUsed.end(), e.track)
            == tracksUsed.end())
            tracksUsed.push_back (e.track);
    std::sort (tracksUsed.begin(), tracksUsed.end());

    std::vector<uint8_t> file;
    file.push_back ('M'); file.push_back ('T');
    file.push_back ('h'); file.push_back ('d');
    pushBE32 (file, 6);
    pushBE16 (file, 1);                                     // type 1
    pushBE16 (file, (uint16_t) (tracksUsed.size() + 1));
    pushBE16 (file, (uint16_t) std::max (1, result.ppq));

    // --- track 0: tempo and metre ------------------------------------------
    {
        std::vector<uint8_t> body;
        pushText (body, 0x03, name.empty() ? std::string ("Digitakt pattern") : name);

        const double tempo = result.tempo > 0.0 ? result.tempo : 120.0;
        const uint32_t usPerQuarter = (uint32_t) std::llround (60000000.0 / tempo);
        pushVlq (body, 0);
        body.push_back (0xff); body.push_back (0x51); body.push_back (0x03);
        body.push_back ((uint8_t) (usPerQuarter >> 16));
        body.push_back ((uint8_t) (usPerQuarter >> 8));
        body.push_back ((uint8_t) usPerQuarter);

        pushVlq (body, 0);
        body.push_back (0xff); body.push_back (0x58); body.push_back (0x04);
        body.push_back (4);      // 4/4
        body.push_back (2);      // denominator as a power of two
        body.push_back (24);     // clocks per metronome click
        body.push_back (8);      // 32nds per quarter

        closeTrack (body);
        appendChunk (file, body);
    }

    // --- one chunk per track ------------------------------------------------
    for (int t : tracksUsed)
    {
        std::vector<RawEvent> raw;
        int channel = 1;

        for (const auto& e : result.events)
        {
            if (e.track != t) continue;
            channel = e.channel;

            const uint8_t ch = (uint8_t) ((e.channel - 1) & 0x0f);
            raw.push_back ({ e.startTick, 1, (uint8_t) (0x90 | ch),
                             (uint8_t) e.note, (uint8_t) e.velocity });
            raw.push_back ({ e.startTick + e.lengthTicks, 0, (uint8_t) (0x80 | ch),
                             (uint8_t) e.note, 0 });
        }

        std::stable_sort (raw.begin(), raw.end(),
                          [] (const RawEvent& a, const RawEvent& b)
                          {
                              if (a.tick != b.tick) return a.tick < b.tick;
                              return a.order < b.order;
                          });

        std::vector<uint8_t> body;
        const bool audio = t < 8;
        pushText (body, 0x03,
                  (audio ? std::string ("T") : std::string ("M"))
                  + std::to_string (audio ? t + 1 : t - 7)
                  + "  ch " + std::to_string (channel));

        int64_t last = 0;
        for (const auto& r : raw)
        {
            pushVlq (body, (uint32_t) std::max<int64_t> (0, r.tick - last));
            body.push_back (r.status);
            body.push_back (r.data1);
            body.push_back (r.data2);
            last = r.tick;
        }

        closeTrack (body);
        appendChunk (file, body);
    }

    return file;
}

} // namespace dtk::gmidi
