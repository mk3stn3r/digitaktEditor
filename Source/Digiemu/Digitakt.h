/*
    Digitakt.h - the whole emulated instrument, as its user sees it: an OS
    file to start from, keys, knobs, a screen, lights, MIDI and sound.

    SPDX-License-Identifier: GPL-3.0-or-later

    Not thread-safe; EmulatedDigitakt.h puts it where threads are.
*/

#pragma once

#include "Drive.h"
#include "Machine.h"

#include <array>
#include <functional>
#include <memory>
#include <string>

namespace digiemu
{

/** What is in an OS file (.syx) from Elektron. */
struct OsFile
{
    std::string version, build;
    std::vector<uint8_t> container;     // as it lies in the flash memory
    std::vector<uint8_t> image;         // the OS itself, unpacked

    /** Throws std::runtime_error with a sentence to show. */
    static OsFile read (const std::vector<uint8_t>& syx);
};

/** The keys, by the numbers the OS has for them. */
enum Key
{
    keyFunc = 1, keyTrk, keyPtn, keyBank, keySong, keyGlobal, keySample, keyTempo, keyRecord, keyPlay, keyStop, keyYes, keyNo,
    keyUp, keyDown, keyLeft, keyRight, keyPage, keyTrig, keySrc, keyFltr, keyAmp, keyLfo, keyStep1 = 24, keyKnobA = 40, numKeys = 48
};

enum Knob { knobA = 0, knobH = 7, knobLevel, numKnobs };

class Digitakt
{
public:
    Digitakt() : machine (std::make_unique<Machine>()) {}

    static constexpr int width = 128, height = 64, numLeds = 44;
    static constexpr int sampleRate = Machine::sampleRate;

    /** Switches it on and waits for the main page: about 20 seconds in the
        Digitakt's time, 40 the first time, and a few on a computer. The card
        has to be there already. An empty one is given its folders, and the OS
        installs its factory project.

        `going` gets 0 to 1 and returns false to stop. False when it was
        stopped; throws when the OS does not get there. */
    bool start (const OsFile&, const std::function<bool (double)>& going);

    /** Plays this many frames. Either pointer may be null. False when the OS
        has crashed: then there is silence. */
    bool process (float* left, float* right, int frames);
    /** For the audio inputs, before process(). */
    void feedInput (const float* left, const float* right, int frames);

    void midiIn (const uint8_t* data, size_t n, int atFrame = 0);
    struct MidiByte { int frame; uint8_t byte; };
    /** What left during the last process(). */
    std::vector<MidiByte> midiOut;

    void key (int number, bool down);
    void turn (int knob, int steps);
    void releaseAll();
    bool isDown (int number) const;

    bool pixel (int x, int y) const noexcept { return (screen[(size_t) (y >> 3 & 7)][(size_t) (x & 127)] >> (y & 7) & 1) != 0; }
    /** 0xrrggbb, or 0 when dark. */
    uint32_t led (int n) const;
    /** The LED of a key, or -1. */
    static int ledOf (int key);
    static const char* keyName (int key);
    /** Goes up with every change of the screen or a light. */
    uint32_t pictures = 0;

    /** Everything but the card, and only for the same OS. Throws. */
    std::vector<uint8_t> save();
    void load (const OsFile&, const std::vector<uint8_t>&);

    /** Puts samples (mono, 48 kHz) into the +Drive's folder "incoming" while it
        runs, as if the OS had done it. One with the same content is not put
        there twice. `places` says where each is. False when the OS is just
        busy with its files: nothing has happened then, try again a little
        later. Throws when there is no room; what fitted stays. */
    struct NewSample { std::string name; const std::vector<int16_t>* pcm; };
    bool addSamples (const std::vector<NewSample>&, std::vector<Drive::Sample>& places);

    bool crashed() const { return machine->cpu.halted; }
    std::unique_ptr<Machine> machine;

private:
    void powerOn (const OsFile&);
    bool settle (const std::function<bool (double)>& going);
    bool installed();
    void insert (const OsFile&);
    void look();
    void message (const uint8_t* m, int type);
    void wire (int channel);
    void knobs();

    std::array<std::array<uint8_t, 128>, 8> screen {};
    std::array<std::array<uint8_t, 4>, 256> slots {};
    std::array<uint8_t, 11> selectors {};
    std::array<uint32_t, 256> palette {};
    std::array<uint8_t, 6> keysDown {};
    std::array<int, numKnobs> turning {};
    int64_t nextKnobs = 0;
    std::vector<uint8_t> unread;
    uint64_t shownFrames = 0;
};

} // namespace digiemu
