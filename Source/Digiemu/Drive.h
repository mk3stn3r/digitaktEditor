/*
    Drive.h - the file system on the +Drive that holds the samples ("ekFS").

    SPDX-License-Identifier: GPL-3.0-or-later

    The OS reads it once, when it starts: what is added here shows up after a
    restart. Everything about the format was found out by digiemu's authors.
*/

#pragma once

#include "Card.h"

#include <map>
#include <string>
#include <vector>

namespace digiemu
{

class Drive
{
public:
    explicit Drive (Card& c) : card (c) {}

    bool isFormatted() const;

    /** An empty one, with the folders "factory" and "incoming". */
    void format();

    /** Puts a mono sample into "incoming" and returns the name it got there,
        which has a number behind it if the name was taken. Throws. */
    std::string addSample (const std::string& name, const std::vector<int16_t>& samples, uint32_t rate);

    /** What a project knows a sample by. */
    struct Sample { uint32_t inode = 0, hash = 0, size = 0; };
    /** The one with this content, whatever its name; inode 0: there is none. */
    Sample find (const std::vector<int16_t>& samples, uint32_t rate) const;

    /** Which files and blocks are taken, as the OS has it in its memory: the
        half of a block that belongs to the card. */
    std::vector<uint8_t> takenInodes() const, takenBlocks() const;

    struct Entry { uint32_t place, inode; std::string name; uint8_t type; };
    std::vector<Entry> list (uint32_t folder) const;
    static constexpr uint32_t root = 2, incoming = 3;

    /** The content of a file. */
    std::vector<uint8_t> read (uint32_t inode) const;

    /** The blocks of the file system that this has changed, without the samples
        themselves and without the two above. */
    struct Change { std::vector<uint8_t> before, after; };
    std::vector<Change> changes() const;

private:
    using Bytes = std::vector<uint8_t>;
    void write (uint64_t at, const uint8_t*, size_t);
    std::map<uint64_t, Bytes> before;
    static Bytes file (const std::vector<int16_t>&, uint32_t rate);
    Bytes get (uint64_t sector, size_t sectors) const;
    void put (uint64_t sector, const Bytes&);
    Bytes block (uint32_t n) const;
    void putBlock (uint32_t n, const Bytes&);
    Bytes inode (uint32_t n) const;
    void putInode (uint32_t n, const Bytes&);
    void putIndexes (const std::vector<Entry>&, const uint32_t blocks[3]);
    void makeFolder (Bytes& inodes, Bytes& blocks, uint32_t n, uint32_t firstBlock, uint32_t links, const std::vector<Entry>&);
    void seal();

    Card& card;
};

} // namespace digiemu
