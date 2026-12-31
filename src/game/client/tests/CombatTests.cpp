// SPDX-License-Identifier: MIT
// Strikes and the damage of spells: official packets of 1.12.1, 2.4.1 and 3.3.5a read, and written again byte for byte; what each version
// has; what would write over a client's memory.
#include "Bytes.h"

#include "game/client/packets/Combat.h"
#include "game/client/testing/ScopedVersion.h"

#include <boost/test/unit_test.hpp>

#include <cstdint>
#include <string_view>
#include <vector>

using namespace cm::client;
using cm::client::testing::all_versions;
using cm::client::testing::from_hex;
using cm::client::testing::same_bytes;
using cm::client::testing::ScopedVersion;

namespace
{

Strike strike_of(std::string_view hex)
{
    return same_bytes(hex, read_strike, [](Strike const& s) { return write_strike(s).value(); });
}
SpellDamage damage_of(std::string_view hex)
{
    return same_bytes(hex, read_spell_damage, write_spell_damage);
}

constexpr auto looked_at = strike_flag::table_dodge | strike_flag::table_parry | strike_flag::table_block;

} // namespace

BOOST_AUTO_TEST_SUITE(client_combat)

BOOST_AUTO_TEST_CASE(official_strikes_of_3_3_5a)
{
    ScopedVersion const version{Expansion::wotlk};
    auto const blocked = strike_of("02348000df469d47294330f18f993b9d0306010000000000000001010000000000803f0100000001ffffffff000000000800000034000000");
    BOOST_TEST(blocked.flags == (strike_flag::reaches | strike_flag::table_block | strike_flag::table_dodge | strike_flag::blocked | strike_flag::rage));
    BOOST_TEST(blocked.blocked == 8U);
    BOOST_TEST(blocked.rage.value() == 52U);
    BOOST_TEST(blocked.total == 1U);

    auto const part = strike_of("46000000df0a7016ae8730f58fdb9ec60206110000000000000001010000000000b6425b0000004a000000010000000000000000");
    BOOST_TEST(part.flags == (strike_flag::reaches | strike_flag::off_hand | strike_flag::partly_absorbed));
    BOOST_TEST(part.total == 17U);
    BOOST_TEST((part.lines == std::vector{StrikeLine{.damage = 91, .absorbed = 74}}));

    auto const all = strike_of("241c0000df706f16ae8730f58fdb9ec60206000000000000000001010000000000d6426b0000006b000000010000000000000000");
    BOOST_TEST(all.flags == (strike_flag::off_hand | strike_flag::all_absorbed | looked_at));
    BOOST_TEST(all.total == 0U);
    BOOST_TEST((all.lines == std::vector{StrikeLine{.damage = 107, .absorbed = 107}}));

    auto const glancing = strike_of("060c81008fdb303b0106d9aeec8750f1b40600000000000001010000000080d644b406000001ffffffff00000000ac000000");
    BOOST_TEST(glancing.flags == (strike_flag::reaches | strike_flag::off_hand | strike_flag::table_dodge | strike_flag::table_parry | strike_flag::glancing |
                                  strike_flag::rage));
    BOOST_TEST(glancing.rage.value() == 172U);

    auto const missed = strike_of("14000000df706f16ae8730f58fdb9ec6020600000000000000000101000000000000000000000000ffffffff00000000");
    BOOST_TEST((missed.state == VictimState::untouched));
    auto const crushing = strike_of("061c8200dfb30217838830f5fb423227e16c40f5a900000000000000010100000000002943a900000001ffffffff000000001f000000");
    BOOST_TEST((crushing.flags & strike_flag::crushing) != 0U);
    auto const resisted = strike_of("021d0000df8699284e3c30f1dfc59228296e30f16f04000000000000010400000000e08d446f0400007e000000010000000000000000");
    BOOST_TEST((resisted.lines == std::vector{StrikeLine{.schools = 4, .damage = 1135, .resisted = 126}}));
    BOOST_TEST(resisted.total == 1135U);
    auto const two = strike_of("02018800cf061d0c038002cf72ec370380024c0000000000000002010000000000884244000000200000000000004108000000000000000100000001e8030000000000"
                               "003f000000");
    BOOST_TEST(two.lines.size() == 2U);
    BOOST_TEST(two.total == 76U);
    auto const dodged = strike_of("06040000dfc16f16ae8730f58fdb9ec60206000000000000000001010000000000000000000000020000000000000000");
    BOOST_TEST((dodged.state == VictimState::dodged));
    BOOST_TEST((dodged.flags & looked_at) == strike_flag::table_dodge);
    // All of it blocked, and still "struck".
    auto const whole = strike_of("023c18008fd6dbf901068f18d758010600000000000000000101000000000000000000000001000000000000000002030000");
    BOOST_TEST((whole.state == VictimState::struck));
    BOOST_TEST(whole.blocked == 0x302U);
    BOOST_TEST((whole.flags & strike_flag::both_players) != 0U);
}

BOOST_AUTO_TEST_CASE(official_strikes_of_2_4_1)
{
    ScopedVersion const version{Expansion::tbc};
    auto const critical = strike_of("82000000df35011ba96130f50f4670b4013d010000010100000000809e433d010000000000000000000001000000000000000000000000000000");
    BOOST_TEST(critical.flags == (strike_flag::reaches | strike_flag::critical));
    BOOST_TEST(critical.total == 317U);
    auto const blocked = strike_of("020f0000df36011baa6130f507fa84dc0d0000000101000000000050410d000000000000000000000001000000000000000000000071000000");
    BOOST_TEST(blocked.flags == (strike_flag::reaches | looked_at | strike_flag::blocked));
    BOOST_TEST(blocked.blocked == 113U);
    auto const absorbed = strike_of("20000000dfc4051ba96130f50fc53b7e0100000000010100000000808b4317010000170100000000000001000000ffffffff0000000000000000");
    BOOST_TEST(absorbed.flags == strike_flag::all_absorbed);
    BOOST_TEST((absorbed.lines == std::vector{StrikeLine{.damage = 279, .absorbed = 279}}));
    // Absorbed in part: no flag says it.
    auto const part = strike_of("02010000df3f1812685730f10f0eeeb601eb000000010100000000009343260100003b0000000000000001000000000000000000000000000000");
    BOOST_TEST(part.flags == (strike_flag::reaches | strike_flag::table_dodge));
    BOOST_TEST((part.lines == std::vector{StrikeLine{.damage = 294, .absorbed = 59}}));
    BOOST_TEST(part.total == 235U);
    auto const glancing = strike_of("0240000007e57a2cdf17fe1a926130f53b010000010100000000809d433b010000000000000000000001000000000000000000000000000000");
    BOOST_TEST(glancing.flags == (strike_flag::reaches | strike_flag::glancing));
    strike_of("14000000df37011ba76130f507fa84dc0000000001010000000000000000000000000000000000000000000000ffffffff0000000000000000");
    auto const resisted = strike_of("02030000df67860b335730f1fbd95d28f23f40f1d2000000010400000000005243d2000000000000005200000001000000000000000000000000000000");
    BOOST_TEST((resisted.lines == std::vector{StrikeLine{.schools = 4, .damage = 210, .resisted = 82}}));
}

BOOST_AUTO_TEST_CASE(official_strikes_of_1_12_1)
{
    ScopedVersion const version{Expansion::classic};
    auto const critical = strike_of("8207000007a24159f7b16b66c10201f00a0000000100000000000020410a000000000000000000000001000000000000000000000000000000");
    BOOST_TEST(critical.flags == (strike_flag::reaches | strike_flag::critical | looked_at));
    BOOST_TEST((critical.lines == std::vector{StrikeLine{.schools = 1, .damage = 10}})); // the number 0
    auto const glancing = strike_of("0243000007a24159f7f47866c10201f00400000001000000000000804004000000000000000000000001000000000000000000000000000000");
    BOOST_TEST(glancing.flags == (strike_flag::reaches | strike_flag::glancing | strike_flag::table_dodge | strike_flag::table_parry));
    auto const missed = strike_of("10000000f7b16b66c10201f007a241590000000001000000000000000000000000000000000000000000000000ffffffff0000000000000000");
    BOOST_TEST(missed.flags == strike_flag::miss);
}

BOOST_AUTO_TEST_CASE(official_damage_of_spells)
{
    {
        ScopedVersion const version{Expansion::wotlk};
        auto const critical = damage_of("d9aeec8750f18f706805020695bf00001d1000000000000040000000009f0100000000000000002700000000");
        BOOST_TEST(critical.damage == 4125U);
        BOOST_TEST(critical.resisted == 415); // a tenth of 4,150; 3,735 is left, then made critical
        BOOST_TEST(critical.schools == 0x40);
        BOOST_TEST((critical.flags & spell_damage_flag::critical) != 0U);
        auto const absorbed = damage_of("8fdb9ec60206df0a7016ae8730f51a7d000000000000000000002059040000000000000000000000000400000000");
        BOOST_TEST(absorbed.damage == 0U);
        BOOST_TEST(absorbed.absorbed == 1113U);
    }
    {
        ScopedVersion const version{Expansion::tbc};
        auto const tick = damage_of("df434408fc0630f1075ef42eb32d0000170000002000000000430000000100000000000000000000");
        BOOST_TEST(tick.tick);
        BOOST_TEST(tick.damage == 23U);
        BOOST_TEST(tick.resisted == 67);
        BOOST_TEST(tick.schools == 0x20);
    }
    {
        ScopedVersion const version{Expansion::classic};
        auto const damage = damage_of("f7175965c10201f0070db65d4b000000120000000000000000000000000000000000000500000000");
        BOOST_TEST(damage.schools == 1);
        BOOST_TEST(damage.damage == 18U);
    }
}

// The units have other numbers here.
BOOST_AUTO_TEST_CASE(official_ticks)
{
    auto const tick_of = [](std::string_view hex, std::uint32_t aura) {
        return same_bytes(hex, read_periodic_damage_log, [aura](DamageTick const& tick) {
            BOOST_TEST(tick.aura == aura);
            return write_periodic_damage_log(tick.damage, tick.aura);
        }).damage;
    };
    {
        ScopedVersion const version{Expansion::wotlk};
        BOOST_TEST((tick_of("01050106bebd00000100000003000000090600000000000001000000000000000000000000", 3) ==
                    SpellDamage{.target = 5, .caster = 6, .spell = 48574, .damage = 1545, .schools = 1, .tick = true}));
        BOOST_TEST((tick_of("010501062a46000001000000030000005c0200000000000004000000000000004c00000001", 3) ==
                    SpellDamage{.target = 5, .caster = 6, .spell = 17962, .damage = 604, .schools = 4, .resisted = 76, .tick = true, .flags = spell_damage_flag::critical}));
        BOOST_TEST((tick_of("010501068cc200000100000003000000000000000000000001000000340100000000000000", 3) ==
                    SpellDamage{.target = 5, .caster = 6, .spell = 49804, .damage = 0, .schools = 1, .absorbed = 308, .tick = true}));
        BOOST_TEST((tick_of("01050106b1310000010000000300000045010000f300000001000000000000000000000000", 3) ==
                    SpellDamage{.target = 5, .caster = 6, .spell = 12721, .damage = 325, .overkill = 243, .schools = 1, .tick = true}));
        BOOST_TEST(tick_of("01050106941201000100000059000000061d00000000000010000000000000000000000000", 89).damage == 7430U);
    }
    {
        ScopedVersion const version{Expansion::tbc};
        BOOST_TEST((tick_of("010501064f6a000001000000030000006d000000020000000000000067000000", 3) ==
                    SpellDamage{.target = 5, .caster = 6, .spell = 27215, .damage = 109, .schools = 2, .resisted = 103, .tick = true}));
        BOOST_TEST((tick_of("01050106997e000001000000030000000000000005000000ce06000000000000", 3) ==
                    SpellDamage{.target = 5, .caster = 6, .spell = 32409, .damage = 0, .schools = 5, .absorbed = 1742, .tick = true}));
    }
    ScopedVersion const version{Expansion::classic}; // the number of its school: 3 is nature
    BOOST_TEST((tick_of("0105010666220000" "01000000" "03000000" "0d000000" "03000000" "00000000" "04000000", 3) ==
                SpellDamage{.target = 5, .caster = 6, .spell = 8806, .damage = 13, .schools = 8, .resisted = 4, .tick = true}));
    auto const heal = [] { ScopedVersion const newer{Expansion::wotlk}; return read_periodic_damage_log(from_hex("010501068b00000001000000080000000900000000000000000000000000")); }();
    BOOST_TEST(!heal); // not one that harms
}

BOOST_AUTO_TEST_CASE(every_school_by_its_number_or_its_mask)
{
    for (auto const expansion : all_versions)
    {
        ScopedVersion const version{expansion};
        for (std::uint8_t number = 0; number < 7; ++number)
        {
            auto const mask = static_cast<std::uint8_t>(1U << number);
            auto const bytes = write_spell_damage({.target = 1, .caster = 2, .schools = mask});
            BOOST_TEST(bytes.at(expansion == Expansion::wotlk ? 16 : 12) == (expansion == Expansion::classic ? number : mask));
            BOOST_TEST(read_spell_damage(bytes).value().schools == mask);
            Strike const strike{.lines = {StrikeLine{.schools = mask, .damage = 3}}};
            BOOST_TEST(read_strike(write_strike(strike).value()).value().lines.at(0).schools == mask);
        }
    }
    ScopedVersion const version{Expansion::classic};
    auto bytes = write_spell_damage({});
    bytes.at(10) = 7;
    BOOST_TEST(!read_spell_damage(bytes));
}

BOOST_AUTO_TEST_CASE(what_follows_is_said_even_when_forgotten)
{
    Strike const strike{.units = {1, 2},
        .flags = strike_flag::reaches,
        .total = 5,
        .overkill = 4,
        .lines = {{.damage = 9, .absorbed = 4, .resisted = 3}},
        .blocked = 6,
        .rage = 7};
    for (auto const expansion : all_versions)
    {
        ScopedVersion const version{expansion};
        auto const back = read_strike(write_strike(strike).value()).value();
        BOOST_TEST((back.lines == strike.lines));
        BOOST_TEST(back.blocked == 6U);
        bool const newer = expansion == Expansion::wotlk;
        BOOST_TEST(back.rage.has_value() == newer);
        BOOST_TEST(back.overkill == (newer ? 4U : 0U));
        BOOST_TEST(back.flags == (strike_flag::reaches | strike_flag::blocked |
                                  (newer ? strike_flag::partly_absorbed | strike_flag::partly_resisted | strike_flag::rage : 0U)));
    }
    ScopedVersion const version{Expansion::tbc};
    Strike const gone{.total = 0, .lines = {{.damage = 9, .absorbed = 9}}};
    BOOST_TEST(write_strike(gone).value().at(0) == 0x20);
    Strike const resisted{.total = 0, .lines = {{.damage = 0, .resisted = 9}}};
    BOOST_TEST(write_strike(resisted).value().at(0) == 0x40);
}

BOOST_AUTO_TEST_CASE(what_would_write_over_a_client_is_refused)
{
    for (auto const expansion : all_versions)
    {
        ScopedVersion const version{expansion};
        auto const most = expansion == Expansion::wotlk ? 2U : 5U;
        BOOST_TEST(most_strike_lines() == most);
        Strike strike;
        strike.lines.assign(most, StrikeLine{});
        auto bytes = write_strike(strike).value();
        BOOST_TEST(read_strike(bytes).value().lines.size() == most);
        strike.lines.emplace_back();
        BOOST_TEST(!write_strike(strike));
        strike.lines.clear();
        BOOST_TEST(!write_strike(strike));
        strike.lines.emplace_back();
        strike.state = static_cast<VictimState>(9);
        BOOST_TEST(!write_strike(strike));
        bytes.at(0) |= 1; // the numbers for the developers
        BOOST_TEST(!read_strike(bytes));
        bytes.at(0) = 0;
        bytes.at(expansion == Expansion::wotlk ? 14 : 10) = 255;
        BOOST_TEST(!read_strike(bytes));
    }
}

BOOST_AUTO_TEST_CASE(attacks_begin_and_end)
{
    for (auto const expansion : all_versions)
    {
        ScopedVersion const version{expansion};
        auto const start = same_bytes("0df0ad0b0000000001000000003000f1", read_attack_start, write_attack_start);
        BOOST_TEST(start.attacker == 0x0BADF00DU);
        BOOST_TEST(start.victim == 0xF100300000000001U);
        auto const stop = same_bytes("030df0c10130f101000000", read_attack_stop, write_attack_stop);
        BOOST_TEST(stop.units.attacker == 0xF00DU);
        BOOST_TEST(stop.units.victim == 0xF130000000000001U);
        BOOST_TEST(stop.attacker_died);
        BOOST_TEST(write_attack_stop({}) == std::vector<std::uint8_t>(6, 0), boost::test_tools::per_element());
        BOOST_TEST(same_bytes("0100000000000030", read_attack_swing, write_attack_swing) == 0x3000000000000001U);
        BOOST_TEST(wire(opcode_of(SwingRefusal::not_in_range)).value() == 0x145);
        BOOST_TEST(wire(opcode_of(SwingRefusal::bad_facing)).value() == 0x146);
        BOOST_TEST(wire(opcode_of(SwingRefusal::dead_target)).value() == 0x148);
        BOOST_TEST(wire(opcode_of(SwingRefusal::cant_attack)).value() == 0x149);
    }
}

BOOST_AUTO_TEST_CASE(spells_that_miss)
{
    for (auto const expansion : all_versions)
    {
        ScopedVersion const version{expansion};
        auto const miss = same_bytes("010200000300000000000000000200000004000000000000000205000000000000000b", read_spell_log_miss, write_spell_log_miss);
        BOOST_TEST(miss.spell == 0x201U);
        BOOST_TEST(miss.caster == 3U);
        BOOST_TEST(miss.targets.size() == 2U);
        BOOST_TEST((miss.targets.at(0) == SpellLogMiss::One{4, Miss::resisted}));
        BOOST_TEST((miss.targets.at(1).why == Miss::reflected));
    }
    ScopedVersion const version{Expansion::wotlk};
    // Two that a spell ended; one that the strike of a weapon did.
    auto const two = same_bytes("cf6dd2df018006dfe0641a8e8230f13c9500000002000000a4ea000000820e000000", read_broken_auras, write_broken_auras);
    BOOST_TEST(two.spell == 38204U);
    BOOST_TEST((two.auras == std::vector<BrokenAuras::One>{{60068, false}, {3714, false}}));
    auto const one = same_bytes("db5c12af6830f1cf57ce6a018006000000000001000000f006000001", read_broken_auras, write_broken_auras);
    BOOST_TEST(one.spell == 0U);
    BOOST_TEST((one.auras == std::vector<BrokenAuras::One>{{1776, true}}));
    BOOST_TEST(!read_broken_auras(from_hex("db5c12af6830f1cf57ce6a018006000000000002000000f006000001")));
    // A reason no client has; more of them than there are bytes.
    BOOST_TEST(!read_spell_log_miss(from_hex("01020000030000000000000000010000000400000000000000" "0c")));
    BOOST_TEST(!read_spell_log_miss(from_hex("010200000300000000000000" "00ffffffff" "0400000000000000" "02")));
}

BOOST_AUTO_TEST_CASE(two_players)
{
    // An official strike of 1.10 and one of 2.4.1, of a player on another.
    ScopedVersion const classic{Expansion::classic};
    BOOST_TEST(strike_of("020004000fa62e2a010fc50e2a010500000001000000000000a04005000000000000000000000001000000ffffffff0000000000000000").flags ==
               (strike_flag::reaches | strike_flag::both_players));
    ScopedVersion const tbc{Expansion::tbc};
    BOOST_TEST(strike_of("020002000f6847c4010f0b960c01f1000000010100000000007143f1000000000000000000000001000000ffffffff0000000000000000").flags ==
               (strike_flag::reaches | strike_flag::both_players));
}

BOOST_AUTO_TEST_CASE(who_stops_a_cast)
{
    // As an official server of 3.3.5a wrote it; 2.4.3 reads the same, 1.12.1 the whole GUID of the one that is stopped.
    Interruption const it{.target = 0x0600000002CAB7F6, .caster = 0x06000000020FB5CD, .spell = 2139, .stopped = 47838};
    for (auto const each : {Expansion::tbc, Expansion::wotlk})
    {
        ScopedVersion const version{each};
        BOOST_TEST((write_interruption(it) == from_hex("8fcdb50f02065b0800000100000044000000010000008ff6b7ca0206deba0000")));
    }
    ScopedVersion const classic{Expansion::classic};
    BOOST_TEST((write_interruption(it) == from_hex("8fcdb50f02065b080000010000004400000001000000f6b7ca0200000006deba0000")));
}

BOOST_AUTO_TEST_CASE(what_it_holds)
{
    for (auto const each : all_versions)
    {
        ScopedVersion const version{each};
        BOOST_TEST(read_set_sheathed(write_set_sheathed(2)).value() == 2);
        BOOST_TEST(!read_set_sheathed(write_set_sheathed(3)));
        BOOST_TEST(!read_set_sheathed({}));
    }
}

BOOST_AUTO_TEST_SUITE_END()
