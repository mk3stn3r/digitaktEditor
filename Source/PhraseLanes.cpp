#include "PhraseLanes.h"

#include <algorithm>
#include <cmath>

namespace dtk
{
namespace phrase
{

namespace
{
    int clampBars (int bars)
    {
        if (bars <= 1) return 1;
        if (bars <= 2) return 2;
        if (bars <= 4) return 4;
        return 8;
    }
}

void Lane::resizeCells (int bars)
{
    const size_t wanted = (size_t) (clampBars (bars) * (int) grid);
    cells.resize (wanted);
}

bool Section::anyLoaded() const
{
    for (const auto& l : lanes) if (l.slot > 0) return true;
    return false;
}

bool Section::anySoloed() const
{
    for (const auto& l : lanes) if (l.soloed) return true;
    return false;
}

//==============================================================================
void cellBeatRange (Grid g, int cellIndex, double& startOut, double& lengthOut)
{
    lengthOut = cellBeats (g);
    startOut = (double) cellIndex * lengthOut;
}

void sourceFrameRange (const Lane& lane, int cellIndex, int loopFrames,
                       int& startOut, int& endOut)
{
    startOut = endOut = 0;
    if (loopFrames <= 0) return;

    const double loopBeats = (double) (clampBars (lane.loopBars) * beatsPerBar);
    if (loopBeats <= 0.0) return;

    const double framesPerBeat = (double) loopFrames / loopBeats;

    double cellStart = 0.0, cellLength = 0.0;
    cellBeatRange (lane.grid, cellIndex, cellStart, cellLength);

    // A loop shorter than the phrase simply repeats inside it.
    const double startBeat = std::fmod (cellStart, loopBeats);

    startOut = std::min (loopFrames, (int) std::lround (startBeat * framesPerBeat));
    endOut   = std::min (loopFrames,
                         (int) std::lround ((startBeat + cellLength) * framesPerBeat));
    endOut = std::max (startOut, endOut);
}

std::vector<Hit> laneHits (const Lane& lane, int phraseBars, int loopFrames,
                           int laneIndex)
{
    std::vector<Hit> result;
    if (loopFrames <= 0) return result;

    const double loopBeats = (double) (clampBars (lane.loopBars) * beatsPerBar);
    if (loopBeats <= 0.0) return result;

    const double framesPerBeat = (double) loopFrames / loopBeats;
    const int cellCount = std::min ((int) lane.cells.size(),
                                    clampBars (phraseBars) * (int) lane.grid);

    for (int cellIndex = 0; cellIndex < cellCount; ++cellIndex)
    {
        const auto& cell = lane.cells[(size_t) cellIndex];
        if (! cell.active) continue;

        const int n = std::max (minRepeats, std::min (maxRepeats, cell.repeats));

        double cellStart = 0.0, cellLength = 0.0;
        cellBeatRange (lane.grid, cellIndex, cellStart, cellLength);

        int srcStart = 0, srcEnd = 0;
        sourceFrameRange (lane, cellIndex, loopFrames, srcStart, srcEnd);

        const double pieceBeats = cellLength / (double) n;
        const int pieceFrames = std::min (srcEnd - srcStart,
                                          (int) std::lround (pieceBeats * framesPerBeat));

        // Every ratchet piece replays the START of the cell's slice: that is
        // what makes it a stutter rather than a faster scan of the same audio.
        for (int r = 0; r < n; ++r)
        {
            Hit h;
            h.lane = laneIndex;
            h.cell = cellIndex;
            h.ratchet = r;
            h.beat = cellStart + (double) r * pieceBeats;
            h.lengthBeats = pieceBeats;
            h.sourceStart = srcStart;
            h.sourceFrames = std::max (0, pieceFrames);
            result.push_back (h);
        }
    }

    std::sort (result.begin(), result.end(),
               [] (const Hit& a, const Hit& b) { return a.beat < b.beat; });
    return result;
}

bool nextHitBeat (double beat, const std::vector<double>& sortedBeats,
                  double phraseBeats, double& out)
{
    if (sortedBeats.empty()) return false;

    for (double b : sortedBeats)
    {
        if (b > beat + beatEpsilon) { out = b; return true; }
    }
    // Nothing later in this pass: the next strike is the first one of the next.
    out = sortedBeats.front() + phraseBeats;
    return true;
}

std::vector<std::vector<Hit>> playbackHits (const Section& section,
                                            const std::vector<int>& loopFrames,
                                            double bpm, double sampleRate)
{
    const double phraseBeats = section.totalBeats();

    std::vector<std::vector<Hit>> perLane;
    perLane.reserve (section.lanes.size());

    for (size_t i = 0; i < section.lanes.size(); ++i)
    {
        const int frames = i < loopFrames.size() ? loopFrames[i] : 0;
        perLane.push_back (laneHits (section.lanes[i], section.bars, frames, (int) i));
    }

    // In exclusive mode a strike is cut by the next strike anywhere.
    std::vector<double> allBeats;
    for (const auto& lane : perLane)
        for (const auto& h : lane) allBeats.push_back (h.beat);
    std::sort (allBeats.begin(), allBeats.end());

    for (auto& lane : perLane)
    {
        std::vector<double> ownBeats;
        ownBeats.reserve (lane.size());
        for (const auto& h : lane) ownBeats.push_back (h.beat);

        const auto& beats = (section.overlap == Overlap::exclusive) ? allBeats
                                                                    : ownBeats;
        for (auto& h : lane)
        {
            double next = 0.0;
            if (! nextHitBeat (h.beat, beats, phraseBeats, next)
                || bpm <= 0.0 || sampleRate <= 0.0)
            {
                h.playFrames = std::max (0, h.sourceFrames);
                continue;
            }

            const double gapBeats = std::max (0.0, next - h.beat);
            const int gapFrames = (int) std::lround (gapBeats * 60.0 / bpm * sampleRate);
            h.playFrames = std::max (0, std::min (h.sourceFrames, gapFrames));
        }
    }
    return perLane;
}

int64_t hitFrame (double beat, double bpm, double sampleRate)
{
    if (bpm <= 0.0 || sampleRate <= 0.0) return 0;
    return (int64_t) std::llround (beat * 60.0 / bpm * sampleRate);
}

int renderBeats (int patternBeats, int phraseBars, bool hasPhrase)
{
    if (! hasPhrase) return std::max (0, patternBeats);
    const int phraseBeats = clampBars (phraseBars) * beatsPerBar;
    return std::max (std::max (0, patternBeats), phraseBeats);
}

} // namespace phrase
} // namespace dtk
