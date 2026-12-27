// SPDX-License-Identifier: MIT
// The name of any character (protocol 8): map → the store (0x1650).
//
// A client shows a line, a friend, a member, a channel's list by GUID, and asks the name of a GUID it does not know.
// The map answers for the players of its worlds; for any other GUID it asks the store, the one process that holds every
// character of every realm in memory, offline ones included, with the index of their names. The
// presence (who is online, where) stays the social service's: this is "does it exist, what is its name".
//
//   query    a batch of GUIDs (the questions of a map's tick, each once): one answer per GUID, in the order asked,
//            from memory (no read of the disk). A living character of the map's realm is `known`, with its name
//            (never empty), declined names, race, class and gender: everything a client's name answer shows. Any
//            other GUID (never given, deleted, being created, another realm's) is `unknown`, explicitly: a client
//            removes a friend or an ignore whose name comes back unknown, so a character that exists is never so.
//
// Neutral: no client's layout. The map writes its client's answer (2.4.3: SMSG_NAME_QUERY_RESPONSE, an
// empty name for `unknown`, as the official servers did).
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

// map → the store (read): the names of these characters. Answered from memory; a burst above the store's budget per
// link gets the error `unavailable` with a delay (the map asks again then).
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
