/*
    Digitakt.cpp

    SPDX-License-Identifier: GPL-3.0-or-later
*/

#include "Digitakt.h"

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace digiemu
{
namespace
{
    uint32_t u32 (const std::vector<uint8_t>& b, size_t at)
    {
        if (at + 4 > b.size()) throw std::runtime_error ("The OS file is cut off.");
        return (uint32_t) b[at] << 24 | (uint32_t) b[at + 1] << 16 | (uint32_t) b[at + 2] << 8 | b[at + 3];
    }

    /** Elektron's packing: literals and repeats, one bit telling which. */
    std::vector<uint8_t> unpack (const std::vector<uint8_t>& d, size_t at, size_t length)
    {
        const auto packed = u32 (d, at);
        size_t p = at + 8;
        const auto end = p + packed;
        if (packed + 8 > length || end > d.size()) throw std::runtime_error ("The OS file is damaged.");

        uint32_t tag = 0;
        const auto byte = [&] { if (p >= end) throw std::runtime_error ("The OS file is damaged."); return (uint32_t) d[p++]; };
        const auto bit = [&]
        {
            tag = tag << 1 & 511;
            if ((tag & 255) == 0) { const auto b = byte(); tag = b << 1 | 1; return b >> 7; }
            return tag >> 8;
        };
        const auto number = [&]
        {
            uint32_t v = 1;
            do { v = v << 1 | bit(); if (v > 1u << 26) throw std::runtime_error ("The OS file is damaged."); } while (bit() == 0);
            return v;
        };

        std::vector<uint8_t> out;
        uint32_t last = 1;
        for (;;)
        {
            if (bit()) { out.push_back ((uint8_t) byte()); continue; }
            auto back = last;
            const auto g = number();
            if (g != 2)
            {
                const auto raw = (g << 8) + byte();
                if (raw == 767) return out;
                last = back = raw - 767;
            }
            uint32_t n = bit() * 2;
            n += bit();
            if (n == 0) n = number() + 2;
            if (back > 3328) ++n;
            if (back == 0 || back > out.size() || out.size() > 16u << 20) throw std::runtime_error ("The OS file is damaged.");
            for (uint32_t i = 0; i <= n; ++i) out.push_back (out[out.size() - back]);
        }
    }

    /** Where each key is on the panel's matrix: channel * 8 + bit. */
    constexpr int8_t keyWire[numKeys] =
    {
        -1, 17, 16, 33, 32, 34, 24, 25,
        26, 35, 36, 37, 38, 27, 39, 29,
        28, 30, 31, 18, 19, 21, 22, 23,
        0, 1, 2, 3, 4, 5, 6, 7,
        8, 9, 10, 11, 12, 13, 14, 15,
        44, 43, 46, 45, 42, 41, 40, 47
    };

    struct KeyInfo { const char* name; int8_t led; };
    constexpr KeyInfo keyInfo[numKeys] =
    {
        { "", -1 }, { "FUNC", 32 }, { "TRK", 38 }, { "PTN", 17 }, { "BANK", 16 }, { "SONG", 33 }, { "GLOBAL", 34 }, { "SAMPLE", 35 },
        { "TEMPO", 25 }, { "RECORD", 36 }, { "PLAY", 37 }, { "STOP", 24 }, { "YES", 26 }, { "NO", 27 }, { "UP", 28 }, { "DOWN", 30 },
        { "LEFT", 29 }, { "RIGHT", 31 }, { "PAGE", 23 }, { "TRIG", 18 }, { "SRC", 19 }, { "FLTR", 20 }, { "AMP", 21 }, { "LFO", 22 },
        { "1", 0 }, { "2", 1 }, { "3", 2 }, { "4", 3 }, { "5", 4 }, { "6", 5 }, { "7", 6 }, { "8", 7 },
        { "9", 8 }, { "10", 9 }, { "11", 10 }, { "12", 11 }, { "13", 12 }, { "14", 13 }, { "15", 14 }, { "16", 15 },
        { "A", -1 }, { "B", -1 }, { "C", -1 }, { "D", -1 }, { "E", -1 }, { "F", -1 }, { "G", -1 }, { "H", -1 }
    };
}

//==============================================================================
OsFile OsFile::read (const std::vector<uint8_t>& syx)
{
    // 128-byte messages with 116 bytes of 7-bit data in each.
    std::vector<uint8_t> raw;
    for (size_t i = 0; i < syx.size();)
    {
        if (syx[i] != 0xf0) throw std::runtime_error ("This is not a SysEx file.");
        const auto end = (size_t) (std::find (syx.begin() + (std::ptrdiff_t) i, syx.end(), (uint8_t) 0xf7) - syx.begin());
        if (end == syx.size()) throw std::runtime_error ("The OS file is cut off.");
        if (i == 0 && (end < 9 || syx[1] != 0 || syx[2] != 0x20 || syx[3] != 0x3c)) throw std::runtime_error ("This file is not from Elektron.");
        if (i == 0 && syx[4] != 0x0a) throw std::runtime_error ("This is the OS of another Elektron instrument, not of the Digitakt I.");
        if (end - i - 1 == 126)
        {
            const auto* p = syx.data() + i + 10;
            for (int k = 0; k < 116;)
            {
                const auto high = p[k++];
                for (int n = 0; n < 7 && k < 116; ++n, ++k) raw.push_back ((uint8_t) (p[k] | (high >> (6 - n) & 1) << 7));
            }
        }
        i = end + 1;
    }

    static constexpr uint8_t magic[] = { 'E', 'L', 'E', '3' };
    const auto at = std::search (raw.begin(), raw.end(), magic, magic + 4);
    if (at == raw.end()) throw std::runtime_error ("This is not an OS file. It may be a sound or project.");

    OsFile os;
    os.container.assign (at, raw.end());
    const auto& c = os.container;
    u32 (c, 0x1c);
    const auto text = [&] (size_t from, size_t n) { std::string s ((const char*) c.data() + from, n); return s.substr (0, s.find_last_not_of (std::string (" \0", 2)) + 1); };
    os.build = text (8, 12);
    os.version = text (0x14, 4);
    for (uint32_t i = 0; i < std::min (u32 (c, 0x1c), 32u); ++i)
    {
        const size_t entry = 0x20 + 16 * i;
        if (u32 (c, entry) == 3 && u32 (c, entry + 12) == 0x40000400) os.image = unpack (c, u32 (c, entry + 4), u32 (c, entry + 8));
    }
    if (os.image.size() < 4096) throw std::runtime_error ("There is no operating system in this file.");
    return os;
}

//==============================================================================
void Digitakt::insert (const OsFile& os)
{
    constexpr size_t place = 0x80000;
    std::copy_n (os.container.begin(), std::min (os.container.size(), machine->flash.size() - place), machine->flash.begin() + place);
}

void Digitakt::powerOn (const OsFile& os)
{
    machine->reset();
    insert (os);
    for (auto& s : slots) s.fill (0xff);
    for (auto& s : screen) s.fill (0);
    selectors.fill (0);
    keysDown.fill (0);
    turning.fill (0);
    nextKnobs = 0;
    unread.clear();
    machine->start (os.image);
}

/** Whether the OS has put its factory project on the card. */
bool Digitakt::installed()
{
    uint8_t mark = 0, project[2] {};
    machine->card.read (2048 * 512, &mark, 1);
    machine->card.read (524288ull * 512, project, 2);
    return (mark & 1) != 0 && project[0] == 0xbe && project[1] == 0xef;
}

bool Digitakt::start (const OsFile& os, const std::function<bool (double)>& going)
{
    Drive drive (machine->card);
    if (! drive.isFormatted()) drive.format();

    const bool first = ! installed();
    powerOn (os);
    if (! settle ([&] (double d) { return going (first ? d / 2 : d); })) return false;
    if (! first) return true;

    // While it installs its factory project, OS 1.53 writes over a part of its
    // own memory management. On a Digitakt that is gone with the next
    // power-on, so that is what happens here, too.
    powerOn (os);
    return settle ([&] (double d) { return going (0.5 + d / 2); });
}

bool Digitakt::settle (const std::function<bool (double)>& going)
{
    // It has settled when it has been drawing its pages for two seconds
    // without writing to the card.
    int quiet = 0;
    auto pages = shownFrames;
    for (double t = 0; t < 180; t += 0.1)
    {
        const auto writes = machine->card.writes;
        if (! machine->run (Machine::speed / 10)) throw std::runtime_error ("This OS crashed while it was starting.");
        look();
        machine->audio.clear();
        machine->midiOut.clear();
        if (! going (std::min (0.99, t / 18))) return false;

        quiet = t > 12 && machine->card.writes == writes && installed() ? quiet + 1 : 0;
        if (quiet == 0) pages = shownFrames;
        if (quiet >= 20 && shownFrames > pages + 10) return true;
    }
    throw std::runtime_error ("This OS did not get to its main page.");
}

//== sound and MIDI ============================================================
bool Digitakt::process (float* left, float* right, int frames)
{
    midiOut.clear();
    auto& m = *machine;
    const auto begin = m.now();
    const auto perFrame = (double) Machine::speed / sampleRate;
    bool ok = ! crashed();
    while (ok && m.audio.size() < (size_t) frames * 2)
    {
        if (m.now() >= nextKnobs) { knobs(); nextKnobs = m.now() + Machine::speed / 25; }
        const auto missing = std::min (480, frames - (int) (m.audio.size() / 2));
        const auto before = m.audio.size();
        ok = m.run (std::max<int64_t> (1, (int64_t) (missing * perFrame)));
        // While it starts there is no sound yet, but time goes by.
        if (ok && ! m.audioRuns() && m.audio.size() == before) m.audio.resize (before + (size_t) missing * 2);
    }
    m.audio.resize (std::max (m.audio.size(), (size_t) frames * 2));
    const auto sample = [] (int32_t v) { return (float) (int32_t) ((uint32_t) v << 8) * (1.0f / 2147483648.0f); };
    for (int i = 0; i < frames; ++i)
    {
        if (left != nullptr)  left[i]  = sample (m.audio[(size_t) i * 2]);
        if (right != nullptr) right[i] = sample (m.audio[(size_t) i * 2 + 1]);
    }
    m.audio.erase (m.audio.begin(), m.audio.begin() + (std::ptrdiff_t) frames * 2);

    for (const auto& b : m.midiOut) midiOut.push_back ({ std::clamp ((int) ((double) (b.at - begin) / perFrame), 0, std::max (0, frames - 1)), b.byte });
    m.midiOut.clear();
    look();
    return ok;
}

void Digitakt::feedInput (const float* left, const float* right, int frames)
{
    auto& in = machine->audioIn;
    if (in.size() > 9600) in.clear();
    for (int i = 0; i < frames; ++i)
        for (const auto* s : { left, right })
            in.push_back ((int32_t) (std::clamp (s != nullptr ? s[i] : 0.0f, -1.0f, 1.0f) * 8388607.0f) & 0xffffff);
}

void Digitakt::midiIn (const uint8_t* data, size_t n, int atFrame)
{
    machine->midiIn (data, n, machine->now() + (int64_t) atFrame * Machine::speed / sampleRate);
}

//== the panel =================================================================
bool Digitakt::isDown (int k) const
{
    if (k < 1 || k >= numKeys) return false;
    return (keysDown[(size_t) (keyWire[k] >> 3)] >> (keyWire[k] & 7) & 1) != 0;
}

void Digitakt::key (int k, bool down)
{
    if (k < 1 || k >= numKeys || isDown (k) == down) return;
    keysDown[(size_t) (keyWire[k] >> 3)] ^= (uint8_t) (1 << (keyWire[k] & 7));
    wire (keyWire[k] >> 3);
}

void Digitakt::wire (int channel) { machine->panelSend ({ (uint8_t) (0x20 | channel), keysDown[(size_t) channel] }); }

void Digitakt::releaseAll()
{
    for (int c = 0; c < 6; ++c) if (keysDown[(size_t) c] != 0) { keysDown[(size_t) c] = 0; wire (c); }
}

void Digitakt::turn (int knob, int steps)
{
    if (knob < 0 || knob >= numKnobs) return;
    // Sixteen counts make the OS go one step.
    auto& t = turning[(size_t) knob];
    t = std::clamp (t + steps * 16, -4000, 4000);
}

/** The OS looks at the knobs about 25 times a second and takes no more than
    thirty counts at a time, so a big movement is spread out. */
void Digitakt::knobs()
{
    for (int k = 0; k < numKnobs; ++k)
        if (auto& t = turning[(size_t) k]; t != 0)
        {
            const int most = std::abs (t) > 160 ? 28 : 16, some = std::clamp (t, -most, most);
            machine->panelSend ({ (uint8_t) (0x30 | k), (uint8_t) some });
            t -= some;
        }
}

const char* Digitakt::keyName (int k) { return k >= 0 && k < numKeys ? keyInfo[k].name : ""; }
int Digitakt::ledOf (int k) { return k >= 0 && k < numKeys ? keyInfo[k].led : -1; }

uint32_t Digitakt::led (int n) const
{
    if (n < 0 || n >= numLeds) return 0;
    const auto which = selectors[(size_t) n >> 2] >> ((n & 3) * 2) & 3;
    return palette[slots[(size_t) n][(size_t) which]];
}

/** Reads what the OS has told the panel. */
void Digitakt::look()
{
    auto& in = machine->panelOut;
    unread.insert (unread.end(), in.begin(), in.end());
    in.clear();
    size_t at = 0;
    while (at < unread.size())
    {
        const int head = unread[at], type = head >> 4;
        size_t n = type == 0 ? 1 : type == 1 ? 10 : 2;
        if (type == 11)
        {
            static constexpr uint8_t lengths[] = { 3, 3, 3, 3, 6, 5, 3, 2, 1 };
            n = head <= 0xb8 ? lengths[head & 15] : 1;
        }
        if (at + n > unread.size()) break;
        message (unread.data() + at, type);
        at += n;
    }
    unread.erase (unread.begin(), unread.begin() + (std::ptrdiff_t) at);
}

void Digitakt::message (const uint8_t* m, int type)
{
    const int low = m[0] & 15;
    if (type == 1)
    {
        for (int i = 0; i < 8; ++i) screen[(size_t) (7 - (low & 7))][(size_t) ((m[1] + i) & 127)] = m[2 + i];
        ++pictures;
    }
    else if (type == 2 && low < 11) { selectors[(size_t) low] = m[1]; ++pictures; }
    else if (type == 11)
    {
        if (low < 4)       { slots[m[1]][(size_t) low] = m[2]; ++pictures; }
        else if (low == 4) { std::copy (m + 2, m + 6, slots[m[1]].begin()); ++pictures; }
        else if (low == 5)
        {
            const auto wide = [] (uint32_t v) { return std::min (v, 31u) * 255 / 31; };
            palette[m[1]] = wide (m[2]) << 16 | wide (m[3]) << 8 | wide (m[4]);
            ++pictures;
        }
        else if (low == 8) ++shownFrames;
    }
}

//==============================================================================
std::vector<uint8_t> Digitakt::save()
{
    Archive a;
    char magic[8] { 'D', 'T', 'K', 'S', 'E', 'S', '0', '1' };
    a (magic, screen, slots, selectors, palette);
    a.list (unread);
    machine->sync (a);
    return std::move (a.data);
}

void Digitakt::load (const OsFile& os, const std::vector<uint8_t>& d)
{
    insert (os);
    Archive a (d);
    char magic[8];
    a (magic);
    if (std::memcmp (magic, "DTKSES01", 8) != 0) throw std::runtime_error ("The saved session is from another version.");
    a (screen, slots, selectors, palette);
    a.list (unread);
    machine->sync (a);
    // Nobody holds a key now.
    nextKnobs = 0;
    turning.fill (0);
    keysDown.fill (0xff);
    releaseAll();
    ++pictures;
}

//== samples ===================================================================
/*  The OS reads the file system when it starts. From then on it goes by what it
    has in its memory: which files and blocks are taken, and a few blocks it used
    last. Whatever changes on the card has to change there as well, in the same
    moment, or the OS would write its next recording over it. Behind the two
    lists lies a second drive, in the memory only, with the factory samples; that
    is none of our business. */
bool Digitakt::addSamples (const std::vector<NewSample>& samples, std::vector<Drive::Sample>& places)
{
    Drive drive (machine->card);
    places.assign (samples.size(), {});
    bool missing = false;
    for (size_t i = 0; i < samples.size(); ++i)
    {
        places[i] = drive.find (*samples[i].pcm, sampleRate);
        missing = missing || places[i].inode == 0;
    }
    if (! missing) return true;

    const auto inodes = machine->find (drive.takenInodes(), 8), blocks = machine->find (drive.takenBlocks(), 8);
    if (inodes.empty() || blocks.empty()) return false;
    const auto end = std::min (inodes.back(), blocks.back());       // those before are only buffers

    const auto tell = [&]
    {
        for (const auto at : inodes) machine->poke (at, drive.takenInodes());
        for (const auto at : blocks) machine->poke (at, drive.takenBlocks());
        for (const auto& c : drive.changes())
            for (const auto at : machine->find (c.before, 8, end)) machine->poke (at, c.after);
    };
    try
    {
        for (size_t i = 0; i < samples.size(); ++i)
        {
            // Two of them may be the same.
            if (places[i].inode == 0) places[i] = drive.find (*samples[i].pcm, sampleRate);
            if (places[i].inode != 0) continue;
            drive.addSample (samples[i].name, *samples[i].pcm, sampleRate);
            places[i] = drive.find (*samples[i].pcm, sampleRate);
        }
    }
    catch (...) { tell(); throw; }
    tell();
    return true;
}

} // namespace digiemu
