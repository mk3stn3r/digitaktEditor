/*
    PhraseLanes.h - loop lanes over a cell grid.

    A port of Boutique's phrase section (Models/Phrase.swift and the maths in
    Models/PhraseTiming.swift), which is the one feature here with no Digitakt
    equivalent at all: lanes that hold a long loop and a grid of cells
    deciding which slice of it plays when.

    Boutique's own summary of the design is worth keeping:

      * A cell's slice is found by its position in the phrase, taken modulo
        the loop's own length - so a one-bar loop under a four-bar phrase
        simply repeats inside it.
      * Ratchets: a cell with n repeats becomes n pieces of length D/n, and
        every piece plays the *start* of the cell's slice. That is what makes
        a ratchet a stutter rather than a faster read of the same audio.
      * A hit plays until the next hit cuts it off - the next on this lane in
        free mode, the next on any lane in exclusive mode. Mute and solo are
        deliberately not involved, so silencing a lane does not change how the
        others sound.

    All maths, no audio: the engine and the renderer both ask this for hits
    and then play them, which is what keeps them in agreement.
*/

#pragma once

#include <cstdint>
#include <vector>

namespace dtk
{
namespace phrase
{

constexpr int beatsPerBar = 4;
constexpr int maxLanes = 4;
constexpr int minRepeats = 1;
constexpr int maxRepeats = 4;
constexpr double beatEpsilon = 1e-9;

/** Cells per bar. */
enum class Grid { quarter = 4, eighth = 8, sixteenth = 16 };

inline double cellBeats (Grid g) { return (double) beatsPerBar / (double) g; }

struct Cell
{
    bool active { false };
    int repeats { 1 };
};

struct Lane
{
    /** Pool slot holding the loop; 0 means the lane is empty. */
    int slot { 0 };
    /** How many bars the loop itself lasts. */
    int loopBars { 1 };
    float volume { 1.0f };
    bool muted { false };
    bool soloed { false };
    Grid grid { Grid::quarter };
    std::vector<Cell> cells;

    void resizeCells (int bars);
};

enum class Overlap { free, exclusive };

struct Section
{
    /** Length of the phrase in bars: 1, 2, 4 or 8. */
    int bars { 1 };
    Overlap overlap { Overlap::free };
    std::vector<Lane> lanes;

    double totalBeats() const { return (double) bars * beatsPerBar; }
    bool anyLoaded() const;
    bool anySoloed() const;
};

/** One scheduled strike of a lane. */
struct Hit
{
    int lane { 0 };
    int cell { 0 };
    int ratchet { 0 };
    double beat { 0.0 };          // from the start of the phrase
    double lengthBeats { 0.0 };
    int sourceStart { 0 };        // frame offset into the loop
    int sourceFrames { 0 };       // frames available from there
    int playFrames { 0 };         // what actually plays, after truncation
};

/** Start and length of a cell, in beats. */
void cellBeatRange (Grid, int cellIndex, double& startOut, double& lengthOut);

/** The slice of the loop a cell refers to, in frames.

    The cell's beat position is taken modulo the loop's length, so a loop
    shorter than the phrase repeats within it. Cells never straddle the loop
    boundary, because cell lengths divide a bar and loops are whole bars. */
void sourceFrameRange (const Lane&, int cellIndex, int loopFrames,
                       int& startOut, int& endOut);

/** Every strike of one lane in a single pass, in time order, ratchets
    expanded. Cells past the phrase length are ignored. */
std::vector<Hit> laneHits (const Lane&, int phraseBars, int loopFrames,
                           int laneIndex);

/** The next strike after `beat`, wrapping into the following pass.
    Returns false when the list is empty. */
bool nextHitBeat (double beat, const std::vector<double>& sortedBeats,
                  double phraseBeats, double& out);

/** Every lane's strikes with their final play length.

    `loopFrames[i]` is the frame count of lane i's loop; 0 means no loop, and
    such a lane contributes nothing and truncates nothing. */
std::vector<std::vector<Hit>> playbackHits (const Section&,
                                            const std::vector<int>& loopFrames,
                                            double bpm, double sampleRate);

/** Frame position of a beat on the phrase timeline. */
int64_t hitFrame (double beat, double bpm, double sampleRate);

/** How many beats a render must cover for pattern and phrase together. */
int renderBeats (int patternBeats, int phraseBars, bool hasPhrase);

} // namespace phrase
} // namespace dtk
