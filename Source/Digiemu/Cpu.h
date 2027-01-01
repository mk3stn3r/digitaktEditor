/*
    Cpu.h - the Digitakt's processor: a ColdFire V4 (MCF5441x, ISA_C + EMAC).

    SPDX-License-Identifier: GPL-3.0-or-later

    Instructions are decoded once, into blocks of small operations that call
    each other directly. Nothing here knows about JUCE or about the Digitakt;
    Machine.h has the hardware around it.
*/

#pragma once

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

namespace digiemu
{

struct Cpu;
struct Block;

/** One decoded instruction. */
struct Op
{
    using Fn = const Op* (*) (Cpu&, const Op*);

    Fn fn;
    mutable Block* link;        // where a branch goes, once that is decoded
    uint32_t a, b;              // immediate, displacement or address
    uint32_t pc;
    uint8_t rx, ry, xi, sc;     // registers: 0-7 data, 8-15 address
};

struct Block
{
    uint32_t pc;
    int32_t count;              // instructions in it
    const Op* ops;
};

/** What the processor cannot reach through its page tables. */
struct Bus
{
    virtual ~Bus() = default;
    virtual uint32_t read (uint32_t address, int size) = 0;
    virtual void write (uint32_t address, uint32_t value, int size) = 0;
    /** The vector of the interrupt being taken. */
    virtual int acknowledge (int level) = 0;
};

struct Cpu
{
    //== registers
    uint32_t r[16] {};
    uint32_t pc = 0;
    uint32_t nf = 0, zf = 1, vf = 0, cf = 0, xf = 0;    // N, V: bit 31. Z: when zero. C, X: 0 or 1
    uint32_t system = 0x2700;                           // the upper half of SR
    uint32_t otherA7 = 0;
    uint32_t vbr = 0;
    uint32_t control[4096] {};

    int64_t acc[4] {};
    uint32_t macsr = 0, mask = 0xffffffff;
    int64_t macLast = 0;
    uint8_t macStale = 0;               // the flags are still to be made from macLast; 2: with V

    //== running
    int64_t budget = 0, slack = 0;      // instructions left; those set aside by kick()
    Block** linkHere = nullptr;
    bool idle = false, stopped = false, halted = false;
    int irqLevel = 0;                   // the highest one asking
    uint32_t haltPc = 0;
    int haltVector = 0;

    /** Runs about this many instructions, or until `halted`. */
    void run (int64_t instructions);

    /** Instructions of the running slice that are still to come. */
    int64_t remaining() const noexcept { return budget + slack; }

    /** Ends the running chain of blocks soon, to look for interrupts. */
    void kick() noexcept { slack += budget; budget = 0; }

    void setIrqLevel (int level) noexcept
    {
        irqLevel = level;
        if (level > ipl()) kick();
    }

    int ipl() const noexcept { return (int) (system >> 8) & 7; }
    uint32_t sr() const noexcept;
    void setSr (uint32_t) noexcept;
    void setCcr (uint32_t) noexcept;
    uint32_t readMacsr() noexcept;
    void writeMacsr (uint32_t) noexcept;

    /** Starts an exception. `level` is that of an interrupt, or -1. */
    void exception (int vector, uint32_t returnTo, int level = -1);

    /** Forgets all decoded code. Takes effect before the next block. */
    void forgetCode() noexcept { stale = true; kick(); }

    //== memory: 64 KB pages. An entry plus the whole address is the host's
    //   address; 0 goes to the bus.
    Bus* bus = nullptr;
    uintptr_t readPage[65536] {}, writePage[65536] {};

    void mapPage (uint32_t page, uint8_t* host, bool writable = true) noexcept
    {
        const auto base = (uintptr_t) host - (uintptr_t) (page << 16);
        readPage[page] = base;
        writePage[page] = writable ? base : 0;
    }

    uint32_t load32 (uint32_t a)
    {
        if (const auto p = readPage[a >> 16]) { uint32_t v; std::memcpy (&v, (const void*) (p + a), 4); return swap32 (v); }
        return bus->read (a, 4);
    }
    uint32_t load16 (uint32_t a)
    {
        if (const auto p = readPage[a >> 16]) { uint16_t v; std::memcpy (&v, (const void*) (p + a), 2); return swap16 (v); }
        return bus->read (a, 2);
    }
    uint32_t load8 (uint32_t a)
    {
        if (const auto p = readPage[a >> 16]) return *(const uint8_t*) (p + a);
        return bus->read (a, 1);
    }
    void store32 (uint32_t a, uint32_t v)
    {
        if (const auto p = writePage[a >> 16]) { v = swap32 (v); std::memcpy ((void*) (p + a), &v, 4); }
        else bus->write (a, v, 4);
    }
    void store16 (uint32_t a, uint32_t v)
    {
        if (const auto p = writePage[a >> 16]) { const auto s = swap16 ((uint16_t) v); std::memcpy ((void*) (p + a), &s, 2); }
        else bus->write (a, v & 0xffff, 2);
    }
    void store8 (uint32_t a, uint32_t v)
    {
        if (const auto p = writePage[a >> 16]) *(uint8_t*) (p + a) = (uint8_t) v;
        else bus->write (a, v & 0xff, 1);
    }

    static uint32_t swap32 (uint32_t v) noexcept
    {
       #if defined (__GNUC__)
        return __builtin_bswap32 (v);
       #else
        return _byteswap_ulong (v);
       #endif
    }
    static uint16_t swap16 (uint16_t v) noexcept { return (uint16_t) ((v << 8) | (v >> 8)); }

    //== decoded code
    static constexpr uint32_t cacheSize = 1u << 17;
    std::vector<Block*> cache = std::vector<Block*> (cacheSize, nullptr);
    std::vector<std::unique_ptr<Op[]>> opChunks;
    std::vector<std::unique_ptr<Block[]>> blockChunks;
    size_t opsLeft = 0, blocksLeft = 0;
    Op* nextOp = nullptr;
    Block* nextBlock = nullptr;
    bool stale = false;
    size_t blocksMade = 0;

    static uint32_t slot (uint32_t pc) noexcept { return ((pc >> 1) ^ (pc >> 18)) & (cacheSize - 1); }
    Block* find (uint32_t pc);
    Block* decode (uint32_t pc);
    uint32_t fetch16 (uint32_t a) { return load16 (a); }
    void clearCode();
};

} // namespace digiemu
