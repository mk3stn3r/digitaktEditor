#include "EmulatorSettings.h"

EmulatorSettings::EmulatorSettings (std::function<void (const juce::File&)> use) : useOs (std::move (use))
{
    addAndMakeVisible (title);
    title.setColour (juce::Label::textColourId, juce::Colour (0xff8fbf9f));
    title.setFont (juce::FontOptions (13.0f, juce::Font::bold));
    for (auto* l : { &folderLabel, &versionLabel })
    {
        addAndMakeVisible (*l);
        l->setJustificationType (juce::Justification::centredRight);
    }
    for (auto* l : { &info, &about })
    {
        addAndMakeVisible (*l);
        l->setFont (juce::FontOptions (12.0f));
        l->setColour (juce::Label::textColourId, juce::Colour (0xff8a929c));
        l->setJustificationType (juce::Justification::topLeft);
    }

    addAndMakeVisible (folderField);
    folderField.setTextToShowWhenEmpty ("none yet", juce::Colour (0xff6a727c));
    folderField.onReturnKey = folderField.onFocusLost = [this]
    {
        const auto text = folderField.getText().trim().unquoted();
        if (text == EmulatedDigitakt::osFolder().getFullPathName()) return;
        const auto path = text.startsWithChar ('~') ? juce::File::getSpecialLocation (juce::File::userHomeDirectory).getFullPathName() + text.substring (1) : text;
        if (path.isNotEmpty() && ! juce::File::isAbsolutePath (path)) { problem = "Please write the whole path, or use Browse."; showCurrent(); return; }
        chosen (path.isEmpty() ? juce::File() : juce::File (path));
    };
    addAndMakeVisible (browseButton);
    browseButton.onClick = [this] { browse(); };
    addAndMakeVisible (againButton);
    againButton.setTooltip ("After you have put another file into the folder.");
    againButton.onClick = [this] { look(); };

    addAndMakeVisible (versionBox);
    versionBox.onChange = [this]
    {
        const int i = versionBox.getSelectedId() - 1;
        if (juce::isPositiveAndBelow (i, (int) found.size()) && found[(size_t) i].build != shownBuild) useOs (found[(size_t) i].file);
        // What it says is what is in use; the timer follows when that changes.
        showCurrent();
    };

    about.setText ("The emulated Digitakt needs Elektron's operating system, which is not included. Download it from the "
                   "Digitakt's page on elektron.se, unpack it and choose its folder here. Versions 1.53 and 1.54 have been tried.\n\n"
                   "The editor keeps a copy, so the folder may be moved later. Projects and samples of the emulated Digitakt "
                   "stay when the version changes, but it starts again for that: save your project on it first.",
                   juce::dontSendNotification);
    setSize (540, 300);
    look();
    startTimer (500);
}

void EmulatorSettings::browse()
{
    const auto now = EmulatedDigitakt::osFolder();
    chooser = std::make_unique<juce::FileChooser> ("The folder with the Digitakt OS file (.syx)",
        now.isDirectory() ? now : juce::File::getSpecialLocation (juce::File::userHomeDirectory));
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
        [safe = juce::Component::SafePointer<EmulatorSettings> (this)] (const juce::FileChooser& fc)
        { if (safe != nullptr && fc.getResult() != juce::File()) safe->chosen (fc.getResult()); });
}

void EmulatorSettings::chosen (const juce::File& f)
{
    // Somebody may well pick the file itself.
    EmulatedDigitakt::setOsFolder (f.existsAsFile() ? f.getParentDirectory() : f);
    look();
    // With nothing set up yet there is nothing to lose and nothing to ask.
    if (! EmulatedDigitakt::hasOs() && ! found.empty()) useOs (found.front().file);
}

void EmulatorSettings::look()
{
    const auto folder = EmulatedDigitakt::osFolder();
    folderField.setText (folder.getFullPathName(), juce::dontSendNotification);
    found = EmulatedDigitakt::findOs (folder);
    problem = folder == juce::File()  ? juce::String()
            : ! folder.isDirectory()  ? "This folder does not exist."
            : found.empty()           ? "There is no Digitakt OS file in this folder. It has to be unpacked, and for the Digitakt I."
                                      : juce::String();
    versionBox.clear (juce::dontSendNotification);
    for (size_t i = 0; i < found.size(); ++i)
        versionBox.addItem (found[i].version + "   (" + found[i].file.getFileName() + ")", (int) i + 1);
    versionBox.setEnabled (! found.empty());
    showCurrent();
}

void EmulatorSettings::showCurrent()
{
    const auto now = EmulatedDigitakt::currentOs();
    shownBuild = now.build;
    shownChange = now.file.getLastModificationTime();
    int id = 0;
    for (size_t i = 0; i < found.size() && id == 0; ++i) if (found[i].build == now.build) id = (int) i + 1;
    versionBox.setTextWhenNothingSelected (found.empty() ? "none found" : "choose one");
    versionBox.setSelectedId (id, juce::dontSendNotification);

    juce::String text = problem;
    if (text.isNotEmpty()) text << "\n";
    text << (now.build.isEmpty() ? juce::String ("No OS has been set up yet.") : "In use: Digitakt OS " + now.version + ".");
    info.setText (text, juce::dontSendNotification);
    info.setColour (juce::Label::textColourId, juce::Colour (problem.isEmpty() ? 0xff8a929c : 0xffe07a5f));
}

void EmulatorSettings::timerCallback()
{
    // It can also be changed on the Digitakt's front and in the Tools menu.
    if (EmulatedDigitakt::osChangedAt() != shownChange) showCurrent();
}

void EmulatorSettings::paint (juce::Graphics& g) { g.fillAll (juce::Colour (0xff16181c)); }

void EmulatorSettings::resized()
{
    constexpr int margin = 12, labelW = 160, fieldX = margin + labelW + 5;
    const int w = getWidth() - 2 * margin, right = margin + w;
    int y = 8;
    title.setBounds (margin, y, w, 22);
    y += 28;
    folderLabel.setBounds (margin, y, labelW, 24);
    folderField.setBounds (fieldX, y, right - fieldX - 90, 24);
    browseButton.setBounds (right - 84, y, 84, 24);
    y += 30;
    versionLabel.setBounds (margin, y, labelW, 24);
    versionBox.setBounds (fieldX, y, right - fieldX - 90, 24);
    againButton.setBounds (right - 84, y, 84, 24);
    y += 30;
    info.setBounds (fieldX - 5, y, right - fieldX + 5, 52);
    y += 60;
    about.setBounds (margin, y, w, 110);
}
