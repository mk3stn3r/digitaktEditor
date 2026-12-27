#include "SamplePool.h"

#include <algorithm>

#include "SampleImport.h"

const SamplePool::Slot SamplePool::emptySlot {};

namespace
{
    /** Playback straight from the original samples. Most slots have no
        processing, and a second copy would double the memory of the pool. */
    struct RawBuffer
    {
        explicit RawBuffer (std::shared_ptr<const std::vector<float>> r) : raw (std::move (r))
        {
            // Only ever handed out as const.
            float* channel[] { const_cast<float*> (raw->data()) };
            buffer.setDataToReferTo (channel, 1, (int) raw->size());
        }
        std::shared_ptr<const std::vector<float>> raw;
        juce::AudioBuffer<float> buffer;
    };

    SamplePool::Audio playing (std::shared_ptr<const std::vector<float>> raw)
    {
        auto held = std::make_shared<RawBuffer> (std::move (raw));
        return { held, &held->buffer };
    }
}

void SamplePool::freeRetired()
{
    retired.erase (std::remove_if (retired.begin(), retired.end(),
                                   [] (const Audio& a) { return a.use_count() == 1; }),
                   retired.end());
}

void SamplePool::replace (int slotNumber, Slot next)
{
    freeRetired();
    if (auto old = slots[(size_t) slotNumber].audio) retired.push_back (std::move (old));
    {
        const juce::SpinLock::ScopedLockType sl (lock);
        std::swap (slots[(size_t) slotNumber], next);
    }
    next = {};
    freeRetired();
}

bool SamplePool::loadFromFile (int slotNumber, const juce::File& file,
                               juce::String& errorOut)
{
    if (! isUsableSlot (slotNumber))
    {
        errorOut = "slot " + juce::String (slotNumber) + " is not a sample slot "
                   "(0 means off; usable slots are 1 to 127)";
        return false;
    }

    std::vector<float> samples;
    if (! loadAudioAsMono48k (file, samples, errorOut)) return false;

    setSlot (slotNumber, std::move (samples), file.getFileNameWithoutExtension(), file);
    return true;
}

void SamplePool::setSlot (int slotNumber, std::vector<float> samples,
                          const juce::String& name, const juce::File& source)
{
    if (! isUsableSlot (slotNumber) || samples.empty()) return;

    // Build the buffer outside the lock; the audio thread must never wait on
    // a file read or an allocation.
    auto raw = std::make_shared<std::vector<float>> (std::move (samples));

    Slot s;
    s.audio  = playing (raw);
    s.raw    = std::move (raw);
    s.name   = name;
    s.source = source;

    replace (slotNumber, std::move (s));
}

void SamplePool::clearSlot (int slotNumber)
{
    if (! isUsableSlot (slotNumber)) return;
    replace (slotNumber, {});
}

void SamplePool::clearAll()
{
    for (int i = 0; i < numSlots; ++i)
        if (! slots[(size_t) i].empty()) replace (i, {});
}

void SamplePool::setProcessing (int slotNumber, const dtk::SlotProcessing& p)
{
    if (! isUsableSlot (slotNumber)) return;

    std::shared_ptr<const std::vector<float>> raw;
    {
        const juce::SpinLock::ScopedLockType sl (lock);
        raw = slots[(size_t) slotNumber].raw;
    }
    if (raw == nullptr) return;

    // Processing runs outside the lock: it can allocate and take real time,
    // and the audio thread must not wait on either.
    Slot next = slots[(size_t) slotNumber];
    next.processing = p;

    if (p.isDefault())
        next.audio = playing (raw);
    else
    {
        auto processed = dtk::processSlot (*raw, p, rate);
        if (processed.empty()) return;
        next.audio = playing (std::make_shared<const std::vector<float>> (std::move (processed)));
    }
    replace (slotNumber, std::move (next));
}

dtk::SlotProcessing SamplePool::processing (int slotNumber) const
{
    if (! isUsableSlot (slotNumber)) return {};
    const juce::SpinLock::ScopedLockType sl (lock);
    return slots[(size_t) slotNumber].processing;
}

const std::vector<float>* SamplePool::rawSamples (int slotNumber) const
{
    if (! isUsableSlot (slotNumber)) return nullptr;
    const juce::SpinLock::ScopedLockType sl (lock);
    const auto& raw = slots[(size_t) slotNumber].raw;
    return raw != nullptr ? raw.get() : nullptr;
}

const SamplePool::Slot& SamplePool::slot (int slotNumber) const
{
    if (slotNumber < 0 || slotNumber >= numSlots) return emptySlot;
    return slots[(size_t) slotNumber];
}

int SamplePool::firstFreeSlot() const
{
    for (int i = firstUsableSlot; i <= lastUsableSlot; ++i)
        if (slots[(size_t) i].empty()) return i;
    return -1;
}

int SamplePool::numLoaded() const
{
    int n = 0;
    for (const auto& s : slots) if (! s.empty()) ++n;
    return n;
}

juce::String SamplePool::slotDescription (int slotNumber) const
{
    if (slotNumber == 0) return "off";
    const auto& s = slot (slotNumber);
    if (s.empty()) return "-";
    return s.name + "  (" + juce::String (s.seconds(), 2) + " s)";
}

SamplePool::Audio SamplePool::audioForSlot (int slotNumber) const noexcept
{
    // Slot 0 is the instrument's "off" entry: never any audio.
    if (! isUsableSlot (slotNumber)) return nullptr;

    // A try-lock keeps the audio thread free of priority inversion. Losing the
    // race means one missed trig at the instant a slot is being replaced,
    // which is inaudible; blocking would be a dropout.
    const juce::SpinLock::ScopedTryLockType sl (lock);
    if (! sl.isLocked()) return nullptr;
    return slots[(size_t) slotNumber].audio;
}
