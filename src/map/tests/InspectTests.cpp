// SPDX-License-Identifier: MIT
// Two players, one looks at the other.
#include "SheetPlay.h"

#include "game/client/packets/Inspect.h"

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;

namespace
{

struct Two : Sheet
{
    explicit Two(Expansion e) : Two(e, second(5)) {}
    Two(Expansion e, Character other) : Sheet(e)
    {
        enter(std::move(other));
        tick();
        tick();
    }
    static Character second(float x)
    {
        auto who = character(2);
        who.place.pos_x = x;
        auto& helm = put(who.rows, 0, plate_helm);
        helm.creator_id = 7;
        auto const id = helm.item_id;
        who.rows.item_enchantment = {{.item_id = id, .enchant_slot = 0, .enchantment_id = 3817}, {.item_id = id, .enchant_slot = 2, .enchantment_id = 3621}, {.item_id = 9999, .enchant_slot = 1, .enchantment_id = 5}};
        auto& weapon = put(who.rows, 15, sword);
        weapon.random_property = -41;
        weapon.suffix_factor = 60;
        put(who.rows, 23, shirt); // in its backpack
        return who;
    }
    void look(std::uint64_t at, Guid who = 1) { ask_of_it(Opcode::CMSG_INSPECT, client::write_inspect(at), who); }
    [[nodiscard]] std::vector<Bytes> answers() const { return heard(expansion == Expansion::wotlk ? Opcode::SMSG_INSPECT_RESULTS : Opcode::SMSG_INSPECT_TALENT); }
    [[nodiscard]] std::size_t honours()
    {
        return heard(Opcode::MSG_INSPECT_HONOR_STATS).size();
    }
};

} // namespace

BOOST_AUTO_TEST_SUITE(inspect)

BOOST_AUTO_TEST_CASE(what_it_wears_and_what_it_knows)
{
    auto other = Two::second(5);
    other.rows.character_sheet->spec_count = 2;
    other.rows.character_sheet->active_spec = 1;
    other.rows.character_talent = {{.spec = 0, .talent_id = 124, .talent_rank = 2}, {.spec = 1, .talent_id = 130, .talent_rank = 0}, {.spec = 5, .talent_id = 1, .talent_rank = 0}};
    other.rows.character_glyph = {{.spec = 1, .glyph_slot = 3, .glyph_id = 365}};
    Two p{Expansion::wotlk, other};
    p.look(2);
    BOOST_TEST_REQUIRE(p.answers().size() == 1U);
    auto const seen = client::read_inspect_results(p.answers()[0]);
    BOOST_TEST_REQUIRE(seen.has_value(), (seen ? std::string{} : seen.error()));
    BOOST_TEST(seen->guid == 2U);
    BOOST_TEST(seen->active == 1);
    BOOST_TEST_REQUIRE(seen->specs.size() == 2U);
    BOOST_TEST_REQUIRE(seen->specs[0].talents.size() == 1U);
    BOOST_TEST(seen->specs[0].talents[0].talent == 124U);
    BOOST_TEST(seen->specs[0].talents[0].rank == 2);
    BOOST_TEST(seen->specs[1].talents.size() == 1U);
    BOOST_TEST(seen->specs[1].glyphs[3] == 365);
    std::vector<client::InspectedItem> expected{{.slot = 0, .entry = static_cast<std::uint32_t>(plate_helm), .creator = 7}, {.slot = 15, .entry = static_cast<std::uint32_t>(sword), .random_property = 0xFFD7, .suffix_factor = 60}};
    expected[0].enchantments[0] = 3817;
    expected[0].enchantments[2] = 3621;
    BOOST_TEST((seen->worn == expected));
    // Itself, as any other.
    p.look(1);
    BOOST_TEST_REQUIRE(p.answers().size() == 1U);
    BOOST_TEST(client::read_inspect_results(p.answers()[0])->guid == 1U);
}

// Its client keeps what it was told of it: told again when it changes, as long as it looks at that one.
BOOST_AUTO_TEST_CASE(it_changes_its_clothes_while_it_is_looked_at)
{
    Two p{Expansion::wotlk};
    auto const undress = [&](std::uint8_t from, std::uint8_t to) {
        p.ask_of_it(Opcode::CMSG_SWAP_INV_ITEM, {to, from}, 2);
        return p.heard(Opcode::SMSG_INSPECT_RESULTS_UPDATE);
    };
    BOOST_TEST(undress(15, 24).empty()); // nobody looks
    p.look(2);
    auto const told = undress(24, 15);
    BOOST_TEST_REQUIRE(told.size() == 1U);
    auto const seen = client::read_inspect_worn(told[0]);
    BOOST_TEST_REQUIRE(seen.has_value());
    BOOST_TEST(seen->guid == 2U);
    BOOST_TEST(seen->worn.size() == 2U);
    // Before the fields that make its client draw it again.
    auto const at = [&](Opcode opcode) { return std::ranges::find_if(p.sent, [&](Sent const& one) { return one.opcode == opcode && std::ranges::contains(one.to, 101U); }) - p.sent.begin(); };
    BOOST_TEST(at(Opcode::SMSG_INSPECT_RESULTS_UPDATE) < at(Opcode::SMSG_UPDATE_OBJECT));
    BOOST_TEST(at(Opcode::SMSG_UPDATE_OBJECT) < std::ssize(p.sent));
    p.look(1); // at another
    BOOST_TEST(undress(15, 24).empty());
}

BOOST_AUTO_TEST_CASE(before_3_3_5a_its_fields_say_it)
{
    {
        Two p{Expansion::tbc};
        p.look(2);
        BOOST_TEST_REQUIRE(p.answers().size() == 1U);
        Bytes none{1, 2, 61, 0, 0, 0};
        none.resize(6 + 61);
        BOOST_TEST(p.answers()[0] == none, boost::test_tools::per_element());
    }
    Two p{Expansion::classic};
    p.look(2);
    BOOST_TEST(p.sent.empty());
    // What the other's client has of it.
    BOOST_TEST(p.m().fields(p.e(2)).get(Field::PLAYER_VISIBLE_ITEM_1_0) == static_cast<std::uint32_t>(plate_helm));
}

BOOST_AUTO_TEST_CASE(its_honour_is_none_and_always_said)
{
    in_each_version([](Expansion expansion) {
        Two p{expansion};
        p.ask_of_it(Opcode::MSG_INSPECT_HONOR_STATS, client::write_inspect(2));
        BOOST_TEST_REQUIRE(p.honours() == 1U);
        Bytes expected{2};
        expected.resize(expansion == Expansion::classic ? 50 : 25);
        BOOST_TEST(p.heard(Opcode::MSG_INSPECT_HONOR_STATS)[0] == expected, boost::test_tools::per_element());
        if (expansion == Expansion::wotlk)
        {
            p.ask_of_it(Opcode::CMSG_QUERY_INSPECT_ACHIEVEMENTS, {1, 2});
            BOOST_TEST((p.heard(Opcode::SMSG_RESPOND_INSPECT_ACHIEVEMENTS) == std::vector<Bytes>{{1, 2, 255, 255, 255, 255, 255, 255, 255, 255}}));
        }
    });
}

BOOST_AUTO_TEST_CASE(whom_it_may_not_look_at_is_not_answered)
{
    in_each_version([](Expansion expansion) {
        auto const answered = [&](Two& p, std::uint64_t whom) {
            p.look(whom);
            auto const looked = p.answers().size();
            p.ask_of_it(Opcode::MSG_INSPECT_HONOR_STATS, client::write_inspect(whom));
            BOOST_TEST(looked == (expansion == Expansion::classic ? 0U : p.honours()));
            return p.honours() == 1U;
        };
        Two close_one{expansion, Two::second(35)};
        BOOST_TEST(answered(close_one, 2));
        BOOST_TEST(!answered(close_one, 3)); // nobody
        BOOST_TEST(!answered(close_one, 0));
        BOOST_TEST(!answered(close_one, world::items_guid | 1)); // no player
        BOOST_TEST(!answered(close_one, 0xF100000000000001));
        close_one.ask_of_it(Opcode::CMSG_INSPECT, {2});
        BOOST_TEST(close_one.answers().empty());
        Two far_one{expansion, Two::second(35.5F)};
        BOOST_TEST(!answered(far_one, 2));
        auto elsewhere = Two::second(5);
        elsewhere.place.map_id = 1;
        Two apart{expansion, elsewhere};
        BOOST_TEST(!answered(apart, 2));
        close_one.world->give_corpse_numbers(501, 600);
        // It died, and is a ghost: the living do not see it.
        close_one.post(Opcode::CMSG_MESSAGECHAT, client::write_chat_request({.type = client::ChatType::CHAT_MSG_SAY, .language = client::language_common, .target = {}, .text = ".die"}).value(), 2);
        close_one.tick();
        BOOST_TEST(answered(close_one, 2)); // its body lies there
        close_one.ask_of_it(Opcode::CMSG_REPOP_REQUEST, expansion == Expansion::classic ? Bytes{} : Bytes{0}, 2);
        for (int i = 0; i < 12; ++i)
            close_one.tick(); // it fades for a second
        BOOST_TEST(!answered(close_one, 2));
    });
}

BOOST_AUTO_TEST_SUITE_END()
