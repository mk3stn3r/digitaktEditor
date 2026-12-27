/*
    PatternRenderer.h - render a pattern to audio offline.

    Ported from Boutique's PatternExporter. Two of its decisions are the whole
    reason the output matches what you heard:

      * **Shared maths.** Hit positions come from the same `Groove::delayFor`
        the live engine uses, so a rendered file does not drift against the
        grid.

      * **One roll per render.** Probability is decided up front into a
        `ProbabilityRolls` and every part of the render reads that same table.
        Rolling again inside the loop would let a trig fire while the decision
        made for it says otherwise. A render is one take, like a recording of
        a live pass - and a fixed seed reproduces it exactly.

    Positions are rounded rather than truncated: truncation biases every event
    early and the error accumulates into audible drift against a DAW grid.

    No JUCE here - it returns samples, and the caller writes the file.
*/

#pragma once

#include <cstdint>
#include <functional>
#include <vector>

#include "DigitaktCore.h"
#include "Groove.h"
#include "PhraseLanes.h"

namespace dtk
{

struct RenderOptions
{
    enum class Mode
    {
        tail,   ///< let the audio ring out past the end
        loop    ///< fold the tail back over the start, so it loops seamlessly
    };

    double sampleRate { 48000.0 };
    int repetitions { 1 };
    Mode mode { Mode::tail };
    /** 0 asks for a fresh roll; anything else reproduces that take. */
    uint64_t seed { 0 };
    /** Hard ceiling on the ring-out, so one long sample cannot produce a
        ten-minute file. */
    double maxTailSeconds { 10.0 };
    float gain { 1.0f };
};

struct RenderResult
{
    std::vector<float> samples;      // mono
    double sampleRate { 48000.0 };
    int trigsPlaced { 0 };
    int trigsLostToProbability { 0 };
    int phraseHits { 0 };

    /** The loudest sample before any limiting, so the caller can say what it
        found. 1.2 here means the mix was 20 % over full scale. */
    float peakBeforeLimit { 0.0f };
    /** What the render had to be scaled by to fit. 1.0 means it fitted. */
    float limiterGain { 1.0f };
    bool wasLimited() const { return limiterGain < 1.0f; }

    double seconds() const
        { return sampleRate > 0.0 ? (double) samples.size() / sampleRate : 0.0; }
};

/** Returns the audio for a pool slot, or nullptr when the slot is empty. */
using SlotProvider = std::function<const std::vector<float>*(int slot)>;

/** Renders the pattern, its groove and any phrase lanes into one mono buffer. */
RenderResult renderPattern (const PatternKit&, const Groove&,
                            const phrase::Section*, const SlotProvider&,
                            const RenderOptions&);

} // namespace dtk
