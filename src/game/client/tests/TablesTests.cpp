// SPDX-License-Identifier: MIT
// The tables of every version, by name (generated from tables/*.txt): some known numbers, the reverse
// search, the facts of the versions. Without a version: these read every version's table.
#include "game/client/Features.h"
#include "game/client/tables/gen/ChatTypes.h"
#include "game/client/tables/gen/Fields.h"
#include "game/client/tables/gen/Opcodes.h"
#include "game/client/tables/gen/ResponseCodes.h"

#include <boost/test/unit_test.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

using namespace cm::client;

namespace
{
constexpr std::array all{Expansion::classic, Expansion::tbc, Expansion::wotlk};
} // namespace

BOOST_AUTO_TEST_SUITE(tables)

BOOST_AUTO_TEST_CASE(an_opcode_with_the_same_number_everywhere)
{
    for (auto const expansion : all)
    {
        BOOST_TEST((wire(expansion, Opcode::SMSG_AUTH_RESPONSE) == std::optional<std::uint16_t>{0x1EE}));
        BOOST_TEST((find_opcode(expansion, 0x1EE) == Opcode::SMSG_AUTH_RESPONSE));
        BOOST_TEST((wire(expansion, Opcode::CMSG_PING) == std::optional<std::uint16_t>{0x1DC}));
    }
    BOOST_TEST(to_string(Opcode::SMSG_AUTH_RESPONSE) == "SMSG_AUTH_RESPONSE");
}

BOOST_AUTO_TEST_CASE(an_opcode_that_a_version_lacks)
{
    static_assert(!present(Expansion::classic, Opcode::CMSG_ARENA_TEAM_ROSTER));
    static_assert(present(Expansion::tbc, Opcode::CMSG_ARENA_TEAM_ROSTER));
    BOOST_TEST(!wire(Expansion::classic, Opcode::CMSG_ARENA_TEAM_ROSTER).has_value());
    BOOST_TEST((wire(Expansion::tbc, Opcode::CMSG_ARENA_TEAM_ROSTER) == std::optional<std::uint16_t>{0x34D}));
    BOOST_TEST((wire(Expansion::wotlk, Opcode::CMSG_ARENA_TEAM_ROSTER) == std::optional<std::uint16_t>{0x34D}));
    BOOST_TEST((find_opcode(Expansion::tbc, 0x34D) == Opcode::CMSG_ARENA_TEAM_ROSTER));
    BOOST_TEST((find_opcode(Expansion::classic, 0x34D) != Opcode::CMSG_ARENA_TEAM_ROSTER));
}

BOOST_AUTO_TEST_CASE(a_number_no_version_has)
{
    for (auto const expansion : all)
        BOOST_TEST(!find_opcode(expansion, 0xFFFE).has_value());
}

BOOST_AUTO_TEST_CASE(every_number_finds_its_name_again)
{
    for (auto const expansion : all)
        for (std::size_t i = 0; i < opcode_count; ++i)
        {
            auto const op = static_cast<Opcode>(i);
            if (auto const number = wire(expansion, op))
                BOOST_TEST((find_opcode(expansion, *number) == op), to_string(op));
        }
    for (auto const expansion : all)
        for (std::size_t i = 0; i < chat_type_count; ++i)
        {
            auto const type = static_cast<ChatType>(i);
            if (auto const number = wire(expansion, type))
                BOOST_TEST((find_chat_type(expansion, *number) == type), to_string(type));
        }
}

BOOST_AUTO_TEST_CASE(a_value_that_moves_between_versions)
{
    BOOST_TEST((wire(Expansion::classic, ChatType::CHAT_MSG_SAY) == std::optional<std::uint8_t>{0x00}));
    BOOST_TEST((wire(Expansion::tbc, ChatType::CHAT_MSG_SAY) == std::optional<std::uint8_t>{0x01}));
    BOOST_TEST((wire(Expansion::wotlk, ChatType::CHAT_MSG_SAY) == std::optional<std::uint8_t>{0x01}));
    BOOST_TEST((find_chat_type(Expansion::classic, 0x00) == ChatType::CHAT_MSG_SAY));
    BOOST_TEST((find_chat_type(Expansion::tbc, 0x00) == ChatType::CHAT_MSG_SYSTEM));
    BOOST_TEST((wire(Expansion::classic, ChatType::CHAT_MSG_CHANNEL) == std::optional<std::uint8_t>{0x0E}));
    BOOST_TEST((wire(Expansion::tbc, ChatType::CHAT_MSG_CHANNEL) == std::optional<std::uint8_t>{0x11}));
}

BOOST_AUTO_TEST_CASE(a_field_that_moves_between_versions)
{
    BOOST_TEST((slot(Expansion::classic, Field::OBJECT_FIELD_GUID) == FieldSlot{0x0, 2}));
    BOOST_TEST((slot(Expansion::classic, Field::UNIT_FIELD_HEALTH) == FieldSlot{0x16, 1}));
    BOOST_TEST((slot(Expansion::tbc, Field::UNIT_FIELD_HEALTH) == FieldSlot{0x16, 1}));
    BOOST_TEST((slot(Expansion::wotlk, Field::UNIT_FIELD_HEALTH) == FieldSlot{0x18, 1}));
    BOOST_TEST(to_string(Field::UNIT_FIELD_HEALTH) == "UNIT_FIELD_HEALTH");
}

BOOST_AUTO_TEST_CASE(what_other_players_see_of_an_object)
{
    // Public or dynamic: seen by others; private or the owner's: never.
    for (auto const expansion : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        BOOST_TEST(shown(expansion, Field::OBJECT_FIELD_GUID));
        BOOST_TEST(shown(expansion, Field::UNIT_FIELD_HEALTH));
        BOOST_TEST(shown(expansion, Field::PLAYER_BYTES));
        BOOST_TEST(!shown(expansion, Field::PLAYER_FIELD_COINAGE));
        BOOST_TEST(!shown(expansion, Field::PLAYER_FIELD_INV_SLOT_HEAD));
        BOOST_TEST(!shown(expansion, Field::UNIT_FIELD_STAT0));
    }
    // 1.12.1: every field the official servers told of other players (the capture of its build), by its number.
    std::vector<std::uint16_t> const told{
        0x00,  0x02,  0x04,  0x10,  0x11,  0x16,  0x17,  0x18,  0x19,  0x1a,  0x1c, 0x1d, 0x1e, 0x1f, 0x20, 0x22, 0x23, 0x24,
        0x2e,  0x2f,  0x30,  0x4f,  0x5f,  0x63,  0x65,  0x6d,  0x71,  0x79,  0x7d, 0x7e, 0x7f, 0x81, 0x82, 0x83, 0x84, 0x8a,
        0x91,  0xa4,  0xbe,  0xc1,  0xc2,  0xc5,  0x128, 0x134, 0x140, 0x14c, 0x158, 0x164, 0x170, 0x1ac, 0x1b8, 0x1d0};
    for (auto const position : told)
    {
        bool seen = false;
        for (std::size_t i = 0; i < field_count; ++i)
        {
            auto const field = static_cast<Field>(i);
            auto const name = to_string(field);
            if (!name.starts_with("OBJECT_FIELD_") && !name.starts_with("UNIT_") && !name.starts_with("PLAYER_"))
                continue;
            auto const at = slot(Expansion::classic, field);
            seen = seen || (at && at->position <= position && position < at->position + at->size &&
                            shown(Expansion::classic, field));
        }
        BOOST_TEST(seen, position);
    }
    // Nothing of a player past what the client keeps of others (486 fields).
    for (std::size_t i = 0; i < field_count; ++i)
    {
        auto const field = static_cast<Field>(i);
        auto const at = slot(Expansion::classic, field);
        if (at && at->position >= 0x1E6)
            BOOST_TEST(!shown(Expansion::classic, field), to_string(field));
    }
}

BOOST_AUTO_TEST_CASE(the_novelties_and_the_families)
{
    BOOST_TEST((introduced_in(Feature::arena) == Expansion::tbc));
    BOOST_TEST((introduced_in(Feature::vehicles) == Expansion::wotlk));
    BOOST_TEST(to_string(Family::tbc_2_4_3) == "tbc-2.4.3");
    BOOST_TEST((expansion_of(default_family(Expansion::wotlk)) == Expansion::wotlk));
}

// A number that is not right shows the player another reason.
BOOST_AUTO_TEST_CASE(the_reasons_of_the_character_screen_have_the_numbers_of_each_client)
{
    struct Row
    {
        ResponseCode code;
        std::array<int, 3> numbers; // 1.12.1, 2.4.3, 3.3.5a
    };
    std::array const rows{Row{ResponseCode::CHAR_CREATE_SUCCESS, {0x2E, 0x2F, 0x2F}}, Row{ResponseCode::CHAR_CREATE_NAME_IN_USE, {0x31, 0x32, 0x32}},
        Row{ResponseCode::CHAR_CREATE_DISABLED, {0x32, 0x33, 0x33}}, Row{ResponseCode::CHAR_CREATE_SERVER_LIMIT, {0x34, 0x35, 0x35}},
        Row{ResponseCode::CHAR_DELETE_SUCCESS, {0x39, 0x3B, 0x47}}, Row{ResponseCode::CHAR_DELETE_FAILED, {0x3A, 0x3C, 0x48}},
        Row{ResponseCode::CHAR_NAME_NO_NAME, {0x45, 0x4C, 0x59}}, Row{ResponseCode::CHAR_NAME_TOO_SHORT, {0x46, 0x4D, 0x5A}},
        Row{ResponseCode::CHAR_NAME_TOO_LONG, {0x47, 0x4E, 0x5B}}, Row{ResponseCode::CHAR_NAME_INVALID_CHARACTER, {0x48, 0x4F, 0x5C}},
        Row{ResponseCode::CHAR_NAME_MIXED_LANGUAGES, {0x49, 0x50, 0x5D}}, Row{ResponseCode::CHAR_NAME_RESERVED, {0x4B, 0x52, 0x5F}},
        Row{ResponseCode::CHAR_NAME_CONSECUTIVE_SPACES, {0x50, 0x57, 0x64}}};
    for (auto const& row : rows)
        for (std::size_t i = 0; i < all.size(); ++i)
            BOOST_TEST(int{wire(all.at(i), row.code).value()} == row.numbers.at(i), to_string(row.code));
}

BOOST_AUTO_TEST_SUITE_END()
