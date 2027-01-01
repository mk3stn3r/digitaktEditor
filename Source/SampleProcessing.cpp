#include "SampleProcessing.h"

#include <algorithm>
#include <cmath>
#include <functional>

namespace dtk
{

namespace
{
    /** Exactly equal, on purpose: is it still the untouched default? */
    bool same (double a, double b) { return std::equal_to<double>() (a, b); }
    double clamp01 (double v) { return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v); }
    double clampPos (double v, double hi) { return v < 0.0 ? 0.0 : (v > hi ? hi : v); }
}

//==============================================================================
bool Envelope::isDefault() const
{
    return same (attack, 0.0) && same (decay, 0.0) && same (sustain, 1.0) && same (release, 0.0)
        && same (startPoint, 0.0) && same (endPoint, 1.0)
        && same (fadeIn, 0.0) && same (fadeOut, 0.0);
}

Envelope Envelope::clamped (Envelope e)
{
    e.attack  = clampPos (e.attack, 2.0);
    e.decay   = clampPos (e.decay, 2.0);
    e.sustain = clamp01 (e.sustain);
    e.release = clampPos (e.release, 5.0);
    e.fadeIn  = clampPos (e.fadeIn, 2.0);
    e.fadeOut = clampPos (e.fadeOut, 2.0);

    e.startPoint = clamp01 (e.startPoint);
    e.endPoint   = clamp01 (e.endPoint);
    if (e.endPoint < e.startPoint) std::swap (e.startPoint, e.endPoint);
    return e;
}

//==============================================================================
void reverseSamples (std::vector<float>& s)
{
    std::reverse (s.begin(), s.end());
}

std::vector<float> pitchShift (const std::vector<float>& in, int semitones)
{
    if (in.empty() || semitones == 0) return in;

    semitones = std::max (SlotProcessing::minPitch,
                          std::min (SlotProcessing::maxPitch, semitones));

    // Up in pitch means reading faster, so fewer output frames.
    const double ratio = std::pow (2.0, (double) semitones / 12.0);
    const size_t outLength = (size_t) std::floor ((double) in.size() / ratio);
    if (outLength < 2) return in;

    std::vector<float> out (outLength, 0.0f);
    const double lastIndex = (double) in.size() - 1.0;

    for (size_t i = 0; i < outLength; ++i)
    {
        const double pos = std::min ((double) i * ratio, lastIndex);
        const size_t i0 = (size_t) pos;
        const size_t i1 = std::min (i0 + 1, in.size() - 1);
        const float frac = (float) (pos - (double) i0);
        out[i] = in[i0] + frac * (in[i1] - in[i0]);
    }
    return out;
}

//==============================================================================
std::vector<float> applyEnvelope (const std::vector<float>& in,
                                  const Envelope& rawEnv, double sampleRate)
{
    if (in.empty()) return in;
    if (sampleRate <= 0.0) sampleRate = 48000.0;

    const Envelope env = Envelope::clamped (rawEnv);

    // --- trim ---------------------------------------------------------------
    const auto total = (double) in.size();
    size_t startFrame = (size_t) (total * env.startPoint);
    size_t endFrame   = (size_t) (total * env.endPoint);
    startFrame = std::min (startFrame, in.size());
    endFrame   = std::min (endFrame, in.size());

    if (endFrame <= startFrame) return in;      // a degenerate trim is ignored

    std::vector<float> out (in.begin() + (long) startFrame,
                            in.begin() + (long) endFrame);
    const size_t length = out.size();

    // --- ADSR ---------------------------------------------------------------
    if (! (same (env.attack, 0.0) && same (env.decay, 0.0)
           && same (env.sustain, 1.0) && same (env.release, 0.0)))
    {
        const size_t attackFrames  = (size_t) (env.attack * sampleRate);
        const size_t decayFrames   = (size_t) (env.decay * sampleRate);
        const size_t releaseFrames = (size_t) (env.release * sampleRate);

        const size_t sustainStart = std::min (attackFrames + decayFrames, length);
        const size_t releaseStart = std::max (sustainStart,
                                              length > releaseFrames
                                                  ? length - releaseFrames : 0u);
        const float sustain = (float) env.sustain;

        for (size_t i = 0; i < length; ++i)
        {
            float gain;
            if (i < attackFrames)
            {
                gain = (float) i / (float) std::max<size_t> (1, attackFrames);
            }
            else if (i < sustainStart)
            {
                const float pos = (float) (i - attackFrames)
                                / (float) std::max<size_t> (1, decayFrames);
                gain = 1.0f - (1.0f - sustain) * pos;
            }
            else if (i < releaseStart)
            {
                gain = sustain;
            }
            else
            {
                const float pos = (float) (i - releaseStart)
                                / (float) std::max<size_t> (1, length - releaseStart);
                gain = sustain * (1.0f - pos);
            }
            out[i] *= gain;
        }
    }

    // --- fades, on top of whatever the ADSR did -----------------------------
    const size_t fadeInFrames = std::min ((size_t) (env.fadeIn * sampleRate), length);
    for (size_t i = 0; i < fadeInFrames; ++i)
        out[i] *= (float) i / (float) std::max<size_t> (1, fadeInFrames);

    const size_t fadeOutFrames = std::min ((size_t) (env.fadeOut * sampleRate), length);
    for (size_t i = 0; i < fadeOutFrames; ++i)
    {
        const size_t index = length - fadeOutFrames + i;
        out[index] *= 1.0f - (float) i / (float) std::max<size_t> (1, fadeOutFrames);
    }

    return out;
}

//==============================================================================
std::vector<float> processSlot (const std::vector<float>& raw,
                                const SlotProcessing& p, double sampleRate)
{
    if (raw.empty() || p.isDefault()) return raw;

    std::vector<float> work = raw;

    if (p.reversed) reverseSamples (work);
    if (p.pitchSemitones != 0) work = pitchShift (work, p.pitchSemitones);
    if (! p.envelope.isDefault()) work = applyEnvelope (work, p.envelope, sampleRate);

    return work;
}

} // namespace dtk
