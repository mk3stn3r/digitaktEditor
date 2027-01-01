/*
    TrackLengths.h - a pattern's PER TRACK lengths, between the Digitakt's own
    fields and the editor's Groove.

    While a pattern is open they are in the Groove only, and the pattern has one
    length, the longest. On the way out they are put back.
*/

#pragma once

#include "DigitaktCore.h"
#include "Groove.h"

namespace dtk
{

/** Moves them out of a pattern that has just come in. Without any, `groove`
    stays as it is. True if there were some. */
bool takeTrackLengths (PatternKit&, Groove&);

/** This pattern can take the groove's track lengths to a Digitakt: not one of
    more than 64 steps, and not one from before OS 1.50. */
bool canCarryTrackLengths (const PatternKit&);

/** The dump as it is to be sent or saved. */
ElkDump withTrackLengths (ElkDump, const Groove&);

} // namespace dtk
