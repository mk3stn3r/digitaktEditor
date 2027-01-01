/*
    Archive.h - one description of what is saved, for saving and for loading.

    SPDX-License-Identifier: GPL-3.0-or-later
*/

#pragma once

#include <cstdint>
#include <cstring>
#include <deque>
#include <stdexcept>
#include <type_traits>
#include <vector>

namespace digiemu
{

class Archive
{
public:
    Archive() = default;
    explicit Archive (const std::vector<uint8_t>& d) : in (&d) {}

    bool loading() const noexcept { return in != nullptr; }
    std::vector<uint8_t> data;

    void bytes (void* p, size_t n)
    {
        if (! loading()) { const auto end = data.size(); data.resize (end + n); std::memcpy (data.data() + end, p, n); return; }
        if (n > in->size() - at) throw std::runtime_error ("The saved session is cut off.");
        std::memcpy (p, in->data() + at, n);
        at += n;
    }

    template <typename... Ts> void operator() (Ts&... values) { (one (values), ...); }

    template <typename T> void list (T& c)
    {
        auto n = (uint32_t) c.size();
        one (n);
        if (loading())
        {
            if (n > (1u << 28)) throw std::runtime_error ("The saved session is damaged.");
            c.resize (n);
        }
        for (auto& v : c) one (v);
    }

    /** Memory that is mostly empty: only pages with something in them. */
    void memory (uint8_t* p, size_t size)
    {
        constexpr size_t page = 4096;
        static const uint8_t none[page] {};
        for (size_t i = 0; i < size; i += page)
        {
            uint8_t used = loading() ? 0 : std::memcmp (p + i, none, page) != 0;
            one (used);
            if (used) bytes (p + i, page);
            else if (loading()) std::memset (p + i, 0, page);
        }
    }

private:
    template <typename T> void one (T& v)
    {
        static_assert (std::is_trivially_copyable_v<T>, "plain values only");
        bytes (&v, sizeof (T));
    }

    const std::vector<uint8_t>* in = nullptr;
    size_t at = 0;
};

} // namespace digiemu
