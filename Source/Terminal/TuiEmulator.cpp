/*
    TuiEmulator.cpp - the front of the emulated Digitakt as text.

    Its display of 128 x 64 dots takes 64 x 16 characters in Braille, which
    fits 80 x 24. Where there is room, half blocks make it twice as big and
    sharp; the bare Linux console needs that too, as its font has no Braille.
    A terminal only says that a key was pressed, never that it was let go, so
    FUNC, TRK, PTN and BANK stay down until the key after them.
*/

#include "Tui.h"

using namespace term;
using namespace digiemu;

namespace
{
    struct PanelKey { int key; const char* name; int letter; };
    const PanelKey steps[] = {
        { keyStep1, "1", '1' }, { keyStep1 + 1, "2", '2' }, { keyStep1 + 2, "3", '3' }, { keyStep1 + 3, "4", '4' },
        { keyStep1 + 4, "5", '5' }, { keyStep1 + 5, "6", '6' }, { keyStep1 + 6, "7", '7' }, { keyStep1 + 7, "8", '8' },
        { keyStep1 + 8, "9", 'q' }, { keyStep1 + 9, "10", 'w' }, { keyStep1 + 10, "11", 'e' }, { keyStep1 + 11, "12", 'r' },
        { keyStep1 + 12, "13", 't' }, { keyStep1 + 13, "14", 'y' }, { keyStep1 + 14, "15", 'u' }, { keyStep1 + 15, "16", 'i' } };
    const PanelKey others[] = {
        { keyFunc, "FUNC", 'x' }, { keyTrk, "TRK", 'v' }, { keyPtn, "PTN", 'b' }, { keyBank, "BANK", 'n' },
        { keyRecord, "REC", 'o' }, { keyPlay, "PLAY", ' ' }, { keyStop, "STOP", 'p' } };
    const int pages[] = { keyTrig, keySrc, keyFltr, keyAmp, keyLfo, keyPage, keySong, keyGlobal, keySample, keyTempo };
    const char* const pageNames[] = { "Trig", "Src", "Fltr", "Amp", "Lfo", "Page", "Song", "Global", "Sample", "Tempo" };
    const char knobUp[] = "asdfghjkz", knobDown[] = "ASDFGHJKZ";

    bool stays (int key) { return key == keyFunc || key == keyTrk || key == keyPtn || key == keyBank; }
    bool large() { return width() >= 130 && height() >= 41; }

    /** What an LED's colour comes closest to. */
    Role lamp (juce::uint32 rgb, bool down)
    {
        if (down) return orangeBox;
        const int r = (int) (rgb >> 16 & 255), g = (int) (rgb >> 8 & 255), b = (int) (rgb & 255);
        if (juce::jmax (r, g, b) < 40) return menuItem;
        if (juce::jmin (r, g, b) > 60) return dialogFocus;
        return g > r ? playhead : error;
    }
}

Tui::EmulatorLayout Tui::emulatorLayout() const
{
    EmulatorLayout l;
    l.w = large() ? 128 : 64;
    l.h = large() ? 32 : 16;
    l.x = (width() - l.w) / 2;
    l.y = juce::jmax (2, (height() - 7 - l.h) / 2 + 1);
    l.steps = l.y + l.h + 1;
    l.left = (width() - 78) / 2;
    return l;
}

void Tui::drawEmulator()
{
    auto& device = session.emulated();
    device.picture (picture);
    const auto l = emulatorLayout();
    fill (0, 1, width(), height() - 4, panel);
    box (l.x - 1, l.y - 1, l.w + 2, l.h + 2, frame, Line::single, "Emulated Digitakt");

    const bool on = device.state() == EmulatedDigitakt::State::running;
    auto dot = [&] (int x, int y) { return on && picture.screen[(size_t) y][(size_t) x] != 0; };
    for (int row = 0; row < l.h; ++row)
    {
        juce::String line;
        for (int c = 0; c < l.w; ++c)
        {
            if (large())
            {
                const int k = (dot (c, row * 2) ? 1 : 0) + (dot (c, row * 2 + 1) ? 2 : 0);
                if (utf8()) line << juce::String::charToString ((juce::juce_wchar) (k == 0 ? 0x20 : k == 1 ? 0x2580 : k == 2 ? 0x2584 : 0x2588));
                else        line << (k == 0 ? " " : k == 1 ? "\"" : k == 2 ? "," : "#");
                continue;
            }
            int bits = 0;
            static const int weight[4][2] = { { 1, 8 }, { 2, 16 }, { 4, 32 }, { 64, 128 } };
            for (int y = 0; y < 4; ++y) for (int x = 0; x < 2; ++x) if (dot (c * 2 + x, row * 4 + y)) bits |= weight[y][x];
            if (utf8()) line << juce::String::charToString ((juce::juce_wchar) (0x2800 + bits));
            else        line << (bits == 0 ? " " : juce::countNumberOfBits ((juce::uint32) bits) > 3 ? "#" : ".");
        }
        put (l.x, l.y + row, line, dialogTitle);
    }

    const auto light = [&] (int key)
    {
        const int led = Digitakt::ledOf (key);
        return lamp (on && led >= 0 ? picture.leds[(size_t) led] : 0u, held.count (key) > 0);
    };
    for (int i = 0; i < 16; ++i)
        field (l.left + i * 5, l.steps, 4, juce::String (steps[i].name).paddedLeft (' ', 3), light (steps[i].key));
    int x = l.left;
    for (const auto& k : others)
    {
        const juce::String letter = k.letter == ' ' ? "Space" : juce::String::charToString ((juce::juce_wchar) k.letter);
        put (x, l.steps + 1, letter, panelBright);
        put (x + letter.length() + 1, l.steps + 1, k.name, light (k.key));
        x += letter.length() + juce::String (k.name).length() + 3;
    }
    put (x, l.steps + 1, "Enter YES  Bksp NO", panelBright);
}

bool Tui::emulatorKey (int key)
{
    auto& device = session.emulated();
    for (const auto& k : steps)  if (key == k.letter) { press (k.key); return true; }
    for (const auto& k : others) if (key == k.letter) { press (k.key); return true; }
    for (int i = 0; i < 9; ++i)
    {
        if (key == knobUp[i])   { device.turn (i, 1);  return true; }
        if (key == knobDown[i]) { device.turn (i, -1); return true; }
    }
    if (key >= f1 && key < f1 + 10) { press (pages[key - f1]); return true; }
    switch (key)
    {
        case up:        press (keyUp);    return true;
        case down:      press (keyDown);  return true;
        case left:      press (keyLeft);  return true;
        case right:     press (keyRight); return true;
        case enter:     press (keyYes);   return true;
        case backspace: press (keyNo);    return true;
        case escape:    letGo(); view = View::grid; return true;
        default:        return false;
    }
}

void Tui::press (int key)
{
    auto& device = session.emulated();
    if (stays (key))
    {
        const bool down = held.count (key) == 0;
        device.key (key, down);
        if (down) held[key] = 0; else held.erase (key);
        return;
    }
    if (const auto was = held.find (key); was != held.end()) device.key (key, false);      // again, before it was up
    device.key (key, true);
    held[key] = juce::Time::getMillisecondCounter() + 90;
}

void Tui::releaseKeys()
{
    const auto now = juce::Time::getMillisecondCounter();
    bool any = false;
    for (auto i = held.begin(); i != held.end();)
    {
        if (i->second == 0 || now < i->second) { ++i; continue; }
        session.emulated().key (i->first, false);
        i = held.erase (i);
        any = true;
    }
    if (any) for (auto i = held.begin(); i != held.end();)          // FUNC was for that key
    {
        if (i->second != 0) { ++i; continue; }
        session.emulated().key (i->first, false);
        i = held.erase (i);
    }
}

void Tui::letGo()
{
    for (const auto& h : held) session.emulated().key (h.first, false);
    held.clear();
}

void Tui::clickEmulator (int x, int y)
{
    const auto l = emulatorLayout();
    if (y == l.steps && x >= l.left && x < l.left + 80 && (x - l.left) % 5 < 4) press (keyStep1 + (x - l.left) / 5);
    if (y != l.steps + 1) return;
    int at = l.left;
    for (const auto& k : others)
    {
        const int w = (k.letter == ' ' ? 5 : 1) + 1 + juce::String (k.name).length();
        if (x >= at && x < at + w) { press (k.key); return; }
        at += w + 2;
    }
    if (x >= at && x < at + 9)  press (keyYes);
    if (x >= at + 11 && x < at + 18) press (keyNo);
}

juce::String Tui::emulatorKeyName (int i) { return pageNames[i]; }

void Tui::openEmulator()
{
    if (const auto problem = session.switchEmulatorOn(); problem.isNotEmpty())
    {
        if (EmulatedDigitakt::hasOs()) session.say (problem, true);
        else setUpEmulator();
        return;
    }
    view = View::emulator;
}

void Tui::setUpEmulator()
{
    const auto f = chooseFile ("The Digitakt OS file from elektron.se", EmulatedDigitakt::osFolder().isDirectory() ? EmulatedDigitakt::osFolder() : juce::File::getCurrentWorkingDirectory(), "*.syx");
    if (! f.existsAsFile()) return;
    if (EmulatedDigitakt::hasSession() && ask ("Emulated Digitakt", EmulatedDigitakt::aboutChangingOs(), { "Change", "Cancel" }) != 0) return;
    if (const auto r = EmulatedDigitakt::addOs (f); r.failed()) { message ("Emulated Digitakt", r.getErrorMessage(), true); return; }
    openEmulator();
}
