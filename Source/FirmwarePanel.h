/*
    FirmwarePanel.h - sending an OS update to the instrument.

    The transfer itself is the same bulk SysEx write the Send button already
    does. Everything else in this panel exists to make it hard to do the
    wrong thing, because this is the one operation here whose failure mode is
    a device that no longer starts.

    The shape of it:

      * The file is inspected the moment it is chosen, and what was found is
        shown - model, message count, size - rather than reduced to a tick.
        A user who can see the facts can catch what the check could not.

      * Send stays disabled until the file passes, a target is chosen, a port
        is open, and the user has confirmed, separately, that the instrument
        is actually waiting and that they will not cut the power. These are
        not decoration: the first is the one people get wrong, and the second
        is the one that destroys hardware.

      * There is a dry run, which does everything except write to the port.

    The panel never picks a file, a port or a target by itself, and nothing
    here starts on a timer.
*/

#pragma once

#include <atomic>
#include <memory>

#include <juce_gui_basics/juce_gui_basics.h>

#include "DigitaktCore.h"
#include "Firmware.h"
#include "RawMidiOut.h"

class FirmwarePanel : public juce::Component,
                      private juce::Timer
{
public:
    struct Listener
    {
        virtual ~Listener() = default;
        virtual void statusMessage (const juce::String&, bool isError) = 0;
        /** The model the editor last saw on the wire, or -1. */
        virtual int detectedModelId() = 0;
        /** True while anything else is using the instrument's port. */
        virtual bool instrumentBusy() = 0;
    };

    FirmwarePanel();
    ~FirmwarePanel() override;

    void setListener (Listener* l) { listener = l; }
    void refreshPorts();

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;

    void chooseFile();
    void inspectChosenFile();
    void updateGate();
    void beginFlash (bool dryRun);
    void finishFlash (bool ok, const juce::String& message);
    int  targetModelId() const;

    /** Runs the write off the message thread: a multi-megabyte blocking
        write would otherwise freeze the window for the whole transfer, which
        looks exactly like a crash at the worst possible moment. */
    class FlashThread : public juce::Thread
    {
    public:
        FlashThread (FirmwarePanel& o) : juce::Thread ("os-upgrade"), owner (o) {}
        ~FlashThread() override { stopThread (4000); }

        void go (std::string portId, dtk::Bytes data, bool dry);
        void run() override;

        std::atomic<int64_t> sent { 0 };
        std::atomic<int64_t> total { 0 };

    private:
        FirmwarePanel& owner;
        std::string port;
        dtk::Bytes bytes;
        bool dryRun { false };
    };

    Listener* listener = nullptr;

    juce::File chosenFile;
    dtk::Bytes fileBytes;
    dtk::fw::Report report;
    bool haveFile { false };

    std::vector<RawMidiOut::Port> ports;

    FlashThread flasher { *this };
    std::atomic<bool> flashing { false };

    //== widgets ==============================================================
    juce::Label      title, warningText;
    juce::TextButton fileButton { "Choose OS file..." };
    juce::Label      fileLabel;
    juce::TextEditor fileReport;

    juce::Label      targetLabel, portLabel;
    juce::ComboBox   targetBox, portBox;
    juce::TextButton rescanButton { "Rescan" };

    juce::Label      stepsLabel;
    juce::ToggleButton waitingToggle
        { "The instrument is in OS UPGRADE mode and says it is waiting" };
    juce::ToggleButton powerToggle
        { "I will not switch it off or unplug it until it has rebooted" };
    juce::ToggleButton oddityToggle
        { "I have checked the file myself" };

    juce::TextButton dryRunButton { "Dry run" };
    juce::TextButton flashButton { "Send OS to instrument" };
    juce::ProgressBar progress { progressValue };
    double progressValue { 0.0 };
    juce::Label      progressLabel;

    std::unique_ptr<juce::FileChooser> chooser;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FirmwarePanel)
};
