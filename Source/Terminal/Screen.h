/*
    Screen.h - drawing and dialogs in the manner of Midnight Commander.

    A thin layer over ncurses. Text goes in as UTF-8; on a terminal that is not
    UTF-8 the few graphic characters fall back to ASCII.
*/

#pragma once

#include <functional>
#include <string>
#include <vector>

#include <juce_core/juce_core.h>

namespace term
{
    /** Colour roles, as Midnight Commander uses them. */
    enum Role
    {
        panel = 1, frame, panelBright, panelDim, cursor, cursorOff, menuBar, menuHot, menuItem,
        menuCursor, menuCursorHot, keyNumber, keyLabel, dialog, dialogTitle, dialogField,
        dialogFocus, error, status, trig, trigNote, trigSample, trigWeak, playhead,
        led, ledDim, orange, orangeBox, numRoles
    };

    void open();
    void close();
    bool utf8();
    int  width();
    int  height();

    void put (int x, int y, const juce::String& text, Role, bool bold = false);
    /** Exactly `w` cells: cut, or filled with blanks. */
    void field (int x, int y, int w, const juce::String& text, Role, bool bold = false);
    void fill (int x, int y, int w, int h, Role);
    enum class Line { single, doubled };
    void box (int x, int y, int w, int h, Role, Line = Line::single,
              const juce::String& title = {}, Role titleRole = frame);
    void rule (int x, int y, int w, Role);          // joins a box's sides
    /** A dialog's shadow, as MC draws it. */
    void shadow (int x, int y, int w, int h);

    const char* glyph (const char* fancy, const char* plain);

    //== input ================================================================
    enum Key
    {
        none = -1, up = 1000, down, left, right, home, end, pageUp, pageDown,
        tab, backTab, enter, escape, backspace, del, mouse, resized,
        f1 = 1101       // f1 + n - 1
    };
    struct Event
    {
        int key { none };           // a character, ctrl ('A' - 64), or a Key
        int x { 0 }, y { 0 };
    };

    /** Waits up to `ms`. Escape followed by a digit is a function key, as in
        MC, for terminals that keep F1 or F10 to themselves. */
    Event read (int ms);

    //== dialogs ==============================================================
    /** Runs while a dialog waits, so playback and transfers carry on. */
    extern std::function<void()> background;

    void message (const juce::String& title, const juce::String& text, bool isError = false);
    /** The index of the button chosen, or -1 for Escape. */
    int ask (const juce::String& title, const juce::String& text, const juce::StringArray& buttons);

    struct Item
    {
        enum Kind { text, number, choice, toggle } kind;
        juce::String label;
        juce::String value;                 // text and number
        juce::StringArray options {};       // choice
        int index { 0 };                    // choice, or 0/1 for a toggle
        double low { 0 }, high { 0 }, step { 1 };
        int width { 24 };
    };
    /** Edits the items in place. False when cancelled. */
    bool form (const juce::String& title, std::vector<Item>&, const juce::String& note = {},
               const juce::String& okText = "OK");

    /** Picks a row. `row` draws nothing but supplies the text. -1 = cancelled. */
    int list (const juce::String& title, int count, int selected,
              const std::function<juce::String (int)>& row, const juce::String& note = {});

    /** A file to open, or a name to save under. Nonexistent file = cancelled. */
    juce::File chooseFile (const juce::String& title, const juce::File& start,
                           const juce::String& wildcard, const juce::String& saveName = {});
}
