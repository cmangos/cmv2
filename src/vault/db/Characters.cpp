// SPDX-License-Identifier: MIT
#include "vault/db/Characters.h"

#include "vault/db/Calendar.h"
#include "vault/db/Contacts.h"
#include "vault/db/Groups.h"
#include "vault/db/Guilds.h"
#include "vault/db/Items.h"
#include "vault/db/Leases.h"
#include "vault/db/Several.h"

#include <cm/store/Units.h>

#include <format>
#include <map>
#include <utility>

namespace cm::vault
{

namespace
{

using Why = Refusal::Why;

cm::unexpected<Refusal> refuse(Why why)
{
    return cm::unexpected(Refusal{.why = why, .problem = {}, .error = {}});
}

cm::unexpected<Refusal> refuse(store::Error const& error)
{
    return cm::unexpected(Refusal{.why = Why::database, .problem = {}, .error = error});
}

template <class F>
auto unit(store::Database& db, F&& body)
{
    return store::atomically(db, std::forward<F>(body), [](store::Error const& error) {
        return Refusal{.why = Why::database, .problem = {}, .error = error};
    });
}

constexpr std::string_view columns =
    "SELECT i.character_id, i.realm_id, i.account_id, i.name, i.race, i.class, i.gender, i.skin, i.face, i.hair_style, i.hair_color, "
    "i.facial_style, i.created_at, i.deleted_at, p.map_id, p.zone_id, p.pos_x, p.pos_y, p.pos_z, p.orientation, p.instance_id, "
    "p.return_map_id, p.return_x, p.return_y, p.return_z, p.return_o, g.level, g.xp, g.money, g.health, g.played_total, l.process_id, "
    "l.set_aside_at, l.set_aside_why, i.must_rename "
    "FROM character_identity i JOIN character_place p ON p.character_id = i.character_id "
    "JOIN character_progress g ON g.character_id = i.character_id LEFT JOIN character_lease l ON l.character_id = i.character_id ";

Character character_of(store::Statement const& row)
{
    auto const byte = [&](int column) { return static_cast<std::uint8_t>(row.int64(column)); };
    Character out;
    out.id = row.int64(0);
    out.realm = row.int64(1);
    out.account = row.int64(2);
    out.name = row.text(3);
    out.looks = {byte(4), byte(5), byte(6), byte(7), byte(8), byte(9), byte(10), byte(11)};
    out.created_at = row.int64(12);
    out.deleted_at = row.optional_int64(13);
    out.place.at = {row.int64(14), row.real(16), row.real(17), row.real(18), row.real(19)};
    out.place.zone = row.int64(15);
    out.place.instance = row.optional_int64(20);
    if (auto const map = row.optional_int64(21))
        out.place.comes_back = Point{*map, row.real(22), row.real(23), row.real(24), row.real(25)};
    out.level = row.int64(26);
    out.xp = row.int64(27);
    out.money = row.int64(28);
    out.health = row.int64(29);
    out.played = row.int64(30);
    out.held_by = from_db(row.optional_int64(31).value_or(0));
    if (!row.is_null(32))
        out.set_aside = row.text(33);
    out.must_rename = row.int64(34) != 0;
    return out;
}

template <class... Args>
cm::expected<std::vector<Character>, store::Error> read(store::Database& db, std::string_view where, Args const&... args)
{
    std::vector<Character> out;
    auto const done = store::each_row(
        db.query(std::format("{}{}", columns, where), args...), [&](store::Statement const& row) { out.push_back(character_of(row)); });
    if (!done)
        return cm::unexpected(done.error());
    return out;
}

cm::expected<Character, Refusal> only(cm::expected<std::vector<Character>, store::Error> found)
{
    if (!found)
        return refuse(found.error());
    if (found->empty())
        return refuse(Why::not_found);
    return std::move(found->front());
}

// A name somebody wants on a realm, written as it will be.
cm::expected<NameCheck, Refusal> free_name(
    store::Database& db, std::int64_t realm, std::string_view wanted, link::msg::NamingRules const& rules, std::int64_t for_whom = 0)
{
    auto checked = check_name(wanted, rules);
    if (checked.problem != link::msg::NameProblem::none)
        return cm::unexpected(Refusal{.why = Why::name_invalid, .problem = checked.problem, .error = {}});
    auto const owner =
        db.scalar_int64("SELECT character_id FROM character_name WHERE realm_id = ? AND name_key = ?", realm, checked.key);
    if (!owner)
        return refuse(owner.error());
    if (auto const whose = owner->value_or(for_whom); whose != for_whom)
        return refuse(Why::name_taken);
    auto const reserved = db.scalar_int64("SELECT 1 FROM reserved_name WHERE realm_id = ? AND name_key = ?", realm, checked.key);
    if (!reserved)
        return refuse(reserved.error());
    if (reserved->has_value())
        return refuse(Why::name_reserved);
    return checked;
}

// One that may be changed now: there, not in the world, of the player who asks.
cm::expected<Character, Refusal> free_to_change(
    store::Database& db, std::int64_t realm, std::int64_t id, std::optional<std::int64_t> player)
{
    auto found = find_character(db, realm, id);
    if (!found)
        return found;
    if (found->deleted_at)
        return refuse(Why::not_found);
    if (player && *player != found->account)
        return refuse(Why::not_owner);
    if (found->held_by != 0)
        return refuse(Why::in_play);
    return found;
}

cm::expected<void, Refusal> room_for_one(
    store::Database& db, std::int64_t realm, std::int64_t account, std::int64_t most)
{
    auto const count = db.scalar_int64(
        "SELECT count(*) FROM character_identity WHERE account_id = ? AND realm_id = ? AND deleted_at IS NULL", account, realm);
    if (!count)
        return refuse(count.error());
    if (count->value_or(0) >= most)
        return refuse(Why::too_many);
    return {};
}

} // namespace

cm::expected<std::vector<RealmRow>, store::Error> realm_rows(store::Database& db)
{
    std::vector<RealmRow> out;
    auto const done = store::each_row(db.query("SELECT realm_id, expansion, place FROM realm ORDER BY realm_id"),
        [&](store::Statement const& row) { out.push_back({row.int64(0), static_cast<link::Expansion>(row.int64(1)), row.text(2)}); });
    if (!done)
        return cm::unexpected(done.error());
    return out;
}

cm::expected<bool, store::Error> has_characters(store::Database& db, std::int64_t realm)
{
    auto const found = db.scalar_int64("SELECT count(*) FROM character_identity WHERE realm_id = ?", realm);
    if (!found)
        return cm::unexpected(found.error());
    return found->value_or(0) != 0;
}

cm::expected<bool, store::Error> put_realm(store::Database& db, RealmRow const& row)
{
    return store::atomically(db, [&]() -> cm::expected<bool, store::Error> {
        auto const rows = realm_rows(db);
        if (!rows)
            return cm::unexpected(rows.error());
        for (auto const& before : *rows)
        {
            if (before == row)
                return true;
            if (before.realm != row.realm)
                continue;
            auto const used = has_characters(db, row.realm);
            if (!used)
                return cm::unexpected(used.error());
            if (*used)
                return false;
        }
        auto const written = db.upsert("realm", "realm_id", "expansion, place", row.realm, static_cast<std::int64_t>(row.expansion), row.place);
        if (!written)
            return cm::unexpected(written.error());
        return true;
    });
}

cm::expected<Character, Refusal> create_character(
    store::Database& db, Character wanted, CreationRules const& rules, std::int64_t now)
{
    return unit(db, [&]() -> cm::expected<Character, Refusal> {
        auto const realm = db.scalar_int64("SELECT 1 FROM realm WHERE realm_id = ?", wanted.realm);
        if (!realm)
            return refuse(realm.error());
        if (!realm->has_value())
            return refuse(Why::no_such_realm);
        auto const name = free_name(db, wanted.realm, wanted.name, rules.naming);
        if (!name)
            return cm::unexpected(name.error());
        if (auto const room = room_for_one(db, wanted.realm, wanted.account, rules.per_realm); !room)
            return cm::unexpected(room.error());

        auto const& l = wanted.looks;
        auto const identity = db.exec("INSERT INTO character_identity (realm_id, account_id, name, name_key, race, class, gender, skin, face, "
                                      "hair_style, hair_color, facial_style, created_at) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
            wanted.realm, wanted.account, name->name, name->key, int{l.race}, int{l.class_id}, int{l.gender}, int{l.skin}, int{l.face},
            int{l.hair_style}, int{l.hair_color}, int{l.facial_style}, now);
        if (!identity)
            return refuse(identity.error());
        auto const id = db.last_insert_id();
        if (auto const done = db.exec("INSERT INTO character_name (realm_id, name_key, character_id) VALUES (?, ?, ?)", wanted.realm,
                name->key, id);
            !done)
            return refuse(done.error());
        if (auto const done = add_holder(db, {HolderKind::character, id, wanted.realm}); !done)
            return refuse(done.error());
        auto const& at = wanted.place.at;
        auto const& back = wanted.place.comes_back;
        auto const of_back = [&](double Point::*member) { return back ? std::optional{(*back).*member} : std::nullopt; };
        auto const place = db.exec(
            "INSERT INTO character_place (character_id, map_id, zone_id, pos_x, pos_y, pos_z, orientation, instance_id, "
            "return_map_id, return_x, return_y, return_z, return_o) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
            id, at.map, wanted.place.zone, at.x, at.y, at.z, at.orientation, wanted.place.instance,
            back ? std::optional{back->map} : std::nullopt, of_back(&Point::x), of_back(&Point::y), of_back(&Point::z),
            of_back(&Point::orientation));
        if (!place)
            return refuse(place.error());
        auto const progress =
            db.exec("INSERT INTO character_progress (character_id, level, xp, money, health, played_total) VALUES (?, ?, ?, ?, ?, ?)",
                id, wanted.level, wanted.xp, wanted.money, wanted.health, wanted.played);
        if (!progress)
            return refuse(progress.error());
        return find_character(db, wanted.realm, id);
    });
}

cm::expected<Character, Refusal> find_character(store::Database& db, std::int64_t realm, std::int64_t id)
{
    return only(read(db, "WHERE i.character_id = ? AND i.realm_id = ?", id, realm));
}

cm::expected<Character, Refusal> find_character(store::Database& db, std::int64_t realm, std::string_view name)
{
    return only(read(db,
        "JOIN character_name n ON n.character_id = i.character_id AND n.realm_id = i.realm_id WHERE n.realm_id = ? AND n.name_key = ?",
        realm, name_key(name)));
}

cm::expected<std::optional<std::string>, store::Error> name_of(store::Database& db, std::int64_t realm, std::int64_t character)
{
    std::optional<std::string> out;
    auto const read = store::each_row(
        db.query("SELECT name FROM character_identity WHERE character_id = ? AND realm_id = ? AND deleted_at IS NULL", character, realm),
        [&](store::Statement const& row) { out = row.text(0); });
    if (!read)
        return cm::unexpected(read.error());
    return out;
}

cm::expected<link::msg::NameList, store::Error> names_of(store::Database& db, std::int64_t realm, std::span<std::uint32_t const> characters)
{
    std::map<std::uint32_t, link::msg::CharacterName> known;
    auto const read = of_several(db,
        "SELECT character_id, name, race, class, gender FROM character_identity WHERE realm_id = ? AND deleted_at IS NULL AND character_id IN ", "",
        realm, characters, [&](store::Statement const& row) {
            auto const byte = [&](int column) { return static_cast<std::uint8_t>(row.int64(column)); };
            auto const id = static_cast<std::uint32_t>(row.int64(0));
            known[id] = {.character = id, .state = link::msg::NameState::known, .name = row.text(1), .declined_names = {}, .race = byte(2),
                .class_id = byte(3), .gender = byte(4)};
        });
    if (!read)
        return cm::unexpected(read.error());
    link::msg::NameList out;
    out.names.reserve(characters.size());
    for (auto const id : characters)
    {
        auto const found = known.find(id);
        out.names.push_back(found != known.end() ? found->second : link::msg::CharacterName{.character = id, .name = {}, .declined_names = {}});
    }
    return out;
}

cm::expected<std::vector<Character>, store::Error> characters_of(
    store::Database& db, std::int64_t realm, std::int64_t account, bool deleted)
{
    return read(db,
        deleted ? "WHERE i.account_id = ? AND i.realm_id = ? AND i.deleted_at IS NOT NULL ORDER BY i.character_id"
                : "WHERE i.account_id = ? AND i.realm_id = ? AND i.deleted_at IS NULL ORDER BY i.character_id",
        account, realm);
}

cm::expected<std::vector<Character>, store::Error> search_characters(store::Database& db, std::int64_t realm,
    std::string_view begins, std::optional<std::int64_t> account, bool deleted, std::int64_t limit)
{
    // No name holds a sign of LIKE: what is searched may, and finds nothing then.
    std::string like;
    for (auto const c : name_key(begins))
        like += c == '%' || c == '_' || c == '!' ? std::string{'!', c} : std::string{c};
    auto const where = std::format("WHERE i.realm_id = ? AND i.name_key LIKE ? ESCAPE '!' AND (? = 0 OR i.account_id = ?) AND "
                                   "i.deleted_at IS {} NULL ORDER BY i.name_key, i.character_id LIMIT ?",
        deleted ? "NOT" : "");
    return read(db, where, realm, like + "%", account.value_or(0), account.value_or(0), limit);
}

cm::expected<std::vector<std::pair<std::int64_t, std::int64_t>>, store::Error> character_counts(
    store::Database& db, std::int64_t account)
{
    std::vector<std::pair<std::int64_t, std::int64_t>> out;
    auto const done = store::each_row(db.query("SELECT realm_id, count(*) FROM character_identity WHERE account_id = ? AND "
                                               "deleted_at IS NULL GROUP BY realm_id ORDER BY realm_id",
                                          account),
        [&](store::Statement const& row) { out.emplace_back(row.int64(0), row.int64(1)); });
    if (!done)
        return cm::unexpected(done.error());
    return out;
}

cm::expected<std::vector<std::pair<std::int64_t, std::int64_t>>, store::Error> accounts_of(
    store::Database& db, std::int64_t realm, std::optional<std::int64_t> account)
{
    std::vector<std::pair<std::int64_t, std::int64_t>> out;
    if (account)
    {
        auto const count = db.scalar_int64(
            "SELECT count(*) FROM character_identity WHERE account_id = ? AND realm_id = ? AND deleted_at IS NULL", *account, realm);
        if (!count)
            return cm::unexpected(count.error());
        out.emplace_back(*account, count->value_or(0));
        return out;
    }
    auto const done = store::each_row(db.query("SELECT account_id, count(*) FROM character_identity WHERE realm_id = ? AND "
                                               "deleted_at IS NULL GROUP BY account_id ORDER BY account_id",
                                          realm),
        [&](store::Statement const& row) { out.emplace_back(row.int64(0), row.int64(1)); });
    if (!done)
        return cm::unexpected(done.error());
    return out;
}

cm::expected<std::string, Refusal> rename_character(
    store::Database& db, News& news, std::int64_t realm, std::int64_t id, std::string_view name, link::msg::NamingRules const& rules,
    std::optional<std::int64_t> player)
{
    return unit(db, [&]() -> cm::expected<std::string, Refusal> {
        auto const found = free_to_change(db, realm, id, player);
        if (!found)
            return cm::unexpected(found.error());
        if (player && !found->must_rename)
        {
            if (name_key(name) == name_key(found->name))
                return found->name; // asked again, its answer lost
            return refuse(Why::not_asked);
        }
        auto const free = free_name(db, realm, name, rules, id);
        if (!free)
            return cm::unexpected(free.error());
        if (auto const done = db.exec("UPDATE character_name SET name_key = ? WHERE character_id = ?", free->key, id); !done)
            return refuse(done.error());
        if (auto const done = db.exec("UPDATE character_identity SET name = ?, name_key = ?, must_rename = 0 WHERE character_id = ?", free->name, free->key, id); !done)
            return refuse(done.error());
        if (free->name != found->name)
            if (auto const done = contact_renamed(db, news, realm, id, free->name)
                                    .and_then([&] { return group_member_renamed(db, news, id, free->name); })
                                    .and_then([&] { return guild_member_renamed(db, news, id, free->name); });
                !done)
                return refuse(done.error());
        return free->name;
    });
}

cm::expected<bool, Refusal> ask_for_a_name(store::Database& db, std::int64_t realm, std::int64_t id)
{
    auto const asked = db.exec("UPDATE character_identity SET must_rename = 1 WHERE character_id = ? AND realm_id = ? AND deleted_at IS "
                               "NULL AND must_rename = 0",
        id, realm);
    if (!asked)
        return refuse(asked.error());
    if (*asked != 0)
        return true;
    auto const found = find_character(db, realm, id);
    if (!found)
        return cm::unexpected(found.error());
    if (found->deleted_at)
        return refuse(Why::not_found);
    return false;
}

cm::expected<void, Refusal> delete_character(
    store::Database& db, News& news, std::int64_t realm, std::int64_t id, std::int64_t now, std::optional<std::int64_t> player)
{
    return unit(db, [&]() -> cm::expected<void, Refusal> {
        if (auto const found = find_character(db, realm, id); player && found && found->deleted_at && found->account == *player)
            return {}; // likewise
        if (auto const found = free_to_change(db, realm, id, player); !found)
            return cm::unexpected(found.error());
        auto const marked = db.exec("UPDATE character_identity SET deleted_at = ? WHERE character_id = ? AND realm_id = ? AND "
                                    "deleted_at IS NULL",
            now, id, realm);
        if (!marked)
            return refuse(marked.error());
        if (*marked == 0)
            return refuse(Why::not_found);
        if (auto const done = db.exec("DELETE FROM character_name WHERE character_id = ?", id); !done)
            return refuse(done.error());
        if (auto const done = contact_deleted(db, news, realm, id)
                                  .and_then([&] { return group_member_deleted(db, news, id); })
                                  .and_then([&] { return guild_member_deleted(db, news, id, now); })
                                  .and_then([&] { return calendar_deleted(db, id); });
            !done)
            return refuse(done.error());
        return {};
    });
}

cm::expected<Character, Refusal> restore_character(store::Database& db, std::int64_t realm, std::int64_t id,
    CreationRules const& rules, std::optional<std::string_view> name)
{
    return unit(db, [&]() -> cm::expected<Character, Refusal> {
        auto const found = find_character(db, realm, id);
        if (!found)
            return cm::unexpected(found.error());
        if (!found->deleted_at)
            return refuse(Why::not_deleted);
        auto const free = free_name(db, realm, name.value_or(found->name), rules.naming);
        if (!free)
            return cm::unexpected(free.error());
        if (auto const room = room_for_one(db, realm, found->account, rules.per_realm); !room)
            return cm::unexpected(room.error());
        if (auto const done =
                db.exec("UPDATE character_identity SET deleted_at = NULL, name = ?, name_key = ? WHERE character_id = ?", free->name, free->key, id);
            !done)
            return refuse(done.error());
        if (auto const done =
                db.exec("INSERT INTO character_name (realm_id, name_key, character_id) VALUES (?, ?, ?)", realm, free->key, id);
            !done)
            return refuse(done.error());
        return find_character(db, realm, id);
    });
}

cm::expected<bool, Refusal> reserve_name(store::Database& db, std::int64_t realm, std::string_view name, std::int64_t now)
{
    auto const checked = check_name(name, {.min_length = 1});
    if (checked.problem != link::msg::NameProblem::none)
        return cm::unexpected(Refusal{.why = Why::name_invalid, .problem = checked.problem, .error = {}});
    return unit(db, [&]() -> cm::expected<bool, Refusal> {
        auto const there = db.scalar_int64("SELECT 1 FROM reserved_name WHERE realm_id = ? AND name_key = ?", realm, checked.key);
        if (!there)
            return refuse(there.error());
        if (there->has_value())
            return false;
        if (auto const done =
                db.exec("INSERT INTO reserved_name (realm_id, name_key, added_at) VALUES (?, ?, ?)", realm, checked.key, now);
            !done)
            return refuse(done.error());
        return true;
    });
}

cm::expected<std::vector<std::string>, store::Error> reserved_names(store::Database& db, std::int64_t realm)
{
    std::vector<std::string> out;
    auto const done = store::each_row(db.query("SELECT name_key FROM reserved_name WHERE realm_id = ? ORDER BY name_key", realm),
        [&](store::Statement const& row) { out.push_back(row.text(0)); });
    if (!done)
        return cm::unexpected(done.error());
    return out;
}

cm::expected<bool, store::Error> release_name(store::Database& db, std::int64_t realm, std::string_view name)
{
    return db.exec("DELETE FROM reserved_name WHERE realm_id = ? AND name_key = ?", realm, name_key(name)).transform([](int rows) {
        return rows != 0;
    });
}

} // namespace cm::vault
