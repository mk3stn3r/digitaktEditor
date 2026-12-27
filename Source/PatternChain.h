/*
    PatternChain.h - play a sequence of patterns, switching at the loop point.

    Boutique chains four banks (A-D) that share a kit. A Digitakt project is
    not built that way: it has 128 pattern slots, and a whole-project download
    puts all of them in memory at once. So the chain here steps through the
    patterns that are actually loaded, which is the same idea against the
    structure this instrument really has.

    One invariant, taken from Boutique: `position` always points at the entry
    that is *currently playing*, never at the one queued next. Getting that
    backwards is what makes chain UIs show the wrong highlight for one bar.
*/

#pragma once

#include <cstddef>
#include <vector>

namespace dtk
{

struct PatternChain
{
    struct Entry
    {
        int patternIndex { 0 };    // index into the loaded dumps
        int repeats { 1 };         // how many times before moving on
    };

    static constexpr int maxEntries = 32;
    static constexpr int maxRepeats = 16;

    std::vector<Entry> entries;
    bool enabled { false };

    /** The entry now playing. */
    int position { 0 };
    /** Completed passes of that entry. */
    int repeatsDone { 0 };

    bool empty() const { return entries.empty(); }
    size_t size() const { return entries.size(); }

    bool add (int patternIndex, int repeats = 1);
    void removeAt (int index);
    void clear();

    /** The pattern index playing right now, or -1 when there is nothing. */
    int currentPattern() const;

    /** Call when a pass of the current pattern finishes.

        Returns the pattern index that should play next - which is the same
        one again while its repeats are unspent. Returns -1 when the chain is
        off or empty, so the caller simply keeps looping what it has. */
    int advance();

    /** Back to the first entry without changing its contents. */
    void reset();

    /** Picking a pattern by hand takes over from the chain, which is what a
        player expects: the machine stops second-guessing you. */
    void takeOverManually() { enabled = false; }

    /** Points the chain at an entry that plays `patternIndex`, if there is
        one, so a manual jump does not leave the highlight stale. */
    void syncPositionTo (int patternIndex);
};

} // namespace dtk
