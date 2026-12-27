/*
    RecordPanel.h - the Record tab.

    Two halves, because there are two jobs and conflating them in one set of
    controls is how you end up recording the wrong thing:

      * Sample - choose a source, record, keep it in a pool slot. This is the
        resampling workflow: play an instrument, or the Digitakt over USB, and
        the result is a sample you can trig.

      * Stems - choose the master and whichever tracks you want, record while
        the sequencer runs, get one .wav each.
*/

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "RecordController.h"
#include "Recorder.h"
#include "SamplePool.h"

class RecordPanel : public juce::Component,
                    private juce::Timer
{
public:
    struct Listener
    {
        virtual ~Listener() = default;
        virtual void statusMessage (const juce::String&, bool isError) = 0;
        virtual void poolChanged() = 0;
        /** Lets the editor attach or drop the engine's tap as needed. */
        virtual void recordingStateChanged() = 0;
        /** Where the editor would like files to go by default. */
        virtual juce::File recordingFolder() = 0;
        /** Whether any audio is flowing at all. */
        virtual bool audioRunning() = 0;
        /** What the open device runs at. Files are labelled with it. */
        virtual double audioSampleRate() = 0;
        virtual int wavBitDepth() = 0;
        /** Whether the open device actually has inputs. */
        virtual bool audioInputAvailable() = 0;
    };

    RecordPanel (RecordController&, SamplePool&);
    ~RecordPanel() override;

    void setListener (Listener* l) { listener = l; }
    void refresh();

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;

    void toggleSampling();
    void keepCapture();
    void discardCapture();
    void toggleStems();
    void chooseFolder();
    void updateEnablement();

    /** A level bar that does not pretend to more precision than it has. */
    class Meter : public juce::Component
    {
    public:
        void setLevel (float peakIn, float rmsIn)
            { peak = peakIn; rms = rmsIn; repaint(); }
        void paint (juce::Graphics&) override;
    private:
        float peak { 0.0f }, rms { 0.0f };
    };

    RecordController& controller;
    SamplePool& pool;
    Listener* listener = nullptr;

    std::vector<float> pending;        // captured, not yet kept
    juce::File folder;
    int dividerY { 0 };                // where resized() put the rule

    //== sampling =============================================================
    juce::Label      sampleTitle, sourceLabel, lengthLabel, captureInfo;
    juce::ComboBox   sourceBox, trackBox;
    juce::Slider     maxLength { juce::Slider::IncDecButtons,
                                 juce::Slider::TextBoxLeft };
    juce::TextButton recordButton { "Record" };
    juce::TextButton keepButton { "Keep in slot" }, discardButton { "Discard" };
    juce::ToggleButton trimToggle { "Trim silence" },
                       normaliseToggle { "Normalise" };
    juce::Label      slotLabel;
    juce::ComboBox   slotBox;
    Meter            meter;

    //== stems ================================================================
    juce::Label      stemTitle, sessionLabel, folderLabel, stemInfo;
    juce::TextEditor sessionName;
    juce::TextButton folderButton { "Folder..." };
    juce::ToggleButton masterToggle { "Master" };
    juce::ToggleButton trackToggles[dtk::rec::numStems];
    juce::TextButton allButton { "All" }, noneButton { "None" };
    juce::TextButton stemButton { "Record stems" };

    std::unique_ptr<juce::FileChooser> chooser;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RecordPanel)
};
