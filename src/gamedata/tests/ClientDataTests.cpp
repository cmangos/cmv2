// SPDX-License-Identifier: MIT
#include "DataFixture.h"

#include "gamedata/CharacterRules.h"
#include "gamedata/Spells.h"

#include <cm/paths/Paths.h>

#include <fstream>
#include <limits>

using namespace cm::gamedata;
using namespace cm::gamedata::test;

namespace
{

constexpr auto classic = Expansion::classic;
constexpr auto tbc = Expansion::tbc;
constexpr auto wotlk = Expansion::wotlk;

constexpr std::int64_t largest = std::numeric_limits<std::uint32_t>::max();

// Descriptions that are wrong, each in its way.
struct Misnamed
{
    std::uint32_t id = 0;
    std::uint32_t flags = 0;
    std::array<std::uint32_t, 2> no{};
    static constexpr auto table()
    {
        return describe("dbc_chr_races", column<&Misnamed::flags>("Flag"), column<&Misnamed::no>("Flags"));
    }
};
struct NoSuchTable
{
    std::uint32_t id = 0;
    std::uint32_t flags = 0;
    static constexpr auto table() { return describe("dbc_nothing", column<&NoSuchTable::flags>("Flags")); }
};
struct NotNullable
{
    std::uint32_t id = 0;
    std::uint32_t expansion = 0;
    static constexpr auto table() { return describe("dbc_chr_races", column<&NotNullable::expansion>("Required_expansion")); }
};
struct TextAsNumber
{
    std::uint32_t id = 0;
    std::uint32_t name = 0;
    static constexpr auto table() { return describe("dbc_chr_races", column<&TextAsNumber::name>("Name_lang")); }
};
struct RealAsInteger
{
    std::uint32_t id = 0;
    std::uint32_t speed = 0;
    static constexpr auto table() { return describe("dbc_spell", column<&RealAsInteger::speed>("Speed")); }
};

// All the kinds of members.
struct Kinds
{
    enum class Power : std::int8_t
    {
        health = -2,
        mana = 0,
    };
    std::uint32_t id = 0;
    std::uint32_t attributes = 0;
    Power power = Power::mana;
    std::int16_t equipped = 0;
    bool cooldown = false;
    double speed = 0;
    std::array<float, 3> per_level{};
    std::array<std::int32_t, 3> points{};
    std::uint8_t school = 77;
    std::string_view name;
    static constexpr auto table()
    {
        return describe("dbc_spell", column<&Kinds::attributes>("Attributes"), column<&Kinds::power>("PowerType"),
                        column<&Kinds::equipped>("EquippedItemClass"), column<&Kinds::cooldown>("Category"),
                        column<&Kinds::speed>("Speed"), column<&Kinds::per_level>("EffectRealPointsPerLevel"),
                        column<&Kinds::points>("EffectBasePoints"), column<&Kinds::school>("School").nullable(),
                        column<&Kinds::name>("Name_lang"));
    }
};

std::string not_opened(Data const& data, Expansion version)
{
    auto const client = data.open(version);
    BOOST_TEST_REQUIRE(!client.has_value());
    return client.error();
}

// The command, whole, as it is to be typed.
void says_the_command(std::string const& text, Data const& data, std::string const& client)
{
    says(text, "cm_extract --client \"<the folder of your " + client + " client>\" --out \"" + cm::paths::to_utf8(data.root()) +
                   "\" --only database");
}

} // namespace

BOOST_AUTO_TEST_SUITE(client_data)

// Its columns exist, under these names and of these kinds, in the file as cm_extract makes it today.
BOOST_AUTO_TEST_CASE(every_table_is_as_described)
{
    Data const data;
    for (auto const version : versions)
    {
        auto client = data.open(version);
        BOOST_TEST_REQUIRE(client.has_value(), (client ? "" : client.error()));
        BOOST_TEST((client->version() == version));
        auto const characters = CharacterData::read(*client);
        BOOST_TEST_REQUIRE(characters.has_value(), (characters ? "" : characters.error()));
        BOOST_TEST((characters->version == version));
        auto const spells = client->read<Spell>();
        BOOST_TEST_REQUIRE(spells.has_value(), (spells ? "" : spells.error()));
        BOOST_TEST(spells->size() == 0U);
    }
}

BOOST_AUTO_TEST_CASE(every_kind_of_value)
{
    Data const data;
    data.add("dbc_spell", wotlk,
             {{{"ID", largest}, {"Attributes", largest}, {"PowerType", -2}, {"EquippedItemClass", -1}, {"Category", 1}, {"Speed", 24.5},
               {"EffectRealPointsPerLevel_0", 0.5}, {"EffectRealPointsPerLevel_2", -2.25}, {"EffectBasePoints_1", -90000001},
               {"EffectBasePoints_2", 5}},
              {{"ID", 3}}});
    data.add("dbc_spell", classic, {{{"ID", 3}, {"School", 6}}});
    data.add("dbc_spell", wotlk, {{{"ID", largest}, {"Name_lang", "Éclair"}}, {{"ID", 3}, {"Name_lang", ""}}}, "enUS");
    data.add("dbc_spell", classic, {{{"ID", 3}, {"Name_lang", "Three"}}}, "enUS");

    auto const spells = data.read<Kinds>(wotlk);
    BOOST_TEST_REQUIRE(spells.size() == 2U);
    auto const* const spell = spells.find(static_cast<std::uint32_t>(largest));
    BOOST_TEST_REQUIRE(spell != nullptr);
    BOOST_TEST(spell->attributes == largest);
    BOOST_TEST((spell->power == Kinds::Power::health));
    BOOST_TEST(spell->equipped == -1);
    BOOST_TEST(spell->cooldown);
    BOOST_TEST(spell->speed == 24.5);
    BOOST_TEST((spell->per_level == std::array{0.5F, 0.0F, -2.25F}));
    BOOST_TEST((spell->points == std::array{0, -90000001, 5}));
    BOOST_TEST(spell->school == 77); // 3.3.5a has it not: as the structure says
    BOOST_TEST(spell->name == "Éclair");
    BOOST_TEST(spells.find(3)->name.empty());
    BOOST_TEST(!spells.find(3)->cooldown);
    BOOST_TEST(spells.find(4) == nullptr);

    // The other version, with the same id.
    auto const olds = data.read<Kinds>(classic);
    BOOST_TEST_REQUIRE(olds.size() == 1U);
    BOOST_TEST(olds.find(3)->school == 6);
    BOOST_TEST(olds.find(3)->name == "Three");
    BOOST_TEST(data.read<Kinds>(tbc).size() == 0U);
}

BOOST_AUTO_TEST_CASE(a_value_too_large_is_an_error)
{
    struct Case
    {
        char const* column;
        std::int64_t value;
        Expansion version;
    };
    for (auto const& [column, value, version] :
         std::vector<Case>{{"PowerType", -129, wotlk}, {"PowerType", 128, wotlk}, {"EquippedItemClass", 40000, wotlk},
                           {"Category", 2, wotlk}, {"School", 256, classic}, {"School", -1, classic}, {"EffectBasePoints_2", largest, wotlk}})
    {
        Data const data;
        data.add("dbc_spell", version, {{{"ID", 133}, {column, value}}});
        says(data.refused<Kinds>(version), std::string{"dbc_spell."} + column + ", row 133: " + std::to_string(value) + " does not fit");
    }
}

BOOST_AUTO_TEST_CASE(the_language_asked_then_english_then_any)
{
    Data const data;
    data.add("dbc_chr_races", tbc, {{{"ID", 1}}, {{"ID", 2}}, {{"ID", 3}}, {{"ID", 4}}, {{"ID", 5}}});
    auto const named = [&](std::string const& locale, std::vector<int> const& ids) {
        std::vector<Values> rows;
        for (auto const id : ids)
            rows.push_back({{"ID", id}, {"Name_lang", locale + std::to_string(id)}});
        data.add("dbc_chr_races", tbc, rows, locale);
    };
    named("deDE", {1, 2, 3, 4});
    named("enUS", {1, 2, 3});
    named("frFR", {0, 2, 9}); // 0 and 9: another client's
    named("ruRU", {4});
    auto const names = [&](std::string_view language) {
        std::string out;
        for (auto const table = data.read<ChrRace>(tbc, language); auto const& row : table.rows())
            out += std::string{row.name} + ",";
        return out;
    };
    BOOST_TEST(names("frFR") == "enUS1,frFR2,enUS3,deDE4,,");
    BOOST_TEST(names("enUS") == "enUS1,enUS2,enUS3,deDE4,,");
    BOOST_TEST(names("ruRU") == "enUS1,enUS2,enUS3,ruRU4,,");
    BOOST_TEST(names("koKR") == "enUS1,enUS2,enUS3,deDE4,,");
    auto const client = data.open(tbc, "frFR");
    BOOST_TEST_REQUIRE(client.has_value());
    auto const languages = client->languages();
    BOOST_TEST((std::vector<std::string>{languages.begin(), languages.end()} == std::vector<std::string>{"frFR", "enUS", "deDE", "ruRU"}));
    BOOST_TEST(data.open(wotlk, "frFR")->languages().size() == 1U); // each version has its own
}

// A name a language leaves empty is so on purpose (the feminine that is as the masculine).
BOOST_AUTO_TEST_CASE(an_empty_text_is_one)
{
    Data const data;
    data.add("dbc_chr_races", tbc, {{{"ID", 1}}});
    data.add("dbc_chr_races", tbc, {{{"ID", 1}, {"Name_lang", "Human"}}}, "enUS");
    data.add("dbc_chr_races", tbc, {{{"ID", 1}, {"Name_lang", ""}}}, "frFR");
    BOOST_TEST(data.read<ChrRace>(tbc, "frFR").find(1)->name.empty());
}

BOOST_AUTO_TEST_CASE(the_tables_outlive_the_database)
{
    Data const data;
    data.add("dbc_chr_races", tbc, {{{"ID", 1}}});
    data.add("dbc_chr_races", tbc, {{{"ID", 1}, {"Name_lang", "A name too long to be kept in the string itself"}}}, "enUS");
    auto const table = data.read<ChrRace>(tbc);
    fs::remove(data.file());
    BOOST_TEST(table.find(1)->name == "A name too long to be kept in the string itself");
}

// cm_extract may be at work while a server starts: all is as at the moment it was opened.
BOOST_AUTO_TEST_CASE(all_of_one_moment)
{
    Data const data;
    data.add("dbc_chr_races", tbc, {{{"ID", 1}}});
    data.add("dbc_chr_classes", tbc, {{{"ID", 1}}});
    auto client = data.open(tbc);
    BOOST_TEST_REQUIRE(client.has_value());
    BOOST_TEST(client->read<ChrRace>()->size() == 1U);
    data.add("dbc_chr_classes", tbc, {{{"ID", 2}}});
    BOOST_TEST(client->read<ChrClass>()->size() == 1U);
    BOOST_TEST(data.read<ChrClass>(tbc).size() == 2U);
}

BOOST_AUTO_TEST_CASE(what_lacks_is_told_with_the_command)
{
    {
        Data const data;
        fs::remove(data.root() / "tbc" / "database.txt");
        auto const error = not_opened(data, tbc);
        says(error, "the database of tbc are not there");
        says_the_command(error, data, "2.4.3");
        BOOST_TEST(data.open(wotlk).has_value());
    }
    {
        Data const data;
        fs::remove(data.file());
        says_the_command(not_opened(data, classic), data, "1.12.1");
        BOOST_TEST(!fs::exists(data.file())); // never made by who reads it
    }
    {
        Data const data;
        write_manifest(data.root(), wotlk, cm::extract::parts::database.format - 1);
        auto const error = not_opened(data, wotlk);
        says(error, "older");
        says_the_command(error, data, "3.3.5a");
    }
    { // The manifest of one, the file of another.
        Data const data;
        data.sql("UPDATE meta_build_info SET value = '3' WHERE key = 'schema_version'");
        auto const error = not_opened(data, wotlk);
        says(error, "made by another cm_extract (format 3, ");
        says_the_command(error, data, "3.3.5a");
    }
    {
        Data const data;
        data.sql("DELETE FROM meta_locale_index WHERE expansion_mask = 4");
        auto const error = not_opened(data, wotlk);
        says(error, "it has nothing of wotlk");
        says_the_command(error, data, "3.3.5a");
        BOOST_TEST(data.open(tbc).has_value());
    }
    {
        Data const data;
        data.sql("PRAGMA application_id = 5");
        says(not_opened(data, tbc), "not cm_extract's");
    }
    {
        Data const data;
        std::ofstream{data.file(), std::ios::binary} << std::string(9000, 'x');
        auto const error = not_opened(data, tbc);
        says(error, "Move it away");
        says_the_command(error, data, "2.4.3");
    }
}

BOOST_AUTO_TEST_CASE(damage_is_seen)
{
    std::vector<Values> rows;
    for (int id = 1; id <= 3000; ++id)
        rows.push_back({{"ID", id}, {"FactionID", id}});
    {
        Data const data;
        data.add("dbc_chr_races", tbc, rows);
        data.sql("DELETE FROM dbc_chr_races WHERE ID = 7");
        auto const error = data.refused<ChrRace>(tbc);
        says(error, "dbc_chr_races: 2999 rows, and 3000 were written: it seems damaged");
        says_the_command(error, data, "2.4.3");
        data.sql("INSERT INTO dbc_chr_races SELECT * FROM dbc_chr_races WHERE 0; "
                 "UPDATE meta_table_info SET row_count = 2998 WHERE table_name = 'dbc_chr_races' AND expansion_mask = 2");
        says(data.refused<ChrRace>(tbc), "2999 rows, and 2998 were written");
    }
    for (std::string const id : {"5000000000", "-1"})
    {
        Data const data;
        data.add("dbc_chr_races", tbc, {{{"ID", 1}}});
        data.sql("UPDATE dbc_chr_races SET ID = " + id);
        says(data.refused<ChrRace>(tbc), "dbc_chr_races: a row " + id + ": it seems damaged");
    }
    { // The texts too.
        Data const data;
        data.add("dbc_chr_races", tbc, {{{"ID", 1}}, {{"ID", 2}}});
        data.add("dbc_chr_races", tbc, {{{"ID", 1}}, {{"ID", 2}}}, "enUS");
        data.sql("DELETE FROM dbc_chr_races_locale WHERE ID = 2");
        says(data.refused<ChrRace>(tbc), "dbc_chr_races_locale, enUS: 1 rows, and 2 were written");
    }
    { // Its end lost.
        Data const data;
        data.add("dbc_chr_races", tbc, rows);
        fs::resize_file(data.file(), fs::file_size(data.file()) - 65536);
        auto client = data.open(tbc);
        auto const why = client ? client->read<ChrRace>().error() : client.error();
        says(why, "it seems damaged");
        says_the_command(why, data, "2.4.3");
    }
}

BOOST_AUTO_TEST_CASE(a_wrong_description_is_told)
{
    Data const data;
    data.add("dbc_chr_races", tbc, {{{"ID", 1}}});
    says(data.refused<Misnamed>(tbc), "dbc_chr_races has no Flag, Flags_0, Flags_1:");
    says(data.refused<NoSuchTable>(tbc), "dbc_nothing has no Flags:");
    says(data.refused<NotNullable>(tbc), "dbc_chr_races.Required_expansion is not in every version of the game");
    says(data.refused<TextAsNumber>(tbc), "dbc_chr_races_locale.Name_lang is TEXT, and this program reads it as INTEGER");
    says(data.refused<RealAsInteger>(tbc), "dbc_spell.Speed is REAL, and this program reads it as INTEGER");
}

BOOST_AUTO_TEST_SUITE_END()
