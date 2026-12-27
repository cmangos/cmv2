// SPDX-License-Identifier: MIT
// Family 0x18xx (continued): the social service ↔ the store, the friends and ignores.
// Between the services only. The store keeps the lists (character_contact); the social service applies them: it
// holds the lists of the characters in the world, and changes them only through the store.
//
//   the social service → the store   ContactsLoad → ContactsLoaded (read): the lists of characters coming into the world, with
//                          each contact's name and faction (a contact deleted since is left out)
//                          ContactWrite → ContactWritten (write, answered after the commit; idempotent: the same write
//                          twice leaves the same row)
//   the store → the social service   ContactGone (state): a character deleted or renamed, with the characters whose lists name
//                          it (its rows are gone with a deletion)
//
// The realm's limits (how many friends and ignores), the faction rule and the "already a friend" answers are
// the social service's, which holds the whole list: the store only resolves a name and writes.
#pragma once

#include <cm/link/Limits.h>
#include <cm/link/Message.h>
#include <cm/link/Messages.h>
#include <cm/link/msg/Realm.h> // Faction
#include <cm/link/msg/SocialPeople.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace cm::link
{

namespace msg
{

// The characters one ContactsLoad asks at most.
inline constexpr std::size_t contacts_load_characters = 1024;
// The characters a ContactGone names.
inline constexpr std::size_t max_contact_holders = 0xFFFF;

// One row of a list, as the store keeps it, with what the social service needs of the contact.
struct StoredContact
{
    std::uint32_t guid = limits::min_character;
    std::string name;
    Faction faction = Faction::alliance; // from its race
    std::uint8_t flags = 0;              // contact_flag bits
    std::string note;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.guid, limits::min_character, limits::max_character);
        io.string(self.name, limits::name);
        io.enumeration(self.faction, Faction::horde);
        io.u8(self.flags, 0, contact_flag::all);
        io.string(self.note, max_contact_note);
    }
    friend bool operator==(StoredContact const&, StoredContact const&) = default;
};

// One character's list.
struct ContactList
{
    std::uint32_t character = limits::min_character;
    bool found = false; // no such living character on the realm: an empty list
    std::vector<StoredContact> contacts;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.boolean(self.found);
        io.list(self.contacts, max_contacts);
    }
    friend bool operator==(ContactList const&, ContactList const&) = default;
};

struct ContactsLoaded
{
    std::vector<ContactList> lists;

    static void fields(auto& self, auto& io) { io.list(self.lists, contacts_load_characters); }
    friend bool operator==(ContactsLoaded const&, ContactsLoaded const&) = default;
};

// the social service → the store (read): the lists of characters of `realm`.
struct ContactsLoad
{
    static constexpr Opcode opcode{0x1810};
    static constexpr MessageClass message_class = MessageClass::read;
    using Reply = ContactsLoaded;

    std::uint8_t realm = 1;
    std::vector<std::uint32_t> characters;

    static void fields(auto& self, auto& io)
    {
        io.u8(self.realm, 1, 255);
        io.list(self.characters, contacts_load_characters);
    }
    friend bool operator==(ContactsLoad const&, ContactsLoad const&) = default;
};

// What a write does to the row (holder, contact): the flags it sets, keeps or clears.
enum class ContactWriteVerb : std::uint8_t
{
    set_friend,   // friend, with `note`
    clear_friend, // the row goes if it is not ignored either
    set_note,     // a friend's note
    set_ignore,
    clear_ignore,
};

enum class ContactWriteStatus : std::uint8_t
{
    done,        // `contact`: the row as it is now (flags 0: gone)
    not_found,   // no such living character of the realm (by name or GUID)
    self,          // the holder itself
    wrong_faction, // `same_faction` asked, and the contact is of the other faction
    unavailable,   // the store cannot write now (degraded): nothing written
};

struct ContactWritten
{
    ContactWriteStatus status = ContactWriteStatus::unavailable;
    StoredContact contact;

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.status, ContactWriteStatus::unavailable);
        io.object(self.contact);
    }
    friend bool operator==(ContactWritten const&, ContactWritten const&) = default;
};

// the social service → the store (write): one row of a holder's list, the contact by GUID or by name (GUID 0).
struct ContactWrite
{
    static constexpr Opcode opcode{0x1811};
    static constexpr MessageClass message_class = MessageClass::command;
    using Reply = ContactWritten;

    std::uint8_t realm = 1;
    std::uint32_t character = limits::min_character; // the holder
    ContactWriteVerb verb = ContactWriteVerb::set_friend;
    std::uint32_t contact = 0; // 0: by `name`
    std::string name;
    std::string note;
    bool same_faction = false; // set_friend: refused for a contact of the other faction (the realm's rule)

    static void fields(auto& self, auto& io)
    {
        io.u8(self.realm, 1, 255);
        io.u32(self.character, limits::min_character, limits::max_character);
        io.enumeration(self.verb, ContactWriteVerb::clear_ignore);
        io.u32(self.contact, 0, limits::max_character);
        io.string(self.name, max_chat_target);
        io.string(self.note, max_contact_note);
        io.boolean(self.same_faction);
    }
    friend bool operator==(ContactWrite const&, ContactWrite const&) = default;
};

enum class ContactGoneReason : std::uint8_t
{
    deleted, // its rows are gone, in both directions
    renamed, // `name`: its new name
};

// the store → the social service (state): a character the lists of `holders` named is deleted or renamed.
struct ContactGone
{
    static constexpr Opcode opcode{0x1890};
    static constexpr MessageClass message_class = MessageClass::state;

    std::uint8_t realm = 1;
    std::uint32_t character = limits::min_character;
    ContactGoneReason reason = ContactGoneReason::deleted;
    std::string name;
    std::vector<std::uint32_t> holders;

    static void fields(auto& self, auto& io)
    {
        io.u8(self.realm, 1, 255);
        io.u32(self.character, limits::min_character, limits::max_character);
        io.enumeration(self.reason, ContactGoneReason::renamed);
        io.string(self.name, limits::name);
        io.list(self.holders, max_contact_holders);
    }
    friend bool operator==(ContactGone const&, ContactGone const&) = default;
};

using SocialContactsFamily = TypeList<StoredContact, ContactList, ContactsLoaded, ContactsLoad, ContactWritten,
                                      ContactWrite, ContactGone>;

} // namespace msg

[[nodiscard]] constexpr std::string_view to_string(msg::ContactWriteStatus status) noexcept
{
    switch (status)
    {
    case msg::ContactWriteStatus::done: return "done";
    case msg::ContactWriteStatus::not_found: return "not_found";
    case msg::ContactWriteStatus::self: return "self";
    case msg::ContactWriteStatus::wrong_faction: return "wrong_faction";
    case msg::ContactWriteStatus::unavailable: return "unavailable";
    }
    return "?";
}

} // namespace cm::link
