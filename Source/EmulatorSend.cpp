#include "EmulatorSend.h"

#include <set>

namespace emulatorSend
{

juce::String slotName (int index)
{
    return juce::String::charToString ((juce::juce_wchar) ('A' + (index >> 4 & 7))) + juce::String ((index & 15) + 1).paddedLeft ('0', 2);
}

std::vector<int> slotsOf (const dtk::PatternKit& kit)
{
    auto copy = kit;
    dtk::PatternEditor e (copy);
    std::set<int> used;
    for (int t = 0; t < 8; ++t)
    {
        used.insert (e.sampleSlot (t));
        for (int s = 0; s < e.length(); ++s)
            if (const auto lock = e.get (t, s).sampleLock) used.insert (*lock);
    }
    std::vector<int> all;
    for (const int s : used) if (SamplePool::isUsableSlot (s)) all.push_back (s);
    return all;
}

juce::String Plan::withSamples() const
{
    juce::String t;
    if (samples.empty()) t << "without samples";
    else t << "with " << (samples.size() == 1 ? juce::String ("its sample") : "its " + juce::String ((int) samples.size()) + " samples");
    if (missing > 0) t << (missing == 1 ? juce::String (" (one more slot it uses is") : " (" + juce::String (missing) + " more slots it uses are") << " empty here)";
    return t;
}

Plan plan (const dtk::ElkDump& first, const SamplePool& pool)
{
    Plan p;
    const auto add = [&p] (const dtk::ElkDump& d)
    {
        const auto b = d.toBytes();
        p.dumps.emplace_back (b.begin(), b.end());
    };
    add (first);
    p.pattern = "pattern " + slotName (first.index);
    if (! first.patternKit.has_value()) return p;
    if (first.patternKit->isLong() && first.index < 127)
    {
        add (dtk::makePatternKitDump (first.patternKit->secondHalfForDevice(), first.index + 1, first.device));
        p.pattern = "patterns " + slotName (first.index) + " and " + slotName (first.index + 1);
    }

    for (const int slot : slotsOf (*first.patternKit))
    {
        // As it is played here, with the slot's own pitch, envelope and so on.
        const auto audio = pool.audioForSlot (slot);
        if (audio == nullptr || audio->getNumSamples() == 0 || audio->getNumChannels() == 0) { ++p.missing; continue; }
        EmulatedDigitakt::SlotSample s { slot, pool.slot (slot).name, {} };
        if (s.name.isEmpty()) s.name = "slot " + juce::String (slot);
        s.pcm.resize ((size_t) audio->getNumSamples());
        const int channels = audio->getNumChannels();
        for (int i = 0; i < audio->getNumSamples(); ++i)
        {
            float v = 0.0f;
            for (int c = 0; c < channels; ++c) v += audio->getSample (c, i);
            s.pcm[(size_t) i] = (int16_t) juce::roundToInt (juce::jlimit (-1.0f, 1.0f, v / (float) channels) * 32767.0f);
        }
        p.samples.push_back (std::move (s));
    }
    return p;
}

} // namespace emulatorSend
