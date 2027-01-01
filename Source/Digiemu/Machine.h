/*
    Machine.h - the Digitakt's main board around its processor: memory,
    interrupts, DMA, timers, serial ports, audio interface, flash and +Drive.

    SPDX-License-Identifier: GPL-3.0-or-later

    Names and addresses are those of the MCF5441x Reference Manual. What hangs
    on which pin was found out by digiemu's authors.
*/

#pragma once

#include "Archive.h"
#include "Card.h"
#include "Cpu.h"

#include <array>
#include <deque>
#include <functional>

namespace digiemu
{

class Machine final : private Bus
{
public:
    Machine();

    /** What the processor does in a second. The sound alone takes 125
        million; the rest is for everything else. Idle time costs nothing. */
    static constexpr int64_t speed = 200000000;
    static constexpr int sampleRate = 48000;
    static constexpr uint32_t ddrSize = 128u << 20;

    Cpu cpu;
    Card card;
    std::vector<uint8_t> flash;         // 16 MB, with the OS file in it

    /** As it is with the power off. The card and the flash memory stay. */
    void reset();

    /** Starts an OS image that is loaded at 0x40000400. */
    void start (const std::vector<uint8_t>& image);

    /** Runs for this long. False when the OS has crashed. */
    bool run (int64_t instructions);
    int64_t now() const noexcept { return sliceEnd - cpu.remaining(); }

    /** Audio, two 32-bit words per frame (24 bits, right-justified). It is
        appended here as it is played; the owner empties it. */
    std::vector<int32_t> audio;
    /** What the audio inputs hear, in the same form; none: silence. */
    std::deque<int32_t> audioIn;

    /** MIDI IN: bytes and the moment from which they may arrive. */
    void midiIn (const uint8_t* data, size_t n, int64_t notBefore);
    /** MIDI OUT: bytes and when they left. */
    struct TimedByte { int64_t at; uint8_t byte; };
    std::vector<TimedByte> midiOut;
    /** How much faster than a cable MIDI runs. */
    int midiSpeed = 8;

    /** To and from the front panel's own processor. */
    void panelSend (std::initializer_list<uint8_t> bytes);
    std::vector<uint8_t> panelOut;

    bool audioRuns() const noexcept { return (requests & bit (54)) != 0; }

    void sync (Archive&);

    /** Where these bytes are in the memory, as offsets, at most `most` of them
        and only below `end`: for data on the card that the OS has read already. */
    std::vector<size_t> find (const std::vector<uint8_t>& bytes, size_t most, size_t end = ddrSize) const;
    void poke (size_t offset, const std::vector<uint8_t>& bytes) { std::copy (bytes.begin(), bytes.end(), ddr.begin() + (std::ptrdiff_t) offset); }

    uint32_t peek32 (uint32_t a) { return cpu.load32 (a); }
    std::string report() const;
    std::function<void (const char*)> log;

private:
    static constexpr uint64_t bit (int n) noexcept { return 1ull << n; }
    static constexpr int64_t never = INT64_MAX;

    uint32_t read (uint32_t address, int size) override;
    void write (uint32_t address, uint32_t value, int size) override;
    int acknowledge (int level) override;

    //== memory
    std::vector<uint8_t> ddr, sram, low;
    std::vector<uint8_t> io[2];         // 1 MB each from 0xec000000 and 0xfc000000
    uint8_t* ioAt (uint32_t a) noexcept { return io[a >> 28 & 1].data() + (a & 0xfffff); }
    uint32_t ioGet (uint32_t a, int size) noexcept;
    void ioPut (uint32_t a, uint32_t v, int size) noexcept;
    void copyOut (uint32_t a, uint8_t* to, size_t n);

    //== interrupts
    struct Controller { uint64_t lines = 0, masks = ~0ull, forced = 0; uint8_t level[64] {}; };
    Controller intc[3];
    int pendingVector[8] {};
    void line (int controller, int source, bool on);
    void findInterrupt();
    uint32_t readIntc (int n, uint32_t o, int size);
    void writeIntc (int n, uint32_t o, uint32_t v, int size);

    //== DMA
    uint64_t requests = 0;              // ERQ
    uint64_t dmaDone = 0;               // INT
    uint64_t wanting = 0;               // channels whose device asks
    bool moving = false;
    uint8_t* tcd (int ch) noexcept { return io[1].data() + 0x45000 + ch * 32; }
    void dmaCommand (uint32_t o, uint8_t v);
    void dmaLines();
    bool minorLoop (int ch);
    void request (int ch, bool on);
    void serve();
    uint64_t started = 0;

    //== timers
    struct Pit { uint16_t control = 0, modulus = 0xffff; int64_t since = 0, next = INT64_MAX; };
    struct Dtim { uint16_t mode = 0; uint8_t ext = 0, event = 0; uint32_t ref = 0xffffffff, capture = 0, base = 0; int64_t since = 0, next = INT64_MAX; };
    Pit pit[4];
    Dtim dtim[4];
    double pitPeriod (const Pit&) const;
    double dtimTick (const Dtim&) const;
    uint32_t dtimCount (const Dtim&) const;
    void armDtim (int n);
    void pitLine (int n), dtimLine (int n);

    //== serial ports: 8 is the panel, 9 is MIDI
    struct Uart
    {
        uint8_t mask = 0, mode[2] {}, modeAt = 0, control = 0;
        bool txOn = false, rxOn = false, holding = false, shifting = false;
        uint8_t held = 0, shift = 0;
        int64_t txDone = INT64_MAX, rxNext = INT64_MAX;
        uint32_t divider = 0;
        std::deque<uint8_t> fifo;
        std::deque<TimedByte> coming;
    };
    Uart uart[2];
    int64_t byteTime (int n) const;
    void uartLine (int n);
    void uartOut (int n, uint8_t byte);
    void uartRx (int n);
    uint32_t readUart (int n, uint32_t o);
    void writeUart (int n, uint32_t o, uint8_t v);
    void armRx (int n);

    //== SPI. On the first one is the flash memory.
    struct Spi { uint32_t mcr = 0x4001, tcr = 0, ctar[8] {}, sr = 0x02000000, rser = 0; uint16_t command = 0; std::deque<uint16_t> rx; };
    Spi spi[3];
    struct FlashChip { uint8_t cmd = 0; bool selected = false, hasCmd = false, writable = false; int need = 0, dummy = 0; uint32_t addr = 0, pos = 0; } chip;
    uint8_t flashByte (uint8_t);
    void flashRelease();
    uint32_t readSpi (int n, uint32_t o, int size);
    void writeSpi (int n, uint32_t o, uint32_t v, int size);
    void spiFrame (int n, uint32_t v);
    void spiLines (int n);
    uint32_t spiStatus (const Spi&) const;

    //== audio
    int64_t nextFrame = INT64_MAX, frames = 0, frameOrigin = 0;
    int32_t frameWord[2] {};
    int frameWords = 0;
    void audioFrame();

    //== the +Drive
    struct Host
    {
        uint32_t reg[64] {};
        int64_t commandDone = INT64_MAX, dataDone = INT64_MAX;
        uint32_t left = 0;              // bytes to go
        uint64_t at = 0;                // on the card
        uint32_t eraseFrom = 0, eraseTo = 0, pattern = 0, rca = 0;
        uint8_t source = 0;             // 0 none, 1 card, 2 its description, 3 bus test
        bool reading = false;
        std::vector<uint8_t> fifo;
        uint32_t fifoAt = 0;
    } host;
    uint8_t extCsd[512] {};
    void hostCommand (uint32_t xfertyp);
    uint32_t readHost (uint32_t o);
    void writeHost (uint32_t o, uint32_t v);
    void hostLine();
    uint32_t hostPop();
    void hostPush (uint32_t v);
    void hostMore();

    int64_t sliceEnd = 0;
    int64_t nextEvent() const;
    void events();
    void panelHears (uint8_t byte);
    uint8_t panelLast = 0;
    std::vector<uint32_t> strangers;
    void stranger (uint32_t a, bool isWrite);
};

} // namespace digiemu
