/*
    PatternJson.h - one pattern as a JSON file you can read and edit.

    Every step is written with every value it has, on one line. A value is
    always the one that sounds; "locks" says which of them were set on the step
    itself rather than taken from the track. Changing a value in a text editor
    is enough - it becomes a lock because it differs from the track's.

    A Digitakt pattern also holds a great deal nobody has decoded (filters,
    envelopes, LFOs, conditions). Those bytes travel in "device", so a pattern
    comes back complete. Loading starts from them and applies the readable
    values on top. A file without them still loads, on a blank pattern.
*/

#pragma once

#include <functional>
#include <map>
#include <optional>

#include <juce_core/juce_core.h>

#include "DigitaktCore.h"
#include "Groove.h"

namespace patternjson
{
    struct SampleRef { juce::String name, file; };

    /** What the pattern itself does not know: names from around the editor. */
    struct Context
    {
        int number { 1 };                                 // 1-99
        int slot   { 0 };                                 // on the instrument
        std::function<SampleRef (int slot)> sample;
        std::function<juce::String (int midiTrack)> instrument;   // 0-7
    };

    juce::String write (const dtk::PatternKit&, const dtk::Groove&, const Context&);

    struct Loaded
    {
        std::optional<dtk::PatternKit> kit;     // empty when `error` is set
        dtk::Groove groove;
        int slot { 0 };
        std::map<int, SampleRef> samples;       // every slot the pattern uses
        juce::String instruments[8];
        juce::String error;
        juce::StringArray notes;                // loaded, but worth mentioning
    };

    Loaded read (const juce::String&);
}
