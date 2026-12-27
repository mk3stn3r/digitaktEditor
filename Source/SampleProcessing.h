/*
    SampleProcessing.h - per-slot envelope, pitch and reverse.

    Ported from Boutique's ADSREnvelope / EnvelopeProcessor and the pitch and
    reverse handling on its SubTrack.

    The structure worth copying is that the **raw buffer is never touched**.
    Processing builds a second buffer from it, so moving a slider re-derives
    from the original rather than compounding the last result - and resetting
    to default costs nothing but a pointer swap back to the raw audio.

    Order matters and matches Boutique: raw -> reverse -> pitch -> envelope.
    Reversing after a pitch shift would reverse a resampled buffer, which is
    the same audio but a different length, and trimming would then land
    somewhere else.

    All of this is plain float maths with no JUCE types, so it is testable
    without an audio device.
*/

#pragma once

#include <cstddef>
#include <vector>

namespace dtk
{

/** Attack/decay/sustain/release plus trimming and fades. */
struct Envelope
{
    double attack { 0.0 };        // seconds
    double decay { 0.0 };
    double sustain { 1.0 };       // 0..1
    double release { 0.0 };

    double startPoint { 0.0 };    // 0..1 of the raw length
    double endPoint { 1.0 };

    double fadeIn { 0.0 };        // seconds, applied on top of the ADSR
    double fadeOut { 0.0 };

    bool isDefault() const;
    static Envelope clamped (Envelope);
};

/** Everything the editor applies to one pool slot. */
struct SlotProcessing
{
    Envelope envelope;
    int pitchSemitones { 0 };     // -24..+24, varispeed
    bool reversed { false };

    bool isDefault() const
        { return envelope.isDefault() && pitchSemitones == 0 && ! reversed; }

    static constexpr int minPitch = -24;
    static constexpr int maxPitch = 24;
};

/** Reverses in place. */
void reverseSamples (std::vector<float>&);

/** Varispeed: +12 semitones is twice the speed and half the length, which is
    what a sampler does when you play a sample higher. Linear interpolation -
    the same reader the playback engine uses, so a rendered file and a live
    hit agree. */
std::vector<float> pitchShift (const std::vector<float>& in, int semitones);

/** Trims to the envelope's start/end, applies the ADSR gain curve, then the
    fades on top. Returns the processed copy; `in` is left alone. */
std::vector<float> applyEnvelope (const std::vector<float>& in,
                                  const Envelope&, double sampleRate);

/** raw -> reverse -> pitch -> envelope, in that order. */
std::vector<float> processSlot (const std::vector<float>& raw,
                                const SlotProcessing&, double sampleRate);

} // namespace dtk
