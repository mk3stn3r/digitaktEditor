#include "TrackLengths.h"

namespace dtk
{

bool takeTrackLengths (PatternKit& pk, Groove& groove)
{
    auto& p = pk.pattern;
    if (pk.isLong() || ! p.hasTrackLengths()) return false;

    const int longest = p.length(), master = p.masterLength();
    for (int t = 0; t < Groove::maxTracks; ++t)
    {
        const int own = p.trackLength (t);
        groove.tracks[(size_t) t].length = own == longest ? 0 : own;
    }
    groove.restart = master;
    groove.perTrack = true;
    p.setLength (longest);          // which switches PER TRACK off in here
    return true;
}

bool canCarryTrackLengths (const PatternKit& pk)
{
    return ! pk.isLong() && pk.pattern.canHaveTrackLengths();
}

ElkDump withTrackLengths (ElkDump d, const Groove& groove)
{
    if (! d.patternKit.has_value() || ! canCarryTrackLengths (*d.patternKit)) return d;
    if (! groove.anyTrackLengths() && groove.restart <= 0 && ! groove.perTrack) return d;

    auto& p = d.patternKit->pattern;
    const int all = p.length();
    std::vector<int> lengths;
    for (int t = 0; t < (int) p.tracks.size(); ++t) lengths.push_back (groove.trackLength (t, all));
    p.setTrackLengths (lengths, groove.restart);
    d.refreshContent();
    return d;
}

} // namespace dtk
