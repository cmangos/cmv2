// SPDX-License-Identifier: MIT
// How the client's files of the world are made: parts, one after the other or one in another.
#pragma once

#include <cm/bytes/Reader.h>

#include <cmath>
#include <cstdint>
#include <span>
#include <string>

namespace cm::extract
{

// The parts of a file of the world: four letters (written backwards), a size, the bytes.
constexpr std::uint32_t part(char const (&name)[5]) noexcept
{
    std::uint32_t out = 0;
    for (int i = 0; i < 4; ++i)
        out = out << 8 | static_cast<std::uint8_t>(name[i]);
    return out;
}

// f(name, bytes) of each part, until one fails; false: the file is cut in a part.
template <class F>
bool each_part(std::span<const std::uint8_t> bytes, F&& f)
{
    bytes::Reader r{bytes};
    while (r.remaining() >= 8)
    {
        auto const name = r.u32();
        auto const size = r.u32();
        auto const body = r.bytes(size);
        if (!r.ok())
            return false;
        if (!f(name, body))
            break;
    }
    return true;
}

// The text that begins there, up to its zero; empty when it begins out of them.
[[nodiscard]] inline std::string text_at(std::span<const std::uint8_t> bytes, std::size_t at)
{
    std::string out;
    for (; at < bytes.size() && bytes[at] != 0; ++at)
        out += static_cast<char>(bytes[at]);
    return out;
}

// A place, a height: what the world can have. A NaN is not.
[[nodiscard]] inline bool good_level(float level) noexcept
{
    return std::abs(level) < 1e6F;
}

} // namespace cm::extract
