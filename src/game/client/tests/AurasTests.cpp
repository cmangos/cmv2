// SPDX-License-Identifier: MIT
// The auras and the proficiencies, as the official servers wrote them.
#include "game/client/packets/Auras.h"
#include "game/client/tables/gen/Tables.h"
#include "game/client/testing/ScopedVersion.h"
#include "game/client/tests/Bytes.h"

#include <boost/test/unit_test.hpp>

#include <vector>

using namespace cm::client;
using testing::from_hex;
using testing::ScopedVersion;

BOOST_AUTO_TEST_SUITE(auras)

// The auras and the proficiencies: the official servers' bytes (2.4.1), the flags of their auras in 1.12.1
// and 2.4.3; an aura of another, with an end.
BOOST_AUTO_TEST_CASE(an_aura_is_told_in_each_version)
{
    using Bytes = std::vector<std::uint8_t>;
    ShownAura stance;
    stance.spell = 2457;
    stance.effects = 1;
    stance.level = 70;
    stance.cancelable = true;
    stance.caster = 0x2DDAC3;
    ShownAura blessing;
    blessing.slot = 2;
    blessing.spell = 0x12345;
    blessing.effects = 7;
    blessing.level = 60;
    blessing.stacks = 3;
    blessing.caster = 5;
    blessing.max_ms = 1800000;
    blessing.left_ms = 256;
    for (auto const expansion : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        ScopedVersion const version{expansion};
        BOOST_TEST((write_set_proficiency(proficiency_weapons, 0x15E5FF) == Bytes{0x02, 0xFF, 0xE5, 0x15, 0x00}));
        BOOST_TEST((write_set_proficiency(proficiency_armours, 0x5F) == Bytes{0x04, 0x5F, 0x00, 0x00, 0x00}));
        BOOST_TEST((write_update_aura_duration(stance) == Bytes{0, 0, 0, 0, 0}));
        BOOST_TEST((write_update_aura_duration(blessing) == Bytes{2, 0, 1, 0, 0}));
    }
    BOOST_TEST((write_set_extra_aura_info(0x2DDAC3, stance) ==
                Bytes{0x07, 0xC3, 0xDA, 0x2D, 0x00, 0x99, 0x09, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0}));
    BOOST_TEST((write_set_extra_aura_info(0x05, blessing) ==
                Bytes{0x01, 0x05, 0x02, 0x45, 0x23, 0x01, 0x00, 0x40, 0x77, 0x1B, 0x00, 0, 1, 0, 0}));
    BOOST_TEST(aura_applications(stance) == 0xFF);
    BOOST_TEST(aura_applications(blessing) == 2);
    auto const flags = [&](Expansion expansion, std::uint8_t effects, bool cancelable, bool own) {
        ScopedVersion const version{expansion};
        ShownAura aura;
        aura.effects = effects;
        aura.cancelable = cancelable;
        return int{aura_flags(aura, own)};
    };
    // 1.12.1: 9 (a stance), 13 (two effects), 15 (three), 11 (the first and the third), 8 (not cancelable).
    BOOST_TEST(flags(Expansion::classic, 1, true, true) == 9);
    BOOST_TEST(flags(Expansion::classic, 3, true, false) == 13);
    BOOST_TEST(flags(Expansion::classic, 7, true, true) == 15);
    BOOST_TEST(flags(Expansion::classic, 5, true, true) == 11);
    BOOST_TEST(flags(Expansion::classic, 1, false, true) == 8);
    BOOST_TEST(flags(Expansion::tbc, 1, true, true) == 0x19);
    BOOST_TEST(flags(Expansion::tbc, 2, true, true) == 0x1A);
    BOOST_TEST(flags(Expansion::tbc, 7, true, true) == 0x1F);
    BOOST_TEST(flags(Expansion::tbc, 1, false, true) == 0x09);
    BOOST_TEST(flags(Expansion::tbc, 1, true, false) == 0x11);
    ScopedVersion const version{Expansion::wotlk};
    std::vector<ShownAura> const both{stance, blessing};
    BOOST_TEST((write_aura_update_all(0x2DDAC3, both) ==
                Bytes{0x07, 0xC3, 0xDA, 0x2D, 0, 0x99, 0x09, 0,    0,    0x19, 70, 0, 2,    0x45, 0x23, 0x01, 0,
                      0x37, 60,   3,    0x01, 5, 0x40, 0x77, 0x1B, 0x00, 0,    1,  0, 0}));
}

// 3.3.5a: a change of some auras alone, one of which goes.
BOOST_AUTO_TEST_CASE(an_aura_changes_or_goes_in_3_3_5a)
{
    ScopedVersion const version{Expansion::wotlk};
    ShownAura stance;
    stance.slot = 1;
    stance.spell = 2457;
    stance.effects = 1;
    stance.level = 70;
    stance.caster = 0x2A;
    ShownAura gone;
    gone.slot = 4;
    gone.level = 9;
    gone.max_ms = 1000;
    std::vector<ShownAura> const changes{gone, stance};
    BOOST_TEST(write_aura_update(0x2A, changes) == from_hex("012a" "0400000000" "0199090000" "19" "46" "00"),
               boost::test_tools::per_element());
    BOOST_TEST(wire(Opcode::SMSG_AURA_UPDATE).value() == 0x496U);
    BOOST_TEST(wire(Opcode::SMSG_AURA_UPDATE_ALL).value() == 0x495U);
}

// 3.2.2a's servers: 0x10 for what helps, 0x80 for what harms.
BOOST_AUTO_TEST_CASE(a_harmful_aura)
{
    ShownAura sting;
    sting.slot = 40;
    sting.spell = 49001;
    sting.effects = 1;
    sting.level = 80;
    sting.caster = 7;
    sting.harmful = true;
    sting.max_ms = 21000;
    sting.left_ms = 15000;
    {
        ScopedVersion const version{Expansion::wotlk};
        BOOST_TEST(int{aura_flags(sting, false)} == 0xA1);
        std::vector<ShownAura> const one{sting};
        BOOST_TEST(write_aura_update(9, one) == from_hex("0109" "28" "69bf0000" "a1" "50" "00" "0107" "08520000" "983a0000"),
                   boost::test_tools::per_element());
        BOOST_TEST(int{aura_slots()} == 255);
    }
    ScopedVersion const version{Expansion::tbc};
    BOOST_TEST(int{aura_flags(sting, false)} == 0x01);
    BOOST_TEST(sting.slot >= buff_slots());
    BOOST_TEST(int{aura_slots()} == 56);
    std::vector<ShownAura> const two{sting, sting};
    BOOST_TEST(write_init_extra_aura_info(9, two) ==
                   from_hex("0109" "28" "69bf0000" "08520000" "983a0000" "28" "69bf0000" "08520000" "983a0000"),
               boost::test_tools::per_element());
    BOOST_TEST(write_clear_extra_aura_info(9, 49001) == from_hex("0109" "69bf0000"), boost::test_tools::per_element());
    ScopedVersion const older{Expansion::classic};
    BOOST_TEST(int{aura_slots()} == 48);
}

BOOST_AUTO_TEST_SUITE_END()
