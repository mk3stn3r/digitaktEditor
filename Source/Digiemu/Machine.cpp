/*
    Machine.cpp

    SPDX-License-Identifier: GPL-3.0-or-later
*/

#include "Machine.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace digiemu
{
namespace
{
    constexpr double busClock = 132e6;
    constexpr uint32_t flashSize = 16u << 20;

    // Blocks of registers: the upper 18 bits of the address.
    constexpr uint32_t DSPI1 = 0xfc03c000, EDMA = 0xfc044000, INTC0 = 0xfc048000, INTC1 = 0xfc04c000, INTC2 = 0xfc050000,
                       DSPI0 = 0xfc05c000, DTIM0 = 0xfc070000, DTIM3 = 0xfc07c000, PIT0 = 0xfc080000, PIT3 = 0xfc08c000,
                       USB = 0xfc0b0000, PLL = 0xfc0c0000, SSI1 = 0xfc0c8000, ESDHC = 0xfc0cc000,
                       DSPI2 = 0xec038000, UART8 = 0xec070000, UART9 = 0xec074000, GPIO = 0xec094000;

    // Registers of the SD host.
    enum { BLKATTR = 1, CMDARG, XFERTYP, CMDRSP0, CMDRSP1, CMDRSP2, CMDRSP3, DATPORT, PRSSTAT, PROCTL, SYSCTL, IRQSTAT, IRQSTATEN, IRQSIGEN,
           HOSTCAPBLT = 16, WML = 17, HOSTVER = 63 };

    uint32_t get (const uint8_t* p, int size) noexcept
    {
        if (size == 4) { uint32_t w; std::memcpy (&w, p, 4); return Cpu::swap32 (w); }
        uint32_t v = 0;
        for (int i = 0; i < size; ++i) v = v << 8 | p[i];
        return v;
    }
    void put (uint8_t* p, uint32_t v, int size) noexcept
    {
        if (size == 4) { v = Cpu::swap32 (v); std::memcpy (p, &v, 4); return; }
        for (int i = size; --i >= 0; v >>= 8) p[i] = (uint8_t) v;
    }
}

//==============================================================================
Machine::Machine()
    : flash (flashSize, 0xff), ddr (ddrSize + 64), sram (65536 + 64), low (1 << 20)
{
    for (auto& b : io) b.assign (1 << 20, 0);
    cpu.bus = this;

    // The memory repeats through the whole space the controller has.
    for (uint32_t p = 0x4000; p < 0x8000; ++p) cpu.mapPage (p, ddr.data() + ((p & 0x7ff) << 16));
    for (uint32_t p = 0x8000; p < 0x8c00; ++p) cpu.mapPage (p, sram.data());
    for (uint32_t p = 0; p < 16; ++p) cpu.mapPage (p, low.data() + (p << 16));

    // The card's own description (EXT_CSD) and the chip it has to be: the OS
    // refuses what is not on its list.
    extCsd[152] = 1;
    put (extCsd + 212, Card::sectors, 4);
    extCsd[175] = extCsd[183] = extCsd[185] = 1;
    put (extCsd + 156, 472, 3);
    extCsd[222] = 1;
    extCsd[227] = 8;

    reset();
}

void Machine::reset()
{
    for (auto* m : { &ddr, &sram, &low, &io[0], &io[1] }) std::fill (m->begin(), m->end(), (uint8_t) 0);
    for (auto& c : intc) c = {};
    requests = dmaDone = wanting = started = 0;
    for (auto& p : pit)  p = {};
    for (auto& d : dtim) d = {};
    for (auto& u : uart) u = {};
    for (auto& x : spi)  x = {};
    chip = {};
    host = {};
    nextFrame = never;
    frames = frameOrigin = 0;
    panelLast = 0;
    audio.clear(); audioIn.clear(); midiOut.clear(); panelOut.clear();

    cpu.clearCode();
    std::fill (std::begin (cpu.r), std::end (cpu.r), 0u);
    std::fill (std::begin (cpu.acc), std::end (cpu.acc), 0);
    cpu.macsr = 0;
    cpu.macStale = 0;
    cpu.idle = cpu.stopped = cpu.halted = false;
    cpu.system = 0x2700;
    cpu.budget = cpu.slack = 0;
    sliceEnd = 0;
    findInterrupt();

    auto& h = host.reg;
    h[BLKATTR] = 0x10000;  h[PRSSTAT] = 0xff880008u | 1u << 16;  h[PROCTL] = 0x20;  h[SYSCTL] = 0x8008;
    h[IRQSTATEN] = 0x117f013f;  h[HOSTCAPBLT] = 0x07f30000;  h[WML] = 0x08100810;  h[HOSTVER] = 0x1201;

    ioPut (PLL + 8, 0x30, 4);                   // locked
}

void Machine::start (const std::vector<uint8_t>& image)
{
    std::fill (ddr.begin(), ddr.end(), 0);
    std::copy (image.begin(), image.end(), ddr.begin() + 0x400);
    cpu.vbr = 0x40000000;
    cpu.setSr (0x2700);
    cpu.r[15] = 0x48000000;
    // The image begins with the address of its first instruction.
    cpu.pc = get (image.data(), 4);

    // The boot program has talked to the panel already.
    uart[0].txOn = uart[0].rxOn = true;
    uart[0].divider = 4;
    // And left the clock running by which the OS measures time.
    dtim[0].mode = 3;
}

//== plain registers ===========================================================
uint32_t Machine::ioGet (uint32_t a, int size) noexcept { return (a & 0xfffff) + 4 <= 1 << 20 ? get (ioAt (a), size) : 0; }
void Machine::ioPut (uint32_t a, uint32_t v, int size) noexcept { if ((a & 0xfffff) + 4 <= 1 << 20) put (ioAt (a), v, size); }

void Machine::stranger (uint32_t a, bool isWrite)
{
    const auto key = (a & ~0xfffu) | (isWrite ? 1 : 0);
    if (std::find (strangers.begin(), strangers.end(), key) != strangers.end() || strangers.size() > 200) return;
    strangers.push_back (key);
    if (log != nullptr)
    {
        char t[100];
        std::snprintf (t, sizeof (t), "nothing is at %08x (%s)", a, isWrite ? "written" : "read");
        log (t);
    }
}

uint32_t Machine::read (uint32_t a, int size)
{
    const auto block = a & ~0x3fffu, o = a & 0x3fffu;
    if (a >> 20 != 0xfc0 && a >> 20 != 0xec0) { stranger (a, false); return 0; }
    switch (block)
    {
        case INTC0: case INTC1: case INTC2: return readIntc ((int) ((block - INTC0) >> 14), o, size);
        case EDMA:
        {
            const auto wide = [&] (uint64_t v, uint32_t base) { uint8_t b[8]; put (b, (uint32_t) (v >> 32), 4); put (b + 4, (uint32_t) v, 4); return get (b + (o - base), size); };
            if (o >= 0x08 && o < 0x10) return wide (requests, 0x08);
            if (o >= 0x20 && o < 0x28) return wide (dmaDone, 0x20);
            break;
        }
        case DSPI0: return readSpi (0, o, size);
        case DSPI1: return readSpi (1, o, size);
        case DSPI2: return readSpi (2, o, size);
        case UART8: return readUart (0, o);
        case UART9: return readUart (1, o);
        case ESDHC:
        {
            uint8_t b[4];
            put (b, readHost (o & ~3u), 4);
            return get (b + (o & 3), size);
        }
        case SSI1:
            if (o == 8 || o == 12)
            {
                if (audioIn.empty()) return 0;
                const auto v = (uint32_t) audioIn.front();
                audioIn.pop_front();
                return v;
            }
            break;
        case GPIO:
            if (o >= 0x18 && o < 0x24)
            {
                // What the pins are at: what was put there, and the card slot's
                // one wire from port D back to port C.
                auto v = ioGet (GPIO + o - 0x18, 1) & ioGet (GPIO + o - 0x18 + 0x0c, 1);
                if (o == 0x1a) v = (v & ~8u) | (ioGet (GPIO + 3, 1) & 0x10 ? 8u : 0u);
                return v;
            }
            break;
        default:
            if (block >= PIT0 && block <= PIT3)
            {
                const auto& p = pit[(block - PIT0) >> 14];
                uint8_t b[8] {};
                put (b, p.control, 2);
                put (b + 2, p.modulus, 2);
                const auto period = pitPeriod (p);
                put (b + 4, period > 0 && p.next != never ? (uint32_t) std::max (0.0, (double) (p.next - now()) / period * (p.modulus + 1.0)) & 0xffff : p.modulus, 2);
                return o + (uint32_t) size <= 8 ? get (b + o, size) : 0;
            }
            if (block >= DTIM0 && block <= DTIM3)
            {
                const auto& t = dtim[(block - DTIM0) >> 14];
                uint8_t b[16] {};
                put (b, t.mode, 2); b[2] = t.ext; b[3] = t.event;
                put (b + 4, t.ref, 4); put (b + 8, t.capture, 4); put (b + 12, dtimCount (t), 4);
                return o + (uint32_t) size <= 16 ? get (b + o, size) : 0;
            }
    }
    return ioGet (a, size);
}

void Machine::write (uint32_t a, uint32_t v, int size)
{
    const auto block = a & ~0x3fffu, o = a & 0x3fffu;
    if (a >> 20 != 0xfc0 && a >> 20 != 0xec0) { stranger (a, true); return; }
    switch (block)
    {
        case INTC0: case INTC1: case INTC2: writeIntc ((int) ((block - INTC0) >> 14), o, v, size); return;
        case EDMA:
            if (o >= 0x18 && o < 0x20)
            {
                for (int i = 0; i < size; ++i) dmaCommand (o + (uint32_t) i, (uint8_t) (v >> (8 * (size - 1 - i))));
                return;
            }
            if (o >= 0x08 && o < 0x10)
            {
                const auto shift = 8 * (int) (0x10 - o - (uint32_t) size);
                const auto m = (size == 4 ? 0xffffffffull : (1ull << (8 * size)) - 1) << shift;
                requests = (requests & ~m) | ((uint64_t) v << shift & m);
                serve();
                return;
            }
            ioPut (a, v, size);
            if (o >= 0x1000 && o < 0x1800 && ((o & 31) + (uint32_t) size) == 32 && (v & 1))
            {
                const int ch = (int) (o - 0x1000) >> 5;
                tcd (ch)[31] &= 0x7e;               // running: neither started nor done
                started |= bit (ch);
                serve();
            }
            return;
        case DSPI0: writeSpi (0, o, v, size); return;
        case DSPI1: writeSpi (1, o, v, size); return;
        case DSPI2: writeSpi (2, o, v, size); return;
        case UART8: writeUart (0, o, (uint8_t) v); return;
        case UART9: writeUart (1, o, (uint8_t) v); return;
        case ESDHC:
            if (size == 4) { writeHost (o, v); return; }
            {
                uint8_t b[4];
                put (b, (o & ~3u) == 0x30 ? 0 : host.reg[(o >> 2) & 63], 4);
                put (b + (o & 3), v, size);
                writeHost (o & ~3u, get (b, 4));
            }
            return;
        case SSI1:
            ioPut (a, v, size);
            if (o == 0)
            {
                if (frameWords < 2) frameWord[frameWords] = (int32_t) v;
                ++frameWords;
            }
            return;
        case GPIO:
            if (o >= 0x18 && o < 0x24)
                for (uint32_t i = 0; i < (uint32_t) size; ++i) *ioAt (GPIO + o - 0x18 + i) |= (uint8_t) (v >> (8 * ((uint32_t) size - 1 - i)));
            else if (o >= 0x24 && o < 0x30)
                for (uint32_t i = 0; i < (uint32_t) size; ++i) *ioAt (GPIO + o - 0x24 + i) &= (uint8_t) (v >> (8 * ((uint32_t) size - 1 - i)));
            else ioPut (a, v, size);
            return;
        case USB:
            ioPut (a, o == 0x140 ? v & ~2u : v, size);          // its reset is over at once
            return;
        default: break;
    }
    if (block >= PIT0 && block <= PIT3)
    {
        const int n = (int) ((block - PIT0) >> 14);
        auto& p = pit[n];
        uint8_t b[4];
        put (b, p.control, 2); put (b + 2, p.modulus, 2);
        const auto before = p.control;
        const auto modulus = p.modulus;
        if (o + (uint32_t) size <= 4) put (b + o, v, size);
        const auto c = (uint16_t) get (b, 2);
        p.modulus = (uint16_t) get (b + 2, 2);
        if (o < 2) p.control = (uint16_t) ((c & ~4) | (before & ~c & 4));       // the flag goes by writing 1
        const bool restart = ((p.control ^ before) & 0x0f01) != 0 || (p.modulus != modulus && ((p.control & 0x10) || p.next == never));
        if (! (p.control & 1)) p.next = never;
        else if (restart || o >= 2)
        {
            if (restart) p.next = now() + std::max<int64_t> (1, (int64_t) pitPeriod (p));
        }
        pitLine (n);
        events();
        return;
    }
    if (block >= DTIM0 && block <= DTIM3)
    {
        const int n = (int) ((block - DTIM0) >> 14);
        auto& t = dtim[n];
        const auto count = dtimCount (t);
        uint8_t b[16];
        put (b, t.mode, 2); b[2] = t.ext; b[3] = 0;
        put (b + 4, t.ref, 4); put (b + 8, t.capture, 4); put (b + 12, count, 4);
        if (o + (uint32_t) size <= 16) put (b + o, v, size);
        t.event &= (uint8_t) ~b[3];
        const auto mode = (uint16_t) get (b, 2);
        t.ext = b[2];
        t.ref = get (b + 4, 4);
        t.base = o >= 12 ? 0 : (mode & 1) ? ((t.mode & 1) ? count : 0) : 0;
        t.mode = mode;
        t.since = now();
        armDtim (n);
        dtimLine (n);
        events();
        return;
    }
    ioPut (a, v, size);
}

//== interrupts ================================================================
void Machine::line (int c, int source, bool on)
{
    auto& l = intc[c].lines;
    const auto was = l;
    l = on ? l | bit (source) : l & ~bit (source);
    if (l != was) findInterrupt();
}

void Machine::findInterrupt()
{
    int best = 0, vector = 0;
    for (int c = 0; c < 3; ++c)
    {
        // Forced ones ask whether they are masked or not.
        for (auto p = (intc[c].lines & ~intc[c].masks) | intc[c].forced; p != 0; p &= p - 1)
        {
            int s = 0;
            while (! (p >> s & 1)) ++s;
            if (intc[c].level[s] > best || (intc[c].level[s] == best && best > 0 && vector >= 64 + 64 * c)) { best = intc[c].level[s]; vector = 64 + 64 * c + s; }
        }
    }
    pendingVector[best] = vector;
    cpu.setIrqLevel (best);
}

int Machine::acknowledge (int level) { return pendingVector[level]; }

uint32_t Machine::readIntc (int n, uint32_t o, int size)
{
    const auto& c = intc[n];
    uint8_t b[0x18];
    const uint64_t pending = c.lines | c.forced;
    put (b, (uint32_t) (pending >> 32), 4);        put (b + 4, (uint32_t) pending, 4);
    put (b + 8, (uint32_t) (c.masks >> 32), 4);    put (b + 12, (uint32_t) c.masks, 4);
    put (b + 16, (uint32_t) (c.forced >> 32), 4);  put (b + 20, (uint32_t) c.forced, 4);
    if (o + (uint32_t) size <= sizeof (b)) return get (b + o, size);
    if (o >= 0x40 && o < 0x80) return c.level[o - 0x40];
    return ioGet (INTC0 + (uint32_t) n * 0x4000 + o, size);
}

void Machine::writeIntc (int n, uint32_t o, uint32_t v, int size)
{
    auto& c = intc[n];
    if (o >= 8 && o + (uint32_t) size <= 0x18)
    {
        uint8_t b[16];
        put (b, (uint32_t) (c.masks >> 32), 4);       put (b + 4, (uint32_t) c.masks, 4);
        put (b + 8, (uint32_t) (c.forced >> 32), 4);  put (b + 12, (uint32_t) c.forced, 4);
        put (b + o - 8, v, size);
        c.masks  = (uint64_t) get (b, 4) << 32 | get (b + 4, 4);
        c.forced = (uint64_t) get (b + 8, 4) << 32 | get (b + 12, 4);
    }
    else if (o == 0x1c) c.masks = v & 0x40 ? ~0ull : c.masks | bit ((int) v & 63);
    else if (o == 0x1d) c.masks = v & 0x40 ? 0ull : c.masks & ~bit ((int) v & 63);
    else if (o >= 0x40 && o < 0x80) c.level[o - 0x40] = (uint8_t) (v & 7);
    else ioPut (INTC0 + (uint32_t) n * 0x4000 + o, v, size);
    findInterrupt();
}

//== DMA =======================================================================
void Machine::dmaCommand (uint32_t o, uint8_t v)
{
    if (v & 0x80) return;
    const auto m = v & 0x40 ? ~0ull : bit (v & 63);
    switch (o)
    {
        case 0x18:
            requests |= m;
            if ((m & bit (54)) && nextFrame == never)
            {
                frames = 0;
                frameOrigin = now();
                nextFrame = frameOrigin + speed / sampleRate;
            }
            serve();
            events();
            break;
        case 0x19: requests &= ~m; break;
        case 0x1c: dmaDone &= ~m; dmaLines(); break;
        case 0x1e: started |= m; for (int i = 0; i < 64; ++i) if (m >> i & 1) tcd (i)[31] &= 0x7e; serve(); break;
        case 0x1f: for (int i = 0; i < 64; ++i) if (m >> i & 1) tcd (i)[31] &= 0x7f; break;
        default: break;
    }
}

void Machine::dmaLines()
{
    intc[0].lines = (intc[0].lines & ~0xffff00ull) | (dmaDone & 0xffff) << 8;
    intc[1].lines = (intc[1].lines & ~0x0000ffffffffff00ull) | (dmaDone >> 8 & 0x0000ffffffffff00ull);
    intc[2].lines = (intc[2].lines & ~1ull) | (dmaDone >> 56 ? 1 : 0);
    findInterrupt();
}

void Machine::request (int ch, bool on)
{
    wanting = on ? wanting | bit (ch) : wanting & ~bit (ch);
    if (on) serve();
}

void Machine::serve()
{
    if (moving) return;
    moving = true;
    for (int guard = 0; guard < 1 << 20; ++guard)
    {
        const auto ready = started | (requests & wanting);
        if (ready == 0) break;
        int ch = 63;
        while (! (ready >> ch & 1)) --ch;
        started &= ~bit (ch);
        if (! minorLoop (ch)) { requests &= ~bit (ch); if (log != nullptr) log ("a DMA channel is set up wrongly"); }
    }
    moving = false;
}

/** One minor loop, which is what one request moves. */
bool Machine::minorLoop (int ch)
{
    auto* t = tcd (ch);
    auto source = get (t, 4), target = get (t + 16, 4);
    const auto attr = get (t + 4, 2), bytes = get (t + 8, 4);
    const auto sourceStep = (uint32_t) (int32_t) (int16_t) get (t + 6, 2), targetStep = (uint32_t) (int32_t) (int16_t) get (t + 22, 2);
    const auto raw = get (t + 20, 2);
    const uint32_t from = 1u << (attr >> 8 & 7), to = 1u << (attr & 7);
    const auto countMask = raw & 0x8000 ? 0x1ffu : 0x7fffu;
    auto count = raw & countMask;
    if (count == 0 || bytes == 0 || bytes > 1u << 20 || bytes % from || bytes % to) return false;

    const auto step = [] (uint32_t a, uint32_t by, uint32_t modulo)
    {
        if (modulo == 0) return a + by;
        const auto m = (1u << modulo) - 1;
        return (a & ~m) | ((a + by) & m);
    };
    const auto sourceWrap = attr >> 11 & 31, targetWrap = attr >> 3 & 31;
    const auto load = [this] (uint32_t a, uint32_t n) { return n == 4 ? cpu.load32 (a) : n == 2 ? cpu.load16 (a) : cpu.load8 (a); };
    const auto store = [this] (uint32_t a, uint32_t v, uint32_t n) { if (n == 4) cpu.store32 (a, v); else if (n == 2) cpu.store16 (a, v); else cpu.store8 (a, v); };

    const auto sourcePage = cpu.readPage[source >> 16], targetPage = cpu.writePage[target >> 16];
    if (sourcePage != 0 && targetPage != 0 && sourceWrap == 0 && targetWrap == 0 && sourceStep == from && targetStep == to
         && (source >> 27) == ((source + bytes - 1) >> 27) && (target >> 27) == ((target + bytes - 1) >> 27)
         && source >> 30 == 1 && target >> 30 == 1)
    {
        std::memmove ((void*) (targetPage + target), (const void*) (sourcePage + source), bytes);
        source += bytes;
        target += bytes;
    }
    else if (from == to && from <= 4)
    {
        for (uint32_t i = 0; i < bytes; i += from)
        {
            store (target, load (source, from), from);
            source = step (source, sourceStep, sourceWrap);
            target = step (target, targetStep, targetWrap);
        }
    }
    else
    {
        static thread_local std::vector<uint8_t> buffer;
        buffer.resize (bytes);
        for (uint32_t i = 0; i < bytes; i += from)
        {
            for (uint32_t k = 0; k < from; k += std::min (from, 4u))
                put (buffer.data() + i + k, load (source + k, std::min (from, 4u)), (int) std::min (from, 4u));
            source = step (source, sourceStep, sourceWrap);
        }
        for (uint32_t i = 0; i < bytes; i += to)
        {
            for (uint32_t k = 0; k < to; k += std::min (to, 4u))
                store (target + k, get (buffer.data() + i + k, (int) std::min (to, 4u)), std::min (to, 4u));
            target = step (target, targetStep, targetWrap);
        }
    }

    const auto control = get (t + 30, 2);
    --count;
    if (count != 0)
    {
        put (t, source, 4);
        put (t + 16, target, 4);
        put (t + 20, (raw & ~countMask) | count, 2);
        if ((control & 4) && count == (get (t + 28, 2) & countMask) / 2) { dmaDone |= bit (ch); dmaLines(); }
        if (raw & 0x8000) started |= bit (raw >> 9 & 63);
        return true;
    }

    // The major loop is over.
    put (t, source + get (t + 12, 4), 4);
    put (t + 20, get (t + 28, 2), 2);
    if (control & 8) requests &= ~bit (ch);
    if (control & 0x10)
    {
        uint8_t next[32];
        copyOut (get (t + 24, 4), next, 32);
        std::memcpy (t, next, 32);
        if (next[31] & 1) { started |= bit (ch); t[31] &= 0x7e; }
    }
    else
    {
        put (t + 16, target + get (t + 24, 4), 4);
        t[31] = (uint8_t) ((t[31] & 0xbe) | 0x80);
    }
    if (control & 0x20) started |= bit (control >> 8 & 63);
    if (control & 2) { dmaDone |= bit (ch); dmaLines(); }
    return true;
}

void Machine::copyOut (uint32_t a, uint8_t* to, size_t n) { for (size_t i = 0; i < n; ++i) to[i] = (uint8_t) cpu.load8 (a + (uint32_t) i); }

//== timers ====================================================================
double Machine::pitPeriod (const Pit& p) const
{
    return std::ldexp (1.0, (p.control >> 8 & 15) + 1) * (p.modulus + 1.0) / busClock * (double) speed;
}

void Machine::pitLine (int n) { line (2, 13 + n, (pit[n].control & 12) == 12); }

double Machine::dtimTick (const Dtim& t) const
{
    const int clock = t.mode >> 1 & 3;
    if (! (t.mode & 1) || clock == 0) return 0;
    if (clock == 3) return &t == dtim + 2 ? (double) speed / (256.0 * sampleRate) : 0;      // the converters' clock is on this pin
    return ((t.mode >> 8) + 1.0) * (clock == 2 ? 16 : 1) / busClock * (double) speed;
}

uint32_t Machine::dtimCount (const Dtim& t) const
{
    const auto tick = dtimTick (t);
    return tick <= 0 ? t.base : t.base + (uint32_t) (uint64_t) ((double) (now() - t.since) / tick);
}

void Machine::armDtim (int n)
{
    auto& t = dtim[n];
    const auto tick = dtimTick (t);
    t.next = never;
    if (tick <= 0) return;
    const auto left = (double) (uint32_t) (t.ref - t.base) + 1.0;
    t.next = t.since + std::max<int64_t> (1, (int64_t) (left * tick));
}

void Machine::dtimLine (int n) { line (0, 32 + n, (dtim[n].event & 2) && (dtim[n].mode & 16) && ! (dtim[n].ext & 0x80)); }

//== serial ports ==============================================================
int64_t Machine::byteTime (int n) const
{
    if (n == 1) return speed * 10 / 31250 / std::max (1, midiSpeed);
    return std::max<int64_t> (200, (int64_t) (10.0 * 32.0 * std::max (1u, uart[n].divider) / busClock * (double) speed));
}

void Machine::uartLine (int n)
{
    const auto& u = uart[n];
    const bool full = (u.mode[0] & 0x40) ? u.fifo.size() >= 4 : ! u.fifo.empty();
    const auto status = (u.txOn && ! u.holding ? 1 : 0) | (full ? 2 : 0);
    line (1, 52 + n, (status & u.mask) != 0);
}

void Machine::uartOut (int n, uint8_t byte)
{
    if (n == 0) { panelOut.push_back (byte); panelHears (byte); }
    else        midiOut.push_back ({ now(), byte });
}

uint32_t Machine::readUart (int n, uint32_t o)
{
    auto& u = uart[n];
    switch (o)
    {
        case 0x00: { const auto v = u.mode[u.modeAt]; u.modeAt = 1; return v; }
        case 0x04: return (u.fifo.empty() ? 0u : 1u) | (u.fifo.size() >= 4 ? 2u : 0u)
                          | (u.txOn && ! u.holding ? 4u : 0u) | (u.txOn && ! u.holding && ! u.shifting ? 8u : 0u);
        case 0x0c:
        {
            if (u.fifo.empty()) return 0;
            const auto v = u.fifo.front();
            u.fifo.pop_front();
            request (34 + 2 * n, ! u.fifo.empty());
            uartLine (n);
            return v;
        }
        case 0x14: return (u.txOn && ! u.holding ? 1u : 0u) | (u.fifo.empty() ? 0u : 2u);
        default:   return ioGet (UART8 + (uint32_t) n * 0x4000 + o, 1);
    }
}

void Machine::writeUart (int n, uint32_t o, uint8_t v)
{
    auto& u = uart[n];
    switch (o)
    {
        case 0x00: u.mode[u.modeAt] = v; u.modeAt = 1; break;
        case 0x08:
            switch (v >> 4 & 7)
            {
                case 1: u.modeAt = 0; break;
                case 2: u.rxOn = false; u.fifo.clear(); u.coming.clear(); u.rxNext = never; request (34 + 2 * n, false); break;
                case 3: u.txOn = u.holding = u.shifting = false; u.txDone = never; break;
                default: break;
            }
            if ((v & 3) == 1) { u.rxOn = true; armRx (n); }
            if ((v & 3) == 2) u.rxOn = false;
            if ((v & 12) == 4) u.txOn = true;
            if ((v & 12) == 8) u.txOn = false;
            request (35 + 2 * n, u.txOn && ! u.holding);
            break;
        case 0x0c:
            if (! u.shifting) { u.shifting = true; u.shift = v; u.txDone = now() + byteTime (n); }
            else { u.holding = true; u.held = v; wanting &= ~bit (35 + 2 * n); }
            break;
        case 0x14: u.mask = v; break;
        case 0x18: u.divider = (u.divider & 0xff) | (uint32_t) v << 8; break;
        case 0x1c: u.divider = (u.divider & 0xff00) | v; break;
        default: break;
    }
    ioPut (UART8 + (uint32_t) n * 0x4000 + o, v, 1);
    uartLine (n);
    events();
}

void Machine::armRx (int n)
{
    auto& u = uart[n];
    u.rxNext = u.coming.empty() || ! u.rxOn ? never : std::max (u.coming.front().at, u.rxNext == never ? 0 : u.rxNext);
}

void Machine::uartRx (int n)
{
    auto& u = uart[n];
    if (u.coming.empty()) { u.rxNext = never; return; }
    if (u.fifo.size() < 4)
    {
        u.fifo.push_back (u.coming.front().byte);
        u.coming.pop_front();
        request (34 + 2 * n, true);
        uartLine (n);
    }
    // Nothing gets lost: what does not fit waits outside.
    u.rxNext = u.coming.empty() ? never : std::max (u.coming.front().at, now() + byteTime (n));
}

void Machine::midiIn (const uint8_t* data, size_t n, int64_t notBefore)
{
    for (size_t i = 0; i < n; ++i) uart[1].coming.push_back ({ notBefore, data[i] });
    if (uart[1].rxNext == never) armRx (1);
}

void Machine::panelSend (std::initializer_list<uint8_t> bytes)
{
    for (const auto b : bytes) uart[0].coming.push_back ({ now(), b });
    if (uart[0].rxNext == never) armRx (0);
}

/** The panel answers three questions: who it is, its serial number and which
    keys are down. */
void Machine::panelHears (uint8_t b)
{
    const auto last = (int) panelLast << 8 | b;
    panelLast = b;
    if (last == 0x6001)                         for (int g = 0; g < 6; ++g) panelSend ({ (uint8_t) (0x20 | g), 0 });
    else if (last == 0x7000 || last == 0x7100)  panelSend ({ 0x70, 4, 2, 0, 1, 0, 0, 0, 0, 0 });
    else if (last == 0x7400)                    panelSend ({ 0x70, 'E', 'M', 'U', 'L', 'A', 'T', 'E', 'D', '0' });
}

//== SPI and the flash memory ==================================================
uint32_t Machine::spiStatus (const Spi& s) const
{
    auto v = (s.sr & 0x90000000u) | 0x02000000u;
    if (! (s.mcr & 1)) v |= 0x40000000u;
    if (! s.rx.empty()) v |= 0x00020000u;
    return v | (uint32_t) std::min<size_t> (s.rx.size(), 15) << 4;
}

void Machine::spiLines (int n)
{
    auto& s = spi[n];
    if (n == 2) return;
    const int ch = n == 0 ? 12 : 14;
    const bool rx = ! s.rx.empty() && (s.rser & 0x30000) == 0x30000, tx = (s.rser & 0x03000000) == 0x03000000 && s.rx.size() < 16;
    wanting = (wanting & ~(bit (ch) | bit (ch + 1))) | (rx ? bit (ch) : 0) | (tx ? bit (ch + 1) : 0);
}

uint32_t Machine::readSpi (int n, uint32_t o, int size)
{
    auto& s = spi[n];
    uint32_t v = 0;
    const auto r = o & ~3u;
    if (r == 0x38)
    {
        if (! s.rx.empty()) { v = s.rx.front(); if ((o & 3) + (uint32_t) size == 4) s.rx.pop_front(); }
        spiLines (n);
    }
    else if (r == 0x00) v = s.mcr;
    else if (r == 0x08) v = s.tcr;
    else if (r >= 0x0c && r < 0x2c) v = s.ctar[(r - 0x0c) / 4];
    else if (r == 0x2c) v = spiStatus (s);
    else if (r == 0x30) v = s.rser;
    return v >> (8 * (4 - (int) (o & 3) - size)) & (size == 4 ? 0xffffffffu : (1u << (8 * size)) - 1);
}

void Machine::writeSpi (int n, uint32_t o, uint32_t v, int size)
{
    auto& s = spi[n];
    if (o == 0x34 && size == 2) { s.command = (uint16_t) v; return; }
    if (o == 0x36 && size == 2) { spiFrame (n, (uint32_t) s.command << 16 | (v & 0xffff)); serve(); return; }
    if (size != 4) return;
    if (o == 0x00) { if (v & 0x400) s.rx.clear(); s.mcr = v & ~0xc00u; }
    else if (o == 0x08) s.tcr = v;
    else if (o >= 0x0c && o < 0x2c) s.ctar[(o - 0x0c) / 4] = v;
    else if (o == 0x2c) s.sr &= ~v;
    else if (o == 0x30) s.rser = v;
    else if (o == 0x34) spiFrame (n, v);
    spiLines (n);
    serve();
}

void Machine::spiFrame (int n, uint32_t v)
{
    auto& s = spi[n];
    const int bits = (int) (s.ctar[v >> 28 & 7] >> 27 & 15) + 1;
    uint32_t in = 0xffff;
    if (n == 0)
    {
        const bool ours = (v >> 16 & 1) != 0;
        if (! ours) flashRelease();
        else
        {
            if (! chip.selected) { chip = { 0, true, false, chip.writable, 0, 0, 0, 0 }; }
            in = 0;
            for (int k = (bits + 7) / 8; --k >= 0;) in = in << 8 | flashByte ((uint8_t) (v >> (8 * k)));
        }
        if (! (v & 0x80000000u)) flashRelease();
    }
    if (s.rx.size() < 4096) s.rx.push_back ((uint16_t) (in & ((1u << bits) - 1)));
    s.sr |= 0x80000000u | (v & 0x08000000u ? 0x10000000u : 0);
    spiLines (n);
}

void Machine::flashRelease()
{
    if (chip.hasCmd && (chip.cmd == 0x02 || chip.cmd == 0x12) && chip.pos > 0) chip.writable = false;
    chip.selected = chip.hasCmd = false;
}

uint8_t Machine::flashByte (uint8_t b)
{
    auto& c = chip;
    if (! c.hasCmd)
    {
        c.hasCmd = true;
        c.cmd = b;
        c.need = b == 0x03 || b == 0x0b || b == 0x02 || b == 0xd8 || b == 0x20 ? 3
               : b == 0x13 || b == 0x0c || b == 0x12 || b == 0xdc || b == 0x21 ? 4 : 0;
        c.dummy = b == 0x0b || b == 0x0c ? 1 : 0;
        if (b == 0x06) c.writable = true;
        if (b == 0x04) c.writable = false;
        return 0xff;
    }
    if (c.need > 0)
    {
        c.addr = c.addr << 8 | b;
        if (--c.need == 0 && c.writable && (c.cmd == 0xd8 || c.cmd == 0xdc || c.cmd == 0x20 || c.cmd == 0x21))
        {
            const auto size = c.cmd == 0xd8 || c.cmd == 0xdc ? 262144u : 4096u;
            const auto at = c.addr % flashSize & ~(size - 1);
            std::fill_n (flash.begin() + at, size, (uint8_t) 0xff);
            c.writable = false;
        }
        return 0xff;
    }
    if (c.dummy > 0) { --c.dummy; return 0xff; }
    static constexpr uint8_t id[] = { 1, 0x20, 0x18, 0x4d, 0, 0x80 };
    switch (c.cmd)
    {
        case 0x03: case 0x0b: case 0x13: case 0x0c: return flash[(c.addr + c.pos++) % flashSize];
        case 0x9f: return c.pos < 6 ? id[c.pos++] : 0xff;
        case 0x05: return c.writable ? 2 : 0;
        case 0x07: case 0x35: return 0;
        case 0x02: case 0x12:
            if (c.writable) flash[((c.addr & ~511u) | ((c.addr + c.pos) & 511u)) % flashSize] &= b;
            ++c.pos;
            return 0xff;
        default: return 0xff;
    }
}

//== audio =====================================================================
void Machine::audioFrame()
{
    if (! audioRuns()) { nextFrame = never; return; }
    ++frames;
    nextFrame = frameOrigin + (frames + 1) / sampleRate * speed + (frames + 1) % sampleRate * speed / sampleRate;

    wanting |= bit (52);
    if (requests & bit (52)) { started |= bit (52); }
    wanting &= ~bit (52);
    frameWords = 0;
    frameWord[0] = frameWord[1] = 0;
    started |= bit (54);
    serve();
    audio.push_back (frameWord[0]);
    audio.push_back (frameWord[1]);
}

//== the +Drive's host controller ===============================================
void Machine::hostLine() { line (2, 31, (host.reg[IRQSTAT] & host.reg[IRQSTATEN] & host.reg[IRQSIGEN]) != 0); }

uint32_t Machine::readHost (uint32_t o)
{
    auto& h = host;
    const auto r = o >> 2 & 63;
    if (o >= 0x100) return 0;
    if (r == DATPORT) return hostPop();
    if (r == PRSSTAT)
    {
        auto v = h.reg[PRSSTAT];
        if (h.commandDone != never) v |= 1;
        if ((h.source != 0 && (! h.reading || h.left > 512)) || h.dataDone != never) v |= 6;
        if (h.source != 0 && h.reading) v |= 1u << 11 | 1u << 9;
        if (h.source != 0 && ! h.reading) v |= 1u << 10 | 1u << 8;
        return v;
    }
    return h.reg[r];
}

void Machine::writeHost (uint32_t o, uint32_t v)
{
    auto& h = host;
    const auto r = o >> 2 & 63;
    if (o >= 0x100) return;
    switch (r)
    {
        case DATPORT: h.pattern = v; hostPush (v); return;
        case PRSSTAT: case CMDRSP0: case CMDRSP1: case CMDRSP2: case CMDRSP3: return;
        case IRQSTAT: h.reg[r] &= ~v; hostLine(); return;
        case SYSCTL:
            if (v & 0x05000000) { h.source = 0; h.left = 0; h.dataDone = never; wanting &= ~bit (59); }
            h.reg[r] = v & ~0x0f000000u;
            return;
        case XFERTYP: h.reg[r] = v; hostCommand (v); return;
        default: h.reg[r] = v; if (r == IRQSTATEN || r == IRQSIGEN) hostLine(); return;
    }
}

void Machine::hostCommand (uint32_t xfer)
{
    auto& h = host;
    const int command = (int) (xfer >> 24) & 63;
    const auto arg = h.reg[CMDARG];
    uint32_t answer[4] { 0x900, 0, 0, 0 };
    switch (command)
    {
        case 0: answer[0] = 0; break;
        case 1: answer[0] = 0xc0ff8000u; break;
        // Who made it: the maker's number and "004GE0".
        case 2: case 10:
            answer[0] = 0;
            answer[1] = (uint32_t) 'E' << 24 | (uint32_t) '0' << 16;
            answer[2] = (uint32_t) '0' << 24 | (uint32_t) '0' << 16 | (uint32_t) '4' << 8 | 'G';
            answer[3] = 17u << 16;
            break;
        case 9: answer[0] = 0; break;
        case 3: h.rca = arg >> 16; break;
        case 35: h.eraseFrom = arg; break;
        case 36: h.eraseTo = arg; break;
        case 38: card.erase ((uint64_t) h.eraseFrom * 512, ((uint64_t) h.eraseTo + 1) * 512); break;
        default: break;
    }
    for (int i = 0; i < 4; ++i) h.reg[CMDRSP0 + i] = answer[i];

    h.source = 0;
    h.left = 0;
    h.dataDone = never;
    if (xfer & 1u << 21)
    {
        const auto attributes = h.reg[BLKATTR];
        const auto size = attributes & 0x1fff;
        const bool many = (xfer & 32) != 0;
        h.left = ! many ? size : (xfer & 2) ? size * (attributes >> 16) : 0xfffffe00u;
        h.reading = (xfer & 16) != 0;
        h.at = command == 8 ? 0 : (uint64_t) arg * 512;
        h.source = command == 8 ? 2 : command == 14 || command == 19 ? 3 : 1;
        if (command == 14) h.pattern = ~h.pattern;
        h.fifo.clear();
        h.fifoAt = 0;
    }
    h.commandDone = now() + speed / 200000;         // five microseconds
    events();
}

void Machine::hostMore()
{
    auto& h = host;
    const auto n = std::min (h.left, 4096u);
    h.fifo.assign (n, 0);
    h.fifoAt = 0;
    if (h.source == 1) card.read (h.at, h.fifo.data(), n);
    else if (h.source == 2) std::memcpy (h.fifo.data(), extCsd, std::min (n, 512u));
    else for (uint32_t i = 0; i + 4 <= n; i += 4) put (h.fifo.data() + i, h.pattern, 4);
    h.at += n;
}

uint32_t Machine::hostPop()
{
    auto& h = host;
    if (h.source == 0 || ! h.reading || h.left == 0) return h.pattern;
    if (h.fifoAt + 4 > h.fifo.size()) hostMore();
    if (h.fifoAt + 4 > h.fifo.size()) { h.left = 0; return 0; }
    const auto v = get (h.fifo.data() + h.fifoAt, 4);
    h.fifoAt += 4;
    h.left -= 4;
    // The transfer is complete for the host once the rest is in its buffer.
    if (h.left == 512) h.dataDone = now() + speed / 100000;
    if (h.left == 0) { h.source = 0; wanting &= ~bit (59); }
    return v;
}

void Machine::hostPush (uint32_t v)
{
    auto& h = host;
    if (h.source == 0 || h.reading || h.left == 0) return;
    uint8_t b[4];
    put (b, v, 4);
    h.fifo.insert (h.fifo.end(), b, b + 4);
    h.left -= std::min (h.left, 4u);
    if (h.fifo.size() >= 4096 || h.left == 0)
    {
        if (h.source == 1) card.write (h.at, h.fifo.data(), h.fifo.size());
        h.at += h.fifo.size();
        h.fifo.clear();
    }
    if (h.left == 0) { h.source = 0; wanting &= ~bit (59); h.dataDone = now() + speed / 100000; }
}

//== time ======================================================================
int64_t Machine::nextEvent() const
{
    auto t = std::min ({ nextFrame, host.commandDone, host.dataDone });
    for (auto& p : pit)  t = std::min (t, p.next);
    for (auto& d : dtim) t = std::min (t, d.next);
    for (auto& u : uart) t = std::min ({ t, u.txDone, u.rxNext });
    return t;
}

/** Called when something may have become due earlier than thought: ends the
    running slice there. */
void Machine::events()
{
    const auto next = std::max (nextEvent(), now());
    if (next < sliceEnd)
    {
        const auto cut = sliceEnd - next;
        cpu.budget -= cut;
        sliceEnd -= cut;
    }
}

bool Machine::run (int64_t instructions)
{
    auto t = now();
    const auto target = t + instructions;
    while (t < target)
    {
        const auto next = std::min (nextEvent(), target);
        if (next > t)
        {
            sliceEnd = next;
            cpu.run (next - t);
            t = now();
            cpu.budget = cpu.slack = 0;
            sliceEnd = t;
            if (cpu.halted) return false;
        }

        if (nextFrame <= t) audioFrame();
        for (int n = 0; n < 4; ++n)
        {
            auto& p = pit[n];
            if (p.next <= t)
            {
                p.control |= 4;
                const auto period = std::max (1.0, pitPeriod (p));
                p.next += (int64_t) period;
                if (p.next <= t) p.next = t + (int64_t) period;
                pitLine (n);
            }
            auto& d = dtim[n];
            if (d.next <= t)
            {
                d.event |= 2;
                if (d.mode & 8) { d.base = 0; d.since = d.next; armDtim (n); if (d.next <= t) { d.since = t; armDtim (n); } }
                else            { d.base = d.ref + 1; d.since = d.next; d.next = never; }
                dtimLine (n);
            }
        }
        for (int n = 0; n < 2; ++n)
        {
            auto& u = uart[n];
            if (u.txDone <= t)
            {
                uartOut (n, u.shift);
                u.shifting = u.holding;
                u.txDone = u.holding ? t + byteTime (n) : never;
                u.shift = u.held;
                u.holding = false;
                request (35 + 2 * n, u.txOn);
                uartLine (n);
            }
            if (u.rxNext <= t) uartRx (n);
        }
        if (host.commandDone <= t)
        {
            host.commandDone = never;
            host.reg[IRQSTAT] |= 1;
            if (host.source == 0) host.reg[IRQSTAT] |= 2;
            else
            {
                host.reg[IRQSTAT] |= host.reading ? 32 : 16;
                if (host.reading && host.left <= 512) host.dataDone = t + speed / 100000;
                request (59, true);
            }
            hostLine();
        }
        if (host.dataDone <= t)
        {
            host.dataDone = never;
            host.reg[IRQSTAT] |= 2;
            hostLine();
        }
    }
    return true;
}

//==============================================================================
std::string Machine::report() const
{
    char t[400];
    std::snprintf (t, sizeof (t), "pc %08x sr %04x sp %08x%s%s, %lld M, erq %016llx, frames %lld, blocks %d%s",
                   cpu.pc, cpu.sr(), cpu.r[15], cpu.idle ? " idle" : "", cpu.stopped ? " stopped" : "", (long long) (now() / 1000000),
                   (unsigned long long) requests, (long long) frames, (int) cpu.blocksMade, cpu.halted ? " HALTED" : "");
    std::string s = t;
    for (int i = 0; i < 3; ++i)
    {
        std::snprintf (t, sizeof (t), "\n   intc%d lines %016llx forced %016llx masks %016llx", i, (unsigned long long) intc[i].lines,
                       (unsigned long long) intc[i].forced, (unsigned long long) intc[i].masks);
        s += t;
    }
    for (auto& p : pit)  { std::snprintf (t, sizeof (t), "%s pit %04x/%04x", &p == pit ? "\n  " : "", p.control, p.modulus); s += t; }
    for (auto& d : dtim) { std::snprintf (t, sizeof (t), " dtim %04x/%x", d.mode, d.ref); s += t; }
    if (cpu.halted) { std::snprintf (t, sizeof (t), " by vector %d at %08x", cpu.haltVector, cpu.haltPc); s += t; }
    return s;
}

std::vector<size_t> Machine::find (const std::vector<uint8_t>& bytes, size_t most, size_t end) const
{
    // Looks for the first word that is not zero, and only there at the rest.
    size_t at = 0;
    while (at + 4 <= bytes.size() && bytes[at] == 0 && bytes[at + 1] == 0 && bytes[at + 2] == 0 && bytes[at + 3] == 0) at += 4;
    std::vector<size_t> found;
    if (at + 4 > bytes.size()) return found;
    uint32_t key;
    std::memcpy (&key, bytes.data() + at, 4);

    constexpr size_t some = 64;             // words at a time, which the compiler makes fast
    end = std::min<size_t> (end, ddrSize);
    if (end < bytes.size()) return found;
    const auto last = end - bytes.size() + at;
    for (size_t i = at; i <= last; i += some * 4)
    {
        uint32_t here[some], same = 0;
        const auto n = std::min (some, (last - i) / 4 + 1);
        std::memset (here, 0, sizeof here);
        std::memcpy (here, ddr.data() + i, n * 4);
        for (const auto w : here) same |= w == key ? 1u : 0u;
        if (same == 0) continue;
        for (size_t k = 0; k < n; ++k)
            if (here[k] == key && std::memcmp (ddr.data() + i + k * 4 - at, bytes.data(), bytes.size()) == 0)
            {
                found.push_back (i + k * 4 - at);
                if (found.size() == most) return found;
            }
    }
    return found;
}

void Machine::sync (Archive& a)
{
    if (a.loading()) cpu.clearCode();
    cpu.readMacsr();
    a (cpu.r, cpu.pc, cpu.nf, cpu.zf, cpu.vf, cpu.cf, cpu.xf, cpu.system, cpu.otherA7, cpu.vbr, cpu.acc, cpu.macsr, cpu.mask,
       cpu.idle, cpu.stopped, cpu.halted, cpu.haltPc, cpu.haltVector, sliceEnd);
    a.bytes (cpu.control, sizeof (cpu.control));
    a.memory (ddr.data(), ddrSize);
    a.memory (sram.data(), 65536);
    a.memory (low.data(), low.size());
    for (auto& b : io) a.memory (b.data(), b.size());
    for (auto& c : intc) a (c.lines, c.masks, c.forced, c.level);
    a (requests, dmaDone, wanting, started);
    for (auto& p : pit)  a (p.control, p.modulus, p.since, p.next);
    for (auto& d : dtim) a (d.mode, d.ext, d.event, d.ref, d.capture, d.base, d.since, d.next);
    for (auto& u : uart)
    {
        a (u.mask, u.mode, u.modeAt, u.control, u.txOn, u.rxOn, u.holding, u.shifting, u.held, u.shift, u.txDone, u.rxNext, u.divider);
        a.list (u.fifo);
        a.list (u.coming);
    }
    for (auto& s : spi) { a (s.mcr, s.tcr, s.ctar, s.sr, s.rser, s.command); a.list (s.rx); }
    a (chip, nextFrame, frames, frameOrigin, panelLast);
    a (host.reg, host.commandDone, host.dataDone, host.left, host.at, host.eraseFrom, host.eraseTo, host.pattern, host.rca, host.source, host.reading, host.fifoAt);
    a.list (host.fifo);
    if (a.loading())
    {
        cpu.budget = cpu.slack = 0;
        cpu.macStale = 0;
        audio.clear(); audioIn.clear(); midiOut.clear(); panelOut.clear();
        findInterrupt();
        cpu.budget = cpu.slack = 0;
    }
}

} // namespace digiemu
