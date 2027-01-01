/*
    Plugin.cpp - the emulated Digitakt as a VST3 instrument and as a program of
    its own.

    SPDX-License-Identifier: GPL-3.0-or-later

    In a DAW everything, samples included, is saved in the DAW's project, and
    every instance is a Digitakt of its own. As a program it keeps its +Drive
    in the settings folder, where the pattern editor uses the same one.
*/

#include <juce_audio_utils/juce_audio_utils.h>

#include "../AppIcon.h"
#include "EmulatedDigitakt.h"
#include "PanelComponent.h"

class DigiemuProcessor : public juce::AudioProcessor
{
public:
    DigiemuProcessor()
        : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), juce::PluginHostType::getPluginLoadedAs() == wrapperType_Standalone)
                                           .withOutput ("Output", juce::AudioChannelSet::stereo())),
          instrument (wrapperType == wrapperType_Standalone ? EmulatedDigitakt::Keeping::files : EmulatedDigitakt::Keeping::hostState)
    {
        addParameter (volume = new juce::AudioParameterFloat ({ "volume", 1 }, "Volume", 0.0f, 1.5f, 1.0f));
        addParameter (follow = new juce::AudioParameterBool ({ "follow", 1 }, "Follow the DAW", true));
    }

    const juce::String getName() const override { return "digiemu"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    double getTailLengthSeconds() const override { return 2.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    bool isBusesLayoutSupported (const BusesLayout& l) const override
    {
        const auto in = l.getMainInputChannelSet(), out = l.getMainOutputChannelSet();
        return (out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono())
            && (in.isDisabled() || in == juce::AudioChannelSet::stereo() || in == juce::AudioChannelSet::mono());
    }

    void prepareToPlay (double rate, int) override
    {
        setLatencySamples (EmulatedDigitakt::latency (rate));
        wasPlaying = false;
        // A host that has something saved has said so by now.
        EmulatedDigitakt::takeOsFromFolder();
    if (instrument.state() == EmulatedDigitakt::State::off || (instrument.state() == EmulatedDigitakt::State::failed && EmulatedDigitakt::hasOs())) instrument.switchOn();
    }
    void releaseResources() override {}

    using AudioProcessor::processBlock;
    void processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer& midi) override
    {
        const juce::ScopedNoDenormals quick;
        const int n = b.getNumSamples();
        incoming.clear();
        incoming.addEvents (midi, 0, n, 0);
        if (follow->get()) addClock (n);

        const int ins = getTotalNumInputChannels(), outs = getTotalNumOutputChannels();
        if (input.getNumSamples() < n || input.getNumChannels() < 2) input.setSize (2, n, false, false, true);
        for (int c = 0; c < juce::jmin (2, ins); ++c) input.copyFrom (c, 0, b, c, 0, n);

        // The panel has the same knob as the host's list of parameters.
        if (const auto v = volume->get(); ! juce::exactlyEqual (v, lastVolume)) { lastVolume = v; instrument.volume.store (v); }
        instrument.process (b.getArrayOfWritePointers(), outs, ins > 0 ? input.getArrayOfReadPointers() : nullptr, juce::jmin (2, ins), n,
                            getSampleRate(), incoming, midi, isNonRealtime());
    }

    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;

    void getStateInformation (juce::MemoryBlock& out) override
    {
        juce::MemoryOutputStream o (out, false);
        o.writeInt (0x444b4531);
        o.writeFloat (instrument.volume.load());
        o.writeBool (follow->get());
        if (wrapperType == wrapperType_Standalone) return;
        juce::MemoryBlock all;
        instrument.getState (all);
        o.write (all.getData(), all.getSize());
    }

    void setStateInformation (const void* data, int size) override
    {
        juce::MemoryInputStream i (data, (size_t) size, false);
        if (i.readInt() != 0x444b4531) return;
        *volume = juce::jlimit (0.0f, 1.5f, i.readFloat());
        *follow = i.readBool();
        const auto at = (size_t) i.getPosition();
        if (wrapperType != wrapperType_Standalone && (size_t) size > at)
            instrument.setState (static_cast<const char*> (data) + at, (size_t) size - at);
    }

    EmulatedDigitakt instrument;

private:
    /** MIDI clock for what the DAW plays, which the Digitakt then follows. */
    void addClock (int n)
    {
        auto* head = getPlayHead();
        const auto p = head != nullptr ? head->getPosition() : juce::Optional<juce::AudioPlayHead::PositionInfo>();
        const bool playing = p.hasValue() && p->getIsPlaying() && p->getBpm().hasValue() && p->getPpqPosition().hasValue();
        if (! playing)
        {
            if (std::exchange (wasPlaying, false)) incoming.addEvent (juce::MidiMessage::midiStop(), 0);
            return;
        }
        const double ppq = *p->getPpqPosition(), perSample = *p->getBpm() / 60.0 / getSampleRate();
        // After a jump it starts again, from there.
        if (wasPlaying && std::abs (ppq - expected) > 0.01) { incoming.addEvent (juce::MidiMessage::midiStop(), 0); wasPlaying = false; }
        if (! wasPlaying)
        {
            wasPlaying = true;
            begun = false;
        }
        expected = ppq + n * perSample;

        const auto signature = p->getTimeSignature().orFallback (juce::AudioPlayHead::TimeSignature());
        const auto perBar = (juce::int64) juce::jmax (1, 96 * signature.numerator / juce::jmax (1, signature.denominator));
        const auto bar = (juce::int64) std::llround (p->getPpqPositionOfLastBarStart().orFallback (0.0) * 24.0);
        auto tick = (juce::int64) std::ceil (ppq * 24.0 - 1.0e-6);
        for (;; ++tick)
        {
            const int at = (int) std::floor (((double) tick / 24.0 - ppq) / perSample + 0.5);
            if (at >= n) break;
            if (! begun)
            {
                // The Digitakt always begins its pattern from the front, so it
                // waits for a bar to begin.
                if ((tick - bar) % perBar != 0) continue;
                begun = true;
                incoming.addEvent (juce::MidiMessage::midiStart(), juce::jmax (0, at));
            }
            incoming.addEvent (juce::MidiMessage::midiClock(), juce::jmax (0, at));
        }
    }

    juce::AudioParameterFloat* volume;
    juce::AudioParameterBool* follow;
    float lastVolume = -1.0f;
    juce::MidiBuffer incoming;
    juce::AudioBuffer<float> input;
    bool wasPlaying = false, begun = false;
    double expected = 0.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DigiemuProcessor)
};

class DigiemuEditor : public juce::AudioProcessorEditor
{
public:
    explicit DigiemuEditor (DigiemuProcessor& p) : AudioProcessorEditor (p), panel (p.instrument)
    {
        addAndMakeVisible (panel);
        setResizable (true, true);
        getConstrainer()->setFixedAspectRatio ((double) PanelComponent::baseWidth / PanelComponent::baseHeight);
        setResizeLimits (PanelComponent::baseWidth / 2, PanelComponent::baseHeight / 2, PanelComponent::baseWidth * 2, PanelComponent::baseHeight * 2);
        setSize (PanelComponent::baseWidth, PanelComponent::baseHeight);
    }
    void resized() override { panel.setBounds (getLocalBounds()); }
    void parentHierarchyChanged() override
    {
        // A DAW's window keeps the DAW's icon.
        if (processor.wrapperType == juce::AudioProcessor::wrapperType_Standalone && isShowing()) showAppIcon (*getTopLevelComponent());
    }
    void visibilityChanged() override { parentHierarchyChanged(); }

private:
    PanelComponent panel;
};

juce::AudioProcessorEditor* DigiemuProcessor::createEditor()
{
    // Without a sound card nobody has called prepareToPlay.
    if (instrument.state() == EmulatedDigitakt::State::off) instrument.switchOn();
    return new DigiemuEditor (*this);
}
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new DigiemuProcessor(); }
