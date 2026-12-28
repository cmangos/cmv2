// SPDX-License-Identifier: MIT
#include "TableFixture.h"

#include "extract/client/Table.h"
#include "extract/db/Texts.h"

#include <cm/test/TempDir.h>

#include <boost/test/unit_test.hpp>

using namespace cm;
using namespace cm::extract;
using namespace cm::extract::db;
using namespace cm::extract::db::test;

BOOST_AUTO_TEST_SUITE(texts)

namespace
{

cm::expected<Language, std::string> language(Client const& client)
{
    cm::test::TempDir const dir{"cm_extract"};
    client.write(dir);
    auto const files = ClientFiles::open(dir);
    BOOST_TEST_REQUIRE(files.has_value(), (files ? "" : files.error()));
    return language_of(*files);
}

// AreaTable of 1.12.1, one zone named in each of these slots, a second one in the first of them if `more`.
Bytes zones(std::vector<std::uint32_t> const& slots, bool more = false)
{
    TableFile file;
    for (std::uint32_t id = 1; id <= (more ? 2U : 1U); ++id)
    {
        std::vector<std::uint32_t> words(25);
        words[0] = id;
        for (auto const slot : slots)
            if (id == 1 || slot == slots.front())
                words[11 + slot] = file.string("Zone");
        file.record(words);
    }
    return file.bytes(100, 25);
}

} // namespace

BOOST_AUTO_TEST_CASE(strings_are_read_whole)
{
    TableFile file;
    std::string const longest(5000, 'x');
    auto const a = file.string("désarmé(e)");
    auto const b = file.string(longest);
    auto const bytes = file.bytes(4, 1);
    Strings const strings{bytes};
    BOOST_TEST(strings.at(0).value() == "");
    BOOST_TEST(strings.at(a).value() == "désarmé(e)");
    BOOST_TEST(strings.at(b).value() == longest);
    BOOST_TEST(strings.at(b + 4999).value() == "x");
    BOOST_TEST(strings.at(b + 5000).value() == "");
}

BOOST_AUTO_TEST_CASE(damaged_strings_are_said)
{
    TableFile file;
    auto const bad = file.string("\xE9t\xE9"); // Latin-1
    auto const open = file.string("open");
    file.strings().pop_back();
    auto const bytes = file.bytes(4, 1);
    Strings const strings{bytes};
    BOOST_TEST(strings.at(bad).error().contains("is not UTF-8"));
    BOOST_TEST(strings.at(open).error().contains("does not end"));
    BOOST_TEST(strings.at(open + 4).error().contains("is out of the file"));
    BOOST_TEST(strings.at(0xFFFFFFFF).error().contains("is out of the file"));
}

BOOST_AUTO_TEST_CASE(the_directory_tells_the_language)
{
    constexpr auto tbc = link::Expansion::tbc;
    for (auto const& [name, slot] : std::map<std::string, std::uint16_t>{{"enUS", 0}, {"enGB", 0}, {"koKR", 1}, {"frFR", 2},
             {"deDE", 3}, {"zhCN", 4}, {"zhTW", 5}, {"esES", 6}, {"esMX", 7}, {"ruRU", 8}})
    {
        // Named elsewhere: the directory is what counts.
        auto const found = language(made_client(tbc, name, 9, "a", 1));
        BOOST_TEST_REQUIRE(found.has_value(), (found ? "" : found.error()));
        BOOST_TEST(found->name == name);
        BOOST_TEST(found->slot == slot);
    }
    auto const other = language(made_client(tbc, "enTW", 5, "a", 1));
    BOOST_TEST(other.value().name == "enTW");
    BOOST_TEST(other.value().slot == 5U);
}

BOOST_AUTO_TEST_CASE(the_zones_tell_that_of_1_12_1)
{
    Client client{link::Expansion::classic};
    BOOST_TEST(language(client).error().contains("AreaTable"));
    client.table("AreaTable", zones({2}));
    BOOST_TEST(language(client).value().name == "frFR");
    BOOST_TEST(language(client).value().slot == 2U);
    client.table("AreaTable", zones({0}));
    BOOST_TEST(language(client).value().name == "enUS");
    client.table("AreaTable", zones({3, 0}, true)); // a few left in another
    BOOST_TEST(language(client).value().name == "deDE");
    client.table("AreaTable", zones({3, 0}));
    BOOST_TEST(language(client).error().contains("in several"));
    client.table("AreaTable", zones({}));
    BOOST_TEST(language(client).error().contains("no name"));
}

BOOST_AUTO_TEST_SUITE_END()
