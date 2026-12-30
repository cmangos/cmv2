// SPDX-License-Identifier: MIT
// The title one bears, its helm, its cloak.
#include "SheetPlay.h"

#include "game/client/packets/Looks.h"
#include "map/world/Titles.h"

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;

namespace
{

struct Titled : Sheet
{
    using Sheet::Sheet;
    void choose(std::int32_t bit) { ask_of_it(Opcode::CMSG_SET_TITLE, client::write_set_title(bit)); }
    [[nodiscard]] std::uint32_t borne() const { return field(Field::PLAYER_CHOSEN_TITLE); }
};

} // namespace

BOOST_AUTO_TEST_SUITE(titles)

BOOST_AUTO_TEST_CASE(a_title_is_given_borne_and_lost)
{
    for (auto const expansion : {Expansion::tbc, Expansion::wotlk})
    {
        Titled p{expansion};
        p.choose(46); // not its own
        BOOST_TEST(p.borne() == 0U);
        p.command(".title explorer");
        BOOST_TEST(p.lines() == "Player the Explorer (78): yours.|");
        BOOST_TEST((p.heard(Opcode::SMSG_TITLE_EARNED) == std::vector<Bytes>{{46, 0, 0, 0, 1, 0, 0, 0}}));
        BOOST_TEST(p.client.word(1, Field::PLAYER__FIELD_KNOWN_TITLES, 1) == 1U << 14);
        BOOST_TEST(p.borne() == 0U); // its player chooses
        p.command(".title 78");
        BOOST_TEST(p.lines() == "Player the Explorer (78): yours already.|");
        BOOST_TEST(p.heard(Opcode::SMSG_TITLE_EARNED).empty());
        p.choose(46);
        BOOST_TEST(p.client.word(1, Field::PLAYER_CHOSEN_TITLE) == 46U);

        // There again at its next entry.
        auto const kept = p.state();
        BOOST_TEST((kept.rows.character_bits->known_titles == std::vector<std::uint8_t>{0, 0, 0, 0, 0, 0x40}));
        BOOST_TEST(kept.rows.character_sheet->chosen_title == 46);
        p.again(kept);
        BOOST_TEST(p.borne() == 46U);
        BOOST_TEST(p.field(Field::PLAYER__FIELD_KNOWN_TITLES, 1) == 1U << 14);
        BOOST_TEST((p.state().rows == kept.rows));

        p.choose(-1); // none
        BOOST_TEST(p.borne() == 0U);
        BOOST_TEST(p.state().rows.character_sheet->chosen_title == 0);
        p.choose(46);
        p.choose(47); // not its own: as it was
        BOOST_TEST(p.borne() == 46U);
        p.command(".title private");
        p.command(".title remove explorer");
        BOOST_TEST(p.lines() == "Player the Explorer (78): yours no more.|");
        BOOST_TEST((p.heard(Opcode::SMSG_TITLE_EARNED) == std::vector<Bytes>{{46, 0, 0, 0, 0, 0, 0, 0}}));
        BOOST_TEST(p.borne() == 0U);
        BOOST_TEST(p.state().rows.character_sheet->chosen_title == 0);
        BOOST_TEST((p.state().rows.character_bits->known_titles == std::vector<std::uint8_t>{2})); // no zero at its end
        p.command(".title remove 78");
        BOOST_TEST(p.lines() == "Player the Explorer (78): it was not yours.|");
        p.ask_of_it(Opcode::CMSG_SET_TITLE, {1});
        BOOST_TEST(p.borne() == 0U);
    }
}

BOOST_AUTO_TEST_CASE(those_of_3_3_5a_go_further)
{
    Titled p{Expansion::wotlk};
    p.command(".title 140");
    BOOST_TEST(p.field(Field::PLAYER__FIELD_KNOWN_TITLES2, 0) == 1U << 12);
    p.choose(140);
    BOOST_TEST(p.borne() == 140U);
    p.choose(2'000'000'000);
    BOOST_TEST(p.borne() == 140U);
}

// Its client would end, or show anything.
BOOST_AUTO_TEST_CASE(a_title_without_words_is_not_shown)
{
    for (auto const expansion : {Expansion::tbc, Expansion::wotlk})
    {
        auto who = character();
        who.rows.character_bits.emplace().known_titles = {0xFF};
        who.rows.character_sheet->chosen_title = 5;
        Titled p{expansion, who};
        BOOST_TEST(p.borne() == 0U);
        p.choose(6);
        BOOST_TEST(p.borne() == 0U);
        BOOST_TEST((p.state().rows == who.rows));
        p.choose(1);
        BOOST_TEST(p.borne() == 1U);
        // Without the client's data, what it has is what is known.
        Titled bare{expansion, who, Sheet::With::no_client_data};
        BOOST_TEST(bare.borne() == 5U);
        bare.command(".title 78");
        BOOST_TEST(bare.lines().contains("cm extract"));
        // Not its own: not shown.
        who.rows.character_bits->known_titles = {2};
        BOOST_TEST((Titled{expansion, who}.borne()) == 0U);
    }
}

BOOST_AUTO_TEST_CASE(a_command_says_what_it_finds)
{
    auto who = character();
    who.identity.gender = 1;
    Titled p{Expansion::wotlk, who};
    p.command(".title lord");
    BOOST_TEST(p.lines() == "Lady Player (79): yours.|");
    p.command(".title the");
    BOOST_TEST(p.lines() == "Which one?|Player the Explorer (78)|Player the Kingslayer (140)|");
    p.command(".title nobody");
    BOOST_TEST(p.lines() == "There is no such title.|");
    p.command(".title");
    BOOST_TEST(p.lines().starts_with(".title [remove]"));
    Titled old{Expansion::classic};
    old.command(".title 1");
    BOOST_TEST(old.lines().contains("no titles"));
    BOOST_TEST(!old.state().rows.character_bits.has_value());
}

// Before 3.3.5a, the other way; since, as it says, whatever it was.
BOOST_AUTO_TEST_CASE(a_helm_and_a_cloak_are_hidden)
{
    in_each_version([](Expansion expansion) {
        Titled p{expansion};
        bool const toggles = expansion != Expansion::wotlk;
        auto const flags = [&] { return p.client.word(1, Field::PLAYER_FLAGS); };
        auto const ask = [&](bool helm, bool shown) {
            if (toggles)
                p.ask_of_it(helm ? Opcode::CMSG_TOGGLE_HELM : Opcode::CMSG_TOGGLE_CLOAK, {});
            else
                p.ask_of_it(helm ? Opcode::CMSG_SHOWING_HELM : Opcode::CMSG_SHOWING_CLOAK, {static_cast<std::uint8_t>(shown ? 1 : 0)});
        };
        BOOST_TEST(flags() == 0U);
        ask(true, false);
        BOOST_TEST(flags() == 0x400U); // in this very turn
        ask(false, false);
        BOOST_TEST(flags() == 0xC00U);
        ask(true, true);
        BOOST_TEST(flags() == 0x800U);
        if (!toggles)
        {
            ask(false, false); // said twice
            BOOST_TEST(flags() == 0x800U);
        }
        auto const kept = p.state();
        BOOST_TEST(kept.rows.character_sheet->cloak_hidden);
        BOOST_TEST(!kept.rows.character_sheet->helm_hidden);
        // Another's packet: nothing.
        p.ask_of_it(toggles ? Opcode::CMSG_TOGGLE_CLOAK : Opcode::CMSG_SHOWING_CLOAK, {1, 1});
        BOOST_TEST(flags() == 0x800U);
        p.again(kept);
        BOOST_TEST(flags() == 0x800U);
        ask(false, true);
        BOOST_TEST(flags() == 0U);
    });
}

BOOST_AUTO_TEST_SUITE_END()
