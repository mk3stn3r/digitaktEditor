/*
    Card.h - the memory chip behind the +Drive, 2 GB of mostly nothing.

    SPDX-License-Identifier: GPL-3.0-or-later
*/

#pragma once

#include <array>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace digiemu
{

/** Kept in a file that only holds the parts that were ever written. Changes
    stay in memory until flush(). */
class Card
{
public:
    static constexpr uint32_t sectors = 0x3b0000;       // of 512 bytes; what the OS expects of this chip
    static constexpr uint32_t pieceSize = 65536;
    static constexpr uint32_t pieces = sectors / (pieceSize / 512);

    Card() : slots (pieces, 0), cache (pieces), changed (pieces, 0) {}
    ~Card() { close(); }
    Card (const Card&) = delete;
    Card& operator= (const Card&) = delete;

    /** Uses this file from now on, which need not exist. Without one, all of
        it is in memory. Throws. */
    void open (const std::string& path);
    void close();

    /** What has changed since the last time, to be written by store(), which
        may run on another thread while this goes on being used. */
    struct Change { uint32_t index; std::vector<uint8_t> data; };
    std::vector<Change> takeChanges();
    void store (const std::vector<Change>&);
    void flush() { store (takeChanges()); }
    bool hasChanges() const noexcept { return pending; }
    /** Another one after every store(). */
    uint64_t stamp() const;

    void read (uint64_t at, uint8_t* to, size_t n);
    void write (uint64_t at, const uint8_t* from, size_t n);
    void erase (uint64_t from, uint64_t to);

    bool isEmpty() const;
    uint64_t writes = 0;                // counts them

    /** All there is on it, to be kept elsewhere. */
    std::vector<uint8_t> contents();
    void setContents (const uint8_t* data, size_t size);

private:
    using Piece = std::array<uint8_t, pieceSize>;
    Piece* piece (uint32_t index, bool forWriting);

    mutable std::mutex fileLock;                // for the next four
    std::FILE* file = nullptr;
    std::string name;
    uint64_t mark = 0;
    std::vector<uint32_t> slots;                // where in the file, from 1
    uint32_t used = 0;
    std::vector<std::unique_ptr<Piece>> cache;
    std::vector<uint8_t> changed;
    bool pending = false;
};

} // namespace digiemu
