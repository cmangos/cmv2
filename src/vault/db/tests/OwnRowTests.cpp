// SPDX-License-Identifier: MIT
// All that a map writes of a character is read as it was written, column by column: in every version of the game, at the bounds of each
// column, by what changed or as a whole; and what cannot be is refused, nothing of it kept.
#include "Own.h"
#include "Played.h"

#include <cm/link/msg/gen/RowVectors.h>
#include <cm/store/Migrations.h>

#include <limits>
#include <random>
#include <type_traits>

using namespace cm;
using namespace cm::vault;
using namespace cm::vault::test;
namespace msg = link::msg;
namespace gen = link::msg::gen;
namespace vectors = link::msg::gen::vectors;

namespace
{

struct Own : Play
{
    Epoch m = taken(maria);
    Seq last = 0;

    void applied(msg::WriteEntry const& write)
    {
        auto const answer = one(write);
        BOOST_REQUIRE_MESSAGE((answer.verdict == Verdict::applied), answer.why);
    }
    void put(gen::CharacterRows const& rows)
    {
        msg::WriteEntry out{maria, m, ++last, {}};
        out.difference.full_state = true;
        out.difference.state = rows;
        applied(out);
    }
    void put(gen::CharacterChanges const& changes)
    {
        msg::WriteEntry out{maria, m, ++last, {}};
        out.difference.changes = changes;
        applied(out);
    }
    gen::CharacterRows there() { return loaded(maria, m).image.rows; }
    // Which table differs, for a failure.
    void same(gen::CharacterRows const& read, gen::CharacterRows const& written)
    {
#define CM_VAULT_TEST_SAME(table) BOOST_TEST((read.table == written.table), #table " is not as it was written");
        CM_VAULT_OWN_ROWS(CM_VAULT_TEST_SAME)
#undef CM_VAULT_TEST_SAME
        BOOST_TEST((read == written));
    }
    // Refused, for this; then played again.
    void refused(gen::CharacterChanges const& changes, std::string_view because = "constraint")
    {
        auto const before = there();
        msg::WriteEntry out{maria, m, last + 1, {}};
        out.difference.changes = changes;
        out.difference.changes.character_progress = {gen::OneOp::put, {.level = 77, .money = 123'456, .health = 1}};
        auto const answer = one(out);
        BOOST_TEST((answer.verdict == Verdict::invalid));
        BOOST_TEST(answer.why.contains(because), answer.why);
        BOOST_REQUIRE(put_back(*db, 3, maria).has_value());
        BOOST_REQUIRE(db->exec("UPDATE character_lease SET process_id = ? WHERE character_id = ?", to_db(here.process), maria).has_value());
        same(there(), before);
    }
};

// The least or the most that a column may hold.
template <class T>
void to_bound(gen::WireColumn const& column, bool most, T& value)
{
    if constexpr (gen::wire::is_optional<T>)
        to_bound(column, most, value.emplace());
    else if constexpr (std::is_same_v<T, double>)
        value = most ? std::numeric_limits<double>::max() : -std::numeric_limits<double>::min();
    else if constexpr (std::is_same_v<T, std::string>)
    {
        for (std::uint32_t i = 0; most && i < column.max_length; ++i)
            value += "\xF0\x9F\x90\x89"; // four bytes, one character
    }
    else if constexpr (std::is_same_v<T, std::vector<std::uint8_t>>)
        value.assign(most ? column.max_length : 0, 0xFF);
    else if constexpr (std::is_same_v<T, std::uint64_t>)
        value = most ? std::numeric_limits<std::uint64_t>::max() : 0;
    else
        value = static_cast<T>(most ? column.max : column.min);
}

template <class Row>
Row at_bounds(gen::RowDomain const& domain, bool most)
{
    Row out;
    out.visit([&](std::uint16_t column, auto& value) { to_bound(domain.columns[column], most, value); });
    return out;
}

gen::CharacterRows all_at_bounds(bool most)
{
    gen::CharacterRows out;
    auto const fill = [&]<class T>(gen::RowDomain const& domain, T& table) {
        if constexpr (gen::wire::is_optional<T>)
            table = at_bounds<typename T::value_type>(domain, most);
        else
            table = {at_bounds<typename T::value_type>(domain, most)};
    };
#define CM_VAULT_TEST_FILL(table) fill(gen::table##_domain, out.table);
    CM_VAULT_OWN_ROWS(CM_VAULT_TEST_FILL)
#undef CM_VAULT_TEST_FILL
    out.character_skill_forgotten.clear(); // of 1.12.1 alone
    out.character_equipment_set_item.front().set_index = out.character_equipment_set.front().set_index;
    return out;
}

// Something of each table, with those that every character has.
gen::CharacterRows grown(std::uint32_t character, std::int64_t n, link::Expansion version = link::Expansion::wotlk)
{
    gen::CharacterRows out;
    out.character_place = vectors::character_place_row();
    out.character_progress = vectors::character_progress_row();
    grow(out, character, n, version);
    return out;
}

} // namespace

BOOST_FIXTURE_TEST_SUITE(own_rows, Own)

BOOST_AUTO_TEST_CASE(every_table_of_every_version)
{
    for (auto const expansion : {link::Expansion::classic, link::Expansion::tbc, link::Expansion::wotlk})
        BOOST_TEST_CONTEXT("expansion " << static_cast<int>(expansion))
        {
            std::int64_t const realm = static_cast<std::int64_t>(expansion) + 1;
            auto const who = guid(make("Vera", realm));
            MapOf const map{.process = 5, .realm = realm, .expansion = expansion};
            auto const epoch = taken(who, map);
            auto written = only_own(vectors::sample_rows(expansion));
            written.character_corpse->corpse_id += realm; // two do not have the same
            // By what changed, from nothing.
            msg::WriteEntry write{who, epoch, 1, {}};
            write.difference.changes = msg::rows::difference({}, written);
            auto answer = one(write, map);
            BOOST_REQUIRE_MESSAGE((answer.verdict == Verdict::applied), answer.why);
            same(loaded(who, epoch, map).image.rows, written);
            // As a whole: nothing but what every character has, then all again.
            for (bool const full : {false, true})
            {
                auto rows = written;
                if (!full)
                {
                    rows = {};
                    rows.character_place = written.character_place;
                    rows.character_progress = written.character_progress;
                    rows.character_sheet.emplace();
                }
                write = {who, epoch, full ? 3U : 2U, {}};
                write.difference.full_state = true;
                write.difference.state = rows;
                answer = one(write, map);
                BOOST_REQUIRE_MESSAGE((answer.verdict == Verdict::applied), answer.why);
                same(loaded(who, epoch, map).image.rows, rows);
            }
            BOOST_TEST(link::encode(loaded(who, epoch, map)).has_value());
            open(); // from the disk
            same(loaded(who, epoch, map).image.rows, written);
        }
}

BOOST_AUTO_TEST_CASE(the_bounds_of_each_column)
{
    for (bool const most : {false, true})
        BOOST_TEST_CONTEXT(most)
        {
            auto const rows = all_at_bounds(most);
            BOOST_REQUIRE(link::encode(rows).has_value()); // they can travel
            put(rows);
            same(there(), rows);
        }
}

BOOST_AUTO_TEST_CASE(what_changed_or_the_whole_it_is_the_same)
{
    std::mt19937 random{1};
    auto now_there = grown(maria, 1);
    put(now_there);
    same(there(), now_there);
    for (int i = 0; i < 60; ++i)
        BOOST_TEST_CONTEXT("write " << i)
        {
            auto next = grown(maria, 1 + static_cast<std::int64_t>(random() % 1000));
            if (i % 7 == 0) // almost nothing left
            {
                next = {};
                next.character_place = now_there.character_place;
                next.character_progress = now_there.character_progress;
                next.character_sheet = now_there.character_sheet;
                next.character_bits.emplace(); // once there are some, none is an empty field
            }
            if (i % 5 == 0)
                put(next);
            else
                put(msg::rows::difference(now_there, next));
            now_there = next;
            same(there(), now_there);
        }
    BOOST_TEST((loaded(bob, taken(bob)).image.rows.character_spell.empty())); // nothing of it is his
}

BOOST_AUTO_TEST_CASE(one_thing_changes_and_the_rest_stays)
{
    auto rows = grown(maria, 100);
    put(rows);
    BOOST_REQUIRE(db->exec("UPDATE character_progress SET logout_at = 55 WHERE character_id = ?", maria).has_value());

    gen::CharacterChanges changes;
    changes.character_bits.explored_areas = std::vector<std::uint8_t>{1, 2};
    rows.character_bits->explored_areas = {1, 2};
    put(changes);
    same(there(), rows);
    changes = {};
    changes.character_bits.known_titles = std::vector<std::uint8_t>{};
    rows.character_bits->known_titles.clear();
    changes.character_sheet = {gen::OneOp::put, *rows.character_sheet};
    changes.character_sheet.row.outfit_given = false;
    rows.character_sheet->outfit_given = false;
    changes.character_corpse.op = gen::OneOp::deleted;
    rows.character_corpse.reset();
    changes.character_spell.deleted = {rows.character_spell.front().key()};
    rows.character_spell.erase(rows.character_spell.begin());
    changes.character_action.deleted = {{.spec = 1, .button = 0}};
    std::erase_if(rows.character_action, [](auto const& row) { return row.spec == 1 && row.button == 0; });
    put(changes);
    same(there(), rows);
    // The effects of one aura; then the auras, which take theirs with them.
    changes = {};
    changes.character_aura_effect.replaced = {{.aura_index = 0}};
    changes.character_aura_effect.rows = {{.aura_index = 0, .effect_index = 1, .base_points = 5, .periodic_time_ms = 0}, {.aura_index = 0, .effect_index = 2}};
    std::erase_if(rows.character_aura_effect, [](auto const& row) { return row.aura_index == 0; });
    rows.character_aura_effect.insert(rows.character_aura_effect.begin(), changes.character_aura_effect.rows.begin(), changes.character_aura_effect.rows.end());
    put(changes);
    same(there(), rows);
    changes = {};
    changes.character_aura.replaced = true;
    changes.character_aura.rows = {rows.character_aura.front()};
    rows.character_aura.resize(1);
    rows.character_aura_effect.clear();
    put(changes);
    same(there(), rows);

    BOOST_TEST(db->scalar_int64("SELECT logout_at FROM character_progress WHERE character_id = ?", maria)->value_or(0) == 55);
}

BOOST_AUTO_TEST_CASE(a_first_bit_field_alone)
{
    gen::CharacterChanges changes;
    changes.character_bits.known_titles = std::vector<std::uint8_t>{8};
    put(changes);
    auto const read = there().character_bits;
    BOOST_REQUIRE(read.has_value());
    BOOST_TEST(read->explored_areas.empty());
    BOOST_TEST((read->known_titles == std::vector<std::uint8_t>{8}));
}

BOOST_AUTO_TEST_CASE(what_cannot_be_is_refused)
{
    put(grown(maria, 2));
    auto const b = taken(bob);
    auto his = msg::WriteEntry{bob, b, 1, {}};
    his.difference.full_state = true;
    his.difference.state = grown(bob, 2);
    applied(his);

    // The effects of an aura that is not there.
    gen::CharacterChanges changes;
    changes.character_aura_effect.replaced = {{.aura_index = 90}};
    changes.character_aura_effect.rows = {{.aura_index = 90}};
    refused(changes);
    // The number of the corpse, or of the set, of another: his stays his.
    changes = {};
    changes.character_corpse = {gen::OneOp::put, *his.difference.state.character_corpse};
    refused(changes);
    gen::CharacterChanges none;
    none.character_corpse.op = gen::OneOp::deleted;
    put(none);
    refused(changes); // nor when she has none: MySQL would write hers over his
    changes = {};
    changes.character_equipment_set.replaced = true;
    changes.character_equipment_set.rows = {his.difference.state.character_equipment_set.front()};
    refused(changes);
    same(loaded(bob, b).image.rows, his.difference.state);
    // Every character has one.
    changes = {};
    changes.character_sheet.op = gen::OneOp::deleted;
    refused(changes, "character_sheet: missing");
    // A home that is nowhere: the link does not let it through, nor does the table.
    changes = {};
    changes.character_sheet.op = gen::OneOp::put;
    changes.character_sheet.row.home_map_id = 1;
    refused(changes);
    // What the store has no table for yet.
    changes = {};
    changes.character_quest.put = {vectors::character_quest_row()};
    refused(changes, "character_quest: the store has no table for it yet");
}

// Deleted, it can be given back: with all that it had.
BOOST_AUTO_TEST_CASE(deleted_and_given_back)
{
    auto const rows = grown(maria, 100);
    msg::WriteEntry last_one{maria, m, 1, {}};
    last_one.difference.full_state = true;
    last_one.difference.release = true;
    last_one.difference.state = rows;
    applied(last_one);
    BOOST_REQUIRE(delete_character(*db, news, 3, maria, now).has_value());
    BOOST_REQUIRE(restore_character(*db, 3, maria, rules).has_value());
    m = taken(maria);
    same(there(), rows);
}

// A character of before: its base becomes the one of today and nothing of it is lost. It has no sheet until its map gives it one.
BOOST_AUTO_TEST_CASE(those_of_before_have_none)
{
    cm::test::TempDir older{"cm_vault_db"};
    std::unique_ptr<cm::test::ServerDatabase> other;
    store::Place where = older / "store.db";
    if (server)
    {
        other = std::make_unique<cm::test::ServerDatabase>(engine());
        where = other->options();
    }
    {
        auto before = schema();
        before.migrations.resize(9);
        auto on = server ? store::Database::connect(other->options()) : store::Database::open(older / "store.db");
        BOOST_REQUIRE(on.has_value());
        BOOST_REQUIRE(store::migrate(*on, before, {.binary_version = "older", .now = now, .backup = false}).has_value());
        BOOST_REQUIRE(put_realm(*on, {3, link::Expansion::wotlk, {}}).value_or(false));
        BOOST_REQUIRE(create_character(*on, wanted("Old"), rules, now).has_value());
    }
    auto opened = open_database(where, "test", now);
    BOOST_REQUIRE_MESSAGE(opened, (opened ? std::string{} : store::describe(opened.error())));
    BOOST_TEST(opened->migration.from == 9U);
    db = std::make_unique<store::Database>(std::move(opened->db));
    maria = guid(find_character(*db, 3, "Old").value());
    m = taken(maria);
    auto rows = there();
    BOOST_TEST(!rows.character_sheet.has_value());
    BOOST_TEST(rows.character_progress->money == 5'000'000'000);
    BOOST_TEST(rows.character_place->map_id == 571);
    BOOST_TEST(link::encode(loaded(maria, m)).has_value()); // it goes to its map so
    auto next = rows;
    next.character_sheet.emplace();
    put(msg::rows::difference(rows, next));
    same(there(), next);
    BOOST_TEST(!there().character_sheet->outfit_given);
    BOOST_TEST(!there().character_sheet->spells_given);
}

BOOST_AUTO_TEST_SUITE_END()
