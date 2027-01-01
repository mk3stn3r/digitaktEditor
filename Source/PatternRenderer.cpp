#include "PatternRenderer.h"

#include <cstdlib>
#include <algorithm>
#include <cmath>

namespace dtk
{

namespace
{
    /** Mixes `src` into `dst` at `position`, interpolating at `increment`.

        Reads the source the same way the live engine's voice does, so a
        rendered hit and a played one are the same audio. */
    void mixVoice (std::vector<float>& dst, int64_t position,
                   const std::vector<float>& src, double increment,
                   float gain, int64_t maxFrames)
    {
        if (src.size() < 2 || position < 0) return;

        const double lastIndex = (double) src.size() - 1.0;
        double pos = 0.0;
        int64_t written = 0;

        while (pos < lastIndex && written < maxFrames)
        {
            const auto out = position + written;
            if (out >= (int64_t) dst.size()) break;

            const auto i0 = (size_t) pos;
            const auto i1 = std::min (i0 + 1, src.size() - 1);
            const float frac = (float) (pos - (double) i0);

            dst[(size_t) out] += (src[i0] + frac * (src[i1] - src[i0])) * gain;

            pos += increment;
            ++written;
        }
    }
}

namespace
{
    /** Scales the whole render down if the mix went past full scale.

        A file that clips is destroyed quietly: the writer clamps, the user
        hears the damage only after it is on the instrument. Scaling the take
        as a whole keeps every balance inside it intact - a limiter per voice
        would not - and the caller reports what it had to do, because a level
        change the user did not ask for has to be visible.

        The 0.995 leaves a hair of headroom so that rounding in the file
        writer cannot push a sample back onto the rail. */
    void fitToFullScale (std::vector<float>& samples, RenderResult& result)
    {
        float peak = 0.0f;
        for (float s : samples) peak = std::max (peak, std::abs (s));

        result.peakBeforeLimit = peak;

        if (peak <= 1.0f || peak <= 0.0f) return;

        const float gain = 0.995f / peak;
        for (auto& s : samples) s *= gain;
        result.limiterGain = gain;
    }
}

RenderResult renderPattern (const PatternKit& pk, const Groove& groove,
                            const phrase::Section* phraseSection,
                            const SlotProvider& slots,
                            const RenderOptions& options)
{
    RenderResult result;
    result.sampleRate = options.sampleRate > 0.0 ? options.sampleRate : 48000.0;

    const double sr = result.sampleRate;
    const double tempo = std::max (30.0, pk.pattern.tempo());
    const int patternSteps = std::max (1, pk.totalLength());
    const int reps = std::max (1, options.repetitions);

    // Sixteenths, as the grid is.
    const double stepSeconds = 60.0 / tempo / 4.0;
    const double patternSeconds = stepSeconds * (double) patternSteps;

    const bool hasPhrase = phraseSection != nullptr && phraseSection->anyLoaded();
    const double phraseSeconds = hasPhrase
        ? phraseSection->totalBeats() * 60.0 / tempo : 0.0;

    // The body is the longer of pattern and phrase, repeated as asked.
    const double bodySeconds = std::max (patternSeconds, phraseSeconds)
                             * (double) reps;

    const int64_t bodyFrames = (int64_t) std::llround (bodySeconds * sr);
    const int64_t tailFrames = (int64_t) std::llround (
        std::max (0.0, options.maxTailSeconds) * sr);

    // Render into body+tail, then decide what to do with the tail.
    std::vector<float> buffer ((size_t) (bodyFrames + tailFrames), 0.0f);

    const int numAudioTracks = 8;
    const int stepsAvailable = pk.pattern.tracks.empty() ? 0 : pk.totalSteps();

    int64_t latestEventEnd = 0;

    // --- the pattern --------------------------------------------------------
    for (int rep = 0; rep < reps; ++rep)
    {
        // A fresh roll per repetition, exactly as a live pass would do, but
        // fixed for this render so every reader agrees.
        const uint64_t repSeed = options.seed != 0
            ? options.seed + (uint64_t) rep * (uint64_t) 0x9E3779B9 : 0;
        const ProbabilityRolls rolls (groove, Groove::maxTracks,
                                      Groove::maxSteps, repSeed,
                                      (int64_t) rep * patternSteps);

        const double repOffset = (double) rep * std::max (patternSeconds, phraseSeconds);

        for (int step = 0; step < patternSteps && step < stepsAvailable; ++step)
        {
            for (int t = 0; t < numAudioTracks; ++t)
            {
                if (t >= (int) pk.pattern.tracks.size()) break;

                const auto& track = pk.pattern.tracks[(size_t) t];
                const int own = Groove::stepFor (groove, t, step,
                                                  (int64_t) rep * patternSteps + step, patternSteps);
                if (own >= stepsAvailable || ! pk.trigAt (t, own)) continue;

                if (! rolls.fires (t, step))
                {
                    ++result.trigsLostToProbability;
                    continue;
                }

                const int trackSlot = (t < (int) pk.kit.sounds.size() && pk.isAudioTrack (t))
                    ? pk.kit.sounds[(size_t) t].sampleSlot : 0;
                const int slot = pk.sampleLockAt (t, own).value_or (trackSlot);
                if (slot <= 0) continue;

                const auto* audio = slots (slot);
                if (audio == nullptr || audio->size() < 2) continue;

                // The same delay the live engine applies.
                const double delay = Groove::delayFor (
                    Groove::effectiveSwing (groove, t),
                    groove.tracks[(size_t) t].timingShiftMs,
                    step, stepSeconds);

                const double at = repOffset + (double) step * stepSeconds + delay;
                const int64_t frame = (int64_t) std::llround (at * sr);

                const int note = pk.lockAt (t, "note", own).value_or (track.defaultNote());
                const int vel  = pk.lockAt (t, "velocity", own)
                                      .value_or (track.defaultVelocity());
                const auto lengthLock = pk.lockAt (t, "length", own);

                const double increment = std::pow (2.0, (double) (note - 60) / 12.0);
                const float gain = options.gain
                                 * std::min (1.0f, std::max (0.0f, (float) vel / 127.0f));

                int64_t maxFrames = (int64_t) buffer.size();
                if (lengthLock.has_value() && *lengthLock > 0)
                    maxFrames = (int64_t) std::llround (
                        (double) *lengthLock * stepSeconds * sr);

                mixVoice (buffer, frame, *audio, increment, gain, maxFrames);

                const auto played = std::min<int64_t> (
                    maxFrames, (int64_t) std::llround ((double) audio->size() / increment));
                latestEventEnd = std::max (latestEventEnd, frame + played);
                ++result.trigsPlaced;
            }
        }
    }

    // --- phrase lanes -------------------------------------------------------
    if (hasPhrase)
    {
        std::vector<int> loopFrames;
        loopFrames.reserve (phraseSection->lanes.size());
        for (const auto& lane : phraseSection->lanes)
        {
            const auto* audio = lane.slot > 0 ? slots (lane.slot) : nullptr;
            loopFrames.push_back (audio != nullptr ? (int) audio->size() : 0);
        }

        const auto hits = phrase::playbackHits (*phraseSection, loopFrames, tempo, sr);
        const bool anySolo = phraseSection->anySoloed();

        for (int rep = 0; rep < reps; ++rep)
        {
            const double repOffset = (double) rep
                                   * std::max (patternSeconds, phraseSeconds);

            for (size_t laneIndex = 0; laneIndex < hits.size(); ++laneIndex)
            {
                const auto& lane = phraseSection->lanes[laneIndex];
                const bool audible = anySolo ? (lane.soloed && ! lane.muted)
                                             : ! lane.muted;
                if (! audible || lane.slot <= 0) continue;

                const auto* audio = slots (lane.slot);
                if (audio == nullptr || audio->size() < 2) continue;

                for (const auto& h : hits[laneIndex])
                {
                    if (h.playFrames <= 0) continue;
                    if (h.sourceStart >= (int) audio->size()) continue;

                    const int64_t frame = (int64_t) std::llround (repOffset * sr)
                                        + phrase::hitFrame (h.beat, tempo, sr);

                    // The slice is a window into the loop; copy it straight,
                    // at its own tempo (nothing is stretched).
                    const size_t from = (size_t) h.sourceStart;
                    const size_t to = std::min (audio->size(),
                                                from + (size_t) h.playFrames);
                    if (to <= from) continue;

                    const std::vector<float> slice (audio->begin() + (long) from,
                                                    audio->begin() + (long) to);
                    mixVoice (buffer, frame, slice, 1.0, options.gain * lane.volume,
                              (int64_t) slice.size());

                    latestEventEnd = std::max (latestEventEnd,
                                               frame + (int64_t) slice.size());
                    ++result.phraseHits;
                }
            }
        }
    }

    // --- trim, or fold the tail back for a seamless loop --------------------
    const int64_t end = std::min ((int64_t) buffer.size(),
                                  std::max (bodyFrames, latestEventEnd));

    if (options.mode == RenderOptions::Mode::tail)
    {
        buffer.resize ((size_t) std::max<int64_t> (0, end));
        fitToFullScale (buffer, result);
        result.samples = std::move (buffer);
        return result;
    }

    // Loop: everything past the body is wrapped onto the start. A tail longer
    // than the body folds repeatedly rather than running off the end.
    std::vector<float> looped (buffer.begin(),
                               buffer.begin() + (long) std::min<int64_t> (
                                   bodyFrames, (int64_t) buffer.size()));

    if (! looped.empty())
    {
        for (int64_t i = bodyFrames; i < end; ++i)
        {
            const auto target = (size_t) ((i - bodyFrames) % (int64_t) looped.size());
            looped[target] += buffer[(size_t) i];
        }
    }

    // The fold can push the start over full scale even when nothing did
    // before it, so this comes after the wrap, not before.
    fitToFullScale (looped, result);
    result.samples = std::move (looped);
    return result;
}

} // namespace dtk
