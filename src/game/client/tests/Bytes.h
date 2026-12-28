// SPDX-License-Identifier: MIT
// What the tests of the packets share: bytes written in hexadecimal, and a packet read then written again.
#pragma once

#include <boost/test/unit_test.hpp>

#include <cstddef>
#include <cstdint>
#include <numeric>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::client::testing
{

inline std::vector<std::uint8_t> from_hex(std::string_view hex)
{
    auto const digit = [](char c) { return c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10; };
    std::vector<std::uint8_t> out;
    for (std::size_t i = 0; i + 1 < hex.size(); i += 2)
        out.push_back(static_cast<std::uint8_t>(digit(hex[i]) * 16 + digit(hex[i + 1])));
    return out;
}

inline std::vector<std::uint8_t> session_key()
{
    std::vector<std::uint8_t> key(40);
    std::iota(key.begin(), key.end(), std::uint8_t{7});
    return key;
}

// A packet as it was seen is read, and written again byte for byte: `write` of what `read` gives.
template <class Read, class Write>
auto same_bytes(std::string_view hex, Read read, Write write)
{
    auto const official = from_hex(hex);
    auto const value = read(official);
    BOOST_TEST_REQUIRE(value.has_value(), (value ? std::string{} : value.error()));
    BOOST_TEST(write(*value) == official, boost::test_tools::per_element());
    // Cut short anywhere, or a byte after it: refused.
    for (std::size_t size = 0; size < official.size(); ++size)
        BOOST_TEST(!read(std::span{official}.first(size)).has_value());
    auto longer = official;
    longer.push_back(0);
    BOOST_TEST(!read(longer).has_value());
    return *value;
}

} // namespace cm::client::testing
