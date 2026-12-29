// SPDX-License-Identifier: MIT
// A character's rows on the wire (msg/gen/, generated from schema/character/ by tools/schemagen):
//   - the vectors of the generator, encoded there in Python: the C++ codec gives the same bytes, and refuses the
//     refused ones with the expected error;
//   - the registry by version (row_domains);
//   - an image and a difference of 1.12.1, 2.4.3 and 3.3.5a, and the messages that carry them (0x1007-0x1009,
//     0x1103-0x1104);
//   - what a version, a full state or a sparse container refuses.
// (These rows against the store's tables: src/vault/db/tests/SaveTests.cpp.)
#include <boost/test/unit_test.hpp>

#include <cm/bytes/Writer.h>
#include <cm/link/Codec.h>
#include <cm/link/Registry.h>
#include <cm/link/msg/StoreMap.h>
#include <cm/link/msg/gen/RowVectors.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

using namespace cm::link;
namespace gen = cm::link::msg::gen;
namespace vectors = cm::link::msg::gen::vectors;

namespace
{

constexpr std::array expansions{Expansion::classic, Expansion::tbc, Expansion::wotlk};

template <class T>
void every_prefix_is_truncated(T const& value)
{
    auto const bytes = encode(value);
    BOOST_REQUIRE(bytes.has_value());
    for (std::size_t size = 0; size < bytes->size(); ++size)
    {
        auto const decoded = decode<T>(std::span{*bytes}.first(size));
        BOOST_REQUIRE(!decoded.has_value());
        BOOST_TEST((decoded.error() == CodecError::truncated));
    }
    auto longer = *bytes;
    longer.push_back(0);
    auto const decoded = decode<T>(longer);
    BOOST_REQUIRE(!decoded.has_value());
    BOOST_TEST((decoded.error() == CodecError::trailing_bytes));
}

template <class T>
T round_trip(T const& value)
{
    auto const bytes = encode(value);
    BOOST_REQUIRE(bytes.has_value());
    auto const decoded = decode<T>(*bytes);
    BOOST_REQUIRE(decoded.has_value());
    BOOST_TEST((*decoded == value));
    auto const again = encode(*decoded);
    BOOST_REQUIRE(again.has_value());
    BOOST_TEST((*again == *bytes)); // canonical
    return *decoded;
}

template <class T>
CodecError encode_error(T const& value)
{
    auto const bytes = encode(value);
    BOOST_REQUIRE(!bytes.has_value());
    return bytes.error();
}

std::string_view domain_name(std::uint8_t id)
{
    auto const* domain = gen::find_row_domain(id);
    return domain != nullptr ? domain->name : std::string_view{"?"};
}

} // namespace

BOOST_AUTO_TEST_SUITE(rows)

BOOST_AUTO_TEST_CASE(the_vectors_of_the_generator_give_the_same_bytes)
{
    std::size_t rows = 0;
    std::size_t keys = 0;
    vectors::for_each_vector(
        [&rows]<class Row>(std::string_view name, Row const& row, std::span<const std::uint8_t> bytes) {
            BOOST_TEST_CONTEXT(name)
            {
                auto const encoded = encode(row);
                BOOST_REQUIRE(encoded.has_value());
                BOOST_TEST(std::ranges::equal(*encoded, bytes));
                auto const decoded = decode<Row>(bytes);
                BOOST_REQUIRE(decoded.has_value());
                BOOST_TEST((*decoded == row));
                BOOST_TEST(encoded_size(row) == bytes.size());
                every_prefix_is_truncated(row);
                ++rows;
            }
        },
        [&keys]<class Key>(std::string_view name, Key const& key, std::span<const std::uint8_t> bytes) {
            BOOST_TEST_CONTEXT(name)
            {
                auto const encoded = encode(key);
                BOOST_REQUIRE(encoded.has_value());
                BOOST_TEST(std::ranges::equal(*encoded, bytes));
                auto const decoded = decode<Key>(bytes);
                BOOST_REQUIRE(decoded.has_value());
                BOOST_TEST((*decoded == key));
                ++keys;
            }
        });
    BOOST_TEST(rows > gen::all_row_domains.size()); // every domain, and the nullable ones twice
    BOOST_TEST(keys > 0U);
}

BOOST_AUTO_TEST_CASE(the_refused_vectors_are_refused)
{
    BOOST_TEST(vectors::refused_vectors.size() > 100U);
    std::set<std::string_view> domains;
    for (auto const& vector : vectors::refused_vectors)
    {
        BOOST_TEST_CONTEXT(vector.domain << "." << vector.column << ": " << vector.why)
        {
            auto const error = vector.decode(vector.bytes);
            BOOST_REQUIRE(error.has_value());
            BOOST_TEST(to_string(*error) == to_string(vector.expected));
        }
        domains.insert(vector.domain);
    }
    // Every domain with a bound to break has its refused vectors (an i32 of any value has none: the prefixes cover it).
    for (auto const* domain : gen::all_row_domains)
    {
        bool const breakable = std::ranges::any_of(domain->columns, [](gen::WireColumn const& column) {
            using enum gen::WireType;
            auto const natural_min = column.type == i16 ? std::int64_t{-32768}
                                     : column.type == i32 ? std::int64_t{std::numeric_limits<std::int32_t>::min()}
                                     : column.type == i64 ? std::numeric_limits<std::int64_t>::min()
                                                          : std::int64_t{0};
            auto const natural_max = column.type == i16 ? std::int64_t{32767}
                                     : column.type == i32 ? std::int64_t{std::numeric_limits<std::int32_t>::max()}
                                     : column.type == i64 ? std::numeric_limits<std::int64_t>::max()
                                     : column.type == u8  ? std::int64_t{255}
                                     : column.type == u16 ? std::int64_t{65535}
                                     : column.type == u32 ? std::int64_t{0xFFFFFFFF}
                                                          : std::int64_t{0};
            bool const integer = column.type == i16 || column.type == i32 || column.type == i64 ||
                                 column.type == u8 || column.type == u16 || column.type == u32;
            return column.nullable || !column.values.empty() || (!integer && column.type != u64) ||
                   (integer && (column.min > natural_min || column.max < natural_max));
        });
        BOOST_TEST_CONTEXT(domain->name)
        {
            BOOST_TEST(domains.contains(domain->name) == breakable);
        }
    }
}

BOOST_AUTO_TEST_CASE(values_out_of_bounds_do_not_encode)
{
    auto progress = vectors::character_progress_row();
    progress.level = 0; // min 1
    BOOST_TEST((encode_error(progress) == CodecError::invalid_value));
    progress = vectors::character_progress_row();
    progress.money = -1;
    BOOST_TEST((encode_error(progress) == CodecError::invalid_value));
    auto place = vectors::character_place_row();
    place.pos_x = std::numeric_limits<double>::quiet_NaN();
    BOOST_TEST((encode_error(place) == CodecError::invalid_value));
    place = vectors::character_place_row();
    place.return_y.reset(); // where it comes back: all of it, or nothing
    BOOST_TEST((encode_error(place) == CodecError::invalid_value));

    auto pet = vectors::pet_row();
    pet.name = std::string(22, 'a'); // TEXT(21)
    BOOST_TEST((encode_error(pet) == CodecError::too_long));
    pet.name = std::string(21, 'a');
    round_trip(pet);
    pet.name = "\xC3\xA9\xC3\xA9\xC3\xA9"; // 3 characters, 6 bytes
    round_trip(pet);

    auto periodic = vectors::character_quest_periodic_row();
    periodic.period_kind = 4; // 1, 2 or 3
    BOOST_TEST((encode_error(periodic) == CodecError::invalid_value));

    auto bits = vectors::character_bits_row();
    bits.explored_areas = {1, 0}; // a trailing zero byte: not canonical
    BOOST_TEST((encode_error(bits) == CodecError::invalid_value));
    bits.explored_areas.assign(8193, 1); // BITS(8192)
    BOOST_TEST((encode_error(bits) == CodecError::too_long));
    bits.explored_areas.assign(8192, 1);
    round_trip(bits);
    bits.explored_areas.clear(); // no bit at all
    round_trip(bits);

    auto item = vectors::item_row();
    item.stack_count = 0; // min 1
    BOOST_TEST((encode_error(item) == CodecError::invalid_value));

    // A 3.3.5a phase mask is unsigned 32 bits: 0xFFFFFFFF is every phase.
    auto corpse = vectors::character_corpse_row();
    corpse.phase_mask = 0xFFFFFFFFU;
    round_trip(corpse);
    // A wire GUID keeps its 64 bits.
    auto aura = vectors::character_aura_row();
    aura.caster_guid = 0xF130000000001234ULL;
    BOOST_TEST(round_trip(aura).caster_guid == 0xF130000000001234ULL);
}

BOOST_AUTO_TEST_CASE(the_registry_by_version)
{
    std::uint8_t previous = 0;
    for (auto const* domain : gen::all_row_domains)
    {
        BOOST_TEST_CONTEXT(domain->name)
        {
            BOOST_TEST(domain->id > previous); // the order of application
            previous = domain->id;
            BOOST_TEST(gen::find_row_domain(domain->id) == domain);
            if (domain->parent != 0)
                BOOST_TEST(domain->parent < domain->id); // parents first
            BOOST_TEST(!domain->columns.empty());
            for (auto const index : domain->key)
                BOOST_TEST(index < domain->columns.size());
            BOOST_TEST(domain->max_rows > 0U);
            BOOST_TEST(domain->max_rows <= 0xFFFFU);
            BOOST_TEST(domain->versions != 0);
        }
    }
    for (auto const* domain : gen::all_row_domains)
        BOOST_TEST(domain->required == (domain == &gen::character_place_domain || domain == &gen::character_progress_domain ||
                                          domain == &gen::character_sheet_domain));

    auto const has = [](Expansion expansion, std::string_view name) {
        return std::ranges::any_of(gen::row_domains(expansion),
                                   [name](gen::RowDomain const* domain) { return domain->name == name; });
    };
    for (auto const expansion : expansions)
    {
        BOOST_TEST(has(expansion, "character_place"));
        BOOST_TEST(has(expansion, "character_progress"));
        BOOST_TEST(has(expansion, "item"));
        BOOST_TEST(has(expansion, "character_spell"));
        for (auto const* domain : gen::row_domains(expansion))
            BOOST_TEST((domain->versions & gen::version_bit(expansion)) != 0);
    }
    BOOST_TEST(has(Expansion::wotlk, "character_achievement"));
    BOOST_TEST(!has(Expansion::tbc, "character_achievement"));
    BOOST_TEST(has(Expansion::classic, "character_honor_kill"));
    BOOST_TEST(!has(Expansion::tbc, "character_honor_kill"));
    BOOST_TEST(has(Expansion::tbc, "pet_declined_name"));
    BOOST_TEST(!has(Expansion::classic, "pet_declined_name"));

    // The operations, as the description says them.
    auto const op_of = [](std::string_view name) {
        for (auto const* domain : gen::all_row_domains)
            if (domain->name == name)
                return domain->op;
        BOOST_FAIL("no domain " << name);
        return gen::RowOp::one;
    };
    BOOST_TEST((op_of("character_spell") == gen::RowOp::rows));
    BOOST_TEST((op_of("character_aura") == gen::RowOp::set));
    BOOST_TEST((op_of("character_aura_effect") == gen::RowOp::child_set));
    BOOST_TEST((op_of("character_bits") == gen::RowOp::bits));
    BOOST_TEST((op_of("character_corpse") == gen::RowOp::one));
    BOOST_TEST((op_of("item") == gen::RowOp::items));
    BOOST_TEST((gen::item_domain.where == gen::RowScope::holder));
    BOOST_TEST((gen::character_spell_domain.where == gen::RowScope::character));
}

BOOST_AUTO_TEST_CASE(a_row_is_written_and_read_column_by_column)
{
    // What the store does with a row: bind each wire column to its table's column (const visit), and fill a row from
    // what it reads (visit): the same order as the descriptor.
    auto const original = vectors::item_row();
    gen::ItemRow copy;
    std::size_t visited = 0;
    original.visit([&copy, &visited](std::uint16_t index, auto const& value) {
        BOOST_TEST(gen::item_domain.columns[index].name.size() > 0U);
        BOOST_TEST(index == visited);
        ++visited;
        copy.visit([index, &value](std::uint16_t target, auto& slot) {
            if constexpr (std::is_same_v<std::remove_cvref_t<decltype(slot)>, std::remove_cvref_t<decltype(value)>>)
                if (target == index)
                    slot = value;
        });
    });
    BOOST_TEST(visited == gen::item_domain.columns.size());
    BOOST_TEST((copy == original));
}

BOOST_AUTO_TEST_CASE(an_image_and_a_difference_of_each_version)
{
    for (auto const expansion : expansions)
    {
        BOOST_TEST_CONTEXT("expansion " << static_cast<int>(expansion))
        {
            // The image: every domain of the version, a pending order (a script), as LoadCharacter answers.
            msg::CharacterImageReply reply;
            reply.result = msg::LoadResult::ok;
            reply.image.identity.guid = 42;
            reply.image.identity.name = "Maria";
            reply.image.rows = vectors::sample_rows(expansion);
            reply.image.orders = {{7, "teleport to Shattrath", {0x01, 0x02, 0x03}}};
            reply.image.epoch = 3;
            BOOST_TEST(!msg::check(reply.image, expansion));
            auto const image = round_trip(reply);
            BOOST_TEST(!msg::check(image.image, expansion));
            BOOST_TEST_MESSAGE("image " << encoded_size(reply) << " bytes for " << gen::row_domains(expansion).size()
                                        << " domains");

            // A difference using every operation of the version's domains.
            msg::CharacterWrite write{42, 3, 1, {}};
            write.difference.changes = vectors::sample_changes(expansion);
            write.difference.orders_done = {7};
            BOOST_TEST(!msg::check(write.difference, expansion));
            round_trip(write);

            // A full state (the answer to a conversion), and the final write of a handover.
            msg::CharacterWrite full{42, 3, 2, {}};
            full.difference.full_state = true;
            full.difference.converted = true;
            full.difference.logout = true;
            full.difference.state = vectors::sample_rows(expansion);
            BOOST_TEST(!msg::check(full.difference, expansion));
            round_trip(full);
            msg::Handover handover{42, 3, 3, 0x0102030405060708ULL, write.difference};
            round_trip(handover);

            // A trade between two characters of the map: the item goes from one to the other.
            msg::WriteEntry from{42, 3, 4, {}};
            msg::WriteEntry to{43, 9, 12, {}};
            to.difference.changes.item.put = {vectors::item_row(gen::version_bit(expansion))};
            msg::CharacterWrites trade{{from, to}, {{25, 2}}};
            for (auto const& entry : trade.writes)
                BOOST_TEST(!msg::check(entry.difference, expansion));
            round_trip(trade);

            // An empty difference is one byte per container.
            BOOST_TEST(encoded_size(msg::Difference{}) == 5U + 1U + 1U + 2U);
            every_prefix_is_truncated(write);
        }
    }
}

// An order is a script in the game side's format: 1 to 4 096 bytes the centre never reads, and a
// description of at most 255 characters.
BOOST_AUTO_TEST_CASE(an_order_is_a_bounded_script)
{
    msg::PendingOrder order{9, "teleport Maria to Shattrath", std::vector<std::uint8_t>(msg::max_order_script, 0xAB)};
    BOOST_TEST((round_trip(order) == order));
    order.script.push_back(1);
    BOOST_TEST((encode_error(order) == CodecError::too_long));
    order.script.clear(); // nothing to run
    BOOST_TEST((encode_error(order) == CodecError::invalid_value));
    order.script = {1};
    order.description = std::string(msg::max_order_description + 1, 'a');
    BOOST_TEST((encode_error(order) == CodecError::too_long));
    order.description = std::string(msg::max_order_description / 2, 'a') + "\xC3\xA9"; // characters, not bytes
    round_trip(order);

    msg::OrderCreate create{1, 42, "", {7}};
    round_trip(create);
    create.script.clear();
    BOOST_TEST((encode_error(create) == CodecError::invalid_value));
}

BOOST_AUTO_TEST_CASE(a_version_refuses_what_it_does_not_have)
{
    auto const fault = [](gen::RowProblem problem) { return problem.fault; };

    // A 3.3.5a domain in a 2.4.3 image.
    auto rows = vectors::sample_rows(Expansion::tbc);
    BOOST_TEST(!gen::check(rows, Expansion::tbc));
    rows.character_achievement = {vectors::character_achievement_row()};
    auto problem = gen::check(rows, Expansion::tbc);
    BOOST_TEST((fault(problem) == gen::RowFault::domain_not_in_version));
    BOOST_TEST(domain_name(problem.domain) == "character_achievement");

    // A 3.3.5a column (an item's played time) in a 1.12.1 image; NULL is fine.
    rows = vectors::sample_rows(Expansion::classic);
    rows.item.front().played_time_s = 60;
    problem = gen::check(rows, Expansion::classic);
    BOOST_TEST((fault(problem) == gen::RowFault::column_not_in_version));
    BOOST_TEST(domain_name(problem.domain) == "item");
    BOOST_TEST(gen::item_domain.columns[static_cast<std::size_t>(problem.column)].name == "played_time_s");
    rows.item.front().played_time_s.reset();
    BOOST_TEST(!gen::check(rows, Expansion::classic));
    // A column that is not nullable holds its default (a corpse is in phase 1 before 3.3.5a).
    auto corpse = *rows.character_corpse;
    corpse.phase_mask = 2;
    rows.character_corpse = corpse;
    BOOST_TEST((fault(gen::check(rows, Expansion::classic)) == gen::RowFault::column_not_in_version));

    // A row that every character has, missing; a key twice; a child without its parent.
    rows = vectors::sample_rows(Expansion::wotlk);
    rows.character_place.reset();
    problem = gen::check(rows, Expansion::wotlk);
    BOOST_TEST((fault(problem) == gen::RowFault::required_missing));
    BOOST_TEST(domain_name(problem.domain) == "character_place");
    BOOST_TEST(!gen::check(rows, Expansion::wotlk, false)); // an ItemRows-like part may go without it
    rows = vectors::sample_rows(Expansion::wotlk);
    rows.character_spell.push_back(rows.character_spell.front());
    BOOST_TEST((fault(gen::check(rows, Expansion::wotlk)) == gen::RowFault::key_twice));
    rows = vectors::sample_rows(Expansion::wotlk);
    rows.item_enchantment.front().item_id += 1;
    problem = gen::check(rows, Expansion::wotlk);
    BOOST_TEST((fault(problem) == gen::RowFault::orphan));
    BOOST_TEST(domain_name(problem.domain) == "item_enchantment");

    // Differences: a row that every character has, deleted; a key put and deleted; a child row of a parent not replaced.
    auto changes = vectors::sample_changes(Expansion::wotlk);
    changes.character_progress = {gen::OneOp::deleted, {}};
    BOOST_TEST((fault(gen::check(changes, Expansion::wotlk)) == gen::RowFault::required_missing));
    changes = vectors::sample_changes(Expansion::wotlk);
    changes.character_spell.deleted = {changes.character_spell.put.front().key()};
    BOOST_TEST((fault(gen::check(changes, Expansion::wotlk)) == gen::RowFault::put_and_deleted));
    changes = vectors::sample_changes(Expansion::wotlk);
    changes.character_quest_objective.replaced.clear();
    BOOST_TEST((fault(gen::check(changes, Expansion::wotlk)) == gen::RowFault::orphan));
    changes = vectors::sample_changes(Expansion::wotlk);
    changes.item.deleted = {changes.item.deleted.front(), changes.item.deleted.front()};
    BOOST_TEST((fault(gen::check(changes, Expansion::wotlk)) == gen::RowFault::key_twice));

    // A write: a full state with changes, a difference with a state, converted without a full state.
    msg::Difference write;
    write.full_state = true;
    write.state = vectors::sample_rows(Expansion::tbc);
    BOOST_TEST(!msg::check(write, Expansion::tbc));
    write.changes.character_spell.put = {vectors::character_spell_row()};
    BOOST_TEST((fault(msg::check(write, Expansion::tbc)) == gen::RowFault::state_and_changes));
    write = {};
    write.state.character_spell = {vectors::character_spell_row()};
    BOOST_TEST((fault(msg::check(write, Expansion::tbc)) == gen::RowFault::state_and_changes));
    write = {};
    write.converted = true;
    BOOST_TEST((fault(msg::check(write, Expansion::tbc)) == gen::RowFault::converted_without_state));
    write = {};
    write.full_state = true; // a full state of nothing
    BOOST_TEST((fault(msg::check(write, Expansion::tbc)) == gen::RowFault::required_missing));
}

BOOST_AUTO_TEST_CASE(a_sparse_container_has_one_form)
{
    // Two domains: the place (id 1) and the spells.
    gen::CharacterRows rows;
    rows.character_place = vectors::character_place_row();
    rows.character_spell = {vectors::character_spell_row()};
    auto const bytes = *encode(rows);
    BOOST_TEST(bytes[0] == 2U); // two domains
    BOOST_TEST(bytes[1] == gen::domain::character_place);
    BOOST_TEST(decode<gen::CharacterRows>(bytes).has_value());

    auto const place = *encode(*rows.character_place);
    auto const spells = *encode(rows.character_spell.front());
    auto const build = [&](std::uint8_t count, std::uint8_t first, std::uint8_t second, std::uint16_t spell_count) {
        cm::bytes::Writer w;
        w.u8(count);
        w.u8(first);
        w.bytes(first == gen::domain::character_place ? place : spells);
        if (count > 1)
        {
            w.u8(second);
            w.u16(spell_count);
            for (std::uint16_t i = 0; i < spell_count; ++i)
                w.bytes(spells);
        }
        return std::move(w).take();
    };
    BOOST_TEST(decode<gen::CharacterRows>(build(2, gen::domain::character_place, gen::domain::character_spell, 1))
                   .has_value());
    // The same domain twice, or out of order.
    auto refused = decode<gen::CharacterRows>(build(2, gen::domain::character_place, gen::domain::character_place, 1));
    BOOST_TEST((!refused && refused.error() == CodecError::invalid_value));
    // An empty domain is left out, never sent.
    refused = decode<gen::CharacterRows>(build(2, gen::domain::character_place, gen::domain::character_spell, 0));
    BOOST_TEST((!refused && refused.error() == CodecError::invalid_value));
    // An id that is no domain, and more domains than there are.
    refused = decode<gen::CharacterRows>(build(2, gen::domain::character_place, 250, 1));
    BOOST_TEST((!refused && refused.error() == CodecError::invalid_value));
    refused = decode<gen::CharacterRows>(build(200, gen::domain::character_place, gen::domain::character_spell, 1));
    BOOST_TEST((!refused && refused.error() == CodecError::invalid_value));
    // An ItemRows takes only the item domains.
    cm::bytes::Writer w;
    w.u8(1);
    w.u8(gen::domain::character_spell);
    w.u16(1);
    w.bytes(spells);
    auto const items = decode<gen::ItemRows>(w.view());
    BOOST_TEST((!items && items.error() == CodecError::invalid_value));

    // A difference's operations: a deletion carries no row; a set marked replaced; a one-row domain.
    gen::OneChange<gen::CharacterCorpseRow> corpse;
    corpse.op = gen::OneOp::deleted;
    BOOST_TEST(encoded_size(corpse) == 1U);
    round_trip(corpse);
    corpse.row = vectors::character_corpse_row(); // a row with a deletion would be lost: refused
    BOOST_TEST((encode_error(corpse) == CodecError::invalid_value));
    gen::CharacterChanges changes;
    changes.character_aura.replaced = true; // every aura gone
    BOOST_TEST(!changes.empty());
    BOOST_TEST(round_trip(changes).character_aura.replaced);
    changes.character_aura.replaced = false;
    changes.character_aura.rows = {vectors::character_aura_row()}; // rows without `replaced`
    BOOST_TEST((encode_error(changes) == CodecError::invalid_value));
}

BOOST_AUTO_TEST_CASE(the_new_messages_are_registered)
{
    for (std::uint16_t const opcode : std::array<std::uint16_t, 5>{0x1007, 0x1008, 0x1009, 0x1103, 0x1104})
    {
        auto const* info = find_message(Opcode{opcode});
        BOOST_REQUIRE(info != nullptr);
        BOOST_TEST(!info->name.empty());
    }
    BOOST_TEST((find_message(Opcode{0x1103})->message_class == MessageClass::durable_numbered));
    BOOST_TEST((find_message(Opcode{0x1007})->priority == Priority::p3));
    msg::CharacterRefused refused{1, 42, 3, msg::RefusalReason::conversion, gen::domain::character_talent, "talent 99"};
    round_trip(refused);
    refused.key = 0; // an idempotency key is never 0
    BOOST_TEST((encode_error(refused) == CodecError::invalid_value));
}

BOOST_AUTO_TEST_SUITE_END()
