/*
    Main.cpp - application entry point.
*/

#include <juce_gui_basics/juce_gui_basics.h>

#include "Log.h"
#include "AppIcon.h"
#include "MainComponent.h"

class DigitaktEditorApplication : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override    { return "Digitakt Pattern Editor"; }
    const juce::String getApplicationVersion() override { return "0.1.0"; }
    bool moreThanOneInstanceAllowed() override          { return true; }

    void initialise (const juce::String& commandLine) override
    {
        // First thing, so the crash handler is installed before any plugin,
        // driver or device code runs.
        dtklog::start();
        DTK_LOG ("app", "version " + getApplicationVersion()
                        + ", command line: " + commandLine);

        mainWindow = std::make_unique<MainWindow> (getApplicationName());

        // Opening a .syx straight from the command line makes the app usable
        // from a file manager and from scripts.
        auto args = juce::ArgumentList (getApplicationName(), commandLine);
        for (const auto& a : args.arguments)
        {
            const auto file = a.resolveAsExistingFile();
            if (file.hasFileExtension ("syx"))
            {
                if (auto* mc = dynamic_cast<MainComponent*> (mainWindow->getContentComponent()))
                    mc->loadFile (file);
                break;
            }
        }
    }

    void shutdown() override
    {
        DTK_LOG ("app", "shutting down");
        mainWindow = nullptr;
        DTK_LOG ("app", "clean exit");
    }

    void systemRequestedQuit() override
    {
        auto* mc = mainWindow != nullptr
                 ? dynamic_cast<MainComponent*> (mainWindow->getContentComponent()) : nullptr;
        const auto numbers = mc != nullptr ? mc->unsavedPatterns() : juce::StringArray();
        if (numbers.isEmpty()) { quit(); return; }

        juce::AlertWindow::showOkCancelBox (
            juce::MessageBoxIconType::WarningIcon, "Quit without saving?",
            "These patterns have changes that are not saved:\n\n"
                + numbers.joinIntoString (", "),
            "Quit", "Cancel", nullptr,
            juce::ModalCallbackFunction::create ([] (int result)
                { if (result != 0) juce::JUCEApplication::quit(); }));
    }

private:
    class MainWindow : public juce::DocumentWindow
    {
    public:
        explicit MainWindow (const juce::String& name)
            : DocumentWindow (name,
                              juce::Colour (0xff16181c),
                              DocumentWindow::allButtons)
        {
            setUsingNativeTitleBar (true);
            auto* content = new MainComponent();
            setContentOwned (content, true);
            addKeyListener (content->shortcutListener());
            setResizable (true, true);
            setResizeLimits (900, 520, 10000, 10000);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
            showAppIcon (*this);
        }

        void closeButtonPressed() override
        {
            JUCEApplication::getInstance()->systemRequestedQuit();
        }

        ~MainWindow() override
        {
            // The listener belongs to the content, so let go of it first.
            if (auto* mc = dynamic_cast<MainComponent*> (getContentComponent()))
                removeKeyListener (mc->shortcutListener());
        }

        /** X11 delivers Ctrl+8 as the character DEL, which matches no shortcut.
            Anything the shortcuts did not recognise ends up here. */
        bool keyPressed (const juce::KeyPress& key) override
        {
            if (key.getKeyCode() == 0x7f && key.getModifiers().isCtrlDown())
                if (auto* mc = dynamic_cast<MainComponent*> (getContentComponent()))
                    return mc->shortcutListener()->keyPressed (
                        juce::KeyPress ('8', key.getModifiers(), 0), this);
            return DocumentWindow::keyPressed (key);
        }

    private:
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainWindow)
    };

    std::unique_ptr<MainWindow> mainWindow;
};

START_JUCE_APPLICATION (DigitaktEditorApplication)
