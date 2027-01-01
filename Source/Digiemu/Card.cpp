/*
    Card.cpp

    SPDX-License-Identifier: GPL-3.0-or-later

    The file: "DTKCARD1", a stamp (64 bits), the number of pieces (32 bits), for
    each piece the slot it is in or 0, and then the slots of 64 KB. Numbers are
    little-endian.
*/

#include "Card.h"

#include <algorithm>
#include <cstring>
#include <random>
#include <stdexcept>

#if defined (_WIN32)
 #define WIN32_LEAN_AND_MEAN
 #define NOMINMAX
 #include <windows.h>
#endif

namespace digiemu
{
namespace
{
    constexpr char magic[] = "DTKCARD1";
    constexpr long long tableAt = 20, head = tableAt + 4ll * Card::pieces;

    bool seek (std::FILE* f, long long at)
    {
       #if defined (_WIN32)
        return _fseeki64 (f, at, SEEK_SET) == 0;
       #else
        return fseeko (f, (off_t) at, SEEK_SET) == 0;
       #endif
    }

    /** Paths are UTF-8 everywhere. */
    std::FILE* openFile (const std::string& path, const char* mode)
    {
       #if defined (_WIN32)
        wchar_t wide[1024], m[8] {};
        if (MultiByteToWideChar (CP_UTF8, 0, path.c_str(), -1, wide, 1024) == 0) return nullptr;
        for (int i = 0; mode[i] != 0 && i < 7; ++i) m[i] = (wchar_t) mode[i];
        return _wfopen (wide, m);
       #else
        return std::fopen (path.c_str(), mode);
       #endif
    }
}

void Card::open (const std::string& path)
{
    close();
    const std::lock_guard<std::mutex> lock (fileLock);
    name = path;
    file = openFile (path, "r+b");
    if (file == nullptr)
    {
        file = openFile (path, "w+b");
        const uint32_t n = pieces;
        if (file == nullptr || std::fwrite (magic, 1, 8, file) != 8 || std::fwrite (&mark, 8, 1, file) != 1 || std::fwrite (&n, 4, 1, file) != 1
             || std::fwrite (slots.data(), 4, pieces, file) != pieces || std::fflush (file) != 0)
            throw std::runtime_error ("The +Drive cannot be written: " + path);
        return;
    }
    char m[8] {};
    uint32_t n = 0;
    if (std::fread (m, 1, 8, file) != 8 || std::memcmp (m, magic, 8) != 0 || std::fread (&mark, 8, 1, file) != 1
         || std::fread (&n, 4, 1, file) != 1 || n != pieces || std::fread (slots.data(), 4, pieces, file) != pieces)
    {
        std::fclose (file);
        file = nullptr;
        std::fill (slots.begin(), slots.end(), 0);
        throw std::runtime_error ("This is not a +Drive of the emulator: " + path);
    }
    used = *std::max_element (slots.begin(), slots.end());
}

void Card::close()
{
    const std::lock_guard<std::mutex> lock (fileLock);
    if (file != nullptr) std::fclose (file);
    file = nullptr;
    used = 0;
    mark = 0;
    pending = false;
    std::fill (slots.begin(), slots.end(), 0);
    std::fill (changed.begin(), changed.end(), (uint8_t) 0);
    for (auto& p : cache) p.reset();
}

uint64_t Card::stamp() const { const std::lock_guard<std::mutex> lock (fileLock); return mark; }

Card::Piece* Card::piece (uint32_t i, bool forWriting)
{
    if (cache[i] == nullptr)
    {
        const std::lock_guard<std::mutex> lock (fileLock);
        if (slots[i] == 0 && ! forWriting) return nullptr;
        cache[i] = std::make_unique<Piece>();
        if (slots[i] == 0 || ! seek (file, head + (long long) (slots[i] - 1) * pieceSize)
             || std::fread (cache[i]->data(), 1, pieceSize, file) != pieceSize)
            cache[i]->fill (0);
    }
    if (forWriting) { pending = true; changed[i] = 1; }
    return cache[i].get();
}

void Card::read (uint64_t at, uint8_t* to, size_t n)
{
    while (n > 0)
    {
        const auto i = (uint32_t) (at / pieceSize), o = (uint32_t) (at % pieceSize);
        const auto some = std::min<size_t> (n, pieceSize - o);
        auto* p = i < pieces ? piece (i, false) : nullptr;
        if (p != nullptr) std::memcpy (to, p->data() + o, some); else std::memset (to, 0, some);
        at += some; to += some; n -= some;
    }
}

void Card::write (uint64_t at, const uint8_t* from, size_t n)
{
    ++writes;
    while (n > 0)
    {
        const auto i = (uint32_t) (at / pieceSize), o = (uint32_t) (at % pieceSize);
        const auto some = std::min<size_t> (n, pieceSize - o);
        if (i < pieces) std::memcpy (piece (i, true)->data() + o, from, some);
        at += some; from += some; n -= some;
    }
}

void Card::erase (uint64_t from, uint64_t to)
{
    to = std::min<uint64_t> (to, (uint64_t) pieces * pieceSize);
    while (from < to)
    {
        const auto i = (uint32_t) (from / pieceSize), o = (uint32_t) (from % pieceSize);
        const auto some = (size_t) std::min<uint64_t> (to - from, pieceSize - o);
        if (piece (i, false) != nullptr) std::memset (piece (i, true)->data() + o, 0, some);
        from += some;
    }
}

bool Card::isEmpty() const
{
    return used == 0 && std::all_of (cache.begin(), cache.end(), [] (auto& p) { return p == nullptr; });
}

std::vector<Card::Change> Card::takeChanges()
{
    std::vector<Change> out;
    if (! pending) return out;
    for (uint32_t i = 0; i < pieces; ++i)
        if (changed[i]) { out.push_back ({ i, { cache[i]->begin(), cache[i]->end() } }); changed[i] = 0; }
    pending = false;
    return out;
}

void Card::store (const std::vector<Change>& list)
{
    const std::lock_guard<std::mutex> lock (fileLock);
    if (file == nullptr || list.empty()) return;
    bool ok = true;
    for (const auto& c : list)
    {
        if (slots[c.index] == 0) slots[c.index] = ++used;
        ok = ok && seek (file, head + (long long) (slots[c.index] - 1) * pieceSize)
                && std::fwrite (c.data.data(), 1, pieceSize, file) == pieceSize;
    }
    std::random_device random;
    mark = (uint64_t) random() << 32 | random();
    ok = ok && seek (file, tableAt) && std::fwrite (slots.data(), 4, pieces, file) == pieces
            && seek (file, 8) && std::fwrite (&mark, 8, 1, file) == 1 && std::fflush (file) == 0;
    if (! ok) throw std::runtime_error ("The +Drive could not be written: " + name);
}

std::vector<uint8_t> Card::contents()
{
    std::vector<uint8_t> out;
    static const Piece none {};
    for (uint32_t i = 0; i < pieces; ++i)
        if (const auto* p = piece (i, false); p != nullptr && *p != none)
        {
            for (int k = 0; k < 4; ++k) out.push_back ((uint8_t) (i >> (8 * k)));
            out.insert (out.end(), p->begin(), p->end());
        }
    return out;
}

void Card::setContents (const uint8_t* d, size_t size)
{
    erase (0, (uint64_t) pieces * pieceSize);
    for (size_t at = 0; at + 4 + pieceSize <= size; at += 4 + pieceSize)
    {
        const auto i = (uint32_t) d[at] | (uint32_t) d[at + 1] << 8 | (uint32_t) d[at + 2] << 16 | (uint32_t) d[at + 3] << 24;
        if (i < pieces) std::memcpy (piece (i, true)->data(), d + at + 4, pieceSize);
    }
}

} // namespace digiemu
