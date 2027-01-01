/*
    Drive.cpp

    SPDX-License-Identifier: GPL-3.0-or-later
*/

#include "Drive.h"

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace digiemu
{
namespace
{
    constexpr uint64_t region = 0x1c0000;           // its first sector
    constexpr uint32_t blockBytes = 16384, blockSectors = 32;
    constexpr uint32_t bitmapBytes = 16384, inodeCount = 65536, blockCount = 61408;
    constexpr uint32_t inodeBitmap = 16, blockBitmap = 48, inodeTable = 80, dataStart = 16464;     // sectors
    constexpr uint32_t reservedBlocks = 96, hashTable = 64, sealCopy = 7680;
    constexpr uint32_t sealSeed = 0x31323334, fileSeed = 0x654c654b;
    constexpr uint32_t ramInode = 0x01000000;       // the factory folder is not on the card
    constexpr size_t mostEntries = 2000, longestName = 64;
    using Bytes = std::vector<uint8_t>;

    uint32_t u32 (const Bytes& b, size_t at) { return (uint32_t) b[at] << 24 | (uint32_t) b[at + 1] << 16 | (uint32_t) b[at + 2] << 8 | b[at + 3]; }
    uint32_t u16 (const Bytes& b, size_t at) { return (uint32_t) b[at] << 8 | b[at + 1]; }
    void set32 (Bytes& b, size_t at, uint32_t v)
    {
        const uint8_t d[] = { (uint8_t) (v >> 24), (uint8_t) (v >> 16), (uint8_t) (v >> 8), (uint8_t) v };
        std::memcpy (b.data() + at, d, 4);
    }
    void set16 (Bytes& b, size_t at, uint32_t v) { b[at] = (uint8_t) (v >> 8); b[at + 1] = (uint8_t) v; }

    bool bitAt (const Bytes& b, uint32_t n) { return (u32 (b, n / 32 * 4) >> (n & 31) & 1) != 0; }
    void setBit (Bytes& b, uint32_t n) { set32 (b, n / 32 * 4, u32 (b, n / 32 * 4) | 1u << (n & 31)); }

    uint32_t rot (uint32_t v, int k) { return v << k | v >> (32 - k); }

    /** Bob Jenkins' lookup3, big-endian. */
    uint32_t hash (const uint8_t* d, size_t n, uint32_t seed)
    {
        uint32_t a = 0xdeadbeef + seed, b = a, c = a;
        const auto word = [&] (size_t at, size_t limit)
        {
            uint32_t v = 0;
            for (size_t i = 0; i < 4; ++i) v = v << 8 | (at + i < limit ? d[at + i] : 0);
            return v;
        };
        size_t i = 0;
        for (; n - i > 12; i += 12)
        {
            a += word (i, n); b += word (i + 4, n); c += word (i + 8, n);
            a -= c; a ^= rot (c, 4);  c += b;   b -= a; b ^= rot (a, 6);  a += c;
            c -= b; c ^= rot (b, 8);  b += a;   a -= c; a ^= rot (c, 16); c += b;
            b -= a; b ^= rot (a, 19); a += c;   c -= b; c ^= rot (b, 4);  b += a;
        }
        if (i == n) return c;
        a += word (i, n); b += word (i + 4, n); c += word (i + 8, n);
        c ^= b; c -= rot (b, 14);  a ^= c; a -= rot (c, 11);  b ^= a; b -= rot (a, 25);
        c ^= b; c -= rot (b, 16);  a ^= c; a -= rot (c, 4);   b ^= a; b -= rot (a, 14);
        c ^= b; c -= rot (b, 24);
        return c;
    }

    uint32_t nameHash (const std::string& name)
    {
        uint32_t h0 = 0x12a3fe2d, h1 = 0x37abe8f9;
        for (const auto ch : name)
        {
            auto h = h1 + (h0 ^ (uint32_t) (uint8_t) ch * 7152373u);
            if (h & 0x80000000u) h -= 0x7fffffffu;
            h1 = h0;
            h0 = h;
        }
        return h0 << 1;
    }

    /** As the OS sorts names: numbers by value, letters without case. */
    int compare (const std::string& a, const std::string& b)
    {
        const auto digit = [] (char c) { return c >= '0' && c <= '9'; };
        size_t i = 0, j = 0;
        for (;;)
        {
            if (i >= a.size()) return j < b.size() ? -1 : 0;
            if (j >= b.size()) return 1;
            if (digit (a[i]) && digit (b[j]))
            {
                const auto i0 = i, j0 = j;
                while (i < a.size() && a[i] == '0') ++i;
                while (j < b.size() && b[j] == '0') ++j;
                const auto za = i - i0, zb = j - j0;
                auto ie = i, je = j;
                while (ie < a.size() && digit (a[ie])) ++ie;
                while (je < b.size() && digit (b[je])) ++je;
                if (ie - i != je - j) return ie - i > je - j ? 1 : -1;
                for (; i < ie; ++i, ++j) if (a[i] != b[j]) return a[i] < b[j] ? -1 : 1;
                if (za != zb) return za > zb ? 1 : -1;
                // The character behind the numbers is passed over, too.
                ++i; ++j;
                continue;
            }
            const auto upper = [] (char c) { return (int) (signed char) (c >= 'a' && c <= 'z' ? c - 32 : c); };
            const int x = upper (a[i]), y = upper (b[j]);
            if (x != y) return x < y ? -1 : 1;
            ++i; ++j;
        }
    }

    uint32_t recordLength (const std::string& name) { return 8 + ((uint32_t) name.size() + 3) / 4 * 4; }
}

Bytes Drive::get (uint64_t sector, size_t n) const { Bytes b (n * 512); card.read (sector * 512, b.data(), b.size()); return b; }
void Drive::put (uint64_t sector, const Bytes& b) { write (sector * 512, b.data(), b.size()); }
Bytes Drive::block (uint32_t n) const { return get (region + dataStart + (uint64_t) n * blockSectors, blockSectors); }
void Drive::putBlock (uint32_t n, const Bytes& b) { put (region + dataStart + (uint64_t) n * blockSectors, b); }

Bytes Drive::inode (uint32_t n) const
{
    Bytes b (128);
    card.read ((region + inodeTable) * 512 + (uint64_t) n * 128, b.data(), 128);
    return b;
}
void Drive::putInode (uint32_t n, const Bytes& b) { write ((region + inodeTable) * 512 + (uint64_t) n * 128, b.data(), 128); }

// Everything from the first bitmap on lies in blocks of 16 KB.
void Drive::write (uint64_t at, const uint8_t* from, size_t n)
{
    constexpr uint64_t first = (region + inodeBitmap) * 512;
    if (at >= first)
        for (auto b = (at - first) / blockBytes; b <= (at + n - 1 - first) / blockBytes; ++b)
            if (before.count (b) == 0) before[b] = get (first / 512 + b * blockSectors, blockSectors);
    card.write (at, from, n);
}

std::vector<Drive::Change> Drive::changes() const
{
    std::vector<Change> all;
    for (const auto& b : before) if (b.first >= 2) all.push_back ({ b.second, get (region + inodeBitmap + b.first * blockSectors, blockSectors) });
    return all;
}

bool Drive::isFormatted() const
{
    const auto s = get (region, 1);
    return std::memcmp (s.data(), "ekFS", 4) == 0 && hash (s.data(), 508, sealSeed) == u32 (s, 508);
}

/** The checksum of the first sector, and its copy in the block map. */
void Drive::seal()
{
    auto s = get (region, 1);
    set32 (s, 508, hash (s.data(), 508, sealSeed));
    put (region, s);
    write ((region + blockBitmap) * 512 + sealCopy, s.data(), s.size());
}

std::vector<Drive::Entry> Drive::list (uint32_t folder) const
{
    std::vector<Entry> out;
    const auto n = inode (folder);
    if (n[0] != 1) return out;
    const auto b = block (u32 (n, 40));
    for (uint32_t at = 0; at + 8 <= b.size();)
    {
        const auto length = u16 (b, at + 4);
        if (length < 8 || at + length > b.size()) break;
        if (const auto target = u32 (b, at))
            out.push_back ({ at, target, std::string ((const char*) b.data() + at + 8, std::min<size_t> (b[at + 6], length - 8)), b[at + 7] });
        at += length;
    }
    return out;
}

Bytes Drive::read (uint32_t file) const
{
    const auto n = inode (file);
    const auto size = u32 (n, 4);
    Bytes out;
    for (uint32_t i = 0; i < std::min (u16 (n, 30), 8u); ++i)
        for (uint32_t k = 0; k < u32 (n, 36 + 12 * i) && out.size() < size; ++k)
        {
            const auto b = block (u32 (n, 40 + 12 * i) + k);
            out.insert (out.end(), b.begin(), b.end());
        }
    out.resize (size);
    return out;
}

/** A folder is found through three lists: by a hash of the name, by the name
    and by the file's number. Folders come before files. */
void Drive::putIndexes (const std::vector<Entry>& entries, const uint32_t blocks[3])
{
    struct Line { uint32_t key, place; const Entry* entry; };
    std::vector<Line> lists[3];
    for (const auto& e : entries)
    {
        const auto byKey = [&] (std::vector<Line>& l, uint32_t key)
        {
            l.insert (std::find_if (l.begin(), l.end(), [&] (const Line& x) { return x.key > key; }), { key, e.place, &e });
        };
        byKey (lists[0], nameHash (e.name));
        byKey (lists[2], e.inode);

        uint32_t key = 0;
        for (size_t i = 0; i < 4; ++i) key = key << 8 | (i < e.name.size() ? (uint8_t) e.name[i] : 0);
        if (e.name == ".")  key = 0x2e00534f;
        if (e.name == "..") key = 0x2e2e0053;
        auto& names = lists[1];
        size_t i = names.size() < 2 ? 0 : 2;
        for (; i < names.size(); ++i)
        {
            const auto& x = *names[i].entry;
            if (x.type != 1 && e.type == 1) break;
            if (x.type == 1 && e.type != 1) continue;
            if (compare (x.name, e.name) > 0) break;
        }
        names.insert (names.begin() + (std::ptrdiff_t) i, { key, e.place, &e });
    }
    for (int k = 0; k < 3; ++k)
    {
        Bytes b (blockBytes);
        set16 (b, 0, (uint32_t) lists[k].size());
        for (size_t i = 0; i < lists[k].size(); ++i) { set32 (b, 8 + 8 * i, lists[k][i].key); set32 (b, 12 + 8 * i, lists[k][i].place); }
        putBlock (blocks[k], b);
    }
}

void Drive::makeFolder (Bytes& inodes, Bytes& blocks, uint32_t n, uint32_t first, uint32_t links, const std::vector<Entry>& content)
{
    for (uint32_t i = 0; i < 4; ++i) setBit (blocks, first + i);
    setBit (inodes, n);

    Bytes node (128);
    node[0] = 1;  node[1] = 2;
    set16 (node, 2, links);  set32 (node, 4, blockBytes);  set32 (node, 8, 3);  set32 (node, 16, n);  set32 (node, 28, root);
    set16 (node, 30, 2);
    set32 (node, 36, 1);        set32 (node, 40, first);
    set32 (node, 44, 0x20000);  set32 (node, 48, 3);  set32 (node, 52, first + 1);
    putInode (n, node);

    Bytes b (blockBytes);
    uint32_t at = 0;
    auto entries = content;
    for (auto& e : entries)
    {
        const auto length = &e == &entries.back() ? blockBytes - at : recordLength (e.name);
        set32 (b, at, e.inode);  set16 (b, at + 4, length);
        b[at + 6] = (uint8_t) e.name.size();  b[at + 7] = e.type;
        std::copy (e.name.begin(), e.name.end(), b.begin() + at + 8);
        e.place = at;
        at += length;
    }
    putBlock (first, b);
    const uint32_t lists[] = { first + 1, first + 2, first + 3 };
    putIndexes (entries, lists);
}

void Drive::format()
{
    card.erase (region * 512, (uint64_t) Card::sectors * 512);
    Bytes s (512);
    std::memcpy (s.data(), "ekFS", 4);
    const uint32_t fields[] = { 2, bitmapBytes, inodeCount, blockCount, inodeBitmap, blockBitmap, inodeTable, dataStart, 16, 64, 64, 80 };
    for (size_t i = 0; i < 12; ++i) set32 (s, 4 + 4 * i, fields[i]);


    Bytes inodes (bitmapBytes), blocks (bitmapBytes);
    setBit (inodes, 0);
    setBit (inodes, 1);
    for (uint32_t i = 0; i < reservedBlocks; ++i) setBit (blocks, i);
    makeFolder (inodes, blocks, root, reservedBlocks, 3,
                { { 0, root, ".", 1 }, { 0, root, "..", 1 }, { 0, ramInode, "factory", 1 }, { 0, incoming, "incoming", 1 } });
    makeFolder (inodes, blocks, incoming, reservedBlocks + 4, 2, { { 0, incoming, ".", 1 }, { 0, root, "..", 1 } });
    put (region + inodeBitmap, inodes);
    put (region + blockBitmap, blocks);
    put (region, s);
    seal();
}

/** The OS's own format: a header, 16 bits big-endian, and a little silence. */
Bytes Drive::file (const std::vector<int16_t>& samples, uint32_t rate)
{
    Bytes data (64 + samples.size() * 2 + 16);
    set32 (data, 4, (uint32_t) samples.size() * 2);
    set32 (data, 8, rate);
    data[20] = 0x7f;
    for (size_t i = 0; i < samples.size(); ++i) set16 (data, 64 + 2 * i, (uint16_t) samples[i]);
    return data;
}

Drive::Sample Drive::find (const std::vector<int16_t>& samples, uint32_t rate) const
{
    const auto data = file (samples, rate);
    Sample s { 0, hash (data.data(), data.size(), fileSeed) | 1, (uint32_t) data.size() };
    const auto taken = get (region + inodeBitmap, bitmapBytes / 512);
    for (uint32_t n = 2; n < inodeCount && s.inode == 0; ++n)
    {
        if (n % 32 == 0 && u32 (taken, n / 8) == 0) { n += 31; continue; }
        if (! bitAt (taken, n)) continue;
        const auto node = inode (n);
        if (node[0] == 0 && u32 (node, 4) == s.size && u32 (node, 12) == s.hash) s.inode = n;
    }
    return s;
}

Bytes Drive::takenInodes() const { return get (region + inodeBitmap, bitmapBytes / 1024); }
Bytes Drive::takenBlocks() const { return get (region + blockBitmap, bitmapBytes / 1024); }

std::string Drive::addSample (const std::string& wish, const std::vector<int16_t>& samples, uint32_t rate)
{
    if (! isFormatted()) throw std::runtime_error ("The +Drive has no folder for samples.");
    if (samples.empty()) throw std::runtime_error ("There is no sound in it.");
    if (samples.size() > (64u << 20) / 2) throw std::runtime_error ("It is longer than the Digitakt's memory.");

    std::string base;
    for (const auto c : wish) base += c >= ' ' && c <= '~' && c != '/' ? c : '_';
    base = base.substr (0, longestName);
    while (! base.empty() && base.back() == ' ') base.pop_back();
    if (base.empty() || base == "." || base == "..") base = "sample";

    auto entries = list (incoming);
    auto name = base;
    for (int k = 2; std::any_of (entries.begin(), entries.end(), [&] (const Entry& e) { return compare (e.name, name) == 0; }); ++k)
    {
        const auto end = "-" + std::to_string (k);
        name = base.substr (0, longestName - end.size()) + end;
    }

    auto data = file (samples, rate);
    const auto folderNode = inode (incoming);
    const auto folderBlock = u32 (folderNode, 40);
    auto folder = block (folderBlock);
    const auto& last = entries.back();
    const auto lastLength = recordLength (last.name), place = last.place + lastLength;
    if (entries.size() >= mostEntries || place + recordLength (name) > blockBytes) throw std::runtime_error ("The folder \"incoming\" is full.");

    auto inodes = get (region + inodeBitmap, bitmapBytes / 512), blocks = get (region + blockBitmap, bitmapBytes / 512);
    uint32_t number = 2, serial = 0;
    while (number < inodeCount && bitAt (inodes, number)) ++number;
    if (number == inodeCount) throw std::runtime_error ("The +Drive is full.");
    for (uint32_t n = 2; n < 4096; ++n) if (bitAt (inodes, n)) serial = std::max (serial, u32 (inode (n), 16));
    setBit (inodes, number);

    struct Run { uint32_t first, count; };
    std::vector<Run> runs;
    uint32_t need = (uint32_t) ((data.size() + blockBytes - 1) / blockBytes);
    for (uint32_t n = 0; need > 0 && n < blockCount; ++n)
    {
        if (bitAt (blocks, n)) continue;
        setBit (blocks, n);
        if (! runs.empty() && runs.back().first + runs.back().count == n) ++runs.back().count; else runs.push_back ({ n, 1 });
        --need;
    }
    if (need > 0 || runs.size() > 8) throw std::runtime_error ("There is not enough room left on the +Drive.");

    Bytes node (128);
    node[1] = 2;
    set16 (node, 2, 1);  set32 (node, 4, (uint32_t) data.size());  set32 (node, 8, incoming);  set32 (node, 16, serial + 1);
    set16 (node, 30, (uint32_t) runs.size());
    const auto fileHash = hash (data.data(), data.size(), fileSeed) | 1;
    set32 (node, 12, fileHash);
    data.resize ((data.size() + blockBytes - 1) / blockBytes * blockBytes);
    uint32_t logical = 0;
    for (size_t i = 0; i < runs.size(); ++i)
    {
        set32 (node, 32 + 12 * i, logical);  set32 (node, 36 + 12 * i, runs[i].count);  set32 (node, 40 + 12 * i, runs[i].first);
        for (uint32_t k = 0; k < runs[i].count; ++k, ++logical)
            card.write ((region + dataStart + (uint64_t) (runs[i].first + k) * blockSectors) * 512, data.data() + (size_t) logical * blockBytes, blockBytes);
    }
    put (region + inodeBitmap, inodes);
    put (region + blockBitmap, blocks);
    putInode (number, node);

    auto table = block (hashTable + number / 4096);
    set32 (table, (number & 4095) * 4, fileHash);
    putBlock (hashTable + number / 4096, table);

    set16 (folder, last.place + 4, lastLength);
    std::fill (folder.begin() + place, folder.end(), (uint8_t) 0);
    set32 (folder, place, number);  set16 (folder, place + 4, blockBytes - place);
    folder[place + 6] = (uint8_t) name.size();
    std::copy (name.begin(), name.end(), folder.begin() + place + 8);
    putBlock (folderBlock, folder);
    const auto lists = u32 (folderNode, 52);
    const uint32_t three[] = { lists, lists + 1, lists + 2 };
    putIndexes (list (incoming), three);
    seal();
    return name;
}

} // namespace digiemu
