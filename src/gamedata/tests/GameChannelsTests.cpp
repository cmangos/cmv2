// SPDX-License-Identifier: MIT
#include "DataFixture.h"

#include "gamedata/GameChannels.h"

using namespace cm::gamedata;
using namespace cm::gamedata::test;
using Names = std::vector<std::string>;
using Numbers = std::vector<std::uint32_t>;

namespace
{

void channel(Data const& data, Expansion version, std::int64_t id, std::int64_t flags, std::string const& pattern, std::string const& short_name)
{
    data.add("dbc_chat_channels", version, {{{"ID", id}, {"Flags", flags}}});
    data.add("dbc_chat_channels", version, {{{"ID", id}, {"Name_lang", pattern}, {"Shortcut_lang", short_name}}}, "enUS");
}

void area(Data const& data, Expansion version, std::int64_t id, std::int64_t parent, std::int64_t flags, std::string const& name)
{
    data.add("dbc_area_table", version, {{{"ID", id}, {"ParentAreaID", parent}, {"Flags", flags}}});
    data.add("dbc_area_table", version, {{{"ID", id}, {"AreaName_lang", name}}}, "enUS");
}

} // namespace

BOOST_AUTO_TEST_SUITE(game_channels)

BOOST_AUTO_TEST_CASE(what_the_social_service_is_given_in_every_version)
{
    for (auto const version : versions)
    {
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
        {
            Data const data;
            channel(data, version, 1, 0x3, "General - %s", "General");
            channel(data, version, 2, 0x3B, "Trade - %s", "Trade");
            channel(data, version, 23, 0x10004, "WorldDefense", "WorldDefense");
            area(data, version, 1637, 0, 0x108, "Orgrimmar");
            area(data, version, 1519, 0, 0x108, "Stormwind City");
            area(data, version, 12, 0, 0x40, "Elwynn Forest");
            area(data, version, 3703, 0, 0x8, "Shattrath City"); // a city, no capital here
            area(data, version, 3459, 0, 0x200, "City");
            area(data, version, 3704, 3487, 0x108, "The Shepherd's Gate"); // a part of a zone, with its flags
            auto const read = GameChannels::read(data.root(), version);
            BOOST_TEST_REQUIRE(read.has_value(), (read ? "" : read.error()));
            auto const& message = read->message();
            BOOST_TEST((message.expansion == version));
            BOOST_TEST(message.city == 3459U);
            BOOST_TEST((message.capitals == Numbers{1519, 1637}));
            BOOST_TEST((message.city_zones == Numbers{1519, 1637, 3703}));
            BOOST_TEST_REQUIRE(message.channels.size() == 3U);
            BOOST_TEST(message.channels[0].number == 1U);
            BOOST_TEST(message.channels[1].flags == 0x3BU);
            BOOST_TEST((message.channels[1].names == Names{"Trade - %s", "Trade"}));
            BOOST_TEST((message.channels[2].names == Names{"WorldDefense"}));
            BOOST_TEST(message.source.find("enUS") != std::string::npos);

            BOOST_TEST((read->name(1, 12, 0) == "General - Elwynn Forest"));
            BOOST_TEST((read->name(2, 3459, 0) == "Trade - City"));
            BOOST_TEST((read->name(23, 0, 0) == "WorldDefense"));
            BOOST_TEST(!read->name(1, 0, 0).has_value());
            BOOST_TEST(!read->name(1, 9999, 0).has_value());
            BOOST_TEST(!read->name(9, 12, 0).has_value());
            BOOST_TEST(!read->name(1, 12, 1).has_value());
            BOOST_TEST((read->flags(2) == 0x3BU));
            BOOST_TEST(!read->flags(9).has_value());
            // By its name; a player's own channel is none.
            auto const found = [&](std::string_view name) {
                auto const it = read->find(name);
                return it ? std::pair{it->number, it->zone} : std::pair{0U, 0U};
            };
            BOOST_TEST((found("General - Elwynn Forest") == std::pair{1U, 12U}));
            BOOST_TEST((found("General - Nowhere") == std::pair{1U, 0U}));
            BOOST_TEST((found("General - The Shepherd's Gate") == std::pair{1U, 0U})); // no zone
            BOOST_TEST((found("Trade - City") == std::pair{2U, 3459U}));
            BOOST_TEST((found("WorldDefense") == std::pair{23U, 0U}));
            for (std::string_view const none : {"General - ", "general - Elwynn Forest", "WorldDefense2", "rp", ""})
                BOOST_TEST((found(none) == std::pair{0U, 0U}), none);
        }
    }
}

// Each client reads and is told the names of its own.
BOOST_AUTO_TEST_CASE(in_every_language_there_is)
{
    GameChannels::Language const english{"enUS", {{1, "General - %s"}}, {{1, "General"}}, {{12, "Elwynn Forest"}}};
    GameChannels::Language const french{"frFR", {{1, "Général - %s"}}, {{1, "Général"}}, {{12, "Forêt d'Elwynn"}}};
    auto const made = GameChannels::of(Expansion::tbc, {{1, 0x3}}, {{12, 0, true}}, {english, french});
    BOOST_TEST_REQUIRE(made.has_value());
    // The patterns first, then the short names.
    BOOST_TEST((made->message().channels[0].names == Names{"General - %s", "Général - %s", "General", "Général"}));
    auto const found = made->find("Général - Forêt d'Elwynn");
    BOOST_TEST_REQUIRE(found.has_value());
    BOOST_TEST(found->zone == 12U);
    BOOST_TEST((made->name(1, 12, found->language) == "Général - Forêt d'Elwynn"));
    BOOST_TEST((made->name(1, 12, 0) == "General - Elwynn Forest"));
}

BOOST_AUTO_TEST_CASE(what_it_refuses)
{
    BOOST_TEST(!GameChannels::of(Expansion::tbc, {{1, 0}, {1, 0}}, {}, {}).has_value());
    BOOST_TEST(!GameChannels::of(Expansion::tbc, {{0, 0}}, {}, {}).has_value());
    std::vector<GameChannels::Channel> many;
    for (std::uint32_t i = 1; i <= 65; ++i)
        many.push_back({i, 0});
    BOOST_TEST(!GameChannels::of(Expansion::tbc, many, {}, {}).has_value());
    cm::test::TempDir const nothing{"cm_gamedata"};
    BOOST_TEST(!GameChannels::read(nothing, Expansion::tbc).has_value());
}

BOOST_AUTO_TEST_SUITE_END()
