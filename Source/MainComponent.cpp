#include "AppIcon.h"
#include "MainComponent.h"
#include "Digiemu/PanelComponent.h"

#include "EmulatorSend.h"
#include "EmulatorSettings.h"
#include "GroovePanel.h"
#include "Log.h"

namespace
{
    const juce::Colour panelBg { 0xff16181c };
    const juce::Colour textCol { 0xffd8dee6 };
    const juce::Colour errCol  { 0xffe07a5f };
    const juce::Colour okCol   { 0xff8fbf7f };
}

MainComponent::MainComponent (Host* h) : host (h)
{
    addAndMakeVisible (menuBar);

    for (auto* l : { &nameLabel, &tempoLabel, &lengthLabel, &slotLabel, &portLabel })
    {
        addAndMakeVisible (*l);
        l->setColour (juce::Label::textColourId, textCol.withAlpha (0.7f));
        l->setFont (juce::FontOptions (12.0f));
        l->setJustificationType (juce::Justification::centredRight);
    }

    addAndMakeVisible (nameEditor);
    nameEditor.setTextToShowWhenEmpty ("(unnamed)", textCol.withAlpha (0.4f));
    nameEditor.onTextChange = [this]
    {
        if (editor == nullptr) return;
        registerUndoSnapshot();
        editor->setName (nameEditor.getText().toStdString());
        markDirty();
    };

    addAndMakeVisible (tempoSlider);
    tempoSlider.setRange (30.0, 300.0, 0.5);
    tempoSlider.onValueChange = [this]
    {
        if (link.enabled()) { link.setTempo (tempoSlider.getValue()); return; }
        if (editor == nullptr) return;
        registerUndoSnapshot();
        editor->setTempo (tempoSlider.getValue());
        markDirty();
        refreshEngine();
    };

    addAndMakeVisible (lengthSlider);
    lengthSlider.setRange (1.0, 128.0, 1.0);
    lengthSlider.onValueChange = [this]
    {
        setLengthFromField ((int) lengthSlider.getValue());
    };

    addAndMakeVisible (slotSlider);
    slotSlider.setRange (0.0, 127.0, 1.0);
    slotSlider.onValueChange = [this]
    {
        if (auto* d = activeDump()) { d->index = (int) slotSlider.getValue(); markDirty(); followSlot (d->index); }
    };

    addAndMakeVisible (outputPortBox);
    addAndMakeVisible (inputPortBox);
    outputPortBox.setTextWhenNothingSelected ("out: none");
    inputPortBox .setTextWhenNothingSelected ("in: none");
    outputPortBox.onChange = [this] { openOutputPort (outputPortBox.getSelectedItemIndex()); };
    inputPortBox.onChange  = [this] { openInputPort (inputPortBox.getSelectedItemIndex()); };

    gridViewport.setViewedComponent (&grid, false);
    gridViewport.setScrollBarsShown (true, true);
    gridPage.addAndMakeVisible (bankBar);
    bankBar.onSelect = [this] (int n) { selectBankPattern (n); };
    bankBar.onSave   = [this] { saveBankPattern(); };
    bankBar.onPlay   = [this] { playPressed(); };
    bankBar.onStop   = [this] { stopPressed(); };
    bankBar.onRecord  = [this] { recordPressed (LiveRecorder::Mode::record); };
    bankBar.onOverdub = [this] { recordPressed (LiveRecorder::Mode::overdub); };
    live.pattern     = [this] { return editor.get(); };
    live.groove      = [this]() -> dtk::Groove& { return groove; };
    live.aboutToEdit = [this] { history.breakCoalescing(); registerUndoSnapshot(); };
    live.edited      = [this] { patternEdited(); grid.repaint(); };
    gridPage.addAndMakeVisible (gridViewport);
    gridPage.onResize = [this] { layoutGrid(); };
    grid.setListener (this);
    grid.setGroove (&groove);
    grid.setPool (&pool);

    samplesPanel.setListener (this);

    addAndMakeVisible (tabs);
    tabs.setOutline (0);
    tabs.setColour (juce::TabbedComponent::backgroundColourId, panelBg);
    tabs.addTab ("Pattern", panelBg, &gridPage, false);
    tabs.addTab ("+Drive samples", panelBg, &samplesPanel, false);
    tabs.addTab ("Sample pool", panelBg, &poolPanel, false);
    tabs.addTab ("Instruments", panelBg, &instrumentsPanel, false);
    tabs.addTab ("Arrange", panelBg, &arrangePanel, false);
    tabs.addTab ("Record", panelBg, &recordPanel, false);
    // Nobody should update an instrument's OS from inside a DAW.
    if (host == nullptr) tabs.addTab ("Firmware", panelBg, &firmwarePanel, false);
    tabs.addTab ("Remote", panelBg, &remotePanel, false);
    arrangePanel.setListener (this);
    recordPanel.setListener (this);
    firmwarePanel.setListener (this);
    instrumentsPanel.setListener (this);
    poolPanel.setListener (this);
    remotePanel.setListener (this);
    engine.setMidiSink (&midiSink);
    midi.offerEmulator = host == nullptr;
    if (host == nullptr)
    {
        engine.setExternalAudio (&midi.emulator);
        midi.emulator.onState = [this] { emulatorChanged(); };
        EmulatedDigitakt::takeOsFromFolder();
    }

    // Open the default audio device. Two inputs are asked for as well as two
    // outputs, because without them the Digitakt cannot be sampled over USB -
    // it arrives as an ordinary audio input like any other interface.
    //
    // Machines with no input at all would refuse that, and an editor that
    // will not make a sound because it could not find a microphone is worse
    // than one that cannot sample, so a refusal falls back to output only and
    // says which it got.
    std::unique_ptr<juce::XmlElement> savedDevice;
    sound = SoundSettings::load (SoundSettings::file(), savedDevice);
    engine.setGain (sound.gain);

    if (host == nullptr)
    {
        engine.setExternalClock (&link);

        // A saved device that is not plugged in falls back to the default one.
        audioStartupError = audioDevices.initialise (2, 2, savedDevice.get(), true);
        audioInputsOpen = audioStartupError.isEmpty();

        if (! audioInputsOpen)
        {
            DTK_LOG ("audio", "no input available (" + audioStartupError
                     + ") - retrying with outputs only");
            audioStartupError = audioDevices.initialise (0, 2, savedDevice.get(), true);
        }

        if (savedDevice == nullptr) preferDigitaktRate();

        if (audioStartupError.isEmpty())
        {
            audioDevices.addAudioCallback (&engine);
            audioReady = true;

            if (auto* d = audioDevices.getCurrentAudioDevice())
                DTK_LOG ("audio", "opened " + d->getName()
                         + "  rate=" + juce::String (d->getCurrentSampleRate(), 0)
                         + " block=" + juce::String (d->getCurrentBufferSizeSamples())
                         + " outs=" + juce::String (d->getActiveOutputChannels().countNumberOfSetBits())
                         + " ins=" + juce::String (d->getActiveInputChannels().countNumberOfSetBits()));
            else
                // Reported success but handed back no device: the callback will
                // never fire, which looks exactly like "Play does nothing".
                DTK_LOG ("audio", "initialised without error but there is no current "
                                  "device - playback will be silent");
        }
        else
        {
            DTK_LOG ("audio", "could not open an output: " + audioStartupError);
        }
        audioDevices.addChangeListener (this);
    }
    else
        audioReady = true;              // the DAW calls the engine

    // Play stays enabled even without a device: clicking it explains the
    // problem, which survives later status messages in a way a startup line
    // does not.

    addAndMakeVisible (inspectorLabel);
    inspectorLabel.setColour (juce::Label::textColourId, textCol);
    inspectorLabel.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                               13.0f, juce::Font::plain));

    addAndMakeVisible (statusLabel);
    statusLabel.setFont (juce::FontOptions (12.0f));

    midi.setListener (this);
    requester.setListener (this);
    refreshMidiPorts();

    openBankPattern (1);
    refreshAudioOutputName();
    if (host == nullptr)
    {
        link.setStartStopSync (sound.linkStartStop);
        if (sound.link) setLinkEnabled (true);
    }
    // Last, because the entries ask the tabs, the grid and the engine.
    commands.registerAllCommandsForTarget (this);
    commands.setFirstCommandTarget (this);
    setApplicationCommandManagerToWatch (&commands);
    menuBar.setModel (this);

    setSize (defaultWidth, defaultHeight);

    // Fast enough to animate the playhead; port scanning is decimated. Last of
    // all: in a plugin the timer may run on another thread than this.
    startTimer (33);
}

MainComponent::~MainComponent()
{
    menuBar.setModel (nullptr);
    setApplicationCommandManagerToWatch (nullptr);

    // The rawmidi probe runs on a worker thread and uses `midi`, so it has to
    // finish before any member is destroyed. Bounded, so a wedged driver
    // cannot stop the app from quitting.
    const auto deadline = juce::Time::getMillisecondCounter() + 3000;
    while (rawProbeRunning.load()
           && juce::Time::getMillisecondCounter() < deadline)
        juce::Thread::sleep (10);

    settingsWindow = nullptr;
    audioDevices.removeChangeListener (this);

    // Remove the callback before anything the audio thread touches goes away,
    // and detach the sink before the port it points at is closed.
    if (audioReady && host == nullptr) audioDevices.removeAudioCallback (&engine);
    engine.setMidiSink (nullptr);
    engine.setExternalAudio (nullptr);
    midi.emulator.onState = nullptr;
    emulatorWindow.reset();
    midiSink.output.store (nullptr);
    engine.stop();
    // Deliberately no rack.clearAll() here: instrumentsPanel owns the editor
    // windows and is destroyed before rack, so the plugins must outlive this
    // function. Clearing them here would leave editors pointing at nothing.
    midi.setListener (nullptr);
    stopTimer();
}

//==============================================================================
void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (panelBg);
}

void MainComponent::resized()
{
    auto area = getLocalBounds();
    menuBar.setBounds (area.removeFromTop (26));
    area = area.reduced (8);

    auto header = area.removeFromTop (28);
    nameLabel  .setBounds (header.removeFromLeft (44));
    nameEditor .setBounds (header.removeFromLeft (170).reduced (2));
    header.removeFromLeft (10);
    tempoLabel .setBounds (header.removeFromLeft (48));
    tempoSlider.setBounds (header.removeFromLeft (150).reduced (2));
    header.removeFromLeft (10);
    lengthLabel .setBounds (header.removeFromLeft (52));
    lengthSlider.setBounds (header.removeFromLeft (130).reduced (2));
    header.removeFromLeft (10);
    slotLabel  .setBounds (header.removeFromLeft (34));
    slotSlider .setBounds (header.removeFromLeft (130).reduced (2));
    header.removeFromLeft (10);
    portLabel.setBounds (header.removeFromLeft (86));
    outputPortBox.setBounds (header.removeFromLeft (header.getWidth() / 2).reduced (2));
    inputPortBox .setBounds (header.reduced (2));

    area.removeFromTop (6);
    statusLabel.setBounds (area.removeFromBottom (22));
    inspectorLabel.setBounds (area.removeFromBottom (24));
    area.removeFromBottom (4);

    tabs.setBounds (area);
    layoutGrid();
}

void MainComponent::layoutGrid()
{
    auto area = gridPage.getLocalBounds();
    bankBar.setBounds (area.removeFromTop (PatternBankBar::height));
    gridViewport.setBounds (area);

    // Two bars always fill the width, so nothing scrolls sideways.
    const bool scrolls = grid.idealHeight() > gridViewport.getHeight();
    const int width = gridViewport.getWidth()
                    - (scrolls ? gridViewport.getScrollBarThickness() : 0);
    grid.setSize (juce::jmax (PatternGrid::minimumWidth, width), grid.idealHeight());
}

//==============================================================================
dtk::ElkDump* MainComponent::activeDump()
{
    if (activeDumpIndex < 0 || activeDumpIndex >= (int) dumps.size()) return nullptr;
    return &dumps[(size_t) activeDumpIndex];
}

const dtk::ElkDump* MainComponent::activeDumpConst() const
{
    if (activeDumpIndex < 0 || activeDumpIndex >= (int) dumps.size()) return nullptr;
    return &dumps[(size_t) activeDumpIndex];
}

MainComponent::EditorSnapshot MainComponent::captureSnapshot() const
{
    EditorSnapshot s;
    s.groove = groove;
    if (const auto* d = activeDumpConst())
        if (d->patternKit.has_value())
        {
            s.pattern = d->patternKit->toBytes();
            s.extraSteps = d->patternKit->extraSteps;
            if (! d->patternKit->second.empty())
                s.second = d->patternKit->second.front().toBytes();
        }
    return s;
}

void MainComponent::applySnapshot (const EditorSnapshot& s)
{
    groove = s.groove;

    auto* d = activeDump();
    if (d == nullptr || s.pattern.empty()) return;

    try
    {
        auto restored = dtk::PatternKit::fromBytes (s.pattern, d->device);
        if (! s.second.empty())
        {
            restored.second.push_back (dtk::PatternKit::fromBytes (s.second, d->device));
            restored.extraSteps = s.extraSteps;
        }
        d->patternKit = std::move (restored);
        d->refreshContent();
    }
    catch (const std::exception& e)
    {
        setStatus (juce::String ("could not restore that step: ") + e.what(), true);
        return;
    }

    // Undoing must not throw you back to page 1.
    const int track = grid.getSelectedTrack(), step = grid.getSelectedStep();
    editor = std::make_unique<dtk::PatternEditor> (*d->patternKit);
    grid.setEditor (editor.get());
    grid.setSelection (track, step);

    refreshHeaderFields();
    refreshInspector();
    refreshEngine();
    grid.repaint();
    dirty = bankDirty = true;
    refreshBankBar();
    tellHost();
}

void MainComponent::loadGrooveSidecar (const juce::File& patternFile)
{
    groove = dtk::Groove {};
    if (patternFile == juce::File()) return;

    const auto path = dtk::Groove::sidecarPathFor (
        patternFile.getFullPathName().toStdString());

    if (dtk::Groove::loadFrom (path, groove))
        setStatus ("Loaded groove settings from "
                   + juce::File (path).getFileName());
}

void MainComponent::saveGrooveSidecar (const juce::File& patternFile) const
{
    if (patternFile == juce::File()) return;

    const auto path = dtk::Groove::sidecarPathFor (
        patternFile.getFullPathName().toStdString());

    if (groove.isDefault())
    {
        // Nothing to say: do not leave an empty file lying beside the pattern.
        juce::File (path).deleteFile();
        return;
    }
    groove.saveTo (path);
}

juce::File MainComponent::stepsSidecarFor (const juce::File& patternFile)
{
    return patternFile.getSiblingFile (patternFile.getFileName() + ".steps");
}

juce::String MainComponent::loadStepsSidecar (const juce::File& patternFile,
                                              std::vector<dtk::ElkDump>& into)
{
    const auto file = stepsSidecarFor (patternFile);
    if (! file.existsAsFile()) return {};

    std::string error;
    dtk::readSecondHalves (file.loadFileAsString().toStdString(), into, error);
    return error.empty() ? juce::String()
                         : file.getFileName() + ": " + juce::String (error)
                           + ", so some of steps 65-128 are missing.";
}

juce::String MainComponent::saveStepsSidecar (const juce::File& patternFile) const
{
    const auto file = stepsSidecarFor (patternFile);
    const auto text = dtk::writeSecondHalves (dumps);

    const bool ok = text.empty() ? (! file.exists() || file.deleteFile())
                                 : file.replaceWithText (juce::String (text));
    return ok ? juce::String() : "could not write " + file.getFullPathName()
                                 + " - steps 65-128 are NOT saved.";
}

void MainComponent::registerUndoSnapshot()
{
    if (editor == nullptr) return;
    history.recordBeforeChange (captureSnapshot());
}

void MainComponent::undo()
{
    if (editor == nullptr) return;
    if (auto previous = history.undo (captureSnapshot()))
    {
        applySnapshot (*previous);
        live.newUndoStep();
        setStatus ("Undo.");
    }
}

void MainComponent::redo()
{
    if (editor == nullptr) return;
    if (auto next = history.redo (captureSnapshot()))
    {
        applySnapshot (*next);
        live.newUndoStep();
        setStatus ("Redo.");
    }
}

void MainComponent::aboutToEdit()
{
    registerUndoSnapshot();
}

void MainComponent::markDirty()
{
    dirty = bankDirty = true;
    refreshBankBar();
    tellHost();

    // Every edit restarts the countdown, so a burst of edits sends once.
    if (autoSendArmed) autoSendCountdown = autoSendTicks;
}

void MainComponent::setStatus (const juce::String& text, bool isError)
{
    statusLabel.setText (text, juce::dontSendNotification);
    statusLabel.setColour (juce::Label::textColourId,
                           isError ? errCol : textCol.withAlpha (0.75f));
}

void MainComponent::loadDumps (std::vector<dtk::ElkDump> newDumps,
                               const juce::String& sourceName)
{
    int index = -1;
    for (size_t i = 0; i < newDumps.size(); ++i)
        if (newDumps[i].patternKit.has_value()) { index = (int) i; break; }

    if (index < 0)
    {
        juce::String detail;
        for (const auto& d : newDumps)
            if (! d.parseError.empty())
                detail += "\n" + juce::String (d.typeName()) + ": " + d.parseError;

        juce::AlertWindow::showMessageBoxAsync (
            juce::MessageBoxIconType::WarningIcon, "No pattern found",
            sourceName + " contains no pattern dump this app can read." + detail);
        return;
    }

    live.end();                         // what it still has belongs to the old one
    dumps = std::move (newDumps);
    activeDumpIndex = index;
    auto& kit = *dumps[(size_t) index].patternKit;
    const bool each = dtk::takeTrackLengths (kit, groove);
    editor = std::make_unique<dtk::PatternEditor> (*dumps[(size_t) index].patternKit);
    grid.setEditor (editor.get());
    selectedTrack.store (0);
    dirty = bankDirty = bankMatchesFile = false;

    // An undo across a document boundary would be nonsense.
    history.clear();

    refreshHeaderFields();
    refreshInspector();
    refreshEngine();
    resized();
    refreshBankBar();

    const auto v = dumps[(size_t) index].patternKit->pattern.version.value;
    setStatus (sourceName + " loaded - storage version " + juce::String (v)
               + ", " + juce::String ((int) dumps.size()) + " message(s)"
               + (each ? ". Its tracks have lengths of their own." : "")
               + (kit.pattern.hasOtherSpeeds()
                      ? " Its SCALE is not 1x: the Digitakt plays it at another speed." : ""));
}

void MainComponent::refreshHeaderFields()
{
    if (editor == nullptr) return;
    nameEditor.setText (editor->name(), juce::dontSendNotification);
    if (! link.enabled()) tempoSlider.setValue (editor->tempo(), juce::dontSendNotification);
    lengthSlider.setRange (1.0, (double) editor->stepCount(), 1.0);
    updateLengthField();
    grid.refreshPages();
    if (auto* d = activeDump())
    {
        slotSlider.setValue (d->index, juce::dontSendNotification);
        followSlot (d->index);
    }
}

void MainComponent::refreshInspector()
{
    if (editor == nullptr) { inspectorLabel.setText ({}, juce::dontSendNotification); return; }

    const int t = grid.getSelectedTrack(), s = grid.getSelectedStep();
    const auto step = editor->get (t, s);
    const auto& track = editor->patternKit().pattern.tracks[(size_t) t];

    auto opt = [] (const std::optional<int>& v, const juce::String& fallback)
    {
        return v.has_value() ? juce::String (*v) : fallback;
    };

    juce::String text;
    text << dtk::trackLabel (t) << "  step " << juce::String (s + 1).paddedLeft (' ', 2)
         << "   trig " << (step.trig ? "ON " : "off")
         << "   note " << (step.note.has_value()
                             ? juce::String (*step.note) + " " + dtk::noteName (*step.note)
                             : "- (track default " + juce::String (track.defaultNote()) + ")")
         << "   vel " << opt (step.velocity,
                              "- (default " + juce::String (track.defaultVelocity()) + ")")
         << "   len " << opt (step.length, "-")
         << "   chance " << juce::String (juce::roundToInt (
                groove.tracks[(size_t) juce::jlimit (0, 15, t)].probabilityAt (s) * 100.0)) << "%"
         << "   sample " << opt (step.sampleLock, editor->isAudioTrack (t)
                                 ? "- (track " + juce::String (editor->sampleSlot (t)) + ")" : juce::String ("-"))
         << "   sound pool " << opt (step.sampleSlot, "-");

    inspectorLabel.setText (text, juce::dontSendNotification);
}

void MainComponent::openOutputPort (int i)
{
    const bool valid = juce::isPositiveAndBelow (i, outputs.size());
    const bool emulated = valid && DigitaktMidi::isEmulator (outputs[i]);
    if (emulated && midi.emulatorOpen()) return;

    // Nothing may go on using the port that is closed here.
    if (midiPlaying.load()) stopMidiPlayback();
    midiSink.output.store (nullptr);
    samplesPanel.setMidiOutput (nullptr);
    requester.setOutput (nullptr);
    if (midi.emulatorOpen())            // it was the input, too
    {
        midi.closeInput();
        inputPortBox.setSelectedId (0, juce::dontSendNotification);
    }
    midi.closeOutput();
    midi.closeRawPort();
    outputPortBox.setSelectedItemIndex (i, juce::dontSendNotification);
    remotePanel.setConnected (false, {});
    if (! valid) return;

    if (! midi.openOutput (outputs[i].identifier))
    {
        outputPortBox.setSelectedId (0, juce::dontSendNotification);
        setStatus ("could not open " + outputs[i].name + " for output", true);
        return;
    }
    DTK_LOG ("midi", "output opened: " + outputs[i].name);
    samplesPanel.setMidiOutput (midi.rawOutput());
    requester.setOutput (midi.rawOutput());
    midiSink.output.store (midi.rawOutput());
    remotePanel.setConnected (true, outputs[i].name);

    if (emulated)       // both directions; emulatorChanged tells the rest
    {
        openInputPort (DigitaktMidi::indexOfEmulator (inputs));
        return;
    }

    // Knowing the OS tells us which storage version to write.
    samplesPanel.identifyDevice();

    // Bulk dumps go over rawmidi, which is the only Linux path that can report
    // whether 31 KB actually left the machine. Opening it happens on a worker
    // thread: this enumerates ALSA cards and opens a hardware port, and nothing
    // that touches a driver belongs on the thread that draws the UI.
    openRawPortInBackground();
}

void MainComponent::openInputPort (int i)
{
    if (! juce::isPositiveAndBelow (i, inputs.size())) return;
    if (DigitaktMidi::isEmulator (inputs[i]) && ! midi.emulatorOpen())
    {
        openOutputPort (DigitaktMidi::indexOfEmulator (outputs));   // comes back here
        return;
    }
    midi.closeInput();
    inputPortBox.setSelectedItemIndex (i, juce::dontSendNotification);
    DTK_LOG ("midi", "opening input: " + inputs[i].name);
    if (! midi.openInput (inputs[i].identifier))
        setStatus ("could not open " + inputs[i].name + " for input", true);
}

void MainComponent::setRestart (int steps)
{
    if (steps == groove.restart) return;
    registerUndoSnapshot();
    groove.restart = steps;
    markDirty();
    refreshEngine();
    grid.repaint();
    setStatus (steps > 0 ? "All tracks start over every " + juce::String (steps) + " steps (M.LEN on the Digitakt)."
                         : juce::String ("Tracks with a length of their own never start over (M.LEN = INF on the Digitakt)."));
}

void MainComponent::openEmulator()
{
    if (midi.emulatorOpen()) { showEmulator(); return; }      // closing its window switches it off
    refreshMidiPorts();
    if (const int i = DigitaktMidi::indexOfEmulator (outputs); i >= 0) openOutputPort (i);
    else if (DigitaktMidi::indexOfDigitakt (outputs) >= 0)
        setStatus ("A real Digitakt is connected; the emulated one is for when there is none.");
    else setUpEmulator();
}

namespace
{
    /** The front of the emulated Digitakt. Closing it switches it off. */
    struct EmulatorWindow : juce::DocumentWindow
    {
        EmulatorWindow (EmulatedDigitakt& d, std::function<void()> whenClosed)
            : DocumentWindow ("Emulated Digitakt", juce::Colour (0xff121519), minimiseButton | closeButton, false), closed (std::move (whenClosed))
        {
            setUsingNativeTitleBar (true);
            setContentOwned (new PanelComponent (d), true);
            setResizable (true, false);
            shape.setFixedAspectRatio ((double) PanelComponent::baseWidth / PanelComponent::baseHeight);
            shape.setMinimumSize (PanelComponent::baseWidth / 2, PanelComponent::baseHeight / 2);
            setConstrainer (&shape);
            centreWithSize (getWidth(), getHeight());
            addToDesktop();
            setVisible (true);
            showAppIcon (*this);
        }
        ~EmulatorWindow() override { setConstrainer (nullptr); }
        // Not from inside its own callback.
        void closeButtonPressed() override { juce::MessageManager::callAsync (closed); }

        juce::ComponentBoundsConstrainer shape;
        std::function<void()> closed;
    };
}

void MainComponent::showEmulator()
{
    if (emulatorWindow == nullptr)
        emulatorWindow = std::make_unique<EmulatorWindow> (midi.emulator.instrument,
            [safe = juce::Component::SafePointer<MainComponent> (this)] { if (safe != nullptr && safe->midi.emulatorOpen()) safe->openOutputPort (-1); });
    emulatorWindow->setMinimised (false);
    emulatorWindow->toFront (true);
}

void MainComponent::emulatorChanged()
{
    using State = EmulatorLink::State;
    const auto state = midi.emulator.state();
    const auto text = midi.emulator.text();
    if (state == State::starting) setStatus ("Starting the emulated Digitakt... " + text);
    if (state == State::running)  setStatus ("The emulated Digitakt is running: " + text + ". It follows this transport.");
    // It plays along from the start, as the Remote tab shows. One that has been
    // restarted, for samples or another OS, comes in again.
    if (state == State::running && ! emulatorRan && midi.emulatorOpen())
    {
        remotePanel.joinEmulator();
        engine.rejoinRemote();
        emulatorCheck = juce::Time::getMillisecondCounter() + 500;
        followedSlot = -1;
        if (const auto* d = activeDump()) followSlot (d->index);
    }
    emulatorRan = state == State::running;
    if (state == State::failed)   setStatus ("The emulated Digitakt stopped: " + text, true);
    if (state == State::off)      setStatus ("The emulated Digitakt is off.");
    // It can be through with starting before this hears of it.
    if (! midi.emulatorOpen()) emulatorWindow.reset();
    else if (emulatorWindow == nullptr && (state == State::starting || state == State::running)) showEmulator();
    commands.commandStatusChanged();
}

/** It goes on where it was switched off, which may have been while playing. One
    that stands still must not get a stop: it would be paused by that, and keep
    a pattern change for the next start. */
void MainComponent::stopEmulatorIfAlone()
{
    if (emulatorCheck == 0 || juce::Time::getMillisecondCounter() < emulatorCheck) return;
    emulatorCheck = 0;
    if (auto* o = midi.rawOutput(); o != nullptr && midi.emulatorOpen() && midi.emulator.playing() && ! engine.isPlaying())
        o->sendMessageNow (juce::MidiMessage::midiStop());
}

void MainComponent::setUpEmulator()
{
    if (emulatorSetup.busy()) { setStatus ("The emulated Digitakt is being set up already."); return; }
    chooser = std::make_unique<juce::FileChooser> ("Choose the Digitakt OS file from elektron.se (.syx)",
                                                   EmulatedDigitakt::whereToLook(), "*.syx");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [this] (const juce::FileChooser& fc)
    {
        const auto file = fc.getResult();
        if (file == juce::File()) return;
        offerEmulatorOs (file);
    });
}

/** Asks first where unsaved work on the emulated Digitakt would be lost. */
void MainComponent::offerEmulatorOs (const juce::File& file)
{
    if (emulatorSetup.busy()) { setStatus ("The emulated Digitakt is being set up already."); return; }
    if (! midi.emulatorOpen() && ! EmulatedDigitakt::hasSession()) { setUpEmulator (file); return; }
    auto* above = settingsWindow != nullptr ? static_cast<juce::Component*> (settingsWindow.get()) : this;
    juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Emulated Digitakt", EmulatedDigitakt::aboutChangingOs(), "Change", "Cancel", above,
        juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<MainComponent> (this), file] (int ok) { if (ok != 0 && safe != nullptr) safe->setUpEmulator (file); }));
}

void MainComponent::setUpEmulator (const juce::File& file)
{
    if (midi.emulatorOpen())            // it runs: on with the other one
    {
        if (const auto r = EmulatedDigitakt::addOs (file); r.failed())
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Emulated Digitakt", r.getErrorMessage(), {}, this);
        else
            midi.emulator.instrument.changeOs();
        return;
    }
    setStatus ("Setting up the emulated Digitakt...");
    emulatorSetup.start (file,
        [this] (const juce::String& line) { setStatus (line); },
        [this] (const juce::String& problem)
    {
        if (problem.isNotEmpty())
        {
            setStatus ("The emulated Digitakt could not be set up.", true);
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Emulated Digitakt", problem, {}, this);
            return;
        }
        refreshMidiPorts();
        setStatus ("The emulated Digitakt is ready: Tools > Emulated Digitakt, or choose it as MIDI output.");
        // Whoever sets it up wants to see it, unless that was done in the settings.
        if (const int i = DigitaktMidi::indexOfEmulator (outputs); i >= 0 && settingsWindow == nullptr && outputPortBox.getSelectedItemIndex() < 0) openOutputPort (i);
    });
}

void MainComponent::refreshMidiPorts()
{
    const auto newOutputs = midi.outputDevices();
    const auto newInputs  = midi.inputDevices();

    auto sameNames = [] (const juce::Array<juce::MidiDeviceInfo>& a,
                         const juce::Array<juce::MidiDeviceInfo>& b)
    {
        if (a.size() != b.size()) return false;
        for (int i = 0; i < a.size(); ++i)
            if (a[i].identifier != b[i].identifier) return false;
        return true;
    };

    if (sameNames (newOutputs, outputs) && sameNames (newInputs, inputs)) return;

    outputs = newOutputs;
    inputs  = newInputs;

    outputPortBox.clear (juce::dontSendNotification);
    inputPortBox .clear (juce::dontSendNotification);

    for (int i = 0; i < outputs.size(); ++i)
        outputPortBox.addItem ("out: " + outputs[i].name, i + 1);
    for (int i = 0; i < inputs.size(); ++i)
        inputPortBox.addItem ("in: " + inputs[i].name, i + 1);

    if (outputs.isEmpty()) outputPortBox.setTextWhenNoChoicesAvailable ("no MIDI outputs");
    if (inputs.isEmpty())  inputPortBox .setTextWhenNoChoicesAvailable ("no MIDI inputs");

    // Pick the Digitakt automatically so the common case needs no setup. Not in
    // a plugin: the DAW, or another instance, may be using the port.
    if (host != nullptr) return;
    if (midi.emulatorOpen())            // a real one plugged in does not cut it off
    {
        outputPortBox.setSelectedItemIndex (DigitaktMidi::indexOfEmulator (outputs), juce::dontSendNotification);
        inputPortBox .setSelectedItemIndex (DigitaktMidi::indexOfEmulator (inputs),  juce::dontSendNotification);
        if (DigitaktMidi::indexOfDigitakt (outputs) >= 0)
            setStatus ("A Digitakt was connected. Choose it at the top to use it instead of the emulated one.");
        return;
    }
    const int o = DigitaktMidi::indexOfDigitakt (outputs);
    const int i = DigitaktMidi::indexOfDigitakt (inputs);
    if (o >= 0) outputPortBox.setSelectedItemIndex (o, juce::sendNotification);
    if (i >= 0) inputPortBox .setSelectedItemIndex (i, juce::sendNotification);
}

int MainComponent::defaultRepetitions() const
{
    // Enough passes for a multirhythm to come full circle, if that is sane.
    return editor == nullptr ? 1 : juce::jmax (1, groove.passesUntilAligned (editor->length(), 16));
}

void MainComponent::setLinkEnabled (bool on)
{
    engine.stop();
    link.setEnabled (on, editor != nullptr ? editor->tempo() : 120.0);
    sound.link = on;
    updateTempoField();
    setStatus (on ? "Ableton Link is on. The tempo is shared, and Play waits for the next bar."
                  : "Ableton Link is off.");
}

void MainComponent::updateTempoField()
{
    const bool on = link.enabled();
    const auto text = on ? "Link " + juce::String (link.peers()) : juce::String ("Tempo");
    if (tempoLabel.getText() != text)
        tempoLabel.setText (text, juce::dontSendNotification);

    if (on != tempoIsLinks)
    {
        tempoIsLinks = on;
        const juce::Colour orange (0xffff7a1a);
        tempoLabel.setTooltip (on ? "Ableton Link is on, with this many other programs" : "");
        tempoLabel.setColour (juce::Label::textColourId, on ? orange : textCol.withAlpha (0.7f));
        tempoSlider.setRange (30.0, 300.0, on ? 0.1 : 0.5);
        if (! on && editor != nullptr)
            tempoSlider.setValue (editor->tempo(), juce::dontSendNotification);
    }
    auto* focused = juce::Component::getCurrentlyFocusedComponent();
    if (on && ! tempoSlider.isMouseButtonDown (true)
        && ! (dynamic_cast<juce::TextEditor*> (focused) != nullptr && tempoSlider.isParentOf (focused)))
        tempoSlider.setValue (link.tempo(), juce::dontSendNotification);
}

void MainComponent::updateLengthField()
{
    if (editor == nullptr) return;

    // A number being typed keeps the target it was started with. Shift is
    // held to click into the field; it need not be held while typing.
    auto* focused = juce::Component::getCurrentlyFocusedComponent();
    if (dynamic_cast<juce::TextEditor*> (focused) != nullptr && lengthSlider.isParentOf (focused))
        return;

    const int track = grid.getSelectedTrack();
    lengthIsForTrack = juce::ModifierKeys::getCurrentModifiersRealtime().isShiftDown()
                    && juce::Process::isForegroundProcess();

    const int value = lengthIsForTrack ? groove.trackLength (track, editor->length())
                                       : editor->length();
    const auto text = lengthIsForTrack ? juce::String (dtk::trackLabel (track)) + " len"
                                       : juce::String ("Length");

    if ((int) lengthSlider.getValue() != value)
        lengthSlider.setValue (value, juce::dontSendNotification);

    if (lengthLabel.getText() != text)
    {
        const juce::Colour orange (0xffff7a1a);
        lengthLabel.setText (text, juce::dontSendNotification);
        lengthLabel.setColour (juce::Label::textColourId,
                               lengthIsForTrack ? orange : textCol.withAlpha (0.7f));
        lengthSlider.setColour (juce::Slider::textBoxTextColourId,
                                lengthIsForTrack ? orange : textCol);
    }
}

void MainComponent::setLengthFromField (int steps)
{
    if (editor == nullptr) return;
    registerUndoSnapshot();

    if (lengthIsForTrack)
    {
        const int track = grid.getSelectedTrack();
        const auto name = juce::String (dtk::trackLabel (track));

        // The pattern's own length means "follow the pattern" again, which is
        // also the way back.
        const bool follows = steps == editor->length();
        groove.tracks[(size_t) juce::jlimit (0, 15, track)].length = follows ? 0 : steps;

        juce::String note = follows ? name + " follows the pattern again."
                                    : name + " loops every " + juce::String (steps) + " steps.";
        if (groove.anyTrackLengths())
        {
            const int passes = groove.passesUntilAligned (editor->length());
            note << (passes > 0 ? " All tracks meet again after " + juce::String (passes)
                                      + (passes == 1 ? " pass" : " passes") + " of the pattern."
                                : juce::String (" The tracks practically never line up again."));
        }
        setStatus (note);
    }
    else
        editor->setLength (steps);

    markDirty();
    refreshEngine();
    grid.refreshPages();
    grid.repaint();
}

void MainComponent::timerCallback()
{
    updateLengthField();
    updateTempoField();
    updateWindowTitle();
    live.service();
    bankBar.showTransport (engine.isPlaying(), live.mode() == LiveRecorder::Mode::record,
                           live.mode() == LiveRecorder::Mode::overdub);
    stopEmulatorIfAlone();

    // Link can start the pattern from elsewhere.
    if (engine.isPlaying())
    {
        showingPlayhead = true;
        grid.setPlayhead (engine.currentStep(), engine.stepsSinceStart());
    }
    else if (showingPlayhead)
    {
        // The engine stopped on its own at the end of a non-looping pass.
        showingPlayhead = false;
        grid.setPlayhead (-1);
    }

    // A plugin that changed its layout (a preset switch, usually) is prepared
    // again here, on the message thread, never in the audio callback.
    if (rack.takeNeedsReprepare())
        rack.reprepareChangedSlots();

    // The audio thread flags a completed pass; the chain advances here, on
    // the message thread, where it is safe to touch the dumps.
    if (engine.takeWrapped())
        handlePatternWrapped();

    if (autoSendArmed && autoSendCountdown > 0 && --autoSendCountdown == 0)
        autoSendNow();

    if (--portScanCountdown <= 0 && (host == nullptr || isShowing()))
    {
        portScanCountdown = portScanTicks;
        refreshMidiPorts();
    }
}

//==============================================================================
void MainComponent::selectionChanged (int track, int) { selectedTrack.store (track); refreshInspector(); }

void MainComponent::patternEdited()
{
    markDirty();
    refreshHeaderFields();
    refreshInspector();
    refreshEngine();
}

void MainComponent::refreshEngine()
{
    if (editor == nullptr) return;
    if (switchAtLoop) engine.queuePattern (editor->patternKit(), groove);
    else              engine.updateFromPattern (editor->patternKit(), groove);
    arrangePanel.refresh();

    // Show which pool slots this pattern actually reaches for.
    std::vector<int> used;
    const auto& pk = editor->patternKit();
    for (int t = 0; t < 8 && t < (int) pk.kit.sounds.size(); ++t)
    {
        const int s = pk.kit.sounds[(size_t) t].sampleSlot;
        if (s > 0) used.push_back (s);
        for (int i = 0; i < editor->stepCount(); ++i)
            if (const auto lock = pk.sampleLockAt (t, i))
                used.push_back (*lock);
    }
    std::sort (used.begin(), used.end());
    used.erase (std::unique (used.begin(), used.end()), used.end());
    poolPanel.setSlotsInUse (used);

    // MIDI tracks 9-16 map onto instrument slots 0-7.
    std::vector<int> midiUsed;
    for (int t = 8; t < (int) pk.pattern.tracks.size() && t < 16; ++t)
        if (pk.anyTrigsOn (t))
            midiUsed.push_back (t - 8);
    instrumentsPanel.setTracksInUse (midiUsed);
}

int MainComponent::detectedModelId()
{
    // What the editor last saw on the wire, if anything. The instrument does
    // not answer while it waits in OS UPGRADE mode, so this is a memory of a
    // normal connection, never a live check.
    if (auto* dump = activeDumpConst())
        return dtk::dumpCode (dump->device);
    return -1;
}

bool MainComponent::instrumentBusy()
{
    // Anything that would put traffic on the same port while an OS is going
    // down it. Receiving and the auto-send debounce both qualify.
    return midi.isReceiving() || autoSendArmed || rawProbeRunning.load();
}

bool MainComponent::audioRunning()
{
    return host != nullptr || (audioReady && audioDevices.getCurrentAudioDevice() != nullptr);
}

bool MainComponent::audioInputAvailable()
{
    if (host != nullptr || ! audioRunning()) return false;
    auto* d = audioDevices.getCurrentAudioDevice();
    return d != nullptr && d->getActiveInputChannels().countNumberOfSetBits() > 0;
}

void MainComponent::recordingStateChanged()
{
    // The tap is attached only while something needs it, so an idle editor
    // does not pay for the bus collection on every block.
    engine.setAudioTap (recorder.needsTap() ? &recorder : nullptr);
    recordPanel.refresh();
}

juce::File MainComponent::recordingFolder()
{
    if (currentFile.existsAsFile()) return currentFile.getParentDirectory();
    return juce::File::getSpecialLocation (juce::File::userHomeDirectory);
}

void MainComponent::poolChanged()
{
    refreshEngine();
    grid.repaint();
    tellHost();

    // The phrase lanes choose from the pool, so a slot that was just filled
    // has to appear in their menus - otherwise the only choice is "(no loop)"
    // and the tab looks broken.
    arrangePanel.refresh();
    recordPanel.refresh();
}

void MainComponent::instrumentsChanged()
{
    refreshEngine();
    grid.repaint();
    tellHost();
}

juce::StringArray MainComponent::patternNames()
{
    juce::StringArray names;
    for (size_t i = 0; i < dumps.size(); ++i)
    {
        if (! dumps[i].patternKit.has_value()) continue;
        const auto name = juce::String (dumps[i].patternKit->name()).trim();
        names.add ("slot " + juce::String (dumps[i].index)
                   + (name.isEmpty() ? "" : "  " + name));
    }
    return names;
}

void MainComponent::chainChanged()
{
    tellHost();
    arrangePanel.refresh();
    if (chain.enabled && ! chain.empty())
        setStatus ("Chain armed: " + juce::String ((int) chain.size())
                   + " entries, switching at each loop point.");
}

void MainComponent::phraseChanged()
{
    markDirty();
    refreshEngine();
}

void MainComponent::queuePatternForChain (int patternIndex)
{
    if (patternIndex < 0 || patternIndex >= (int) dumps.size()) return;
    if (! dumps[(size_t) patternIndex].patternKit.has_value()) return;

    auto kit = *dumps[(size_t) patternIndex].patternKit;
    auto g = groove;
    if (patternIndex != activeDumpIndex)
    {
        // Swing and the like are for all of them, lengths each one's own.
        for (auto& t : g.tracks) t.length = 0;
        g.restart = 0;
        dtk::takeTrackLengths (kit, g);
    }
    engine.queuePattern (kit, g);
}

void MainComponent::handlePatternWrapped()
{
    if (! chain.enabled || chain.empty()) return;

    const int next = chain.advance();
    if (next < 0) return;

    queuePatternForChain (next);
    arrangePanel.refresh();

    // The instrument follows the chain too, if the user asked for that.
    if (remotePanel.followEnabled())
        if (next < (int) dumps.size())
            sendProgramChange (dumps[(size_t) next].index + 1);
}

/** The instrument changes its pattern along with the Slot field. */
void MainComponent::followSlot (int index)
{
    if (! remotePanel.followEnabled() || midi.rawOutput() == nullptr) { followedSlot = -1; return; }
    // While a chain plays, the instrument goes by that.
    if (index == followedSlot || (chain.enabled && ! chain.empty() && engine.isPlaying())) return;
    followedSlot = index;
    midi.rawOutput()->sendMessageNow (juce::MidiMessage::programChange (programChannel, juce::jlimit (0, 127, index)));
}

void MainComponent::externalMidiChanged (bool enabled, int baseChannel)
{
    engine.setExternalMidiInput (enabled, baseChannel);

    if (! enabled) { setStatus ("Live MIDI input to the instruments is off."); return; }

    if (! midi.inputOpen())
    {
        setStatus ("Choose a MIDI input port at the top of the window - without one there "
                   "is nothing for the Digitakt to play the instruments with.", true);
        return;
    }
    setStatus ("M1-M8 will follow the Digitakt on channels "
               + juce::String (baseChannel) + "-"
               + juce::String (juce::jmin (16, baseChannel + 7))
               + ". Set those channels on the machine under MIDI CONFIG > CHANNELS.");
}

void MainComponent::pluginAudioChanged (bool enabled)
{
    engine.setPluginAudioEnabled (enabled);
    showAudioSwitches();
}

void MainComponent::sampleAudioChanged (bool enabled)
{
    engine.setLocalAudioEnabled (enabled);
    showAudioSwitches();
}

void MainComponent::liveMidiReceived (const juce::MidiMessage& m)
{
    // Called on the MIDI thread: hand straight to the engine's collector,
    // which is built for exactly this hand-off.
    engine.handleExternalMidi (m);
    LiveRecorder::route (engine, m, midi.inputIsDigitakt(), selectedTrack.load());
}

//==============================================================================
void MainComponent::remoteConfigChanged (SequencerEngine::RemoteConfig c)
{
    engine.setRemoteConfig (c);
    if (c.enabled && ! midi.emulatorOpen())
        setStatus ("Driving the Digitakt: clock and trigs go out on channels "
                   + juce::String (c.firstTrackChannel) + "-"
                   + juce::String (juce::jmin (16, c.firstTrackChannel + 7))
                   + ". Edits are audible on the next pass.");
}

void MainComponent::localAudioChanged (bool enabled)
{
    engine.setLocalAudioEnabled (enabled);
    showAudioSwitches();
}

void MainComponent::autoSendChanged (bool enabled)
{
    autoSendArmed = enabled;
    autoSendCountdown = 0;

    if (! enabled) { setStatus ("Auto-send off."); return; }

    const auto* d = const_cast<const MainComponent*> (this)->activeDumpConst();
    setStatus ("Auto-send armed - the pattern will be uploaded to slot "
               + juce::String (d != nullptr ? d->index : 0)
               + " two seconds after each edit.");
}

/** Uploads the current pattern to its slot. Used by the auto-send debounce. */
void MainComponent::autoSendNow()
{
    auto* d = activeDump();
    if (d == nullptr || ! midi.outputOpen()) return;

    d->refreshContent();
    if (midi.emulatorOpen()) { sendToEmulator(); return; }

    juce::String error, via;
    if (midi.send (*d, error, &via))
        setStatus ("Auto-sent to slot " + juce::String (d->index) + " via " + via
                   + " - the Digitakt must be at WAITING DATA to accept it."
                   + (d->patternKit.has_value() && d->patternKit->isLong()
                        ? " Steps 1-64 only: use Send for 65-128." : ""));
    else
        setStatus ("Auto-send failed: " + error, true);
}

void MainComponent::sendProgramChange (int patternSlot)
{
    auto* out = midi.rawOutput();
    if (out == nullptr) { setStatus ("No MIDI output is open.", true); return; }

    constexpr int channel = programChannel;
    out->sendMessageNow (juce::MidiMessage::programChange (channel, patternSlot - 1));

    setStatus ("Sent program change " + juce::String (patternSlot - 1)
               + " (pattern " + juce::String (patternSlot) + ") on channel "
               + juce::String (channel)
               + " - the Digitakt queues it until the current pattern ends.");
}

void MainComponent::sendControlChange (int channel, int cc, int value)
{
    auto* out = midi.rawOutput();
    if (out == nullptr) { setStatus ("No MIDI output is open.", true); return; }
    out->sendMessageNow (juce::MidiMessage::controllerEvent (channel, cc, value));
    setStatus ("Sent CC " + juce::String (cc) + " = " + juce::String (value)
               + " on channel " + juce::String (channel));
}

void MainComponent::togglePlay()
{
    if (! audioReady)
    {
        juce::AlertWindow::showMessageBoxAsync (
            juce::MessageBoxIconType::InfoIcon, "No audio output",
            "Local playback needs an audio output, and none could be opened at "
            "startup.\n\n"
            + (audioStartupError.isEmpty() ? juce::String ("No device was found.")
                                           : audioStartupError)
            + "\n\nEverything else - editing, MIDI import, and talking to the "
              "Digitakt - works without it. Open File > Settings to choose a device.");
        return;
    }
    if (link.enabled())
    {
        const bool on = ! engine.isPlaying();
        if (on) refreshEngine();
        link.requestPlay (on);
        if (! on)                   setStatus ("Stopped.");
        else if (link.peers() > 0)  setStatus ("Starts with the next bar of the Link session.");
        else                        setStatus ("Playing. No other Link program is on the network yet.");
        return;
    }
    if (engine.isPlaying())
    {
        engine.stop();
        showingPlayhead = false;
        grid.setPlayhead (-1);
        return;
    }

    if (editor == nullptr) return;
    refreshEngine();

    if (pool.numLoaded() == 0)
        setStatus ("Playing, but the sample pool is empty - load audio in the "
                   "Sample pool tab to hear anything.");
    else
        setStatus ("Playing at " + juce::String (editor->tempo(), 1) + " BPM.");

    engine.start();
    showingPlayhead = true;
}

void MainComponent::playPressed()
{
    if (live.mode() != LiveRecorder::Mode::off)
    {
        live.end();
        setStatus (LiveRecorder::describe (LiveRecorder::Mode::off));
    }
    if (! engine.isPlaying()) togglePlay();
}

void MainComponent::stopPressed()
{
    if (engine.isPlaying()) togglePlay();
    else if (link.enabled()) link.requestPlay (false);      // it may be waiting for the bar
    live.end();
}

void MainComponent::recordPressed (LiveRecorder::Mode mode)
{
    if (editor == nullptr) return;
    if (live.mode() == mode) { playPressed(); return; }
    if (chain.enabled && ! chain.empty())
    {
        setStatus ("Switch the chain off on the Arrange tab first: it plays other patterns than the one shown here.", true);
        return;
    }
    if (! engine.isPlaying() && live.mode() == LiveRecorder::Mode::off) togglePlay();
    if (! engine.isPlaying() && ! link.enabled()) return;   // no sound card; it has said so
    live.begin (mode);
    if (grid.isShowing()) grid.grabKeyboardFocus();         // for the keys 1-8
    setStatus (LiveRecorder::describe (mode));
}

void MainComponent::padPlayed (int track)
{
    if (editor == nullptr) return;
    const auto& t = editor->patternKit().pattern.tracks[(size_t) track];
    engine.playLive (track, t.defaultNote(), t.defaultVelocity(), juce::Time::getMillisecondCounterHiRes());
}

void MainComponent::showAudioSwitches()
{
    // Three places show these; the engine is the one that counts.
    instrumentsPanel.setAudioSwitches (engine.localAudioEnabled(), engine.pluginAudioEnabled());
    remotePanel.setLocalAudio (engine.localAudioEnabled());
}

//==============================================================================
void MainComponent::showSettings()
{
    if (settingsWindow != nullptr) { settingsWindow->toFront (true); return; }

    // Not modal, so a pattern can keep playing while the sound is adjusted.
    struct Window : juce::DocumentWindow
    {
        Window (MainComponent& o)
            : DocumentWindow ("Settings", panelBg, DocumentWindow::closeButton, false), owner (o) {}
        void closeButtonPressed() override
        {
            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<MainComponent> (&owner)]
                { if (safe != nullptr) safe->settingsWindow = nullptr; });
        }
        bool keyPressed (const juce::KeyPress& key) override
        {
            if (key != juce::KeyPress::escapeKey) return DocumentWindow::keyPressed (key);
            closeButtonPressed();
            return true;
        }
        MainComponent& owner;
        juce::TooltipWindow tips { this, 500 };
    };

    auto panel = std::make_unique<SettingsPanel> (audioDevices, engine, sound,
                                                  static_cast<SettingsPanel::Listener&> (*this),
                                                  host != nullptr);
    panel->setSize (540, 600);          // finds its own height

    auto view = std::make_unique<juce::Viewport>();
    const int height = juce::jmin (panel->getHeight(), 700);
    view->setScrollBarsShown (true, false);
    view->setSize (panel->getWidth() + view->getScrollBarThickness(), height);
    view->setViewedComponent (panel.release(), true);

    settingsWindow = std::make_unique<Window> (*this);
    settingsWindow->setUsingNativeTitleBar (true);
    if (host == nullptr)
    {
        auto pages = std::make_unique<juce::TabbedComponent> (juce::TabbedButtonBar::TabsAtTop);
        pages->setTabBarDepth (28);
        pages->setOutline (0);
        pages->setSize (view->getWidth(), view->getHeight() + pages->getTabBarDepth());
        pages->addTab ("Sound", panelBg, view.release(), true);
        pages->addTab ("Emulator", panelBg, new EmulatorSettings ([this] (const juce::File& f) { offerEmulatorOs (f); }), true);
        settingsWindow->setContentOwned (pages.release(), true);
    }
    else settingsWindow->setContentOwned (view.release(), true);        // digiemu is its own plugin there
    settingsWindow->setResizable (false, false);
    settingsWindow->addKeyListener (shortcutListener());
    settingsWindow->centreAroundComponent (this, settingsWindow->getWidth(),
                                           settingsWindow->getHeight());
    // On the screen only now: X11 may still answer for a size it had before.
    settingsWindow->addToDesktop();
    settingsWindow->setVisible (true);
    showAppIcon (*settingsWindow);
}

void MainComponent::soundSettingsChanged()
{
    if (host != nullptr)
    {
        // The volume belongs to this instance and goes into the DAW's project.
        // The export format is everyone's; the rest of the file stays as it is.
        std::unique_ptr<juce::XmlElement> device;
        auto shared = SoundSettings::load (SoundSettings::file(), device);
        shared.exportRate = sound.exportRate;
        shared.wavBits = sound.wavBits;
        shared.save (SoundSettings::file(), std::move (device));
        tellHost();
        return;
    }

    std::unique_ptr<juce::XmlElement> device;
    if (! defaultSetup.has_value() || audioDevices.getAudioDeviceSetup() != *defaultSetup)
    {
        defaultSetup.reset();
        device = audioDevices.createStateXml();
    }
    if (! sound.save (SoundSettings::file(), std::move (device)))
        setStatus ("Could not save the settings to "
                   + SoundSettings::file().getFullPathName(), true);
}

void MainComponent::attachEngineToDevice()
{
    if (audioReady || audioDevices.getCurrentAudioDevice() == nullptr) return;
    audioDevices.addAudioCallback (&engine);
    audioReady = true;
    audioStartupError.clear();
    setStatus ("Audio output ready - F5 plays the pattern.");
}

void MainComponent::changeListenerCallback (juce::ChangeBroadcaster*)
{
    // Another device, rate or buffer, chosen on the settings page.
    attachEngineToDevice();
    refreshAudioOutputName();
    if (auto* d = audioDevices.getCurrentAudioDevice())
        DTK_LOG ("audio", "now " + d->getName()
                 + "  rate=" + juce::String (d->getCurrentSampleRate(), 0)
                 + " block=" + juce::String (d->getCurrentBufferSizeSamples()));
    if (settingsWindow != nullptr) soundSettingsChanged();
}

void MainComponent::lookForDevices()
{
    // An open device would be reported as busy and drop out of its own list,
    // so it is closed for the search.
    audioDevices.closeAudioDevice();
    for (auto* type : audioDevices.getAvailableDeviceTypes()) type->scanForDevices();
    audioDevices.restartLastAudioDevice();
    if (audioDevices.getCurrentAudioDevice() == nullptr)
        audioDevices.initialise (2, 2, nullptr, true);
    audioDevices.sendChangeMessage();
}

void MainComponent::restoreSoundDefaults()
{
    sound = {};
    sound.link = link.enabled();                 // switched in the Tools menu
    sound.linkStartStop = link.startStopSync();
    engine.setGain (sound.gain);
    engine.setLocalAudioEnabled (true);
    engine.setPluginAudioEnabled (true);
    showAudioSwitches();
    if (host != nullptr) { soundSettingsChanged(); return; }

    if (audioDevices.initialise (2, 2, nullptr, true).isNotEmpty())
        audioDevices.initialise (0, 2, nullptr, true);
    preferDigitaktRate();
    // JUCE goes on reporting the last device someone picked, so what the
    // defaults came to is noted here and not saved as a choice.
    defaultSetup = audioDevices.getAudioDeviceSetup();
    soundSettingsChanged();
}

void MainComponent::preferDigitaktRate()
{
    // Left alone, a device opens at 44100 Hz and every sample is converted.
    auto* d = audioDevices.getCurrentAudioDevice();
    if (d == nullptr || juce::roundToInt (d->getCurrentSampleRate()) == 48000
        || ! d->getAvailableSampleRates().contains (48000.0))
        return;
    auto setup = audioDevices.getAudioDeviceSetup();
    const auto before = setup;
    setup.sampleRate = 48000.0;
    if (audioDevices.setAudioDeviceSetup (setup, false).isNotEmpty())
        audioDevices.setAudioDeviceSetup (before, false);
}

double MainComponent::audioSampleRate()
{
    if (host != nullptr) return engine.currentSampleRate();
    auto* d = audioDevices.getCurrentAudioDevice();
    const double rate = d != nullptr ? d->getCurrentSampleRate() : 0.0;
    return rate > 0.0 ? rate : 48000.0;
}

void MainComponent::openRawPortInBackground()
{
    if (rawProbeRunning.exchange (true)) return;   // one probe at a time

    juce::Component::SafePointer<MainComponent> safe (this);

    juce::Thread::launch ([this, safe]
    {
        juce::String error;
        const bool ok = midi.openRawPortAutomatically (error);
        const auto id = midi.rawPortId();

        // Cleared here, on the worker, not in the callAsync below: the
        // destructor waits on this flag, and it waits on the message thread,
        // which is the thread that would have to run the callAsync.
        rawProbeRunning.store (false);

        juce::MessageManager::callAsync ([safe, ok, error, id]
        {
            if (auto* self = safe.getComponent())
            {
                if (ok)
                    self->setStatus ("Using raw MIDI " + id
                                     + " for pattern transfers.");
                else if (RawMidiOut::available())
                    self->setStatus ("Raw MIDI unavailable (" + error
                                     + ") - large dumps will use the sequencer "
                                       "port, which cannot confirm delivery.", true);
            }
        });
    });
}

void MainComponent::refreshAudioOutputName()
{
    if (host != nullptr) { instrumentsPanel.setAudioOutputName ("the DAW"); return; }
    auto* device = audioDevices.getCurrentAudioDevice();
    instrumentsPanel.setAudioOutputName (device != nullptr ? device->getName()
                                                           : juce::String());
}

//==============================================================================
void MainComponent::newPattern()
{
    withDiscardConfirmation ([this]
    {
        try
        {
            auto pk = dtk::blankPatternKit (deviceStorageVersion);
            std::vector<dtk::ElkDump> d { dtk::makePatternKitDump (pk, bankNumber - 1) };
            currentFile = juce::File();
            groove = dtk::Groove {};
            loadDumps (std::move (d), "New pattern");
        }
        catch (const std::exception& e)
        {
            setStatus (juce::String ("could not create a blank pattern: ") + e.what(), true);
        }
    });
}

//== patterns 01-99 ============================================================
juce::File MainComponent::bankFolder()
{
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
               .getChildFile ("Digitakt Patterns");
}

juce::File MainComponent::bankFile (int number)
{
    return bankFolder().getChildFile ("pattern-" + PatternBankBar::twoDigits (number) + ".json");
}

void MainComponent::refreshBankBar()
{
    const bool stored = bankFile (bankNumber).existsAsFile();
    juce::String text;
    if (stored && ! bankMatchesFile)
        text = "A different pattern is saved as " + PatternBankBar::twoDigits (bankNumber);
    else if (stored)
        text = bankDirty ? "Changed since it was saved" : "Saved";
    else
        text = bankDirty ? "Not saved yet" : "Empty";

    bankBar.show (bankNumber, stored, bankDirty, text);
}

void MainComponent::selectBankPattern (int number)
{
    if (number == bankNumber) return;
    live.end();

    if (activeDump() != nullptr)
    {
        auto& p = parked[bankNumber];
        p.groove      = groove;
        p.currentFile = currentFile;
        p.dirty       = dirty;
        p.bankDirty   = bankDirty;
        p.fromBank    = bankMatchesFile;
        editor.reset();                 // it points into the dumps about to move
        grid.setEditor (nullptr);
        p.dumps       = std::move (dumps);
        dumps.clear();
        activeDumpIndex = -1;
    }
    openBankPattern (number);
}

/** Shows a number: the copy parked in memory, else its file, else a blank. */
void MainComponent::openBankPattern (int number)
{
    bankNumber = number;
    const auto label = "Pattern " + PatternBankBar::twoDigits (number);

    // While playing, the new pattern comes in when the current one ends.
    const juce::ScopedValueSetter<bool> atLoop (switchAtLoop, engine.isPlaying());

    if (auto it = parked.find (number); it != parked.end())
    {
        auto entry = std::move (it->second);
        parked.erase (it);
        groove = entry.groove;
        currentFile = entry.currentFile;
        loadDumps (std::move (entry.dumps), label);
        dirty = entry.dirty;
        bankDirty = entry.bankDirty;
        bankMatchesFile = entry.fromBank;
        refreshBankBar();
        setStatus (label + (bankDirty ? " - with your unsaved changes." : "."));
        return;
    }

    juce::String problem;
    const auto file = bankFile (number);

    if (file.existsAsFile())
    {
        auto loaded = patternjson::read (file.loadFileAsString());
        if (loaded.kit.has_value())
        {
            auto notes = loaded.notes;
            notes.addArray (restoreSurroundings (loaded));

            groove = loaded.groove;
            currentFile = juce::File();
            const auto device = loaded.kit->pattern.version.device;
            loadDumps ({ dtk::makePatternKitDump (*loaded.kit, loaded.slot, device) }, label);
            bankMatchesFile = true;
            refreshBankBar();
            setStatus (notes.isEmpty() ? "Loaded " + file.getFileName() + "."
                                       : label + ": " + notes.joinIntoString ("; ") + ".",
                       ! notes.isEmpty());
            return;
        }
        problem = "Could not load " + file.getFileName() + " - " + loaded.error
                + ". The file is untouched.";
    }

    try
    {
        groove = dtk::Groove {};
        currentFile = juce::File();
        loadDumps ({ dtk::makePatternKitDump (dtk::blankPatternKit (deviceStorageVersion),
                                              number - 1) }, label);
        setStatus (problem.isNotEmpty() ? problem : label + " is empty.", problem.isNotEmpty());
    }
    catch (const std::exception& e)
    {
        setStatus (juce::String ("could not create a blank pattern: ") + e.what(), true);
    }
}

/** A pattern only refers to its samples and instruments. Samples are fetched
    back into empty pool slots; nothing already loaded is ever replaced. */
juce::StringArray MainComponent::restoreSurroundings (const patternjson::Loaded& loaded)
{
    juce::StringArray notes, missing;
    bool poolTouched = false;

    for (const auto& [slot, ref] : loaded.samples)
    {
        if (! SamplePool::isUsableSlot (slot) || ref.name.isEmpty()) continue;

        if (pool.slot (slot).empty())
        {
            juce::String error;
            if (juce::File::isAbsolutePath (ref.file)
                && pool.loadFromFile (slot, juce::File (ref.file), error))
                poolTouched = true;
            else
                missing.add (juce::String (slot) + " (" + ref.name + ")");
        }
        else if (pool.slot (slot).name != ref.name)
            notes.add ("slot " + juce::String (slot) + " holds " + pool.slot (slot).name
                       + ", not " + ref.name);
    }
    if (! missing.isEmpty())
        notes.add ("samples to load again: " + missing.joinIntoString (", "));

    for (int i = 0; i < PluginRack::numSlots; ++i)
        if (loaded.instruments[i].isNotEmpty()
            && (! rack.slotLoaded (i) || rack.slotName (i) != loaded.instruments[i]))
            notes.add ("M" + juce::String (i + 1) + " needs " + loaded.instruments[i]
                       + " (Instruments tab)");

    if (poolTouched) { poolPanel.refresh(); recordPanel.refresh(); }
    return notes;
}

void MainComponent::saveBankPattern()
{
    if (editor == nullptr) return;

    // The number may already hold something this pattern did not come from -
    // after opening a .syx here, say. That is the one case worth asking about.
    if (bankFile (bankNumber).existsAsFile() && ! bankMatchesFile)
    {
        juce::AlertWindow::showOkCancelBox (
            juce::MessageBoxIconType::WarningIcon,
            "Replace pattern " + PatternBankBar::twoDigits (bankNumber) + "?",
            "A different pattern is saved under this number. Saving replaces it.",
            "Replace", "Cancel", nullptr,
            juce::ModalCallbackFunction::create ([this, n = bankNumber] (int result)
            {
                if (result != 0 && n == bankNumber) writeBankPattern();
            }));
        return;
    }
    writeBankPattern();
}

void MainComponent::writeBankPattern()
{
    const auto file = bankFile (bankNumber);
    const auto made = bankFolder().createDirectory();
    if (made.failed())
    {
        setStatus ("could not create " + bankFolder().getFullPathName() + ": "
                   + made.getErrorMessage(), true);
        return;
    }

    patternjson::Context context;
    context.number = bankNumber;
    if (const auto* d = activeDumpConst()) context.slot = d->index;
    context.sample = [this] (int slot) -> patternjson::SampleRef
    {
        if (! SamplePool::isUsableSlot (slot) || pool.slot (slot).empty()) return {};
        const auto& s = pool.slot (slot);
        return { s.name, s.source == juce::File() ? juce::String() : s.source.getFullPathName() };
    };
    context.instrument = [this] (int i)
        { return rack.slotLoaded (i) ? rack.slotName (i) : juce::String(); };

    // replaceWithText goes through a temporary file, so a failed write leaves
    // the previous version in place.
    if (! file.replaceWithText (patternjson::write (editor->patternKit(), groove, context),
                                false, false, "\n"))
    {
        setStatus ("could not write " + file.getFullPathName(), true);
        return;
    }

    bankDirty = false;
    bankMatchesFile = true;
    refreshBankBar();
    setStatus ("Saved " + file.getFullPathName());
}

juce::StringArray MainComponent::unsavedPatterns() const
{
    std::map<int, bool> all;
    for (const auto& [n, p] : parked) all[n] = unsaved (p.dirty, p.bankDirty, p.dumps.size());
    all[bankNumber] = hasUnsavedChanges();

    juce::StringArray numbers;
    for (const auto& [n, is] : all) if (is) numbers.add (PatternBankBar::twoDigits (n));
    return numbers;
}

void MainComponent::openFile()
{
    withDiscardConfirmation ([this]
    {
    chooser = std::make_unique<juce::FileChooser> ("Open a Digitakt SysEx dump",
                                                   juce::File(), "*.syx");
    chooser->launchAsync (juce::FileBrowserComponent::openMode
                        | juce::FileBrowserComponent::canSelectFiles,
        [this] (const juce::FileChooser& fc)
        {
            const auto file = fc.getResult();
            if (file != juce::File()) loadFile (file);
        });
    });
}

bool MainComponent::loadFile (const juce::File& file)
{
    juce::MemoryBlock mb;
    if (! file.existsAsFile() || ! file.loadFileAsData (mb))
    {
        setStatus ("could not read " + file.getFullPathName(), true);
        return false;
    }
    const auto* p = static_cast<const uint8_t*> (mb.getData());

    try
    {
        auto parsed = dtk::parseSysExFile (dtk::Bytes (p, p + mb.getSize()));
        currentFile = file;
        loadGrooveSidecar (file);      // before loadDumps, which pushes to the engine
        const auto problem = loadStepsSidecar (file, parsed);
        loadDumps (std::move (parsed), file.getFileName());
        if (problem.isNotEmpty()) setStatus (problem, true);
        return true;
    }
    catch (const std::exception& e)
    {
        setStatus (file.getFileName() + ": " + e.what(), true);
        return false;
    }
}

void MainComponent::saveFile (bool saveAs)
{
    if (editor == nullptr) return;

    auto write = [this] (const juce::File& file)
    {
        if (auto* d = activeDump()) d->refreshContent();
        auto out = dumps;
        if (activeDumpIndex >= 0 && activeDumpIndex < (int) out.size())
            out[(size_t) activeDumpIndex] = dtk::withTrackLengths (out[(size_t) activeDumpIndex], groove);
        const auto bytes = dtk::buildSysExFile (out);
        if (file.replaceWithData (bytes.data(), bytes.size()))
        {
            currentFile = file;
            saveGrooveSidecar (file);

            // Half a save is not a save: stay dirty if the rest did not land.
            const auto problem = saveStepsSidecar (file);
            if (problem.isNotEmpty()) { setStatus (problem, true); return; }

            dirty = false;
            juce::String note = "wrote " + file.getFileName() + " ("
                              + juce::String ((int) bytes.size()) + " bytes)";
            if (stepsSidecarFor (file).existsAsFile())
                note << " and " << stepsSidecarFor (file).getFileName()
                     << " - keep the two together, it holds steps 65-128";
            setStatus (note);
        }
        else
        {
            setStatus ("could not write " + file.getFullPathName(), true);
        }
    };

    if (! saveAs && currentFile != juce::File()) { write (currentFile); return; }

    chooser = std::make_unique<juce::FileChooser> ("Save pattern as",
                                                   juce::File(), "*.syx");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode
                        | juce::FileBrowserComponent::warnAboutOverwriting,
        [write] (const juce::FileChooser& fc)
        {
            const auto file = fc.getResult();
            if (file != juce::File()) write (file);
        });
}

void MainComponent::importMidi()
{
    if (editor == nullptr) return;

    chooser = std::make_unique<juce::FileChooser> ("Import a MIDI file",
                                                   juce::File(), "*.mid;*.midi");
    chooser->launchAsync (juce::FileBrowserComponent::openMode
                        | juce::FileBrowserComponent::canSelectFiles,
        [this] (const juce::FileChooser& fc)
        {
            const auto file = fc.getResult();
            if (file == juce::File() || editor == nullptr) return;

            MidiImportOptions options;   // default: channel n -> track n
            juce::String error;
            const auto result = importMidiFile (file, *editor, options, error);

            if (error.isNotEmpty()) { setStatus (file.getFileName() + ": " + error, true); return; }

            markDirty();
            refreshHeaderFields();
            refreshInspector();
            grid.repaint();
            setStatus (file.getFileName() + " - " + result.summary().replace ("\n", "  "));

            if (result.outOfRange > 0 || result.collisions > 0
                || ! result.unmappedChannels.isEmpty())
                juce::AlertWindow::showMessageBoxAsync (
                    juce::MessageBoxIconType::InfoIcon, "MIDI import", result.summary());
        });
}

void MainComponent::sendToDevice()
{
    if (editor == nullptr) return;

    if (! midi.outputOpen())
    {
        setStatus ("choose a MIDI output port first", true);
        return;
    }

    if (midi.emulatorOpen())
    {
        auto* d = activeDump();
        if (d == nullptr) return;
        d->refreshContent();
        const auto plan = emulatorSend::plan (dtk::withTrackLengths (*d, groove), pool);
        juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Send to the emulated Digitakt",
            "This replaces " + plan.pattern + " in the project that is open on it, " + plan.withSamples() + "."
            + (plan.samples.empty() ? "" : "\n\nThe samples go into the same slots of that project as they have here. "
                                           "What was in those slots stays on its +Drive."),
            "Send", "Cancel", nullptr,
            juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<MainComponent> (this)] (int ok) { if (ok != 0 && safe != nullptr) safe->sendToEmulator(); }));
        return;
    }

    const bool twoParts = editor->patternKit().isLong();

    juce::AlertWindow::showOkCancelBox (
        juce::MessageBoxIconType::QuestionIcon,
        twoParts ? "Send steps 1-64 to Digitakt" : "Send to Digitakt",
        juce::String (twoParts
            ? "A Digitakt pattern holds 64 steps, so this one goes over as two "
              "patterns: steps 1-64 now, then 65-128 into the next slot.\n\n" : "")
        + ("On the Digitakt:\n\n"
              "  1. SETTINGS > SYSTEM > USB CONFIG = USB MIDI (not Overbridge)\n"
              "  2. SETTINGS > MIDI CONFIG > PORT CONFIG > INPUT FROM = MIDI+USB\n"
              "     This one is saved per project and a new project defaults to\n"
              "     MIDI only, so it is the usual reason WAITING DATA never ends.\n"
              "  3. SETTINGS > SYSEX DUMP > SYSEX RECEIVE > PATTERN, choose the\n"
              "     target slot, and check the screen reads WAITING DATA.\n\n")
        + "Back up the target pattern first - this overwrites it.",
        "Send", "Cancel", nullptr,
        juce::ModalCallbackFunction::create ([this] (int result)
        {
            if (result != 0) sendFirstHalf();
        }));
}

/** With its samples, and without any menu on the other side. */
void MainComponent::sendToEmulator()
{
    auto* d = activeDump();
    if (d == nullptr || ! midi.emulatorOpen()) return;
    if (midi.emulator.instrument.taking()) { setStatus ("The emulated Digitakt is still taking the last one."); return; }

    d->refreshContent();
    auto plan = emulatorSend::plan (dtk::withTrackLengths (*d, groove), pool);
    const auto what = plan.pattern.replaceSection (0, 1, "P") + " " + plan.withSamples();
    setStatus ("Sending " + plan.pattern + " " + plan.withSamples() + "...");
    midi.emulator.instrument.take (std::move (plan.samples), std::move (plan.dumps),
        [safe = juce::Component::SafePointer<MainComponent> (this), what] (const juce::String& problem)
        {
            if (safe == nullptr) return;
            if (problem.isNotEmpty()) safe->setStatus ("Sending failed: " + problem, true);
            else safe->setStatus (what + (what.startsWith ("Patterns") ? " are" : " is") + " sent. Save the project on the Digitakt to keep it.");
        });
}

void MainComponent::sendFirstHalf()
{
    auto* d = activeDump();
    if (d == nullptr) return;

    d->refreshContent();
    juce::String error, via;
    if (! midi.send (dtk::withTrackLengths (*d, groove), error, &via)) { setStatus ("send failed: " + error, true); return; }

    setStatus (juce::String ((int) d->toBytes().size())
               + " bytes sent to slot " + juce::String (d->index)
               + " via " + via
               + " - the Digitakt should have shown WRITING DATA. "
                 "If it still says WAITING DATA, check MIDI CONFIG "
                 "> PORT CONFIG > INPUT FROM includes USB.");

    if (groove.anyTrackLengths() && d->patternKit.has_value() && ! dtk::canCarryTrackLengths (*d->patternKit))
        setStatus (statusLabel.getText() + " Track lengths are not in the upload: set them "
                   "on the Digitakt with FUNC+PAGE, then FUNC+YES.");

    if (d->patternKit.has_value() && d->patternKit->isLong()) offerSecondHalf();
}

/** The second half is never sent on the back of the first: it overwrites
    another slot, so the user picks that slot on the instrument first. */
void MainComponent::offerSecondHalf()
{
    const auto* d = activeDumpConst();
    if (d == nullptr || ! d->patternKit.has_value()) return;

    // Built now, so later edits cannot make the halves disagree.
    const auto half = dtk::makePatternKitDump (d->patternKit->secondHalfForDevice(),
                                               juce::jmin (127, d->index + 1), d->device);

    juce::AlertWindow::showOkCancelBox (
        juce::MessageBoxIconType::QuestionIcon, "Now send steps 65-128",
        "On the Digitakt:\n\n"
        "  1. Wait until steps 1-64 have been written.\n"
        "  2. SYSEX RECEIVE > PATTERN again, and choose the NEXT slot.\n"
        "     Whatever is in that slot will be overwritten.\n"
        "  3. Check the screen reads WAITING DATA.\n\n"
        "To play all of it, chain the two slots: hold [PTN], press and keep\n"
        "holding the first pattern's [TRIG] key, then press the second's.\n"
        "If the first one switches early, set its change length (CHG) to 64.",
        "Send", "Skip", nullptr,
        juce::ModalCallbackFunction::create ([this, half] (int result)
        {
            if (result == 0)
            {
                setStatus ("Only steps 1-64 were sent.");
                return;
            }
            juce::String error, via;
            if (midi.send (half, error, &via))
                setStatus ("Steps 65-128 sent via " + via + ". Chain the two "
                           "slots on the Digitakt to play all "
                           + juce::String (editor != nullptr ? editor->length() : 128)
                           + " steps.");
            else
                setStatus ("sending steps 65-128 failed: " + error, true);
        }));
}

void MainComponent::toggleReceive()
{
    if (midi.isReceiving())
    {
        midi.endReceive();

        const auto data = midi.capturedBytes();
        if (data.empty()) { setStatus ("nothing received", true); return; }

        try
        {
            auto parsed = dtk::parseSysExFile (data);
            currentFile = juce::File();
            groove = dtk::Groove {};       // the last pattern's is not this one's
            loadDumps (std::move (parsed), "Received dump");
        }
        catch (const std::exception& e)
        {
            setStatus (juce::String ("received ") + juce::String ((int) data.size())
                       + " bytes but could not parse them: " + e.what(), true);
        }
        return;
    }

    if (! midi.inputOpen()) { setStatus ("choose a MIDI input port first", true); return; }

    withDiscardConfirmation ([this]
    {
        midi.beginReceive();
        setStatus ("listening - on the Digitakt: SETTINGS > SYSEX DUMP > SYSEX SEND "
                   "> PATTERN > YES, then Tools > Stop Receiving and Load (Ctrl+R)");
    });
}

void MainComponent::exportWav()
{
    if (editor == nullptr) { setStatus ("Nothing to export.", true); return; }

    auto* content = new juce::AlertWindow (
        "Export WAV",
        "Renders the pattern offline using the same groove and probability as "
        "playback.\n\n"
        "Tail lets the audio ring out past the end. Loop folds that ring-out "
        "back over the start, so the file loops seamlessly - which is what you "
        "want before uploading it to the +Drive to resample.",
        juce::MessageBoxIconType::QuestionIcon);

    content->addComboBox ("mode", { "Tail - let it ring out",
                                    "Loop - seamless" }, "Mode");
    content->addTextEditor ("reps", juce::String (defaultRepetitions()), "Repetitions:");
    content->addButton ("Export", 1);
    content->addButton ("Cancel", 0);

    content->enterModalState (true, juce::ModalCallbackFunction::create (
        [this, content] (int result)
        {
            const bool loop = content->getComboBoxComponent ("mode")
                                     ->getSelectedItemIndex() == 1;
            const int reps = juce::jlimit (1, 64,
                content->getTextEditorContents ("reps").getIntValue());
            std::unique_ptr<juce::AlertWindow> owner (content);
            if (result == 0) return;

            chooser = std::make_unique<juce::FileChooser> (
                "Save the rendered pattern", juce::File(), "*.wav");

            chooser->launchAsync (juce::FileBrowserComponent::saveMode
                                | juce::FileBrowserComponent::warnAboutOverwriting,
                [this, loop, reps] (const juce::FileChooser& fc)
                {
                    const auto file = fc.getResult();
                    if (file == juce::File() || editor == nullptr) return;
                    renderToFile (file, loop, reps);
                });
        }), false);
}

void MainComponent::renderToFile (const juce::File& file, bool loop, int reps)
{
    dtk::RenderOptions opts;
    opts.sampleRate = SamplePool::rate;
    opts.repetitions = reps;
    opts.mode = loop ? dtk::RenderOptions::Mode::loop
                     : dtk::RenderOptions::Mode::tail;

    // The renderer reads raw audio and applies nothing of its own, so a slot's
    // envelope, pitch and reverse have to be baked in here - exactly the
    // buffer the engine plays.
    std::vector<std::vector<float>> processed ((size_t) SamplePool::numSlots);
    for (int s = SamplePool::firstUsableSlot; s <= SamplePool::lastUsableSlot; ++s)
    {
        if (const auto* raw = pool.rawSamples (s))
            processed[(size_t) s] = dtk::processSlot (*raw, pool.processing (s),
                                                      SamplePool::rate);
    }

    auto provider = [&processed] (int slot) -> const std::vector<float>*
    {
        if (slot < 0 || slot >= (int) processed.size()) return nullptr;
        return processed[(size_t) slot].empty() ? nullptr : &processed[(size_t) slot];
    };

    const bool hasPhrase = phraseSection.anyLoaded();
    const auto result = dtk::renderPattern (editor->patternKit(), groove,
                                            hasPhrase ? &phraseSection : nullptr,
                                            provider, opts);

    if (result.samples.empty())
    {
        setStatus ("Nothing was rendered - the pattern has no audible trigs.", true);
        return;
    }

    // Rendered at the pool's rate, where the timing is exact, then converted.
    auto samples = dtk::rec::convertRate (result.samples, SamplePool::rate,
                                          sound.exportRate, loop);
    // Filtering can push a full-scale peak slightly over.
    float peak = 0.0f;
    for (const float v : samples) peak = juce::jmax (peak, std::abs (v));
    if (peak > 1.0f)
        for (auto& v : samples) v *= 0.995f / peak;

    juce::AudioBuffer<float> buffer (1, (int) samples.size());
    buffer.copyFrom (0, 0, samples.data(), (int) samples.size());

    auto target = file.hasFileExtension ("wav") ? file
                                                : file.withFileExtension ("wav");
    target.deleteFile();

    juce::WavAudioFormat wav;
    std::unique_ptr<juce::FileOutputStream> stream (target.createOutputStream());
    if (stream == nullptr)
    {
        setStatus ("Could not write " + target.getFullPathName(), true);
        return;
    }

    std::unique_ptr<juce::AudioFormatWriter> writer (
        wav.createWriterFor (stream.get(), sound.exportRate, 1, sound.wavBits, {}, 0));
    if (writer == nullptr)
    {
        setStatus ("Could not create a WAV writer.", true);
        return;
    }
    stream.release();      // the writer owns it now

    const bool ok = writer->writeFromAudioSampleBuffer (buffer, 0,
                                                        buffer.getNumSamples());
    writer.reset();

    if (! ok) { setStatus ("Writing the WAV failed.", true); return; }

    juce::String note = "Wrote " + target.getFileName() + " - "
                      + juce::String (result.seconds(), 2) + " s, "
                      + juce::String (sound.exportRate) + " Hz, "
                      + juce::String (sound.wavBits) + " bit, "
                      + juce::String (result.trigsPlaced) + " trig(s)";
    if (result.phraseHits > 0)
        note << ", " << result.phraseHits << " phrase strike(s)";
    if (result.trigsLostToProbability > 0)
        note << ", " << result.trigsLostToProbability << " lost to probability";

    // A level change nobody asked for has to be stated, or the next render at
    // a different density comes out at a different loudness for no visible
    // reason.
    if (result.wasLimited())
        note << " - mix peaked at "
             << juce::String (result.peakBeforeLimit, 2)
             << ", scaled down "
             << juce::String (-juce::Decibels::gainToDecibels (result.limiterGain), 1)
             << " dB to fit";

    setStatus (note);
}

//== the groove, as MIDI notes =================================================

juce::String MainComponent::microTimingSummary() const
{
    const auto m = dtk::gmidi::microTimingForSwing (groove.swing);

    if (m.units == 0)
        return "Swing is straight, so no micro timing is needed on the instrument.";

    juce::String s;
    s << "On the instrument: nudge every off-beat trig by "
      << juce::String (m.asFraction())
      << " (" << m.units << "/384)";

    if (std::abs (m.errorPercent) > 0.01)
        s << ", the nearest it can store - that is "
          << juce::String (m.exactSwing, 2) << " % against your "
          << juce::String (groove.swing, 2) << " %";
    else
        s << ", which is exact";

    if (m.clamped)
        s << ". The nudge was capped at the device's limit";

    return s + ".";
}

void MainComponent::exportMidi()
{
    if (editor == nullptr) { setStatus ("Nothing to export.", true); return; }

    const bool havePort = midiSink.output.load() != nullptr;

    juce::String blurb;
    blurb << "Writes every trig as a MIDI note, placed at the moment it "
             "actually sounds - the swing, the per-track shift and the "
             "probability are baked into the timing rather than left in the "
             "sidecar.\n\n"
             "To get it into the Digitakt: set SETTINGS so live recording is "
             "NOT quantised, hold REC and double-tap PLAY to arm unquantised "
             "live recording, then play this in. The device stores the offsets "
             "as micro timing on each trig.\n\n";
    blurb << microTimingSummary();

    if (! havePort)
        blurb << "\n\nNo MIDI port is open, so only the file can be written.";

    // The dialog sizes itself before it wraps, and long lines were cut off.
    {
        juce::StringArray wrapped;
        for (const auto& paragraph : juce::StringArray::fromLines (blurb))
        {
            juce::String line;
            for (const auto& word : juce::StringArray::fromTokens (paragraph, " ", ""))
            {
                if (line.isNotEmpty() && line.length() + word.length() >= 78)
                    { wrapped.add (line); line.clear(); }
                line << (line.isEmpty() ? "" : " ") << word;
            }
            wrapped.add (line);
        }
        blurb = wrapped.joinIntoString ("\n");
    }

    auto* content = new juce::AlertWindow ("Export MIDI", blurb,
                                           juce::MessageBoxIconType::QuestionIcon);

    content->addTextEditor ("reps", juce::String (defaultRepetitions()), "Repetitions:");
    content->addComboBox ("ppq", { "960 (fine, recommended)",
                                   "480", "192", "96" }, "Resolution:");
    content->addComboBox ("groove", { "Bake the groove into the notes",
                                      "Straight grid - let the device swing" },
                          "Timing:");
    content->addComboBox ("prob", { "Roll the dice once, write that take",
                                    "Write every trig" }, "Probability:");
    content->addComboBox ("tracks", { "Audio tracks only",
                                      "Audio and MIDI tracks",
                                      "MIDI tracks only" }, "Tracks:");
    content->addTextEditor ("len", "0.5", "Note length (steps):");

    // A count-in only makes sense when playing into something waiting to
    // record; in a file it is an empty bar the user has to delete.
    content->addButton ("Write a file", 1);
    if (havePort) content->addButton ("Play into the device", 2);
    content->addButton ("Cancel", 0);

    content->enterModalState (true, juce::ModalCallbackFunction::create (
        [this, content] (int result)
        {
            dtk::gmidi::Options o;
            o.repetitions = juce::jlimit (1, 128,
                content->getTextEditorContents ("reps").getIntValue());

            switch (content->getComboBoxComponent ("ppq")->getSelectedItemIndex())
            {
                case 1:  o.ppq = 480; break;
                case 2:  o.ppq = 192; break;
                case 3:  o.ppq = 96;  break;
                default: o.ppq = 960; break;
            }

            o.bakeGroove = content->getComboBoxComponent ("groove")
                                  ->getSelectedItemIndex() == 0;
            o.resolveProbability = content->getComboBoxComponent ("prob")
                                          ->getSelectedItemIndex() == 0;

            const int tracks = content->getComboBoxComponent ("tracks")
                                      ->getSelectedItemIndex();
            o.includeAudioTracks = tracks != 2;
            o.includeMidiTracks  = tracks != 0;

            o.seed = 0x5eed1234u;
            o.noteLengthSteps = juce::jlimit (0.05, 16.0,
                (double) content->getTextEditorContents ("len").getDoubleValue());
            if (o.noteLengthSteps <= 0.0) o.noteLengthSteps = 0.5;

            o.firstTrackChannel = remotePanel.firstTrackChannel();

            std::unique_ptr<juce::AlertWindow> owner (content);
            if (result == 0) return;

            if (result == 2)
            {
                // Played in, not written: the empty bar is the point.
                o.countInBar = true;
                playMidiIntoDevice (o);
                return;
            }

            chooser = std::make_unique<juce::FileChooser> (
                "Save the groove as MIDI", juce::File(), "*.mid");

            chooser->launchAsync (juce::FileBrowserComponent::saveMode
                                | juce::FileBrowserComponent::warnAboutOverwriting,
                [this, o] (const juce::FileChooser& fc)
                {
                    const auto file = fc.getResult();
                    if (file == juce::File() || editor == nullptr) return;
                    writeMidiToFile (file, o);
                });
        }), false);
}

void MainComponent::writeMidiToFile (const juce::File& file,
                                     const dtk::gmidi::Options& options)
{
    if (editor == nullptr) { setStatus ("Nothing to export.", true); return; }

    const auto rendered = dtk::gmidi::renderToMidi (editor->patternKit(),
                                                    groove, options);

    if (rendered.notesWritten == 0)
    {
        setStatus ("Nothing to write - the pattern has no trigs on the chosen "
                   "tracks.", true);
        return;
    }

    auto target = file;
    if (target.getFileExtension().isEmpty()) target = target.withFileExtension ("mid");

    const auto bytes = dtk::gmidi::writeSmf (
        rendered, target.getFileNameWithoutExtension().toStdString());

    if (! target.replaceWithData (bytes.data(), bytes.size()))
    {
        setStatus ("Could not write " + target.getFileName() + ".", true);
        return;
    }

    juce::String note;
    note << "Wrote " << target.getFileName() << " - "
         << rendered.notesWritten << " note(s), "
         << juce::String (rendered.seconds(), 2) << " s at "
         << rendered.ppq << " ppq";

    if (rendered.notesLostToProbability > 0)
        note << ", " << rendered.notesLostToProbability << " lost to probability";
    if (rendered.notesClipped > 0)
        note << ", " << rendered.notesClipped
             << " shortened to clear the next trig";

    setStatus (note);
    dtklog::write ("midi", note);
    dtklog::write ("midi", microTimingSummary());
}

void MainComponent::playMidiIntoDevice (const dtk::gmidi::Options& options)
{
    if (editor == nullptr) { setStatus ("Nothing to play.", true); return; }

    auto* out = midiSink.output.load();
    if (out == nullptr) { setStatus ("No MIDI output port is open.", true); return; }

    if (midiPlaying.load()) { stopMidiPlayback(); return; }

    const auto rendered = dtk::gmidi::renderToMidi (editor->patternKit(),
                                                    groove, options);
    if (rendered.notesWritten == 0)
    {
        setStatus ("Nothing to play - the pattern has no trigs.", true);
        return;
    }

    midiPlayer.start (rendered, out);
    midiPlaying.store (true);

    setStatus ("Playing " + juce::String (rendered.notesWritten)
               + " note(s) into the instrument - one bar of count-in first. "
                 "Arm unquantised live recording now.");
}

void MainComponent::stopMidiPlayback()
{
    midiPlayer.signalThreadShouldExit();
    midiPlayer.stopThread (1000);
    midiPlaying.store (false);
    setStatus ("Stopped playing into the instrument.");
}

void MainComponent::MidiPlayer::start (dtk::gmidi::Result r, MidiOut* out)
{
    stopThread (1000);
    rendered = std::move (r);
    output.store (out);
    startThread (juce::Thread::Priority::high);
}

void MainComponent::MidiPlayer::run()
{
    auto* out = output.load();
    if (out == nullptr) return;

    // The list, its ordering and its timing all come from the tested core; what
    // is left here is only the waiting and the sending.
    const auto events = dtk::gmidi::toTimedMessages (rendered);
    if (events.empty()) return;

    const double start = juce::Time::getMillisecondCounterHiRes() * 0.001;

    for (const auto& e : events)
    {
        if (threadShouldExit()) break;
        const double at = e.seconds;

        // Sleep in slices so a stop is answered promptly, then spin the last
        // couple of milliseconds: the whole point of this is the timing.
        for (;;)
        {
            const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
            const double remaining = (start + at) - now;
            if (remaining <= 0.0015) break;
            if (threadShouldExit()) return;
            wait (juce::jlimit (1, 20, (int) ((remaining - 0.001) * 1000.0)));
        }

        while (juce::Time::getMillisecondCounterHiRes() * 0.001 < start + at)
            if (threadShouldExit()) return;

        out->sendMessageNow (e.noteOn
            ? juce::MidiMessage::noteOn (e.channel, e.note, (juce::uint8) e.velocity)
            : juce::MidiMessage::noteOff (e.channel, e.note));
    }

    // Whatever happened, leave nothing hanging.
    for (int ch = 1; ch <= 16; ++ch)
        out->sendMessageNow (juce::MidiMessage::allNotesOff (ch));

    juce::MessageManager::callAsync ([self = juce::Component::SafePointer<MainComponent> (&owner)]
    {
        if (self != nullptr && self->midiPlaying.load())
        {
            self->midiPlaying.store (false);
            self->setStatus ("Finished playing into the instrument.");
        }
    });
}

void MainComponent::showGroovePanel()
{
    auto* content = new GroovePanel (groove, [this]
    {
        // Groove is editor-only state, so it needs no pattern rewrite - just
        // a fresh snapshot for the audio thread.
        refreshEngine();
        markDirty();
        grid.repaint();
    });
    content->setSize (590, 430);      // wide enough for the cut group column

    juce::DialogWindow::LaunchOptions options;
    options.content.setOwned (content);
    options.dialogTitle = "Groove";
    options.dialogBackgroundColour = panelBg;
    options.escapeKeyTriggersCloseButton = true;
    options.useNativeTitleBar = true;
    options.resizable = false;
    options.launchAsync();
}

void MainComponent::showProbe()
{
    if (editor == nullptr) return;

    chooser = std::make_unique<juce::FileChooser> (
        "Choose the 'before' dump to compare against", juce::File(), "*.syx");
    chooser->launchAsync (juce::FileBrowserComponent::openMode
                        | juce::FileBrowserComponent::canSelectFiles,
        [this] (const juce::FileChooser& fc)
        {
            const auto file = fc.getResult();
            if (file == juce::File() || editor == nullptr) return;

            juce::MemoryBlock mb;
            if (! file.loadFileAsData (mb)) { setStatus ("could not read file", true); return; }
            const auto* p = static_cast<const uint8_t*> (mb.getData());

            try
            {
                auto before = dtk::parseSysExFile (dtk::Bytes (p, p + mb.getSize()));
                const dtk::PatternKit* bpk = nullptr;
                for (const auto& d : before)
                    if (d.patternKit.has_value()) { bpk = &*d.patternKit; break; }
                if (bpk == nullptr) { setStatus ("no pattern in that file", true); return; }

                const auto regions = dtk::patternKitRegions (editor->patternKit());
                const auto diffs = dtk::diffBytes (bpk->toBytes(),
                                                   editor->patternKit().toBytes(),
                                                   regions);
                juce::String text;
                text << juce::String ((int) diffs.size()) << " differing byte(s)\n\n";
                int shown = 0;
                for (const auto& d : diffs)
                {
                    if (++shown > 60) { text << "...\n"; break; }
                    text << juce::String ((int) d.offset).paddedLeft (' ', 7) << "  "
                         << juce::String::toHexString (d.before).paddedLeft ('0', 2)
                         << " -> "
                         << juce::String::toHexString (d.after).paddedLeft ('0', 2)
                         << "   " << d.label << "\n";
                }
                juce::AlertWindow::showMessageBoxAsync (
                    juce::MessageBoxIconType::InfoIcon,
                    "Probe: " + file.getFileName() + " vs current", text);
            }
            catch (const std::exception& e)
            {
                setStatus (juce::String ("probe failed: ") + e.what(), true);
            }
        });
}

void MainComponent::withDiscardConfirmation (std::function<void()> proceed)
{
    if (! hasUnsavedChanges()) { proceed(); return; }

    juce::AlertWindow::showOkCancelBox (
        juce::MessageBoxIconType::WarningIcon, "Discard changes?",
        "This pattern has unsaved edits. Replacing it will lose them.",
        "Discard", "Cancel", nullptr,
        juce::ModalCallbackFunction::create ([proceed] (int result)
        {
            if (result != 0) proceed();
        }));
}

//==============================================================================
void MainComponent::assignSampleToSlot (const dtk::api::DirEntry& entry, int slot)
{
    // A pattern dump does not carry the project's sample pool - that lives in
    // the projectSettings dump - so say so rather than pretend the assignment
    // took effect.
    dtk::ProjectSettings* settings = nullptr;
    for (auto& d : dumps)
        if (d.projectSettings.has_value()) { settings = &*d.projectSettings; break; }

    if (settings == nullptr)
    {
        juce::AlertWindow::showMessageBoxAsync (
            juce::MessageBoxIconType::InfoIcon, "No project settings loaded",
            "Sample pool slots live in the project settings dump, not in a "
            "pattern dump.\n\nTo assign samples to slots, receive a whole "
            "project from the Digitakt (SYSEX DUMP > SYSEX SEND > WHOLE PROJECT) "
            "so the project settings come along too.\n\n"
            "You can still sequence sample slot " + juce::String (slot)
            + " from the Pattern tab with the s and S keys - the slot number is "
              "all a pattern needs.");
        return;
    }

    if (slot < 0 || slot >= (int) settings->samples.size()) return;

    settings->samples[(size_t) slot] = dtk::Sample::fromDriveFile (entry.hash, entry.size);
    for (auto& d : dumps) if (d.projectSettings.has_value()) d.refreshContent();
    markDirty();
    setStatus ("slot " + juce::String (slot) + " now points at "
               + juce::String (entry.name));
}

void MainComponent::statusMessage (const juce::String& text, bool isError)
{
    setStatus (text, isError);
}

void MainComponent::deviceVersionKnown (const juce::String& build,
                                        const juce::String& osVersion)
{
    deviceOsVersion = osVersion;

    const auto versions = dtk::storageVersionsForBuild (dtk::Device::digitakt,
                                                        build.toStdString());
    if (! versions)
    {
        setStatus ("Digitakt OS " + osVersion + " (build " + build
                   + ") is older than anything this build knows about; new "
                     "patterns will use storage version "
                   + juce::String (deviceStorageVersion) + ".", true);
        return;
    }

    deviceStorageVersion = midi.deviceStorageVersion = versions->patternAndKit;

    juce::String note = "Digitakt OS " + osVersion + " writes pattern storage "
                        "version " + juce::String (deviceStorageVersion)
                      + "; new patterns will match it.";

    if (dtk::buildIsNewerThanKnown (dtk::Device::digitakt, build.toStdString()))
        note << "  This OS is newer than the version table, so that is a best "
                "guess - check a pattern received from the machine.";

    setStatus (note);
}

//==============================================================================
void MainComponent::dumpReceived (const dtk::ElkDump& d)
{
    setStatus ("received " + juce::String (d.typeName())
               + " for slot " + juce::String (d.index)
               + (d.parseError.empty() ? " - Tools > Stop Receiving and Load (Ctrl+R) to load it"
                                       : juce::String (" - parse error: ") + d.parseError));
}

void MainComponent::receiveProgress (int bytes)
{
    if (midi.isReceiving())
        setStatus ("receiving... " + juce::String (bytes) + " bytes");
}

void MainComponent::midiError (const juce::String& e) { setStatus (e, true); }

void MainComponent::rawSysExReceived (const dtk::Bytes& msg)
{
    // Each of these filters out anything that is not its own kind of message.
    samplesPanel.handleIncomingSysEx (msg);
    requester.handleSysEx (msg);
}

//==============================================================================
void MainComponent::downloadPattern()
{
    if (requester.isBusy()) { requester.cancel(); return; }
    if (! midi.outputOpen() || ! midi.inputOpen())
    {
        setStatus ("Choose both a MIDI output and a MIDI input port first - "
                   "a download needs to send a request and hear the reply.", true);
        return;
    }

    auto* aw = new juce::AlertWindow (
        "Download from Digitakt",
        "This asks the machine to send data, so there is nothing to press on "
        "the front panel.\n\n"
        "A single pattern is quick. A whole project also brings the sample "
        "pool, which is what you need to assign +Drive samples to slots - but "
        "it sends all 128 patterns and takes a while.",
        juce::MessageBoxIconType::QuestionIcon);

    aw->addTextEditor ("slot", "1", "Pattern (1-128):");
    aw->addButton ("Pattern", 1);
    aw->addButton ("Whole project", 2);
    aw->addButton ("Cancel", 0);

    aw->enterModalState (true, juce::ModalCallbackFunction::create (
        [this, aw] (int result)
        {
            const int slot = aw->getTextEditorContents ("slot").getIntValue();
            std::unique_ptr<juce::AlertWindow> owner (aw);

            if (result == 1)
            {
                if (slot < 1 || slot > 128)
                {
                    setStatus ("Pattern must be between 1 and 128.", true);
                    return;
                }
                withDiscardConfirmation ([this, slot]
                {
                    setStatus ("Requesting pattern " + juce::String (slot) + "...");
                    requester.requestPattern (slot - 1);
                });
            }
            else if (result == 2)
            {
                withDiscardConfirmation ([this]
                {
                    setStatus ("Requesting the whole project - this sends 128 "
                               "patterns and can take a minute...");
                    requester.requestWholeProject();
                });
            }
        }), false);
}

void MainComponent::dumpsArriving (int count, const juce::String& latest)
{
    setStatus ("Receiving... " + juce::String (count) + " message(s), latest "
               + latest);
}

void MainComponent::dumpsComplete (std::vector<dtk::ElkDump> received)
{
    if (received.empty()) { setStatus ("Nothing was received.", true); return; }

    int patterns = 0;
    bool haveSettings = false;
    for (const auto& d : received)
    {
        if (d.patternKit.has_value()) ++patterns;
        if (d.projectSettings.has_value()) haveSettings = true;
    }

    currentFile = juce::File();
    if (patterns > 0) groove = dtk::Groove {};
    loadDumps (std::move (received), "Downloaded");

    juce::String note = juce::String (patterns) + " pattern(s) downloaded";
    if (haveSettings)
        note << ", including the sample pool - you can now assign +Drive "
                "samples to slots";
    setStatus (note);
}

void MainComponent::dumpsFailed (const juce::String& why)
{
    setStatus (why.upToFirstOccurrenceOf ("\n", false, false), true);
    if (why.length() > 60)
        juce::AlertWindow::showMessageBoxAsync (
            juce::MessageBoxIconType::WarningIcon, "Download failed", why);
}
