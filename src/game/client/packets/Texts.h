// SPDX-License-Identifier: MIT
// The texts of the packets, within what the clients hold. A client never cuts a text too long for it: it takes it for empty and
// loses all that follows in the packet, or writes past its own memory. So each text is cut where it is written.
#pragma once

#include <cstddef>
#include <string_view>

namespace cm::client
{

// Its first `bytes` bytes at most, never a UTF-8 character cut in two.
[[nodiscard]] constexpr std::string_view fit(std::string_view text, std::size_t bytes) noexcept
{
    if (text.size() <= bytes)
        return text;
    while (bytes > 0 && (static_cast<unsigned char>(text[bytes]) & 0xC0) == 0x80)
        --bytes;
    return text.substr(0, bytes);
}

// What comes before its first zero.
[[nodiscard]] constexpr std::string_view first_string(std::string_view text) noexcept
{
    return text.substr(0, text.find('\0'));
}

// A character's name, a player's or a pet's: the same in the three versions.
inline constexpr std::size_t max_character_name = 47;
// The names, the line under them and the cursor of a creature or an object.
[[nodiscard]] std::size_t max_name_text() noexcept;
// An item's name.
[[nodiscard]] std::size_t max_item_name() noexcept;
// A page of a book or a letter.
[[nodiscard]] std::size_t max_page_text() noexcept;

} // namespace cm::client
