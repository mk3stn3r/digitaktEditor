/*
    Tui.h - the editor as a text screen.

    Fits 80 x 24, the size of a bare Linux console: menu bar, sixteen tracks by
    thirty-two steps, step line, status line and function keys. A taller
    terminal also shows the sample slots under the grid.
*/

#pragma once

#include "../Headless/Session.h"
#include "Screen.h"

class Tui
{
public:
    explicit Tui (Session& s) : session (s) {}
    void run (const std::atomic<bool>& quitRequested);

private:
    enum class View { grid, samples };

    enum Action
    {
        actNone, actHelp, actSaveNumber, actLoadNumber, actGroove, actPlay, actPage, actSamples,
        actClearTrack, actMenu, actQuit,
        actNew, actOpen, actSaveSyx, actSaveSyxAs, actImportMidi, actExportMidi, actExportWav,
        actSettings, actUndo, actRedo, actLength, actTrackLength, actTempo, actName, actClearStep,
        actPattern, actPage1, actPage2, actPage3, actPage4,
        actLoop, actLink, actLinkTransport, actDownload, actReceive, actSend, actDrive, actMidiOut,
        actRefresh, actShortcuts, actLog, actAbout
    };
    struct MenuItem { juce::String name, key; Action action; int tick; bool enabled; };

    void draw();
    void drawTop();
    void drawGrid();
    void drawPool (int y, int h);
    void drawSamples();
    void drawBottom();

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
    static int trackY (int track);              // row under gridTop

    Session& session;
    View view = View::grid;
    int track = 0, step = 0, page = 0;
    bool quitting = false;
    int lastPlayStep = -2;

    // samples view
    bool poolFocused = false;
    int slot = 1, poolScroll = 1;
    juce::File directory;
    juce::Array<juce::File> entries;            // folders first
    int numFolders = 0, entry = 0, entryScroll = 0;
};
