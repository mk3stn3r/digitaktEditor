/*
    EmulatorSettings.h - File > Settings > Emulator: where the operating system
    of the emulated Digitakt comes from.

    Elektron's OS file is not part of this program. The user names the folder
    their .syx files are in, and picks one of the versions found there.
*/

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "Digiemu/EmulatedDigitakt.h"

class EmulatorSettings : public juce::Component,
                         private juce::Timer
{
public:
    /** `use` takes an OS: it asks where that costs something, and sets it up. */
    explicit EmulatorSettings (std::function<void (const juce::File&)> use);

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void browse();
    void chosen (const juce::File& folder);
    void look();
    void showCurrent();

    std::function<void (const juce::File&)> useOs;
    std::vector<EmulatedDigitakt::Os> found;
    juce::String problem, shownBuild;
    juce::Time shownChange;

    juce::Label title { {}, "Operating system" };
    juce::Label folderLabel { {}, "Folder with the OS file:" }, versionLabel { {}, "Version:" };
    juce::TextEditor folderField;
    juce::TextButton browseButton { "Browse..." }, againButton { "Look again" };
    juce::ComboBox versionBox;
    juce::Label info, about;
    std::unique_ptr<juce::FileChooser> chooser;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EmulatorSettings)
};
