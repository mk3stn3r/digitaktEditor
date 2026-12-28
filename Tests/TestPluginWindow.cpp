/*  Tests for the window around an instrument's interface: it always has a
    minimise and a close button within reach, and leaves the plugin's own size
    alone. Needs a display, but no window manager.
*/

#include "PluginWindow.h"

#include <iostream>

static int failures = 0, checks = 0;

static void check (bool ok, const juce::String& what)
{
    ++checks;
    if (ok) std::cout << "  PASS  " << what << "\n";
    else  { std::cout << "  FAIL  " << what << "\n"; ++failures; }
}

/** A stand-in instrument that writes to every channel it was promised. */
class FakePlugin : public juce::AudioPluginInstance
{
public:
    explicit FakePlugin (int outChannels) : declaredOuts (outChannels)
    {
        setPlayConfigDetails (0, declaredOuts, 48000.0, 512);
    }

    /** Mimics a plugin whose bus layout changes when a setting changes. */
    void growTo (int outChannels)
    {
        declaredOuts = outChannels;
        setPlayConfigDetails (0, declaredOuts, getSampleRate(),
                              getBlockSize() > 0 ? getBlockSize() : 512);
    }

    const juce::String getName() const override { return "Fake"; }
    void prepareToPlay (double, int) override { prepared = true; }
    void releaseResources() override { prepared = false; }

    void processBlock (juce::AudioBuffer<float>& buffer,
                       juce::MidiBuffer& midi) override
    {
        sawChannels = buffer.getNumChannels();
        notesSeen += (int) std::distance (midi.begin(), midi.end());

        // Write to every channel the host handed over. If the host lied about
        // the size, this is where a real plugin would corrupt the heap.
        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
            juce::FloatVectorOperations::fill (buffer.getWritePointer (ch),
                                               0.5f, buffer.getNumSamples());
    }

    double getTailLengthSeconds() const override { return 0.0; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return own; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override {}
    void setStateInformation (const void*, int) override {}
    void fillInPluginDescription (juce::PluginDescription& d) const override
    {
        d.name = "Fake";
        d.pluginFormatName = "Fake";
        d.isInstrument = true;
    }

    int declaredOuts = 2;
    int sawChannels = 0;
    int notesSeen = 0;
    bool prepared = false;
    bool own = true, resizable = false;
    int width = 400, height = 300;
};

struct FakeEditor : juce::AudioProcessorEditor
{
    explicit FakeEditor (FakePlugin& p) : AudioProcessorEditor (p)
    {
        if (p.resizable) { setResizable (true, false); setResizeLimits (200, 150, 900, 700); }
        setSize (p.width, p.height);
    }
    ~FakeEditor() override { processor.editorBeingDeleted (this); }
    void paint (juce::Graphics& g) override { g.fillAll (juce::Colours::darkgreen); }
};

juce::AudioProcessorEditor* FakePlugin::createEditor() 
{
    return own ? new FakeEditor (*this) : nullptr;
}

int main()
{
    const juce::ScopedJuceInitialiser_GUI init;
    if (juce::Desktop::getInstance().getDisplays().displays.isEmpty())
    {
        std::cout << "no display here, nothing checked\n";
        return 0;
    }
    const auto screen = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()->userArea;

    {
        FakePlugin plugin (2);
        int closed = 0;
        {
            PluginWindow w (plugin, "M1 - Fake", false);
            w.onClose = [&closed] { ++closed; };
            check (w.isOnDesktop() && w.isVisible(), "opens as a window of its own");
            check (w.isUsingNativeTitleBar() != PluginWindow::ownFrame, "draws its own frame where it has to");
            check ((w.getDesktopWindowStyleFlags() & juce::ComponentPeer::windowHasCloseButton) != 0
                       && (w.getDesktopWindowStyleFlags() & juce::ComponentPeer::windowHasMinimiseButton) != 0,
                   "with a close and a minimise button");
            if constexpr (PluginWindow::ownFrame)
            {
            check ((w.getDesktopWindowStyleFlags() & juce::ComponentPeer::windowHasTitleBar) == 0,
                   "and asks the desktop for none, so there are never two");
            check (w.isNative(), "shows the plugin's own interface");
            check (w.getCloseButton() != nullptr && w.getCloseButton()->isVisible()
                       && w.getLocalBounds().contains (w.getCloseButton()->getBounds())
                       && w.getCloseButton()->getWidth() >= 24, "has a close button");
            check (w.getMinimiseButton() != nullptr && w.getMinimiseButton()->isVisible()
                       && w.getMinimiseButton()->getRight() <= w.getCloseButton()->getX(),
                   "has a minimise button beside it");
            check (w.getContentComponent()->getWidth() == 400
                       && w.getContentComponent()->getHeight() == 300, "keeps the plugin's size");
            check (w.getContentComponent()->getY() >= w.getCloseButton()->getBottom(),
                   "the interface does not cover the buttons");
            }
            check (! w.isResizable(), "fixed size stays fixed");
            w.getContentComponent()->setSize (500, 320);
            check (w.getWidth() >= 500 && w.getContentComponent()->getHeight() == 320,
                   "grows when the plugin does");
            w.closeButtonPressed();
            check (closed == 1, "the button closes");
            check (plugin.getActiveEditor() != nullptr, "the plugin has an editor until then");
        }
        check (plugin.getActiveEditor() == nullptr, "and knows that it is gone afterwards");
        PluginWindow again (plugin, "M1 - Fake", false, juce::Point<int> (40, 50));
        check (again.getPosition() == screen.getConstrainedPoint ({ 40, 50 }), "comes back where it was");
    }
    {
        FakePlugin plugin (2);
        plugin.height = screen.getHeight() + 500;
        PluginWindow w (plugin, "M2 - Tall", false);
        check (w.getY() >= screen.getY(), "taller than the screen: the title bar stays on it");
    }
    {
        FakePlugin plugin (2);
        PluginWindow w (plugin, "M3 - Away", false, juce::Point<int> (99999, -99999));
        check (screen.contains (w.getPosition() + juce::Point<int> (w.getWidth() - 10, 10)),
               "a position off the screen is corrected");
    }
    {
        FakePlugin plugin (2);
        plugin.resizable = true;
        PluginWindow w (plugin, "M4 - Resizable", false);
        check (w.isResizable(), "resizable when the plugin is");
        w.setBoundsConstrained ({ 0, 0, 10, 10 });
        check (w.getContentComponent()->getWidth() == 200
                   && w.getContentComponent()->getHeight() == 150, "never below the plugin's minimum");
    }
    {
        FakePlugin plugin (2);
        plugin.own = false;
        PluginWindow w (plugin, "M5 - Plain", false);
        check (! w.isNative(), "a plugin without interface gets the plain list");
    }

    std::cout << "\n" << (checks - failures) << "/" << checks << " checks passed\n";
    return failures == 0 ? 0 : 1;
}
