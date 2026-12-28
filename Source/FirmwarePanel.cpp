#include "FirmwarePanel.h"

#include "Log.h"

namespace
{
    const juce::Colour bgColour  { 0xff1b1d21 };
    const juce::Colour textCol   { 0xffd8dee6 };
    const juce::Colour textDim   { 0xff7d858f };
    const juce::Colour accentCol { 0xff7fc7a8 };
    const juce::Colour warnCol   { 0xffd2706b };
    const juce::Colour panelCol  { 0xff24272c };

    /** The procedure, as Elektron documents it for the Digitakt. It is here
        rather than in a manual the user does not have open, because the step
        people miss is the one that matters: the instrument has to already be
        waiting before anything is sent. */
    const char* const steps =
        "On the instrument, either:\n"
        "    SETTINGS > SYSTEM > OS UPGRADE\n"
        "  or hold [FUNC] while switching it on, then press [TRIG 4].\n"
        "It should say it is waiting for the update before you send.\n"
        "A progress bar appears on its screen while it receives.\n"
        "When it finishes it restarts by itself. Some updates then upgrade\n"
        "the bootstrap on that first restart - do not cut the power until\n"
        "the instrument tells you it is done.";
}

FirmwarePanel::FirmwarePanel()
{
    auto label = [this] (juce::Label& l, const juce::String& t, float size,
                         bool bold = false, juce::Colour c = textDim)
    {
        addAndMakeVisible (l);
        l.setText (t, juce::dontSendNotification);
        l.setColour (juce::Label::textColourId, bold ? textCol : c);
        l.setFont (juce::FontOptions (size, bold ? juce::Font::bold
                                                 : juce::Font::plain));
    };

    label (title, "Update the instrument's OS", 13.0f, true);

    label (warningText,
           "This writes a new operating system to the instrument. A wrong or "
           "damaged file, or losing power part-way, can leave it unable to "
           "start. Back your projects up first - Tools > Download does "
           "that - and read the steps below before you begin.",
           11.5f, false, warnCol);
    warningText.setJustificationType (juce::Justification::topLeft);

    addAndMakeVisible (fileButton);
    fileButton.onClick = [this] { chooseFile(); };

    label (fileLabel, "No file chosen.", 11.5f);

    addAndMakeVisible (fileReport);
    fileReport.setMultiLine (true, true);
    fileReport.setReadOnly (true);
    fileReport.setCaretVisible (false);
    fileReport.setColour (juce::TextEditor::backgroundColourId, panelCol);
    fileReport.setColour (juce::TextEditor::outlineColourId,
                          textDim.withAlpha (0.25f));
    fileReport.setColour (juce::TextEditor::textColourId, textDim);
    fileReport.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                           11.5f, juce::Font::plain));
    fileReport.setText ("Choose the .syx file you downloaded from Elektron.\n"
                        "It will be checked before anything can be sent.",
                        juce::dontSendNotification);

    label (targetLabel, "Instrument", 11.5f);
    addAndMakeVisible (targetBox);
    targetBox.addItem ("Digitakt", 1);
    targetBox.addItem ("Digitakt II", 2);
    targetBox.setSelectedId (1, juce::dontSendNotification);
    targetBox.onChange = [this] { inspectChosenFile(); };

    label (portLabel, "Port", 11.5f);
    addAndMakeVisible (portBox);
    portBox.onChange = [this] { updateGate(); };

    addAndMakeVisible (rescanButton);
    rescanButton.onClick = [this] { refreshPorts(); };

    label (stepsLabel, steps, 11.5f);
    stepsLabel.setJustificationType (juce::Justification::topLeft);

    for (auto* t : { &waitingToggle, &powerToggle, &oddityToggle })
    {
        addAndMakeVisible (*t);
        t->setColour (juce::ToggleButton::textColourId, textCol);
        t->onClick = [this] { updateGate(); };
    }
    oddityToggle.setVisible (false);

    addAndMakeVisible (dryRunButton);
    dryRunButton.onClick = [this] { beginFlash (true); };

    addAndMakeVisible (flashButton);
    flashButton.onClick = [this] { beginFlash (false); };
    flashButton.setColour (juce::TextButton::buttonColourId, warnCol);

    addAndMakeVisible (progress);
    progress.setVisible (false);
    label (progressLabel, "", 11.5f);

    refreshPorts();
    updateGate();
}

FirmwarePanel::~FirmwarePanel()
{
    stopTimer();
    flasher.stopThread (4000);
}

void FirmwarePanel::refreshPorts()
{
    ports = RawMidiOut::list();

    const auto previous = portBox.getText();
    portBox.clear (juce::dontSendNotification);

    for (size_t i = 0; i < ports.size(); ++i)
        portBox.addItem (ports[i].describe(), (int) i + 1);

    if (ports.empty())
    {
        portBox.addItem (RawMidiOut::available()
                         ? "no MIDI ports found" : "use Elektron Transfer on this system",
                         1);
        portBox.setSelectedId (1, juce::dontSendNotification);
        portBox.setEnabled (false);
    }
    else
    {
        portBox.setEnabled (true);

        int pick = 1;
        for (size_t i = 0; i < ports.size(); ++i)
        {
            if (ports[i].describe() == previous) { pick = (int) i + 1; break; }
            const auto card = juce::String (ports[i].card).toLowerCase();
            if (card.contains ("digitakt") || card.contains ("elektron"))
                pick = (int) i + 1;
        }
        portBox.setSelectedId (pick, juce::dontSendNotification);
    }

    updateGate();
}

int FirmwarePanel::targetModelId() const
{
    return targetBox.getSelectedId() == 2 ? dtk::fw::modelDigitaktII
                                          : dtk::fw::modelDigitakt;
}

void FirmwarePanel::chooseFile()
{
    chooser = std::make_unique<juce::FileChooser> (
        "Choose the OS file", juce::File(), "*.syx");

    chooser->launchAsync (juce::FileBrowserComponent::openMode
                        | juce::FileBrowserComponent::canSelectFiles,
        [this] (const juce::FileChooser& fc)
        {
            const auto file = fc.getResult();
            if (file == juce::File()) return;

            juce::MemoryBlock block;
            if (! file.loadFileAsData (block))
            {
                fileLabel.setText ("Could not read " + file.getFileName(),
                                   juce::dontSendNotification);
                haveFile = false;
                updateGate();
                return;
            }

            chosenFile = file;
            fileBytes.assign ((const uint8_t*) block.getData(),
                              (const uint8_t*) block.getData() + block.getSize());
            haveFile = true;

            fileLabel.setText (file.getFileName() + "   ("
                               + juce::File::descriptionOfSizeInBytes ((juce::int64) fileBytes.size())
                               + ")", juce::dontSendNotification);
            inspectChosenFile();
        });
}

void FirmwarePanel::inspectChosenFile()
{
    if (! haveFile) { updateGate(); return; }

    report = dtk::fw::inspect (fileBytes, targetModelId());

    juce::String text;

    text << (report.blocked ? "REFUSED\n\n" : "Looks usable\n\n");
    text << report.summary << "\n\n";

    // The facts, whatever the verdict - a user who can see them can catch
    // what the check could not.
    text << "Size            " << (int64_t) report.bytes << " bytes\n";
    text << "Messages        " << (int64_t) report.messageCount << "\n";
    if (report.messageCount > 0)
    {
        text << "Message size    " << (int64_t) report.smallestMessage
             << " to " << (int64_t) report.largestMessage << " bytes\n";
    }
    if (report.modelId >= 0)
    {
        const juce::String name = dtk::fw::modelName (report.modelId);
        text << "Model byte      0x"
             << juce::String::toHexString (report.modelId).paddedLeft ('0', 2).toUpperCase()
             << (name.isEmpty() ? juce::String ("  (not recognised)")
                                : "  (" + name + ")")
             << "\n";
    }
    text << "Target          " << targetBox.getText() << "\n";

    if (report.hasWarnings())
    {
        text << "\nWorth checking:\n";
        for (const auto& w : report.warnings)
            text << "  - " << juce::String (w) << "\n";
    }

    fileReport.setText (text, juce::dontSendNotification);

    // The extra confirmation only appears when there is something to confirm.
    oddityToggle.setVisible (! report.blocked && report.hasWarnings());
    if (! oddityToggle.isVisible())
        oddityToggle.setToggleState (false, juce::dontSendNotification);

    DTK_LOG ("firmware", "inspected " + chosenFile.getFileName() + ": "
             + juce::String (report.summary));

    updateGate();
}

void FirmwarePanel::updateGate()
{
    const bool busy = flashing.load();

    const bool fileOk = haveFile && ! report.blocked;
    const bool portOk = ! ports.empty() && portBox.getSelectedId() >= 1
                        && portBox.isEnabled();
    const bool oddityOk = ! oddityToggle.isVisible()
                          || oddityToggle.getToggleState();

    const bool confirmed = waitingToggle.getToggleState()
                        && powerToggle.getToggleState()
                        && oddityOk;

    // A dry run needs a valid file but no promises: its whole purpose is to
    // be safe to press.
    dryRunButton.setEnabled (fileOk && ! busy);
    flashButton.setEnabled (fileOk && portOk && confirmed && ! busy);

    fileButton.setEnabled (! busy);
    targetBox.setEnabled (! busy);
    portBox.setEnabled (! busy && ! ports.empty());
    rescanButton.setEnabled (! busy);
    waitingToggle.setEnabled (! busy);
    powerToggle.setEnabled (! busy);
    oddityToggle.setEnabled (! busy);
}

void FirmwarePanel::beginFlash (bool dryRun)
{
    if (flashing.load()) return;
    if (! haveFile || report.blocked) return;

    if (! dryRun)
    {
        if (listener != nullptr && listener->instrumentBusy())
        {
            listener->statusMessage ("Something else is using the instrument's "
                                     "port. Stop it before sending an OS.", true);
            return;
        }

        if (ports.empty()) return;

        // The last gate, and the only one that cannot be clicked past by
        // habit: it names the file and the instrument, and defaults to no.
        const auto target = targetBox.getText();
        juce::NativeMessageBox::showYesNoBox (
            juce::MessageBoxIconType::WarningIcon,
            "Send this OS to the instrument?",
            "About to send\n    " + chosenFile.getFileName()
            + "\nto " + target + " on\n    "
            + juce::String (ports[(size_t) juce::jmax (0, portBox.getSelectedId() - 1)].describe())
            + "\n\nDo not switch the instrument off until it has finished and "
              "restarted, even if it looks stuck.",
            this,
            juce::ModalCallbackFunction::create ([this] (int result)
            {
                if (result != 1) return;

                const auto& port = ports[(size_t) juce::jmax (0, portBox.getSelectedId() - 1)];
                flashing.store (true);
                progressValue = 0.0;
                progress.setVisible (true);
                progressLabel.setText ("Sending...", juce::dontSendNotification);
                updateGate();
                startTimerHz (10);

                DTK_LOG ("firmware", "sending " + chosenFile.getFileName()
                         + " (" + juce::String ((int64_t) fileBytes.size())
                         + " bytes) to " + juce::String (port.describe()));

                flasher.go (port.id, fileBytes, false);
            }));
        return;
    }

    // Dry run: everything but the write.
    flashing.store (true);
    progressValue = 0.0;
    progress.setVisible (true);
    progressLabel.setText ("Dry run...", juce::dontSendNotification);
    updateGate();
    startTimerHz (10);
    flasher.go ({}, fileBytes, true);
}

void FirmwarePanel::FlashThread::go (std::string portId, dtk::Bytes data, bool dry)
{
    stopThread (4000);
    port = std::move (portId);
    bytes = std::move (data);
    dryRun = dry;
    sent.store (0);
    total.store ((int64_t) bytes.size());
    startThread (juce::Thread::Priority::normal);
}

void FirmwarePanel::FlashThread::run()
{
    juce::String error;

    if (dryRun)
    {
        // Walks the file at a believable rate so the panel can be seen to
        // work, and touches no hardware at all.
        const int64_t step = juce::jmax<int64_t> (1, (int64_t) bytes.size() / 40);
        for (int64_t at = 0; at < (int64_t) bytes.size(); at += step)
        {
            if (threadShouldExit()) return;
            sent.store (juce::jmin (at + step, (int64_t) bytes.size()));
            wait (25);
        }

        juce::MessageManager::callAsync (
            [self = juce::Component::SafePointer<FirmwarePanel> (&owner)]
            {
                if (self != nullptr)
                    self->finishFlash (true, "Dry run finished - the file was "
                                             "read and checked, and nothing was "
                                             "sent.");
            });
        return;
    }

    RawMidiOut out;
    if (! out.open (port, error))
    {
        juce::MessageManager::callAsync (
            [self = juce::Component::SafePointer<FirmwarePanel> (&owner), error]
            {
                if (self != nullptr)
                    self->finishFlash (false, "Could not open the port: " + error);
            });
        return;
    }

    // Written in chunks so there is something to report, and so a stop can
    // be honoured between them. The writes themselves block until the driver
    // has taken the bytes, which is what makes this reliable.
    constexpr size_t chunk = 4096;
    bool ok = true;

    for (size_t at = 0; at < bytes.size(); at += chunk)
    {
        if (threadShouldExit())
        {
            ok = false;
            error = "Stopped before the whole file was sent.";
            break;
        }

        const size_t n = juce::jmin (chunk, bytes.size() - at);
        if (! out.write (bytes.data() + at, n, error)) { ok = false; break; }

        sent.store ((int64_t) (at + n));
    }

    out.close();

    juce::MessageManager::callAsync (
        [self = juce::Component::SafePointer<FirmwarePanel> (&owner), ok, error]
        {
            if (self == nullptr) return;
            self->finishFlash (ok, ok
                ? "The whole file was sent. Watch the instrument: it should "
                  "finish and restart by itself. Do not cut the power."
                : "The transfer failed: " + error
                  + "  The instrument may still be waiting - do not switch it "
                    "off; check the cable and try again.");
        });
}

void FirmwarePanel::finishFlash (bool ok, const juce::String& message)
{
    stopTimer();
    flashing.store (false);

    progressValue = ok ? 1.0 : progressValue;
    progress.setVisible (false);
    progressLabel.setText (message, juce::dontSendNotification);

    // Both promises are cleared, so the next send has to be confirmed again
    // rather than inherited from this one.
    waitingToggle.setToggleState (false, juce::dontSendNotification);
    powerToggle.setToggleState (false, juce::dontSendNotification);

    updateGate();

    DTK_LOG ("firmware", (ok ? "done: " : "failed: ") + message);
    if (listener != nullptr) listener->statusMessage (message, ! ok);
}

void FirmwarePanel::timerCallback()
{
    const auto total = flasher.total.load();
    const auto sent = flasher.sent.load();

    progressValue = total > 0 ? (double) sent / (double) total : 0.0;

    juce::String note;
    note << (int64_t) (sent / 1024) << " of " << (int64_t) (total / 1024) << " KB";
    progressLabel.setText (note, juce::dontSendNotification);
}

void FirmwarePanel::paint (juce::Graphics& g)
{
    g.fillAll (bgColour);
    g.setColour (warnCol.withAlpha (0.35f));
    g.drawHorizontalLine (74, 12.0f, (float) getWidth() - 12.0f);
    g.setColour (accentCol.withAlpha (0.18f));
    g.drawHorizontalLine (getHeight() - 150, 12.0f, (float) getWidth() - 12.0f);
}

void FirmwarePanel::resized()
{
    auto area = getLocalBounds().reduced (12);

    title.setBounds (area.removeFromTop (20));
    warningText.setBounds (area.removeFromTop (48));
    area.removeFromTop (14);

    {
        auto row = area.removeFromTop (28);
        fileButton.setBounds (row.removeFromLeft (140).reduced (1));
        row.removeFromLeft (10);
        fileLabel.setBounds (row);
    }

    area.removeFromTop (6);

    {
        auto row = area.removeFromTop (26);
        targetLabel.setBounds (row.removeFromLeft (70));
        targetBox.setBounds (row.removeFromLeft (150).reduced (1));
        row.removeFromLeft (16);
        portLabel.setBounds (row.removeFromLeft (34));
        portBox.setBounds (row.removeFromLeft (300).reduced (1));
        row.removeFromLeft (6);
        rescanButton.setBounds (row.removeFromLeft (80).reduced (1));
    }

    area.removeFromTop (8);

    // The report and the procedure side by side: what you have, and what to
    // do with it.
    auto middle = area.removeFromTop (juce::jmax (120, area.getHeight() - 150));
    fileReport.setBounds (middle.removeFromLeft (middle.getWidth() / 2 - 8));
    middle.removeFromLeft (16);
    stepsLabel.setBounds (middle);

    area.removeFromTop (12);

    waitingToggle.setBounds (area.removeFromTop (24));
    powerToggle.setBounds (area.removeFromTop (24));
    if (oddityToggle.isVisible()) oddityToggle.setBounds (area.removeFromTop (24));
    else area.removeFromTop (24);

    area.removeFromTop (8);

    {
        auto row = area.removeFromTop (30);
        dryRunButton.setBounds (row.removeFromLeft (100).reduced (1));
        row.removeFromLeft (8);
        flashButton.setBounds (row.removeFromLeft (190).reduced (1));
        row.removeFromLeft (12);
        progress.setBounds (row.removeFromLeft (200).reduced (0, 6));
        row.removeFromLeft (10);
        progressLabel.setBounds (row);
    }
}
