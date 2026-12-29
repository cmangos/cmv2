// SPDX-License-Identifier: MIT
// The name of any character: map -> the store (0x1650).
//
// A client shows a line, a friend, a member of a guild by its number, and asks the name of a number it does not know. The map answers
// for the players it has; for any other, in the world or not, it asks the store.
//
//   query    up to 256 numbers, one answer for each, in the order asked. A character of the realm of the map that is not deleted is
//            `known`, with all that a client shows of it. Anyone else is `unknown`, and that is said: some clients show nothing of a
//            whole list as long as one of its names is not answered
//
// An answer that cannot be read now is the error `unavailable`, never `unknown`: a client forgets a friend it is told does not exist.
#pragma once

#include <cm/link/Limits.h>
#include <cm/link/Message.h>
#include <cm/link/msg/StoreData.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace cm::link
{

namespace msg
{

// The GUIDs of one NameQuery (a map's tick asks fewer; more are split over several queries).
inline constexpr std::size_t max_name_query = 256;

enum class NameState : std::uint8_t
{
    known,   // a living character of the map's realm
    unknown, // never given, deleted, being created, or another realm's
};

// One answer. `unknown`: every other field empty.
struct CharacterName
{
    std::uint32_t character = limits::min_character;
    NameState state = NameState::unknown;
    std::string name;                        // known: as stored, never empty
    std::vector<std::string> declined_names; // known: the clients that have them (5), else none
    std::uint8_t race = 0;
    std::uint8_t class_id = 0;
    std::uint8_t gender = 0;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.enumeration(self.state, NameState::unknown);
        io.string(self.name, max_name_bytes);
        io.strings(self.declined_names, max_declined_names, max_name_bytes);
        io.u8(self.race);
        io.u8(self.class_id);
        io.u8(self.gender);
    }
    friend bool operator==(CharacterName const&, CharacterName const&) = default;
};

struct NameList
{
    std::vector<CharacterName> names; // one per GUID asked, in the order asked

    static void fields(auto& self, auto& io) { io.list(self.names, max_name_query); }
    friend bool operator==(NameList const&, NameList const&) = default;
};

// map → the store (read): the names of these characters.
struct NameQuery
{
    static constexpr Opcode opcode{0x1650};
    static constexpr MessageClass message_class = MessageClass::read;
    using Reply = NameList;

    std::vector<std::uint32_t> characters; // 1 to max_name_query character GUIDs

    static void fields(auto& self, auto& io)
    {
        io.list(self.characters, max_name_query);
        io.require(!self.characters.empty() && std::ranges::all_of(self.characters, [](std::uint32_t guid) {
            return guid >= limits::min_character && guid <= limits::max_character;
        }));
    }
    friend bool operator==(NameQuery const&, NameQuery const&) = default;
};

// The family, for Registry.h.
using StoreNameFamily = TypeList<CharacterName, NameList, NameQuery>;

} // namespace msg

} // namespace cm::link
