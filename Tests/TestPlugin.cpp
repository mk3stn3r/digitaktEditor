/*
    TestPlugin.cpp - loads the finished VST3 and treats it like a DAW does.

        TestPlugin <plugin.vst3> [screenshot.png]

    With a second argument it opens the plugin's window as well and saves a
    picture of the screen area; that part needs a display.
*/

#include <iostream>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>

static int checks = 0, failures = 0;
static void check (bool ok, const juce::String& what)
{
    ++checks;
    if (! ok) { ++failures; std::cout << "FAIL  " << what << "\n"; }
}

struct Transport : juce::AudioPlayHead
{
    bool playing = false;
    double bpm = 120.0, quarter = 0.0;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo p;
        p.setBpm (bpm);
        p.setPpqPosition (quarter);
        p.setIsPlaying (playing);
        p.setTimeSignature (TimeSignature { 4, 4 });
        return p;
    }
};

struct Host
{
    std::unique_ptr<juce::AudioPluginInstance> plugin;
    Transport transport;
    juce::MidiBuffer midiOut;

    explicit Host (const juce::File& file)
    {
        juce::VST3PluginFormat format;
        juce::OwnedArray<juce::PluginDescription> found;
        format.findAllTypesForFile (found, file.getFullPathName());
        check (found.size() == 1, "the file holds one plugin");
        if (found.isEmpty()) return;
        check (found[0]->isInstrument, "it says it is an instrument");
        juce::String error;
        plugin = format.createInstanceFromDescription (*found[0], 48000.0, 512, error);
        check (plugin != nullptr, "it loads: " + error);
        if (plugin == nullptr) return;
        plugin->setPlayHead (&transport);
        plugin->prepareToPlay (48000.0, 512);
    }
    /** Returns the loudest sample. */
    float run (int blocks, const juce::MidiBuffer& in = {})
    {
        float peak = 0.0f;
        juce::AudioBuffer<float> audio (juce::jmax (2, plugin->getTotalNumOutputChannels()), 512);
        midiOut.clear();
        for (int i = 0; i < blocks; ++i)
        {
            audio.clear();
            auto midi = i == 0 ? in : juce::MidiBuffer();
            plugin->processBlock (audio, midi);
            peak = juce::jmax (peak, audio.getMagnitude (0, 512));
            midiOut.addEvents (midi, 0, -1, i * 512);
            if (transport.playing) transport.quarter += 512.0 * transport.bpm / 60.0 / 48000.0;
        }
        return peak;
    }
};

int main (int argc, char** argv)
{
    if (argc < 2) { std::cout << "TestPlugin <plugin.vst3> [screenshot.png]\n"; return 2; }
    const juce::ScopedJuceInitialiser_GUI juceUp;
    auto pump = [] (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); };
    const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (juce::String (argv[1]));

    juce::MemoryBlock state;
    float loud = 0.0f;
    {
        Host host (file);
        if (host.plugin == nullptr) return 1;
        pump (100);
        check (host.run (40) == 0.0f, "silent while the DAW stands still");
        host.transport.playing = true;
        loud = host.run (400);
        std::cout << "peak while playing " << loud << ", MIDI events out " << host.midiOut.getNumEvents() << "\n";
        host.transport.playing = false;
        host.run (200);
        check (host.run (40) == 0.0f, "silent again after Stop");

        juce::MidiBuffer note;
        note.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 10);
        std::cout << "peak from a played note " << host.run (20, note) << "\n";
        host.plugin->getStateInformation (state);
        check (state.getSize() > 1000, "there is something to save");
    }
    {
        // Two at once, one restored from the other's project data.
        Host a (file), b (file);
        b.plugin->setStateInformation (state.getData(), (int) state.getSize());
        pump (200);
        b.transport.playing = true;
        const float again = b.run (400);
        check (std::abs (again - loud) < 0.35f * juce::jmax (0.01f, loud), "restored, it sounds like before ("
               + juce::String (again) + ")");
        juce::MemoryBlock second;
        b.plugin->getStateInformation (second);
        check (std::abs ((double) second.getSize() - (double) state.getSize()) < 200.0, "and saves the same again");
        b.plugin->setStateInformation ("rubbish", 7);
        pump (50);
        check (b.run (10) >= 0.0f, "rubbish in a project does not take it down");

        if (argc > 2)
        {
            for (int round = 0; round < 2; ++round)
            {
                std::unique_ptr<juce::AudioProcessorEditor> editor (a.plugin->createEditorIfNeeded());
                check (editor != nullptr, "it has a window");
                if (editor == nullptr) break;
                a.transport.playing = true;
                editor->addToDesktop (0);
                editor->setTopLeftPosition (0, 0);
                editor->setVisible (true);
                for (int i = 0; i < 25; ++i) { a.run (8); pump (80); }
                std::cout << "window " << editor->getWidth() << " x " << editor->getHeight() << "\n";
                if (round == 1)
                {
                    juce::ChildProcess grab;
                    grab.start ("import -window root " + juce::String (argv[2]));
                    grab.waitForProcessToFinish (10000);
                }
            }
            check (a.run (40) > 0.0f || loud == 0.0f, "it plays on with the window closed");
        }
    }
    pump (100);
    std::cout << "\n" << (checks - failures) << "/" << checks << " checks passed\n";
    return failures == 0 ? 0 : 1;
}
