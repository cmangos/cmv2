// SPDX-License-Identifier: MIT
#include "extract/CommandLine.h"

#include <boost/test/unit_test.hpp>

using namespace cm::extract;

BOOST_AUTO_TEST_SUITE(the_command_line)

namespace
{

std::vector<Part> const some{{parts::database, {}}, {parts::icons, {}}};

Asked asked(std::vector<std::string> const& words)
{
    return parse(words, some);
}

std::string refused(std::vector<std::string> const& words)
{
    auto const answer = asked(words);
    BOOST_TEST_REQUIRE(std::holds_alternative<Answer>(answer));
    BOOST_TEST(std::get<Answer>(answer).is_error);
    return std::get<Answer>(answer).text;
}

} // namespace

BOOST_AUTO_TEST_CASE(what_is_asked)
{
    auto const all = std::get<ExtractOptions>(asked({"--client", "a b", "--client=c", "--out", "\xC3\xA9", "--only", "icons,database",
                                                     "--locale", "frFR", "--threads", "3"}));
    BOOST_TEST((all.clients == std::vector<std::filesystem::path>{"a b", "c"}));
    BOOST_TEST((all.out == std::filesystem::path{u8"\u00E9"}));
    BOOST_TEST((all.only == std::vector<std::string>{"icons", "database"}));
    BOOST_TEST(all.locale == "frFR");
    BOOST_TEST(all.threads == 3U);
    auto const least = std::get<ExtractOptions>(asked({"--client", "a"}));
    BOOST_TEST(least.out.empty());
    BOOST_TEST(least.only.empty());
    BOOST_TEST(least.threads >= 1U);
}

BOOST_AUTO_TEST_CASE(what_is_not_understood)
{
    BOOST_TEST(refused({}).contains("usage: cm_extract"));
    BOOST_TEST(refused({"--out", "x"}).contains("--client is needed"));
    BOOST_TEST(refused({"--client"}).contains("--client needs a value"));
    BOOST_TEST(refused({"--client", "--out", "x"}).contains("--client needs a value"));
    BOOST_TEST(refused({"--client", "a", "--out", "x", "--out", "y"}).contains("--out is given twice"));
    BOOST_TEST(refused({"--client", "a", "more"}).contains("'more' is not understood"));
    BOOST_TEST(refused({"--client", "a", "--only", "icons,sounds"}).contains("'sounds' is not one of database,icons"));
    BOOST_TEST(refused({"--client", "a", "--only", "icons,"}).contains("'' is not one of"));
    for (auto const* const threads : {"0", "65", "3x", "-1"})
        BOOST_TEST(refused({"--client", "a", "--threads", threads}).contains("from 1 to 64"));
    auto const help = std::get<Answer>(asked({"--help"}));
    BOOST_TEST(!help.is_error);
    BOOST_TEST(help.text.contains("database,icons"));
}

BOOST_AUTO_TEST_CASE(what_is_shown)
{
    PartDone database;
    database.part = "database";
    database.files = 2;
    database.bytes = 3U << 20;
    database.notes = {"patch-w"};
    PartDone icons;
    icons.part = "icons";
    icons.error = "no icons";
    auto maps = database;
    maps.part = "maps";
    maps.up_to_date = true;
    PartDone const all[] = {database, icons, maps};
    BOOST_TEST(report(all) == "classic database: done, 2 files, 3.0 MiB, in \n"
                              "classic icons: NOT made: no icons\n"
                              "classic maps: up to date, 2 files, 3.0 MiB, in \n"
                              "note, classic: patch-w\n");
}

BOOST_AUTO_TEST_SUITE_END()
