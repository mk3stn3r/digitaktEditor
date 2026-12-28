/*
    dtk-hostcheck - loads one VST3 and opens its editor. Nothing else.

    No sequencer, no sample pool, no MIDI ports, no audio device, no timers
    touching the plugin. If a plugin crashes here, the crash has nothing to do
    with this project's own code, and the question becomes JUCE's VST3 hosting
    or the plugin itself.

        dtk-hostcheck /path/to/Plugin.vst3
        dtk-hostcheck /path/to/Plugin.vst3 --generic     (skip the plugin's GUI)
        dtk-hostcheck /path/to/Plugin.vst3 --no-editor   (load only)
*/

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>

#include "Log.h"

#include <iostream>

class HostCheckApplication : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override    { return "dtk-hostcheck"; }
    const juce::String getApplicationVersion() override { return "0.1.0"; }

    void initialise (const juce::String& commandLine) override
    {
        dtklog::start();
        DTK_LOG ("hostcheck", "command line: " + commandLine);

        juce::ArgumentList args (getApplicationName(), commandLine);

        juce::File file;
        for (const auto& a : args.arguments)
        {
            const auto f = a.resolveAsFile();
            if (f.getFullPathName().endsWithIgnoreCase (".vst3")) { file = f; break; }
        }

        if (file == juce::File())
        {
            DTK_LOG ("hostcheck", "no .vst3 path given");
            std::cerr << "usage: dtk-hostcheck /path/to/Plugin.vst3 "
                         "[--generic] [--no-editor]\n";
            quit();
            return;
        }

        const bool generic  = commandLine.contains ("--generic");
        const bool noEditor = commandLine.contains ("--no-editor");

       #if JUCE_VERSION >= 0x80009
        juce::addDefaultFormatsToManager (formats);
       #else
        formats.addDefaultFormats();
       #endif
        DTK_LOG ("hostcheck", "scanning " + file.getFullPathName());

        juce::OwnedArray<juce::PluginDescription> found;
        for (auto* format : formats.getFormats())
        {
            if (! format->fileMightContainThisPluginType (file.getFullPathName()))
                continue;
            format->findAllTypesForFile (found, file.getFullPathName());
        }

        DTK_LOG ("hostcheck", "found " + juce::String (found.size()) + " type(s)");
        if (found.isEmpty()) { quit(); return; }

        for (auto* d : found)
            DTK_LOG ("hostcheck", "  " + d->name + "  " + d->pluginFormatName
                     + (d->isInstrument ? "  instrument" : "  effect"));

        juce::String error;
        plugin = formats.createPluginInstance (*found[0], 44100.0, 512, error);
        if (plugin == nullptr)
        {
            DTK_LOG ("hostcheck", "could not instantiate: " + error);
            quit();
            return;
        }

        plugin->setPlayConfigDetails (0, 2, 44100.0, 512);
        plugin->prepareToPlay (44100.0, 512);

        DTK_LOG ("hostcheck", "instantiated: in="
                 + juce::String (plugin->getTotalNumInputChannels())
                 + " out=" + juce::String (plugin->getTotalNumOutputChannels())
                 + " rate=" + juce::String (plugin->getSampleRate(), 0)
                 + " block=" + juce::String (plugin->getBlockSize())
                 + " latency=" + juce::String (plugin->getLatencySamples())
                 + " hasEditor=" + juce::String (plugin->hasEditor() ? "yes" : "no"));

        if (noEditor)
        {
            DTK_LOG ("hostcheck", "--no-editor: loaded successfully, not opening a GUI");
            DTK_LOG ("hostcheck", "if this is stable, the plugin loads fine and the "
                                  "problem is in its interface");
            return;
        }

        juce::AudioProcessorEditor* editor = nullptr;
        if (! generic) editor = plugin->createEditorIfNeeded();

        const bool usedGeneric = (editor == nullptr);
        if (usedGeneric) editor = new juce::GenericAudioProcessorEditor (*plugin);

        window = std::make_unique<juce::DocumentWindow> (
            found[0]->name, juce::Colours::darkgrey,
            juce::DocumentWindow::allButtons);
        window->setUsingNativeTitleBar (true);
        window->setContentOwned (editor, true);
        window->setResizable (usedGeneric || editor->isResizable(), false);
        window->centreWithSize (juce::jmax (1, window->getWidth()),
                                juce::jmax (1, window->getHeight()));
        window->setVisible (true);

        DTK_LOG ("hostcheck", juce::String (usedGeneric ? "generic" : "native")
                 + " editor open at " + juce::String (window->getWidth()) + "x"
                 + juce::String (window->getHeight())
                 + " - interact with it now; any crash is logged");
    }

    void shutdown() override
    {
        DTK_LOG ("hostcheck", "shutting down");
        window = nullptr;      // editor dies before the plugin
        plugin = nullptr;
        DTK_LOG ("hostcheck", "clean exit");
    }

    void systemRequestedQuit() override { quit(); }

private:
    juce::AudioPluginFormatManager formats;
    std::unique_ptr<juce::AudioPluginInstance> plugin;
    std::unique_ptr<juce::DocumentWindow> window;
};

START_JUCE_APPLICATION (HostCheckApplication)
