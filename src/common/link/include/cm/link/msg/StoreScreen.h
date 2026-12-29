// SPDX-License-Identifier: MIT
// Family 0x17xx: the character screen, relay → the store. The relay translates its
// client's character screen into these messages and renders the replies. It may only ask about the account of one of
// its own open sessions (the session table the login service pushes to the store): any other request is refused (error reply
// `refused`). A character is named by its realm and its number.
//
// The store knows nothing of the client's data: the relay says where a new character begins, once it has seen that its race, its
// class and its looks go together. Asked again after a fall of either, a request that was done is answered as done.
//
// Names: the store normalises a name (first letter upper case,
// the others lower case) and checks it against the realm's naming rules (RealmSettings), its reserved names and the
// names in use. Client data, item texts and the next mail come with their domains.
#pragma once

#include <cm/link/Limits.h>
#include <cm/link/Message.h>
#include <cm/link/msg/StoreData.h>

#include <cstdint>
#include <string>
#include <vector>

namespace cm::link
{

namespace msg
{

inline constexpr std::size_t max_screen_characters = 255; // characters of one account on one realm

// Why a name was refused (name_invalid), so that the relay shows its client the right message.
enum class NameProblem : std::uint8_t
{
    none,
    empty,
    too_short,
    too_long,
    invalid_character, // not a letter of any allowed alphabet (digits, spaces, signs...)
    mixed_alphabets,   // letters of two alphabets
};

struct CharacterListReply
{
    std::vector<CharacterSummary> characters; // the account's living characters on the relay's realm, by GUID

    static void fields(auto& self, auto& io) { io.list(self.characters, max_screen_characters); }
    friend bool operator==(CharacterListReply const&, CharacterListReply const&) = default;
};

// relay → the store (read): the account's characters on this realm, after every change asked before.
struct CharacterList
{
    static constexpr Opcode opcode{0x1701};
    static constexpr MessageClass message_class = MessageClass::read;
    using Reply = CharacterListReply;

    std::uint64_t session = 0;
    std::uint8_t realm = 1;
    std::uint32_t account = 0;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.session);
        io.u8(self.realm, min_realm, max_realm);
        io.u32(self.account);
    }
    friend bool operator==(CharacterList const&, CharacterList const&) = default;
};

enum class CreateResult : std::uint8_t
{
    ok,
    name_taken,
    name_invalid,     // see NameProblem
    name_reserved,
    realm_limit,      // the account has the realm's maximum of characters here
    account_limit,    // the account has the install's maximum of characters on all realms
    not_allowed,      // this race and class cannot be created (unknown, or the account's expansion is too low)
    closed,           // creation is closed on this realm for this faction, race or class
    faction_conflict, // a PvP realm: the account already has characters of the other faction
    unavailable,      // try later: no creation catalogue for the realm yet, no realm settings, or the store degraded
};

struct CharacterCreated
{
    CreateResult result = CreateResult::unavailable;
    NameProblem name_problem = NameProblem::none;
    std::uint32_t character = 0; // ok: the new GUID

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.result, CreateResult::unavailable);
        io.enumeration(self.name_problem, NameProblem::mixed_alphabets);
        io.u32(self.character, 0, limits::max_character);
    }
    friend bool operator==(CharacterCreated const&, CharacterCreated const&) = default;
};

// relay → the store (keyed durable write): create a character: the store checks the name and how many the account has, and writes
// it. The first map to load it gives it what it begins with. The reply comes after the commit.
struct CharacterCreate
{
    static constexpr Opcode opcode{0x1702};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = CharacterCreated;

    std::uint64_t key = 0; // idempotency key: non-zero, unique per sender
    std::uint64_t session = 0;
    std::uint8_t realm = 1;
    std::uint32_t account = 0;
    std::string name; // as the player typed it
    std::vector<std::string> declined_names;
    std::uint8_t race = 1;
    std::uint8_t class_id = 1;
    std::uint8_t gender = 0;
    Appearance appearance;
    std::uint8_t outfit = 0; // the start outfit chosen, when the client offers a choice
    std::uint8_t level = 1;
    Position start; // where it begins

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.u64(self.session);
        io.u8(self.realm, min_realm, max_realm);
        io.u32(self.account);
        io.string(self.name, max_name_bytes);
        io.strings(self.declined_names, max_declined_names, max_name_bytes);
        io.u8(self.race);
        io.u8(self.class_id);
        io.u8(self.gender);
        io.object(self.appearance);
        io.u8(self.outfit);
        io.u8(self.level, std::uint8_t{1}, std::uint8_t{255});
        io.object(self.start);
    }
    friend bool operator==(CharacterCreate const&, CharacterCreate const&) = default;
};

enum class DeleteResult : std::uint8_t
{
    ok,
    not_found,
    not_yours,   // another account's character
    wrong_realm, // another realm's character
    busy,        // a lease is still held: a map is still returning it
    unavailable,
};

struct CharacterDeleted
{
    DeleteResult result = DeleteResult::unavailable;

    static void fields(auto& self, auto& io) { io.enumeration(self.result, DeleteResult::unavailable); }
    friend bool operator==(CharacterDeleted const&, CharacterDeleted const&) = default;
};

// relay → the store (keyed durable write): soft deletion of one of the account's characters; its name is free again.
struct CharacterDelete
{
    static constexpr Opcode opcode{0x1703};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = CharacterDeleted;

    std::uint64_t key = 0; // idempotency key: non-zero, unique per sender
    std::uint64_t session = 0;
    std::uint8_t realm = 1;
    std::uint32_t account = 0;
    std::uint32_t character = limits::min_character;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.u64(self.session);
        io.u8(self.realm, min_realm, max_realm);
        io.u32(self.account);
        io.u32(self.character, limits::min_character, limits::max_character);
    }
    friend bool operator==(CharacterDelete const&, CharacterDelete const&) = default;
};

enum class RenameResult : std::uint8_t
{
    ok,
    not_found,
    not_yours,
    wrong_realm,
    not_allowed, // the character does not carry the `rename` flag
    name_taken,
    name_invalid,
    name_reserved,
    busy,
    unavailable,
};

struct CharacterRenamed
{
    RenameResult result = RenameResult::unavailable;
    NameProblem name_problem = NameProblem::none;
    std::string name; // ok: the name as stored (normalised)

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.result, RenameResult::unavailable);
        io.enumeration(self.name_problem, NameProblem::mixed_alphabets);
        io.string(self.name, max_name_bytes);
    }
    friend bool operator==(CharacterRenamed const&, CharacterRenamed const&) = default;
};

// relay → the store (keyed durable write): a new name, only for a character flagged `rename` (the flag is cleared in
// the same transaction).
struct CharacterRename
{
    static constexpr Opcode opcode{0x1704};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = CharacterRenamed;

    std::uint64_t key = 0; // idempotency key: non-zero, unique per sender
    std::uint64_t session = 0;
    std::uint8_t realm = 1;
    std::uint32_t account = 0;
    std::uint32_t character = limits::min_character;
    std::string name;
    std::vector<std::string> declined_names;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.u64(self.session);
        io.u8(self.realm, min_realm, max_realm);
        io.u32(self.account);
        io.u32(self.character, limits::min_character, limits::max_character);
        io.string(self.name, max_name_bytes);
        io.strings(self.declined_names, max_declined_names, max_name_bytes);
    }
    friend bool operator==(CharacterRename const&, CharacterRename const&) = default;
};

// The family, for Registry.h.
using StoreScreenFamily = TypeList<CharacterListReply, CharacterList, CharacterCreated, CharacterCreate,
                                   CharacterDeleted, CharacterDelete, CharacterRenamed, CharacterRename>;

} // namespace msg

} // namespace cm::link
