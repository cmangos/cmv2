// SPDX-License-Identifier: MIT
// The character screen's creation, deletion and renaming: CMSG_CHAR_CREATE (the name typed, race, class, gender, appearance and
// the outfit chosen), CMSG_CHAR_DELETE (the character's GUID), and their answers SMSG_CHAR_CREATE and SMSG_CHAR_DELETE
// (one result code each, by name: tables/response_codes.txt). The same layout in the three versions.
//
// CMSG_CHAR_RENAME (the GUID, the new name) is sent for a character the list says must be renamed (char_flags::rename).
// SMSG_CHAR_RENAME: u8 code, and after RESPONSE_SUCCESS the GUID and the name. The client waits for it for ever, behind a window.
// Told of a success, 2.4.3 and 3.3.5a enter the world with this character at once; 1.12.1 does not.
#pragma once

#include "game/client/tables/gen/Tables.h"

#include <cm/bytes/Expected.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace cm::client
{

inline constexpr std::size_t max_char_create_name = 47; // what the client's name box holds, in bytes (UTF-8)

// CMSG_CHAR_CREATE.
struct CharCreate
{
    std::string name; // as typed
    std::uint8_t race = 0;
    std::uint8_t class_id = 0;
    std::uint8_t gender = 0;
    std::uint8_t skin = 0;
    std::uint8_t face = 0;
    std::uint8_t hair_style = 0;
    std::uint8_t hair_colour = 0;
    std::uint8_t facial_hair = 0;
    std::uint8_t outfit = 0; // the start outfit chosen (the 2.4.3 client sends 0)

    bool operator==(CharCreate const&) const = default;
};

[[nodiscard]] cm::expected<CharCreate, std::string> read_char_create(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write(CharCreate const& create);

// CMSG_CHAR_DELETE: the GUID as the character list gave it.
[[nodiscard]] cm::expected<std::uint64_t, std::string> read_char_delete(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_char_delete(std::uint64_t guid);

struct CharRename
{
    std::uint64_t guid = 0;
    std::string name;

    bool operator==(CharRename const&) const = default;
};

[[nodiscard]] cm::expected<CharRename, std::string> read_char_rename(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write(CharRename const& rename);

struct CharRenamed
{
    ResponseCode code = ResponseCode::RESPONSE_SUCCESS;
    CharRename now; // after a success

    bool operator==(CharRenamed const&) const = default;
};

[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_char_renamed(CharRenamed const& renamed);
[[nodiscard]] cm::expected<CharRenamed, std::string> read_char_renamed(std::span<const std::uint8_t> body);

// SMSG_CHAR_CREATE, SMSG_CHAR_DELETE: one code. Fails for a code the version does not have.
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_char_result(ResponseCode code);
[[nodiscard]] cm::expected<ResponseCode, std::string> read_char_result(std::span<const std::uint8_t> body);

} // namespace cm::client
