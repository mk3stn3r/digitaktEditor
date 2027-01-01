/*
    Tui.h - the editor as a text screen.

    Fits 80 x 24, the size of a bare Linux console: menu bar, sixteen tracks by
    thirty-two steps, step line, status line and function keys. A taller
    terminal also shows the sample slots under the grid.
*/

#pragma once

#include "../Headless/Session.h"
#include "Screen.h"

#include <map>

class Tui
{
public:
    explicit Tui (Session& s) : session (s) {}
    void run (const std::atomic<bool>& quitRequested);

private:
    enum class View { grid, samples, emulator };

    enum Action
    {
        actNone, actHelp, actSaveNumber, actLoadNumber, actGroove, actPlay, actPage, actSamples,
        actClearTrack, actMenu, actQuit,
        actNew, actOpen, actSaveSyx, actSaveSyxAs, actImportMidi, actExportMidi, actExportWav,
        actSettings, actUndo, actRedo, actLength, actTrackLength, actTempo, actName, actClearStep,
        actPattern, actPage1, actPage2, actPage3, actPage4,
        actLoop, actLink, actLinkTransport, actDownload, actReceive, actSend, actDrive, actMidiOut,
        actEmulator, actEmulatorOff, actEmulatorSetup, actStart, actStop, actRecord, actOverdub, actRefresh, actShortcuts, actLog, actAbout
    };
    struct MenuItem { juce::String name, key; Action action; int tick; bool enabled; };

    void draw();
    void drawTop();
    void drawGrid();
    void drawPool (int y, int h);
    void drawSamples();
    void drawBottom();

    // the emulated Digitakt's front: TuiEmulator.cpp
    struct EmulatorLayout { int x = 0, y = 0, w = 0, h = 0, steps = 0, left = 0; };
    EmulatorLayout emulatorLayout() const;
    void drawEmulator();
    bool emulatorKey (int key);
    void clickEmulator (int x, int y);
    void press (int key);
    void releaseKeys();
    void letGo();
    void openEmulator();
    void setUpEmulator();
    static juce::String emulatorKeyName (int functionKey);

    void handle (const term::Event&);
    bool gridKey (int key);
    bool samplesKey (int key);
    void clickGrid (int x, int y);
    void clickSamples (int x, int y);
    void perform (Action);

    std::vector<MenuItem> menu (int index);
    void openMenu (int index);

    // dialogs
    void pickNumber();
    void editGroove();
    void editSettings();
    void editLength();
    void editTrackLength();
    void exportMidi();
    void exportWav();
    void download();
    void send();
    void saveNumber();
    void help();
    bool confirmDiscard();
    bool confirmQuit();

    void select (int track, int step);
    void changeTrackLength (int by);
    void bump (const char* field, int by);
    void cycleSample (int by);
    void readDirectory (const juce::File&, const juce::String& highlight = {});
    void loadHighlighted();

    int  gridTop() const { return 3; }
    static int cellX (int column);              // column 0-31
    // Play, stop, record and overdub, in the frame above the grid.
    static int transportX() { return term::width() - 44; }
    static int transportWidth (int button) { return button < 2 ? 8 : 7; }
    static int trackY (int track);              // row under gridTop

    Session& session;
    View view = View::grid;
    int track = 0, step = 0, page = 0;
    bool quitting = false;
    int lastPad = 0;
    juce::uint32 lastPadAt = 0;

    // samples view
    bool poolFocused = false;
    int slot = 1, poolScroll = 1;
    juce::File directory;
    juce::Array<juce::File> entries;            // folders first
    int numFolders = 0, entry = 0, entryScroll = 0;

    // emulator view
    EmulatedDigitakt::Picture picture;
    std::map<int, juce::uint32> held;           // key -> when it goes up; 0: with the next one
};
