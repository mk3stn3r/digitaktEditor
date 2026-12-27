#include "PatternChain.h"

#include <algorithm>

namespace dtk
{

bool PatternChain::add (int patternIndex, int repeats)
{
    if ((int) entries.size() >= maxEntries) return false;
    entries.push_back ({ patternIndex, std::max (1, std::min (maxRepeats, repeats)) });
    return true;
}

void PatternChain::removeAt (int index)
{
    if (index < 0 || index >= (int) entries.size()) return;
    entries.erase (entries.begin() + index);

    if (entries.empty()) { position = 0; repeatsDone = 0; return; }
    if (position >= (int) entries.size()) position = (int) entries.size() - 1;
    repeatsDone = 0;
}

void PatternChain::clear()
{
    entries.clear();
    position = 0;
    repeatsDone = 0;
    enabled = false;
}

int PatternChain::currentPattern() const
{
    if (entries.empty()) return -1;
    const int p = std::max (0, std::min ((int) entries.size() - 1, position));
    return entries[(size_t) p].patternIndex;
}

int PatternChain::advance()
{
    if (! enabled || entries.empty()) return -1;

    if (position < 0 || position >= (int) entries.size())
    {
        position = 0;
        repeatsDone = 0;
        return currentPattern();
    }

    ++repeatsDone;

    const int wanted = std::max (1, entries[(size_t) position].repeats);
    if (repeatsDone < wanted)
        return currentPattern();            // stay here, this pass is not the last

    repeatsDone = 0;
    position = (position + 1) % (int) entries.size();
    return currentPattern();
}

void PatternChain::reset()
{
    position = 0;
    repeatsDone = 0;
}

void PatternChain::syncPositionTo (int patternIndex)
{
    for (size_t i = 0; i < entries.size(); ++i)
    {
        if (entries[i].patternIndex == patternIndex)
        {
            position = (int) i;
            repeatsDone = 0;
            return;
        }
    }
}

} // namespace dtk
