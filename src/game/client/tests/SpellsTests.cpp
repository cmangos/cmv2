// SPDX-License-Identifier: MIT
// The packets of spells, as the official servers and their clients wrote them: 1.12.1, 2.4.1, and 3.2.2a, whose are 3.3.5a's.
#include "game/client/packets/Spells.h"
#include "game/client/packets/Update.h"
#include "game/client/tables/gen/Tables.h"
#include "game/client/testing/ScopedVersion.h"
#include "game/client/tests/Bytes.h"

#include <boost/test/unit_test.hpp>

#include <array>
#include <limits>
#include <random>
#include <string>
#include <vector>

using namespace cm::client;
using cm::link::Expansion;
using cm::spells::CastResult;
using cm::spells::Refusal;
using testing::from_hex;
using testing::same_bytes;
using testing::ScopedVersion;

namespace
{

auto start(std::string_view hex)
{
    return same_bytes(hex, read_spell_start, [](SpellStart const& s) { return write_spell_start(s).value(); });
}
auto go(std::string_view hex)
{
    return same_bytes(hex, read_spell_go, [](SpellGo const& s) { return write_spell_go(s).value(); });
}
auto cast(std::string_view hex)
{
    return same_bytes(hex, read_cast_spell, write_cast_spell);
}
auto use(std::string_view hex)
{
    return same_bytes(hex, read_use_item, write_use_item);
}
void same(std::vector<std::uint8_t> const& written, std::string_view hex)
{
    BOOST_TEST(written == from_hex(hex), boost::test_tools::per_element());
}

} // namespace

BOOST_AUTO_TEST_SUITE(spell_packets)

BOOST_AUTO_TEST_CASE(casts_of_1_12_1)
{
    ScopedVersion const version{Expansion::classic};
    auto const asked = cast("d80600000200f7e66a66c10201f0");
    BOOST_TEST(asked.spell == 1752U);
    BOOST_TEST(asked.targets.mask == target_flag::unit);
    BOOST_TEST(asked.targets.object == 0xF00102C100666AE6U);
    BOOST_TEST(start("07a2415907a24159d80600000200000000000200f7e66a66c10201f0").head.spell == 1752U);
    auto const shot = start("070db65d070db65dba0700002200000000000200f7175965c10201f06e17000018000000");
    BOOST_TEST((shot.ammunition == Ammunition{5998, 24}));
    auto const hit = go("070db65d070db65dba07000020010117596500c10201f0000200f7175965c10201f06e17000018000000");
    BOOST_TEST(hit.hits.size() == 1U);
    BOOST_TEST(hit.hits[0] == 0xF00102C100655917U);
    // A creature's, on a player: its GUID whole in the list, packed as a target.
    BOOST_TEST(go("f3ea395b1901f0f3ea395b1901f063430000000102a241590000000000ea3900005b1901f000020007a24159").hits.size() == 2U);
    same(write_cast_done(836).value(), "4403000000");
    same(write_cast_refused(1752, 0, {CastResult::unit_not_infront}), "d8060000027c");
    BOOST_TEST(read_cancel_cast(from_hex("d8060000")).value().spell == 1752U);
    // The first of its item's spells, on itself.
    auto const drink = use("ff1700" "0000");
    BOOST_TEST(drink.bag == 0xFF);
    BOOST_TEST(drink.slot == 0x17);
}

BOOST_AUTO_TEST_CASE(casts_of_2_4_3)
{
    ScopedVersion const version{Expansion::tbc};
    BOOST_TEST(cast("2f4c000000020000000f914cd601").targets.object == 0x01D64C91U);
    BOOST_TEST(cast("8e6900000040000000b162a1c42dd690c30474b442").targets.to.z == 90.2266F, boost::test_tools::tolerance(1e-4F));
    BOOST_TEST(cast("4f1b000000100000009f80b0ce0c0140").targets.item != 0U);
    BOOST_TEST(cast("935400000000080000fb1f0802bb0210f1").targets.mask == target_flag::game_object);
    auto const eaten = use("ff190000aa63120d0100004000000000");
    BOOST_TEST(eaten.item == 0x400000010D1263AAU);
    BOOST_TEST(use("1508000092b53318010000404000000007d796c3096fc04481e92242").cast.targets.mask == target_flag::to_place);

    auto const heal = start("06332f06332f0c820000000200b80b000000000000");
    BOOST_TEST(heal.cast_ms == 3000U);
    BOOST_TEST(heal.head.flags == cast_flag::start);
    BOOST_TEST(start("0fbe8db2010fbe8db2018e6900000022000000000040000000c67e4744b4d6f7c3f04bc7424a9e000018000000").ammunition.has_value());
    start("06332f06332fce330000000200b80b0000100000009fd70106150140");
    start("dbce147f6130f1dbce147f6130f194af00000002000000000020000000292f4f44aad11c4593599643");

    auto const shadow = go("07b65e2b07b65e2b2c9700000c05ce75fd480001c2e40aaa610030f1020200000000");
    BOOST_TEST(shadow.hits.empty());
    BOOST_TEST((shadow.misses.at(0).why == Miss::resisted));
    BOOST_TEST(shadow.server_ms == 0x48FD75CEU);
    BOOST_TEST(go("dff1bc0a936130f1dff1bc0a936130f15f8c000031052420f4480001c5283200000000000242000000002e594646b089cec58c1e9440ab5a00"
                  "0018000000")
                   .ammunition.has_value());
    go("dfea470eb54b30f5dfea470eb54b30f50a8400001145362e09490001a4460ec4610030f50662000000009242374627b3dcc51526c6419242374627b3"
       "dcc51526c641");
    // Cast by an item: the first GUID is the item's.
    auto const by_item = go("9f3a6a0f1501400f25cfcf01de310000004123dff73a000062000000002a4799c5f5d16fc4debbfa432a4799c5f5d16fc4debbfa43");
    BOOST_TEST(by_item.head.source != by_item.head.caster);

    BOOST_TEST(!write_cast_done(1).has_value());
    same(write_cast_refused(0x1234, 1, {CastResult::not_ready, 0U}), "341200003f0100000000");
    same(write_spell_failure(0xF1300005750095C9U, 0x253C, 0, CastResult::interrupted), "dbc995750530f13c25000025");
    same(write_spell_failed_other(0x014FD0C9, 0x382B, 0, CastResult::interrupted), "0fc9d04f012b380000");
    same(write_spell_delayed(0x285ED5, 678), "07d55e28a6020000");
    same(write_channel_start(0x015607ED, 0x4212, 10000), "0fed0756011242000010270000");
    same(write_channel_update(0x015607ED, 0), "0fed07560100000000");
    std::array const lash{SpellCooldown{75, 0}};
    same(write_spell_cooldowns(0x2DAA6E, cooldown_flag::begins, lash), "6eaa2d0000000000004b00000000000000");
    same(write_cooldown_event(0x8147, 0x2DAA6E), "478100006eaa2d0000000000");
    same(write_item_cooldown(0x400000005823B2C2U, 0x8383), "c2b223580000004083830000");
    same(write_learned_spell(0x826F).value(), "6f820000");
    same(write_superceded_spell(0x4748, 0x8147).value(), "48474781");
    same(write_removed_spell(0x4BD9).value(), "d94b");
    same(write_unlearn_spells({}).value(), "00000000");
    same(write_combo_points(0, 0).value(), "0000");
    BOOST_TEST(write_cancel_auto_repeat(5).empty());
}

BOOST_AUTO_TEST_CASE(casts_of_3_3_5a)
{
    ScopedVersion const version{Expansion::wotlk};
    auto const asked = cast("032f4f00000002000000dfd15709311530f1");
    BOOST_TEST(asked.count == 3);
    BOOST_TEST(asked.spell == 20271U);
    BOOST_TEST(cast("fc42e40000004000000000109240c6a82be7c49f420243").targets.to.transport == 0U);
    BOOST_TEST(use("14043aac2600005754605a01008046000000000010000000df04a9589e018046").cast.spell == 9900U);
    use("160709ccd50000d12b306701008046000000000000800000837bd9f1");

    BOOST_TEST(start("dbe1bbb53830f1dbe1bbb53830f100e23e000002000004d0070000000000000000000000020000").immunity.has_value());
    BOOST_TEST(start("c763e5f68006c763e5f68006424d19000002000400e803000000080000fbe610fdea0210f1").cast_ms == 1000U);
    // A flag of the packet that says how it went: here, it says nothing of what follows.
    start("c771c92b8006c771c92b8006a0c8ef00000600170000000000600000000093f0044682511a44ae73094400d906054642b02144aa6a0944");

    auto const thrown = go("c771c92b8006c771c92b8006a0c8ef0000040b1700f3bd0b210000600000000093f0044682511a44ae73094400d906054642b02144"
                           "aa6a0944d94200008f2b99bbe703000006");
    BOOST_TEST(thrown.power_left.value() == 17113U);
    BOOST_TEST(thrown.flight.value().second == 999U);
    BOOST_TEST(thrown.place_number == 6);
    auto const struck = go("cf741968018006cf741968018006b8a8c10000000f2400b0e84721000103f600c0860030f10702000000db03f6c08630f1000000"
                           "000a0a");
    BOOST_TEST((struck.misses.at(0).why == Miss::immune));
    BOOST_TEST((struck.runes.value() == RunesUsed{0x0A, 0x0A, {}}));
    auto const icy = go("c75a8fce8006c75a8fce800600a7c10000090b2000720dcf0c00004000000000eda907440458e0421d45c543000000003f3f1b");
    BOOST_TEST(icy.place_number == 0x1B);
    auto const back = go("c7b3156c8006c7b3156c800664fbbb0000000d0400b1a45a210001b1fc6500000080060b0002000000c7b1fc6580069f400000");
    BOOST_TEST((back.misses.at(0).why == Miss::reflected));
    // Arrows and the power left, on a place: the power first, the number of the place last.
    auto const volley = go("c729c0a38006c729c0a380061c42e4000020090400f3234a200129c0a300000080060042000000000048fd36c6db46f4c46b3264"
                           "42b31400004c9e00001800000005");
    BOOST_TEST(volley.power_left.value() == 5299U);
    BOOST_TEST((volley.ammunition == Ammunition{40524, 24}));
    BOOST_TEST(volley.place_number == 5);
    // Who cast it is immune to something: said by a flag alone, with nothing after.
    go("dbbc32c82730f1dbbc32c82730f1006a0d01000001000444999b45018d57db0000008006000200000000");

    same(write_cast_refused(0xF46F55, 0, {CastResult::too_close}), "00556ff40080");
    same(write_spell_failure(0x068000000168CD52U, 0xEAD2, 0x0E, CastResult::interrupted), "cf52cd680180060ed2ea000028");
    same(write_spell_failed_other(0x0680000001AF4FB8U, 0xD8EB, 2, CastResult::spell_in_progress),
         "cfb84faf01800602ebd8000069");
    std::array const closed{SpellCooldown{589, 6000}, SpellCooldown{15473, 6000}};
    same(write_spell_cooldowns(5, cooldown_flag::begins, closed), "0500000000000000" "02" "4d020000" "70170000" "713c0000" "70170000");
    same(write_learned_spell(0x7C86).value(), "867c00000000");
    same(write_superceded_spell(0x0D55, 0x4754).value(), "550d000054470000");
    same(write_removed_spell(0x7C85).value(), "857c0000");
    same(write_modify_cooldown(0xB5F8, 0x02833C7E, -30000).value(), "f8b500007e3c830200000000d08affff");
    std::array const runes{RuneState{0, 0}, RuneState{0}, RuneState{1}, RuneState{1}, RuneState{2}, RuneState{2}};
    same(write_resync_runes(runes).value(), "06000000" "0000" "00ff" "01ff" "01ff" "02ff" "02ff");
    same(write_convert_rune(0, 3).value(), "0003");
    same(write_add_rune_power(1).value(), "01000000");
    same(write_cancel_auto_repeat(0x2DF4EC), "07ecf42d");
    same(write_resume_cast_bar(5, 0, 0x1234, 1000, 3000).value(), "0105" "00" "34120000" "e8030000" "b80b0000");
}

// All that may follow at once, in the one order the client reads: the power, the runes, the flight, the ammunition, the
// chain, the number of the place.
BOOST_AUTO_TEST_CASE(everything_after_a_cast_of_3_3_5a)
{
    ScopedVersion const version{Expansion::wotlk};
    SpellGo all;
    all.head = {1, 1, 0x10, 2, cast_flag::go};
    all.server_ms = 3;
    all.targets.mask = target_flag::to_place;
    all.power_left = 4;
    all.runes = RunesUsed{0x01, 0x00, {5}};
    all.flight = {0.5F, 6};
    all.ammunition = Ammunition{7, 8};
    all.chain = {9, 10};
    all.place_number = 11;
    auto const written = write_spell_go(all).value();
    same(written, "0101" "0101" "02" "10000000" "20092a00" "03000000" "00" "00" "40000000" "00" "000000000000000000000000" "04000000"
                  "010005" "0000003f06000000" "0700000008000000" "090000000a000000" "0b");
    all.head.flags = read_spell_go(written).value().head.flags;
    BOOST_TEST((read_spell_go(written).value() == all));
}

// Runes used by a cast: one byte for each, no more.
BOOST_AUTO_TEST_CASE(runes_that_were_used)
{
    ScopedVersion const version{Expansion::wotlk};
    SpellGo strike;
    strike.head = {5, 5, 45902, 7, cast_flag::go};
    strike.runes = RunesUsed{0x3F, 0x3C, {0, 128}};
    auto const written = write_spell_go(strike).value();
    BOOST_TEST((read_spell_go(written).value().runes == strike.runes));
    strike.runes->back.push_back(1);
    BOOST_TEST(!write_spell_go(strike).has_value());
    strike.runes = RunesUsed{0x40, 0, {0}};
    BOOST_TEST(!write_spell_go(strike).has_value());
    // The other versions say nothing of them.
    ScopedVersion const older{Expansion::tbc};
    strike.runes = RunesUsed{0x3F, 0x3C, {0, 128}};
    strike.power_left = 5;
    BOOST_TEST(!read_spell_go(write_spell_go(strike).value()).value().power_left.has_value());
}

BOOST_AUTO_TEST_CASE(a_throw_whose_curve_is_chosen)
{
    ScopedVersion const version{Expansion::wotlk};
    CastRequest thrown;
    thrown.spell = 61632;
    thrown.count = 255;
    thrown.targets.mask = target_flag::from_place | target_flag::to_place;
    thrown.targets.from = {0x1FC0000000000042U, 1, 2, 3};
    thrown.targets.to = {0, 4, 5, 6};
    Moved stopped{.guid = 0x2A, .movement = {}};
    stopped.movement.time = 77;
    stopped.movement.x = 10;
    thrown.aim = MissileAim{0.5F, 40, stopped};
    auto const read = read_cast_spell(write_cast_spell(thrown)).value();
    BOOST_TEST((read.targets == thrown.targets));
    BOOST_TEST(read.aim.value().speed == 40);
    BOOST_TEST((read.aim->movement.value().movement == thrown.aim->movement->movement));
    BOOST_TEST(read.aim->movement->guid == 0x2AU);
    thrown.targets.to.x = std::numeric_limits<float>::quiet_NaN();
    BOOST_TEST(!read_cast_spell(write_cast_spell(thrown)).has_value());
}

BOOST_AUTO_TEST_CASE(a_text_takes_128_bytes)
{
    for (auto const expansion : testing::all_versions)
    {
        ScopedVersion const version{expansion};
        CastRequest named;
        named.spell = 1;
        named.targets.mask = target_flag::text;
        named.targets.text = "Milly";
        auto const written = write_cast_spell(named);
        BOOST_TEST(written.size() == (expansion == Expansion::classic ? 4U + 2 : expansion == Expansion::tbc ? 5U + 4 : 6U + 4) + 128);
        BOOST_TEST(read_cast_spell(written).value().targets.text == "Milly");
    }
}

BOOST_AUTO_TEST_CASE(the_spell_book_and_what_still_recovers)
{
    std::array<std::uint32_t, 2> const spells{75, 0x1234};
    std::array const cooldowns{CooldownLeft{28569, 0, 310, 0, 35879561}, CooldownLeft{5, 6, 7, 8, 9, true}};
    {
        ScopedVersion const version{Expansion::tbc};
        same(write_spell_book(spells, cooldowns).value(),
             "00" "0200" "4b000000" "34120000" "0200" "996f" "0000" "3601" "00000000" "897a2302" "0500" "0600" "0700" "01000000"
             "00000080");
        std::array<std::uint32_t, 1> const above{70000};
        BOOST_TEST(!write_spell_book(above, {}).has_value());
        BOOST_TEST(!write_learned_spell(70000).has_value());
        BOOST_TEST(!write_removed_spell(70000).has_value());
        BOOST_TEST(!write_superceded_spell(1, 70000).has_value());
    }
    ScopedVersion const version{Expansion::wotlk};
    same(write_spell_book(spells, std::span{cooldowns}.first(1)).value(),
         "00" "0200" "4b0000000000" "341200000000" "0100" "996f0000" "0000" "3601" "00000000" "897a2302");
}

// The refusals each version has a number for, and what the others say instead.
BOOST_AUTO_TEST_CASE(a_refusal_in_each_version)
{
    auto const told = [](Expansion expansion, Refusal const& why) {
        ScopedVersion const version{expansion};
        return write_cast_refused(1, 9, why);
    };
    Refusal const reagent{CastResult::reagents, 17030U};
    BOOST_TEST(told(Expansion::classic, reagent) == from_hex("0100000002" "5c" "86420000"), boost::test_tools::per_element());
    BOOST_TEST(told(Expansion::tbc, reagent) == from_hex("01000000" "5f" "09" "86420000"), boost::test_tools::per_element());
    BOOST_TEST(told(Expansion::wotlk, reagent) == from_hex("09" "01000000" "64" "86420000"), boost::test_tools::per_element());
    Refusal const held{CastResult::equipped_item_class_mainhand, 2U, 0x8000U};
    BOOST_TEST(told(Expansion::wotlk, held) == from_hex("09" "01000000" "1e" "02000000" "00800000"), boost::test_tools::per_element());
    // 1.12.1 has no word for a kind of tool: "requires" a tool, whose item it is not told.
    BOOST_TEST(told(Expansion::classic, {CastResult::totem_category, 4U}) == from_hex("0100000002" "78"), boost::test_tools::per_element());
}

BOOST_AUTO_TEST_CASE(modifiers_stay_within_the_clients_table)
{
    for (auto const expansion : testing::all_versions)
    {
        ScopedVersion const version{expansion};
        int const bits = expansion == Expansion::wotlk ? 96 : 64;
        int const ops = expansion == Expansion::classic ? 29 : 31;
        for (int bit = 0; bit < 256; ++bit)
            BOOST_TEST(write_spell_modifier(static_cast<std::uint8_t>(bit), 0, 1).has_value() == (bit < bits));
        for (int op = 0; op < 256; ++op)
            BOOST_TEST(write_spell_modifier(0, static_cast<std::uint8_t>(op), 1).has_value() == (op < ops));
        same(write_spell_modifier(13, 10, -500).value(), "0d0a0cfeffff");
    }
}

BOOST_AUTO_TEST_CASE(what_a_version_has_not)
{
    ScopedVersion const version{Expansion::classic};
    BOOST_TEST(!write_unlearn_spells({}).has_value());
    BOOST_TEST(!write_combo_points(1, 1).has_value());
    BOOST_TEST(!write_resume_cast_bar(1, 0, 1, 1, 1).has_value());
    BOOST_TEST(!write_modify_cooldown(1, 1, 1).has_value());
    BOOST_TEST(!write_resync_runes({}).has_value());
    BOOST_TEST(!write_convert_rune(0, 0).has_value());
    BOOST_TEST(!write_add_rune_power(1).has_value());
    // Whole GUIDs, and nobody's name for a channel.
    same(write_spell_failure(0x595941A2, 1752, 0, CastResult::interrupted), "a241595900000000" "d8060000" "23");
    same(write_spell_failed_other(0x595941A2, 1752, 0, CastResult::interrupted), "a241595900000000" "d8060000");
    same(write_spell_delayed(5, 500), "0500000000000000" "f4010000");
    same(write_channel_start(5, 10, 8000), "0a000000" "401f0000");
    same(write_channel_update(5, 0), "00000000");
    std::array const shot{SpellCooldown{75, 1500}};
    same(write_spell_cooldowns(5, cooldown_flag::with_global, shot), "0500000000000000" "4b000000" "dc050000");
}

// Any bytes: nothing past them is read; what is read is written the same.
BOOST_AUTO_TEST_CASE(any_bytes)
{
    std::mt19937 random{11}; // NOLINT: the same each time
    for (auto const expansion : testing::all_versions)
    {
        ScopedVersion const version{expansion};
        for (int i = 0; i < 30000; ++i)
        {
            std::vector<std::uint8_t> body(random() % 70);
            for (auto& byte : body)
                byte = random() % 3 == 0 ? static_cast<std::uint8_t>(random()) : std::uint8_t{0};
            static_cast<void>(read_cancel_cast(body));
            static_cast<void>(read_cast_spell(body));
            static_cast<void>(read_use_item(body));
            if (auto const read = read_spell_go(body))
                if (auto const written = write_spell_go(*read))
                    BOOST_TEST(read_spell_go(*written).has_value());
            static_cast<void>(read_spell_start(body));
        }
    }
}

BOOST_AUTO_TEST_SUITE_END()
