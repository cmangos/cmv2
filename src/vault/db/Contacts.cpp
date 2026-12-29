// SPDX-License-Identifier: MIT
#include "vault/db/Contacts.h"

#include "vault/db/Names.h"
#include "vault/db/Several.h"

#include <cm/store/Units.h>

#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace cm::vault
{

namespace msg = link::msg;
using msg::ContactWriteStatus;
using msg::ContactWriteVerb;
using store::Error;

namespace
{

// Of the races that players have, the same in every version. Another one, that someone added: nothing is known of it.
std::optional<link::Faction> faction_of(std::int64_t race)
{
    switch (race)
    {
    case 1:                                           // human
    case 3:                                           // dwarf
    case 4:                                           // night elf
    case 7:                                           // gnome
    case 11: return link::Faction::alliance;          // draenei
    case 2:                                           // orc
    case 5:                                           // undead
    case 6:                                           // tauren
    case 8:                                           // troll
    case 10: return link::Faction::horde;             // blood elf
    default: return std::nullopt;
    }
}

struct Known
{
    std::int64_t id = 0;
    std::string name;
    std::optional<link::Faction> faction;
};

template <class Key>
cm::expected<std::optional<Known>, Error> living(store::Database& db, std::int64_t realm, std::string_view which, Key const& key)
{
    std::optional<Known> out;
    auto const read = store::each_row(
        db.query(std::string{"SELECT character_id, name, race FROM character_identity WHERE realm_id = ? AND deleted_at IS NULL AND "} + std::string{which},
            realm, key),
        [&](store::Statement const& row) { out = Known{row.int64(0), row.text(1), faction_of(row.int64(2))}; });
    if (!read)
        return cm::unexpected(read.error());
    return out;
}

std::uint8_t flags_of(bool is_friend, bool is_ignored)
{
    return static_cast<std::uint8_t>((is_friend ? msg::contact_flag::friend_ : 0) | (is_ignored ? msg::contact_flag::ignored : 0));
}

cm::expected<std::vector<std::uint32_t>, Error> who_have_it(store::Database& db, std::int64_t character)
{
    std::vector<std::uint32_t> out;
    auto const read = store::each_row(db.query("SELECT character_id FROM character_contact WHERE contact_id = ? ORDER BY character_id", character),
        [&](store::Statement const& row) { out.push_back(static_cast<std::uint32_t>(row.int64(0))); });
    if (!read)
        return cm::unexpected(read.error());
    return out;
}

} // namespace

cm::expected<msg::ContactsLoaded, Error> contacts_of(store::Database& db, msg::ContactsLoad const& asked)
{
    std::map<std::uint32_t, msg::ContactList> found;
    auto read = of_several(db, "SELECT character_id FROM character_identity WHERE realm_id = ? AND deleted_at IS NULL AND character_id IN ", "",
        asked.realm, asked.characters, [&](store::Statement const& row) { found[static_cast<std::uint32_t>(row.int64(0))].found = true; });
    if (read)
        read = of_several(db,
            "SELECT c.character_id, c.contact_id, i.name, i.race, c.is_friend, c.is_ignored, c.note FROM character_contact c JOIN "
            "character_identity i ON i.character_id = c.contact_id WHERE i.realm_id = ? AND i.deleted_at IS NULL AND c.character_id IN ",
            " ORDER BY c.character_id, c.contact_id", asked.realm, asked.characters, [&](store::Statement const& row) {
                auto const list = found.find(static_cast<std::uint32_t>(row.int64(0)));
                if (list == found.end() || list->second.contacts.size() >= msg::max_contacts)
                    return;
                list->second.contacts.push_back({static_cast<std::uint32_t>(row.int64(1)), row.text(2),
                    faction_of(row.int64(3)).value_or(link::Faction::alliance), flags_of(row.int64(4) != 0, row.int64(5) != 0), row.text(6)});
            });
    if (!read)
        return cm::unexpected(read.error());
    msg::ContactsLoaded out;
    out.lists.reserve(asked.characters.size());
    for (auto const character : asked.characters)
    {
        auto& list = out.lists.emplace_back();
        if (auto const it = found.find(character); it != found.end())
            list = it->second;
        list.character = character;
    }
    return out;
}

cm::expected<msg::ContactWritten, Error> write_contact(store::Database& db, msg::ContactWrite const& asked)
{
    return store::atomically(db, [&]() -> cm::expected<msg::ContactWritten, Error> {
        auto const refuse = [](ContactWriteStatus why) { return msg::ContactWritten{.status = why, .contact = {}}; };
        auto const holder = living(db, asked.realm, "character_id = ?", std::int64_t{asked.character});
        if (!holder)
            return cm::unexpected(holder.error());
        if (!*holder)
            return refuse(ContactWriteStatus::not_found);
        // Only the living have a name that somebody can say.
        auto const contact = asked.contact != 0 ? living(db, asked.realm, "character_id = ?", std::int64_t{asked.contact})
                                                : living(db, asked.realm, "name_key = ?", name_key(asked.name));
        if (!contact)
            return cm::unexpected(contact.error());
        if (!*contact)
            return refuse(ContactWriteStatus::not_found);
        auto const& it = **contact;
        std::int64_t const owner = asked.character;
        if (it.id == owner)
            return refuse(ContactWriteStatus::self);
        if (asked.same_faction && asked.verb == ContactWriteVerb::set_friend && it.faction && (*holder)->faction && *it.faction != *(*holder)->faction)
            return refuse(ContactWriteStatus::wrong_faction);

        bool is_friend = false;
        bool is_ignored = false;
        std::string note;
        auto const before = store::each_row(
            db.query("SELECT is_friend, is_ignored, note FROM character_contact WHERE character_id = ? AND contact_id = ?", owner, it.id),
            [&](store::Statement const& row) {
                is_friend = row.int64(0) != 0;
                is_ignored = row.int64(1) != 0;
                note = row.text(2);
            });
        if (!before)
            return cm::unexpected(before.error());
        switch (asked.verb)
        {
        case ContactWriteVerb::set_friend:
            is_friend = true;
            note = asked.note;
            break;
        case ContactWriteVerb::clear_friend: is_friend = false; break;
        case ContactWriteVerb::set_note: note = asked.note; break;
        case ContactWriteVerb::set_ignore: is_ignored = true; break;
        case ContactWriteVerb::clear_ignore: is_ignored = false; break;
        }
        if (!is_friend)
            note.clear(); // it is a friend's
        auto const written = is_friend || is_ignored
            ? db.upsert("character_contact", "character_id, contact_id", "is_friend, is_ignored, note", owner, it.id, is_friend, is_ignored, note)
            : db.exec("DELETE FROM character_contact WHERE character_id = ? AND contact_id = ?", owner, it.id);
        if (!written)
            return cm::unexpected(written.error());
        return msg::ContactWritten{.status = ContactWriteStatus::done,
            .contact = {static_cast<std::uint32_t>(it.id), it.name, it.faction.value_or(link::Faction::alliance), flags_of(is_friend, is_ignored), note}};
    });
}

cm::expected<void, Error> contact_deleted(store::Database& db, News& news, std::int64_t realm, std::int64_t character)
{
    auto holders = who_have_it(db, character);
    if (!holders)
        return cm::unexpected(holders.error());
    if (auto const gone = db.exec("DELETE FROM character_contact WHERE contact_id = ?", character); !gone)
        return cm::unexpected(gone.error());
    if (auto const gone = db.exec("DELETE FROM character_contact WHERE character_id = ?", character); !gone)
        return cm::unexpected(gone.error());
    if (!holders->empty())
        news.contacts.push_back({.realm = static_cast<std::uint8_t>(realm), .character = static_cast<std::uint32_t>(character),
            .reason = msg::ContactGoneReason::deleted, .name = {}, .holders = std::move(*holders)});
    return {};
}

cm::expected<void, Error> contact_renamed(
    store::Database& db, News& news, std::int64_t realm, std::int64_t character, std::string const& name)
{
    auto holders = who_have_it(db, character);
    if (!holders)
        return cm::unexpected(holders.error());
    if (!holders->empty())
        news.contacts.push_back({.realm = static_cast<std::uint8_t>(realm), .character = static_cast<std::uint32_t>(character),
            .reason = msg::ContactGoneReason::renamed, .name = name, .holders = std::move(*holders)});
    return {};
}

} // namespace cm::vault
