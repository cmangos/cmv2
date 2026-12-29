// SPDX-License-Identifier: MIT
// The characters of the realms: created, listed, renamed, deleted, given back. Each write is one unit: all of it, or nothing.
//
// A name changes, and a character is deleted, in one transaction that first looks who holds it (Leases.h); it is given to a map in
// another, which looks at both. The writer runs them one after the other: whichever comes first is done, on the disk or undone,
// before the other begins. There is no lock to leave behind, and never a moment when a map has a character whose name changes.
//
// A character belongs to its realm for good: every function takes both, and one of another realm is not found. What the game's
// data decide (which race may be of which class, where one begins) is given by the caller.
#pragma once

#include "vault/db/Names.h"
#include "vault/db/News.h"

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>
#include <cm/link/msg/StoreName.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::vault
{

struct Point
{
    std::int64_t map = 0;
    double x = 0;
    double y = 0;
    double z = 0;
    double orientation = 0;

    [[nodiscard]] bool operator==(Point const&) const = default;
};

struct Place
{
    Point at;
    std::int64_t zone = 0;
    std::optional<std::int64_t> instance;
    std::optional<Point> comes_back; // where, if its map falls; nothing: where it is
};

struct Looks
{
    std::uint8_t race = 0;
    std::uint8_t class_id = 0;
    std::uint8_t gender = 0; // 0 male, 1 female
    std::uint8_t skin = 0;
    std::uint8_t face = 0;
    std::uint8_t hair_style = 0;
    std::uint8_t hair_color = 0;
    std::uint8_t facial_style = 0;

    [[nodiscard]] bool operator==(Looks const&) const = default;
};

struct Character
{
    std::int64_t id = 0;
    std::int64_t realm = 0;
    std::int64_t account = 0;
    std::string name;
    Looks looks;
    Place place;
    std::int64_t level = 1;
    std::int64_t xp = 0;
    std::int64_t money = 0;
    std::int64_t health = 1;
    std::int64_t played = 0; // seconds
    std::int64_t created_at = 0;
    std::optional<std::int64_t> deleted_at;
    bool must_rename = false; // not in the world until its player has given it another name
    std::uint64_t held_by = 0; // the map it is in the world of; 0: none
    std::optional<std::string> set_aside; // why nobody can play it (Leases.h)
};

// Why something was not done.
struct Refusal
{
    enum class Why : std::uint8_t
    {
        database, // see `error`
        no_such_realm,
        not_found,
        name_invalid, // see `problem`
        name_taken,
        name_reserved,
        too_many, // characters of this account on this realm
        not_deleted,
        in_play,   // a map holds it
        not_owner, // it is of another account
        not_asked, // its player may give it another name when it was asked to only
        not_aside, // nothing to put back
    };

    Why why = Why::database;
    link::msg::NameProblem problem = link::msg::NameProblem::none;
    store::Error error{};
};

struct CreationRules
{
    link::msg::NamingRules naming;
    std::int64_t per_realm = 10; // characters of an account on a realm: what the clients can show
};

struct RealmRow
{
    std::int64_t realm = 0;
    link::Expansion expansion = link::Expansion::wotlk;
    std::string place; // empty: its data are in this database

    [[nodiscard]] bool operator==(RealmRow const&) const = default;
};

[[nodiscard]] cm::expected<std::vector<RealmRow>, store::Error> realm_rows(store::Database& db);
// Writes the row of a realm. False, and nothing written, when it would change one whose characters are here.
[[nodiscard]] cm::expected<bool, store::Error> put_realm(store::Database& db, RealmRow const& row);
[[nodiscard]] cm::expected<bool, store::Error> has_characters(store::Database& db, std::int64_t realm);

// Creates one: `wanted` without its id and dates. The character as it was written.
[[nodiscard]] cm::expected<Character, Refusal> create_character(
    store::Database& db, Character wanted, CreationRules const& rules, std::int64_t now);
[[nodiscard]] cm::expected<Character, Refusal> find_character(store::Database& db, std::int64_t realm, std::int64_t id);
// By its name, in any case; a deleted one has none.
[[nodiscard]] cm::expected<Character, Refusal> find_character(store::Database& db, std::int64_t realm, std::string_view name);
// Its name; nothing: there is none of this number on this realm, or it is deleted.
[[nodiscard]] cm::expected<std::optional<std::string>, store::Error> name_of(store::Database& db, std::int64_t realm, std::int64_t character);
// Who these are, for those that show them: an answer for each, in the same order; `unknown` for one that is not of this realm, or that
// is deleted.
[[nodiscard]] cm::expected<link::msg::NameList, store::Error> names_of(
    store::Database& db, std::int64_t realm, std::span<std::uint32_t const> characters);
// Those of an account on a realm, the oldest first: the deleted ones, or the others.
[[nodiscard]] cm::expected<std::vector<Character>, store::Error> characters_of(
    store::Database& db, std::int64_t realm, std::int64_t account, bool deleted = false);
// Those of a realm whose name begins like this (all of them without), in the order of the names; of one account, when it is
// given. The deleted ones, or the others.
[[nodiscard]] cm::expected<std::vector<Character>, store::Error> search_characters(store::Database& db, std::int64_t realm,
    std::string_view begins, std::optional<std::int64_t> account, bool deleted, std::int64_t limit);
// How many each realm has for this account: (realm, number).
[[nodiscard]] cm::expected<std::vector<std::pair<std::int64_t, std::int64_t>>, store::Error> character_counts(
    store::Database& db, std::int64_t account);

// The accounts that have some on a realm: (account, number). Of one account only, when it is given: 0 then when it has none.
[[nodiscard]] cm::expected<std::vector<std::pair<std::int64_t, std::int64_t>>, store::Error> accounts_of(
    store::Database& db, std::int64_t realm, std::optional<std::int64_t> account = {});

// Its new name, as it was written. Not while a map holds it, as for a deletion: it has the name it was given with.
// `player`: the account that asks, from the list of its characters; nothing: an administrator. A player who asks again for what is
// done, his answer lost, is told that it is.
[[nodiscard]] cm::expected<std::string, Refusal> rename_character(store::Database& db, News& news, std::int64_t realm, std::int64_t id,
    std::string_view name, link::msg::NamingRules const& rules, std::optional<std::int64_t> player = {});
// From now on it does not enter the world until its player has given it another name; it keeps its own until then. In the world
// already, it stays there. False when it was so already.
[[nodiscard]] cm::expected<bool, Refusal> ask_for_a_name(store::Database& db, std::int64_t realm, std::int64_t id);
// Its name is free at once, and it is in nobody's list, in no group and in no guild any more (Guilds.h: who leads it then); the
// rest stays.
[[nodiscard]] cm::expected<void, Refusal> delete_character(store::Database& db, News& news, std::int64_t realm, std::int64_t id,
    std::int64_t now, std::optional<std::int64_t> player = {});
// Gives a deleted one back, under its name, or under `name` when that one was taken meanwhile.
[[nodiscard]] cm::expected<Character, Refusal> restore_character(store::Database& db, std::int64_t realm, std::int64_t id,
    CreationRules const& rules, std::optional<std::string_view> name = {});

// Names nobody takes from now on (those who have them keep them). False when it was so already.
[[nodiscard]] cm::expected<bool, Refusal> reserve_name(
    store::Database& db, std::int64_t realm, std::string_view name, std::int64_t now);
[[nodiscard]] cm::expected<std::vector<std::string>, store::Error> reserved_names(store::Database& db, std::int64_t realm);
[[nodiscard]] cm::expected<bool, store::Error> release_name(store::Database& db, std::int64_t realm, std::string_view name);

} // namespace cm::vault
