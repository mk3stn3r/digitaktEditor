/*
    Plugin.cpp - the editor as a VST3 instrument.

    The processor owns one MainComponent for its whole life and the plugin
    window only borrows it. That way the pattern plays, and is saved with the
    project, whether or not anyone has the window open - and the plugin is the
    same editor as the standalone one instead of a second one to maintain.
*/

#include <juce_audio_processors/juce_audio_processors.h>

#include "Log.h"
#include "MainComponent.h"

class DigitaktPlugin : public juce::AudioProcessor,
                       private MainComponent::Host,
                       private juce::AsyncUpdater,
                       private juce::Timer
{
public:
    DigitaktPlugin()
        : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true))
    {
        dtklog::startInPlugin();
        editor = std::make_unique<MainComponent> (static_cast<MainComponent::Host*> (this));
        cached = editor->saveState();
        startTimer (2000);
    }

    ~DigitaktPlugin() override
    {
        stopTimer();
        cancelPendingUpdate();
        const juce::MessageManagerLock lock;
        editor = nullptr;
    }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    bool isBusesLayoutSupported (const BusesLayout& l) const override
    {
        return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo()
            || l.getMainOutputChannelSet() == juce::AudioChannelSet::mono();
    }

    //== audio ================================================================
    void prepareToPlay (double rate, int block) override { editor->sequencer().prepare (rate, block); }
    void releaseResources() override                     { editor->sequencer().audioDeviceStopped(); }

    void processBlock (juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi) override
    {
        const juce::ScopedNoDenormals noDenormals;
        auto& engine = editor->sequencer();
        const int numSamples = audio.getNumSamples();

        SequencerEngine::HostPosition at;
        bool known = false;
        if (editor->followsHost())
            if (auto* head = getPlayHead())
                if (const auto p = head->getPosition())
                    if (const auto bpm = p->getBpm())
                    {
                        known = true;
                        at.bpm = *bpm;
                        at.quarterNotes = p->getPpqPosition().orFallback (0.0);
                        // Without a position there is nothing to follow.
                        at.playing = p->getIsPlaying() && p->getPpqPosition().hasValue();
                    }

        engine.syncToHost (known ? &at : nullptr, numSamples);
        engine.setHostMidi (&midi);
        engine.audioDeviceIOCallbackWithContext (nullptr, 0, audio.getArrayOfWritePointers(),
                                                 audio.getNumChannels(), numSamples, {});
        midi.clear();
        midi.addEvents (engine.midiTrackNotes(), 0, numSamples, 0);
    }

    //== state ================================================================
    /*  Both calls normally arrive on the message thread. A host that uses
        another one gets the last copy made there, and its restore is carried
        out there: the editor is a component and belongs to that thread. */
    void getStateInformation (juce::MemoryBlock& out) override
    {
        if (juce::MessageManager::getInstance()->isThisTheMessageThread())
        {
            handleUpdateNowIfNeeded();
            refreshCache();
        }
        const juce::ScopedLock sl (cacheLock);
        out = cached;
    }

    void setStateInformation (const void* data, int size) override
    {
        {
            const juce::ScopedLock sl (cacheLock);
            cached.replaceAll (data, (size_t) size);
            waiting = true;
        }
        if (juce::MessageManager::getInstance()->isThisTheMessageThread()) handleAsyncUpdate();
        else                                                               triggerAsyncUpdate();
    }

    //== window ===============================================================
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override { return new Window (*this); }

private:
    class Window : public juce::AudioProcessorEditor
    {
    public:
        explicit Window (DigitaktPlugin& p) : AudioProcessorEditor (p), plugin (p)
        {
            addAndMakeVisible (*plugin.editor);
            addKeyListener (plugin.editor->shortcutListener());
            setWantsKeyboardFocus (true);
            // Setting the limits resizes as well, so the size is read first.
            const int w = plugin.width, h = plugin.height;
            setResizable (true, true);
            setResizeLimits (900, 560, 3000, 2000);
            setSize (w, h);
        }

        ~Window() override
        {
            removeKeyListener (plugin.editor->shortcutListener());
            plugin.editor->hostWindowClosed();
            removeChildComponent (plugin.editor.get());
        }

        void resized() override
        {
            plugin.editor->setBounds (getLocalBounds());
            plugin.width = getWidth();
            plugin.height = getHeight();
        }

        /** X11 delivers Ctrl+8 as DEL; see MainWindow. */
        bool keyPressed (const juce::KeyPress& key) override
        {
            return key.getKeyCode() == 0x7f && key.getModifiers().isCtrlDown()
                && plugin.editor->shortcutListener()->keyPressed (
                       juce::KeyPress ('8', key.getModifiers(), 0), this);
        }

    private:
        DigitaktPlugin& plugin;
    };

    void editorStateChanged() override
    {
        stale = true;
        updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
    }

    void showAtDefaultSize() override
    {
        if (auto* w = getActiveEditor())
            w->setSize (MainComponent::defaultWidth, MainComponent::defaultHeight);
    }

    void handleAsyncUpdate() override
    {
        juce::MemoryBlock data;
        {
            const juce::ScopedLock sl (cacheLock);
            if (! std::exchange (waiting, false)) return;
            data = cached;
        }
        editor->restoreState (data.getData(), data.getSize());
    }

    void timerCallback() override
    {
        if (std::exchange (stale, false)) refreshCache();
    }

    void refreshCache()
    {
        {
            const juce::ScopedLock sl (cacheLock);
            if (waiting) return;        // a restore is on its way
        }
        auto fresh = editor->saveState();
        const juce::ScopedLock sl (cacheLock);
        cached = std::move (fresh);
    }

    std::unique_ptr<MainComponent> editor;
    int width = MainComponent::defaultWidth, height = MainComponent::defaultHeight;

    juce::CriticalSection cacheLock;
    juce::MemoryBlock cached;
    bool waiting = false;
    bool stale = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DigitaktPlugin)
};

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new DigitaktPlugin(); }
