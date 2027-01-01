/*
    EmulatorSend.h - a pattern for the emulated Digitakt, with its samples.

    A real one gets the two on different ways, and the samples have to be put
    into the project's slots by hand. Into this one they go together.
*/

#pragma once

#include "DigitaktCore.h"
#include "Digiemu/EmulatedDigitakt.h"
#include "SamplePool.h"

namespace emulatorSend
{
    /** "A01" to "H16". */
    juce::String slotName (int index);

    /** The slots a pattern plays: the tracks' own and those locked to steps. */
    std::vector<int> slotsOf (const dtk::PatternKit&);

    /** What is done, for a question or a line of status. */
    struct Plan
    {
        std::vector<EmulatedDigitakt::SlotSample> samples;
        std::vector<std::vector<juce::uint8>> dumps;
        juce::String pattern;           // "pattern A01", or "patterns A01 and A02"
        int missing = 0;                // slots that are empty in the pool

        juce::String withSamples() const;
    };
    /** `first` is the dump as it would go to a real one. */
    Plan plan (const dtk::ElkDump& first, const SamplePool&);
}
