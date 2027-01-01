/*
    AppMenu.cpp - the menu bar: File, Edit, View, Tools, Window, Help.

    Every entry is an application command, so the menu, its keyboard shortcut
    and the shortcut list under Help all come from the one table below and
    cannot disagree. Entries that start something long-running change into the
    entry that stops it.
*/

#include "Log.h"
#include "MainComponent.h"

namespace
{
    enum Command
    {
        cmdNew = 0x1001, cmdOpen, cmdSave, cmdSaveAs, cmdSaveBank,
        cmdImportMidi, cmdExportMidi, cmdExportWav, cmdSettings, cmdQuit,

        cmdUndo = 0x1101, cmdRedo, cmdGroove,

        cmdTab = 0x1201,        // + tab index
        cmdPage = 0x1301,       // + page index

        cmdPlay = 0x1401, cmdRecord, cmdOverdub, cmdLoop, cmdFollow, cmdLink, cmdLinkTransport, cmdDownload, cmdReceive, cmdSend, cmdProbe, cmdEmulator, cmdEmulatorSetup,

        cmdMinimise = 0x1501, cmdFullScreen, cmdResetSize, cmdInstruments,

        cmdShortcuts = 0x1601, cmdShowLog, cmdAbout
    };

    constexpr int ctrl      = juce::ModifierKeys::commandModifier;
    constexpr int ctrlShift = ctrl | juce::ModifierKeys::shiftModifier;

    const char* const menuNames[] = { "File", "Edit", "View", "Tools", "Window", "Help" };

    // Keys the step grid handles itself, for the list under Help.
    const char* const gridKeys[][2] = {
        { "Arrows",  "Move the selection; past the edge turns the page" },
        { "Space",   "Trig on / off" },
        { "1 - 8",   "Play T1-T8" },
        { "r",       "Record what you play; a track starts over empty" },
        { "o",       "Overdub: add what you play" },
        { "n / N",   "Note down / up" },
        { "v / V",   "Velocity down / up" },
        { "l / L",   "Step length down / up" },
        { "p / P",   "Chance down / up by 5 %" },
        { "s / S",   "Sample lock: previous / next slot" },
        { "t / T",   "Track's own sample: previous / next slot" },
        { "d",       "Remove the sample lock" },
        { "c",       "Clear the step's own values" },
        { "C",       "Clear the track" },
        { "Shift",   "Hold: the Length field sets the selected track only" }
    };
}

//==============================================================================
juce::StringArray MainComponent::getMenuBarNames()
{
    juce::StringArray names;
    for (auto* n : menuNames) names.add (n);
    return names;
}

juce::PopupMenu MainComponent::getMenuForIndex (int index, const juce::String&)
{
    juce::PopupMenu m;
    auto add = [this, &m] (std::initializer_list<int> ids)
    {
        for (const int id : ids)
            if (id == 0) m.addSeparator();
            else         m.addCommandItem (&commands, id);
    };

    switch (index)
    {
        case 0: add ({ cmdNew, cmdOpen, 0, cmdSave, cmdSaveAs, cmdSaveBank, 0,
                       cmdImportMidi, cmdExportMidi, cmdExportWav, 0, cmdSettings });
                if (host == nullptr) add ({ 0, cmdQuit });
                break;
        case 1:
        {
            add ({ cmdUndo, cmdRedo, 0, cmdGroove });
            juce::PopupMenu r;
            juce::Array<int> choices { 0, 16, 32, 64, 128, 256 };
            choices.addUsingDefaultSort (groove.restart);
            for (int i = 0; i < choices.size(); ++i)
                if (const int n = choices[i]; i == 0 || n != choices[i - 1])
                    r.addItem (n == 0 ? juce::String ("Never (INF)") : "Every " + juce::String (n) + " Steps",
                               true, n == groove.restart, [this, n] { setRestart (n); });
            m.addSubMenu ("Restart All Tracks", r, editor != nullptr);
            break;
        }
        case 2:
            for (int i = 0; i < tabs.getNumTabs(); ++i) add ({ cmdTab + i });
            m.addSeparator();
            for (int i = 0; i < PatternGrid::numPages; ++i) add ({ cmdPage + i });
            break;
        case 3: add ({ cmdPlay, cmdRecord, cmdOverdub, cmdLoop });
                if (host != nullptr)          add ({ cmdFollow });
                else if (link.available())    add ({ 0, cmdLink, cmdLinkTransport });
                add ({ 0, cmdDownload, cmdReceive, cmdSend, cmdProbe });
                if (host == nullptr) add ({ 0, cmdEmulator, cmdEmulatorSetup });
                break;
        case 4: if (host == nullptr) add ({ cmdMinimise, cmdFullScreen });
                add ({ cmdResetSize, 0, cmdInstruments });
                break;
        case 5: add ({ cmdShortcuts, cmdShowLog, 0, cmdAbout }); break;
        default: break;
    }
    return m;
}

//==============================================================================
void MainComponent::getAllCommands (juce::Array<juce::CommandID>& ids)
{
    ids.addArray ({ cmdNew, cmdOpen, cmdSave, cmdSaveAs, cmdSaveBank, cmdImportMidi,
                    cmdExportMidi, cmdExportWav, cmdSettings, cmdUndo, cmdRedo, cmdGroove });
    for (int i = 0; i < tabs.getNumTabs(); ++i)       ids.add (cmdTab + i);
    for (int i = 0; i < PatternGrid::numPages; ++i)   ids.add (cmdPage + i);
    ids.addArray ({ cmdPlay, cmdRecord, cmdOverdub, cmdLoop, cmdDownload, cmdReceive, cmdSend, cmdProbe,
                    cmdResetSize, cmdInstruments, cmdShortcuts, cmdShowLog, cmdAbout });

    // Quitting and the window itself are the DAW's business in a plugin.
    if (host == nullptr) ids.addArray ({ cmdQuit, cmdMinimise, cmdFullScreen, cmdEmulator, cmdEmulatorSetup });
    else                 ids.add (cmdFollow);
    if (host == nullptr && link.available()) ids.addArray ({ cmdLink, cmdLinkTransport });
}

void MainComponent::getCommandInfo (juce::CommandID id, juce::ApplicationCommandInfo& info)
{
    auto set = [&info] (const juce::String& name, int category, int key = 0, int mods = 0)
    {
        info.setInfo (name, name, menuNames[category], 0);
        info.defaultKeypresses.clear();
        if (key != 0) info.addDefaultKeypress (key, juce::ModifierKeys (mods));
    };
    const bool havePattern = editor != nullptr;

    switch (id)
    {
        case cmdNew:        set ("New", 0, 'n', ctrl); return;
        case cmdOpen:       set ("Open...", 0, 'o', ctrl); return;
        case cmdSave:       set (dirty ? "Save *" : "Save", 0, 's', ctrl);
                            info.setActive (havePattern); return;
        case cmdSaveAs:     set ("Save As...", 0, 's', ctrlShift);
                            info.setActive (havePattern); return;
        case cmdSaveBank:   set ("Save as Pattern " + juce::String (bankNumber).paddedLeft ('0', 2)
                                     + (bankDirty ? " *" : ""), 0, 'b', ctrl);
                            info.setActive (havePattern); return;
        case cmdImportMidi: set ("Import MIDI...", 0, 'i', ctrl); return;
        case cmdExportMidi: set (midiPlaying.load() ? "Stop Playing into the Device"
                                                    : "Export MIDI...", 0, 'e', ctrl);
                            info.setActive (havePattern); return;
        case cmdExportWav:  set ("Export WAV...", 0, 'e', ctrlShift);
                            info.setActive (havePattern); return;
        case cmdSettings:   set ("Settings...", 0, ',', ctrl); return;
        case cmdQuit:       set ("Quit", 0, 'q', ctrl); return;

        case cmdUndo:       set ("Undo", 1, 'z', ctrl);
                            info.setActive (history.canUndo()); return;
        case cmdRedo:       set ("Redo", 1, 'z', ctrlShift);
                            info.addDefaultKeypress ('y', juce::ModifierKeys (ctrl));
                            info.setActive (history.canRedo()); return;
        case cmdGroove:     set ("Groove...", 1, 'g', ctrl); return;

        case cmdPlay:       set (engine.isPlaying() ? "Stop" : "Play", 3,
                                 juce::KeyPress::F5Key); return;
        case cmdRecord:     set ("Record Notes", 3);
                            info.setTicked (live.mode() == LiveRecorder::Mode::record);
                            info.setActive (havePattern); return;
        case cmdOverdub:    set ("Overdub Notes", 3);
                            info.setTicked (live.mode() == LiveRecorder::Mode::overdub);
                            info.setActive (havePattern); return;
        case cmdLoop:       set ("Loop", 3, 'l', ctrl);
                            info.setTicked (engine.isLooping()); return;
        case cmdFollow:     set ("Follow the DAW's Transport", 3);
                            info.setTicked (followHost.load()); return;
        case cmdLink:       set ("Ableton Link", 3, 'k', ctrl);
                            info.setTicked (link.enabled()); return;
        case cmdLinkTransport: set ("Link: Share Play and Stop", 3);
                            info.setTicked (link.startStopSync()); return;
        case cmdEmulator:   set ("Emulated Digitakt", 3);
                            info.setTicked (midi.emulatorOpen()); return;
        case cmdEmulatorSetup: set ("Set Up Emulated Digitakt...", 3);
                            info.setActive (! midi.emulatorOpen()); return;
        case cmdDownload:   set (requester.isBusy() ? "Stop Download"
                                                    : "Download from Digitakt...", 3, 'd', ctrl); return;
        case cmdReceive:    set (midi.isReceiving() ? "Stop Receiving and Load"
                                                    : "Receive from Digitakt", 3, 'r', ctrl); return;
        case cmdSend:       set ("Send to Digitakt...", 3, 'u', ctrl);
                            info.setActive (havePattern); return;
        case cmdProbe:      set ("Probe: Compare with a File...", 3);
                            info.setActive (havePattern); return;

        case cmdMinimise:   set ("Minimise", 4, 'm', ctrl); return;
        case cmdFullScreen: set ("Full Screen", 4, juce::KeyPress::F11Key);
                            info.setTicked (juce::Desktop::getInstance().getKioskModeComponent()
                                                != nullptr); return;
        case cmdResetSize:  set ("Default Size", 4);
                            info.setActive (juce::Desktop::getInstance().getKioskModeComponent()
                                                == nullptr); return;

        case cmdInstruments: set (instrumentsPanel.anyEditorOpen() ? "Hide Instrument Windows"
                                                                   : "Show Instrument Windows",
                                  4, 'h',
                                 #if JUCE_MAC
                                  ctrlShift);       // Cmd+H hides the whole program there
                                 #else
                                  ctrl);
                                 #endif
                            info.setActive (instrumentsPanel.canToggleEditors()); return;

        case cmdShortcuts:  set ("Keyboard Shortcuts", 5, juce::KeyPress::F1Key); return;
        case cmdShowLog:    set ("Show Log File", 5); return;
        case cmdAbout:      set ("About", 5); return;
        default: break;
    }

    if (id >= cmdTab && id < cmdTab + tabs.getNumTabs())
    {
        const int i = id - cmdTab;
        set (tabs.getTabNames()[i], 2, '1' + i, ctrl);
        info.setTicked (tabs.getCurrentTabIndex() == i);
    }
    else if (id >= cmdPage && id < cmdPage + PatternGrid::numPages)
    {
        const int i = id - cmdPage;
        const int first = i * PatternGrid::stepsPerPage + 1;
        set ("Steps " + juce::String (first) + "-"
                 + juce::String (first + PatternGrid::stepsPerPage - 1),
             2, '1' + i, juce::ModifierKeys::altModifier);
        info.setTicked (grid.getPage() == i);
    }
}

bool MainComponent::perform (const InvocationInfo& invocation)
{
    const int id = invocation.commandID;
    auto* window = findParentComponentOfClass<juce::DocumentWindow>();

    switch (id)
    {
        case cmdNew:        newPattern(); return true;
        case cmdOpen:       openFile(); return true;
        case cmdSave:       saveFile (false); return true;
        case cmdSaveAs:     saveFile (true); return true;
        case cmdSaveBank:   saveBankPattern(); return true;
        case cmdImportMidi: importMidi(); return true;
        case cmdExportMidi: exportMidi(); return true;
        case cmdExportWav:  exportWav(); return true;
        case cmdSettings:   showSettings(); return true;
        case cmdQuit:       juce::JUCEApplicationBase::getInstance()->systemRequestedQuit(); return true;

        case cmdUndo:       undo(); return true;
        case cmdRedo:       redo(); return true;
        case cmdGroove:     showGroovePanel(); return true;

        case cmdPlay:       togglePlay(); return true;
        case cmdRecord:     recordPressed (LiveRecorder::Mode::record); return true;
        case cmdOverdub:    recordPressed (LiveRecorder::Mode::overdub); return true;
        case cmdLoop:       engine.setLooping (! engine.isLooping());
                            setStatus (engine.isLooping() ? "Loop on." : "Loop off - plays once and stops.");
                            return true;
        case cmdFollow:
            followHost.store (! followHost.load());
            setStatus (followHost.load() ? "Follows the DAW: its tempo, its position, its Play and Stop."
                                         : "Runs on its own: this pattern's tempo, F5 plays and stops.");
            tellHost();
            return true;
        case cmdLink:       setLinkEnabled (! link.enabled()); soundSettingsChanged(); return true;
        case cmdLinkTransport:
            sound.linkStartStop = ! link.startStopSync();
            link.setStartStopSync (sound.linkStartStop);
            soundSettingsChanged();
            setStatus (sound.linkStartStop ? "Play and Stop are shared with Link programs that allow it."
                                           : "Play and Stop are this program's own again.");
            return true;
        case cmdDownload:   downloadPattern(); return true;
        case cmdReceive:    toggleReceive(); return true;
        case cmdSend:       sendToDevice(); return true;
        case cmdProbe:      showProbe(); return true;
        case cmdEmulator:   openEmulator(); return true;
        case cmdEmulatorSetup: setUpEmulator(); return true;

        case cmdMinimise:   if (window != nullptr) window->setMinimised (true); return true;
        case cmdFullScreen:
        {
            auto& desktop = juce::Desktop::getInstance();
            desktop.setKioskModeComponent (desktop.getKioskModeComponent() == nullptr
                                               ? window : nullptr, false);
            return true;
        }
        case cmdResetSize:
            if (host != nullptr) { host->showAtDefaultSize(); return true; }
            if (window != nullptr)
            {
                window->setFullScreen (false);
                window->centreWithSize (defaultWidth, defaultHeight);
            }
            return true;

        case cmdInstruments: instrumentsPanel.toggleAllEditors(); return true;
        case cmdShortcuts:  showShortcuts(); return true;
        case cmdShowLog:    dtklog::file().revealToUser(); return true;
        case cmdAbout:
            juce::AlertWindow::showMessageBoxAsync (
                juce::MessageBoxIconType::InfoIcon, "Digitakt Pattern Editor",
                "Version " + juce::String (DTK_VERSION)
                + "\n\nA pattern editor and sample sequencer for the Elektron Digitakt, "
                  "grown out of a port of elk-herd.\n\nNot made or endorsed by Elektron.");
            return true;
        default: break;
    }

    if (id >= cmdTab && id < cmdTab + tabs.getNumTabs())
    {
        tabs.setCurrentTabIndex (id - cmdTab);
        return true;
    }
    if (id >= cmdPage && id < cmdPage + PatternGrid::numPages)
    {
        tabs.setCurrentTabIndex (0);
        grid.setPage (id - cmdPage);
        return true;
    }
    return false;
}

//==============================================================================
void MainComponent::showShortcuts()
{
    juce::String text;
    auto line = [&text] (const juce::String& keys, const juce::String& what)
    {
        text << "  " << keys.paddedRight (' ', 30) << what << "\n";
    };

    juce::Array<juce::CommandID> ids;
    getAllCommands (ids);
    juce::String category;
    for (const auto id : ids)
    {
        juce::StringArray keys;
        for (const auto& k : commands.getKeyMappings()->getKeyPressesAssignedToCommand (id))
            keys.add (k.getTextDescription());
        if (keys.isEmpty()) continue;

        juce::ApplicationCommandInfo info (id);
        getCommandInfo (id, info);
        if (info.categoryName != category)
        {
            if (category.isNotEmpty()) text << "\n";
            category = info.categoryName;
            text << category << "\n";
        }
        line (keys.joinIntoString (", "), info.shortName.trimCharactersAtEnd (" *."));
    }

    text << "\nIn the step grid\n";
    for (const auto& k : gridKeys) line (k[0], k[1]);

    auto view = std::make_unique<juce::TextEditor>();
    view->setMultiLine (true);
    view->setReadOnly (true);
    view->setCaretVisible (false);
    view->setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 13.0f,
                                      juce::Font::plain));
    view->setText (text, false);
    view->setSize (620, 560);

    juce::DialogWindow::LaunchOptions options;
    options.dialogTitle = "Keyboard Shortcuts";
    options.dialogBackgroundColour = juce::Colour (0xff16181c);
    options.content.setOwned (view.release());
    options.componentToCentreAround = this;
    options.useNativeTitleBar = true;
    options.resizable = true;
    options.launchAsync();
}

void MainComponent::updateWindowTitle()
{
    if (host != nullptr) return;       // the window is the DAW's
    auto* window = findParentComponentOfClass<juce::DocumentWindow>();
    if (window == nullptr) return;

    // The star used to sit on the Save button; it has to be visible without
    // opening a menu.
    const auto title = (currentFile == juce::File() ? juce::String ("Untitled")
                                                    : currentFile.getFileName())
                     + (dirty ? " *" : "") + " - Digitakt Pattern Editor";
    if (window->getName() != title) window->setName (title);
}
