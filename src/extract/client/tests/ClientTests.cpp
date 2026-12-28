// SPDX-License-Identifier: MIT
#include "ClientFixture.h"

#include "extract/client/ClientFiles.h"
#include "extract/client/Table.h"
#include "extract/client/Table.h"

#include <cm/test/TempDir.h>

#include <boost/test/unit_test.hpp>

using namespace cm;
using namespace cm::extract;
using namespace cm::extract::test;

BOOST_AUTO_TEST_SUITE(client)

namespace
{

Bytes text(std::string_view of)
{
    return {of.begin(), of.end()};
}

ClientFiles opened(std::filesystem::path const& dir, std::string const& locale = {})
{
    auto files = ClientFiles::open(dir, locale);
    BOOST_TEST_REQUIRE(files.has_value(), (files ? "" : files.error()));
    return std::move(*files);
}

} // namespace

BOOST_AUTO_TEST_CASE(which_one_it_is)
{
    for (auto const expansion : {link::Expansion::classic, link::Expansion::tbc, link::Expansion::wotlk})
    {
        cm::test::TempDir const dir{"cm_extract"};
        Client{expansion}.write(dir);
        auto const files = opened(dir);
        BOOST_TEST((files.expansion() == expansion));
        BOOST_TEST(files.locale() == (expansion == link::Expansion::classic ? "" : "enUS"));
        BOOST_TEST(files.ignored().empty());
    }
}

// The last patch wins; what it deletes is gone, though an older archive still has it.
BOOST_AUTO_TEST_CASE(the_patches)
{
    cm::test::TempDir const dir{"cm_extract"};
    Client client{link::Expansion::wotlk};
    client.put("common.MPQ", "A\\one", text("base"));
    client.put("common.MPQ", "A\\two", text("base"));
    client.put("common.MPQ", "A\\three", text("base"));
    client.put("patch.MPQ", "A\\one", text("patch"));
    client.put("patch-3.MPQ", "a\\ONE", text("patch 3"));
    client.put("patch-3.MPQ", "A\\two", {}, mpq_flag::deleted);
    client.write(dir);
    auto const files = opened(dir);
    BOOST_TEST((files.read("a\\one").value() == text("patch 3")));
    BOOST_TEST(!files.has("A\\two"));
    BOOST_TEST(!files.read("A\\two").has_value());
    BOOST_TEST((files.read("A/three").value() == text("base")));
    BOOST_TEST(files.names("a\\").size() == 2U);
}

BOOST_AUTO_TEST_CASE(what_lacks_is_said)
{
    cm::test::TempDir const dir{"cm_extract"};
    BOOST_TEST(ClientFiles::open(dir).error().contains("not a client's directory"));
    Client client{link::Expansion::tbc};
    client.archives.erase("expansion.MPQ");
    client.archives["patch-w.MPQ"];
    client.write(dir);
    BOOST_TEST(ClientFiles::open(dir).error().contains("it lacks Data/expansion.MPQ"));
    write_file(dir / "Data" / "expansion.MPQ", make_mpq({}));
    BOOST_TEST((opened(dir).ignored() == std::vector<std::string>{"Data/patch-w.MPQ"}));
    write_file(dir / "Wow.exe", make_program(4, 3, 4, 15595));
    BOOST_TEST(ClientFiles::open(dir).error().contains("4.3.4"));
}

BOOST_AUTO_TEST_CASE(several_languages)
{
    cm::test::TempDir const dir{"cm_extract"};
    Client client{link::Expansion::tbc};
    for (std::string const name : {"locale-", "patch-", "expansion-locale-"})
        client.archives["frFR/" + name + "frFR.MPQ"];
    client.archives["frFR/patch-frFR-2.MPQ"];
    client.write(dir);
    BOOST_TEST(ClientFiles::open(dir).error().contains("enUS, frFR"));
    BOOST_TEST(opened(dir, "FRfr").locale() == "frFR");
    BOOST_TEST(!ClientFiles::open(dir, "deDE").has_value());
}

// A text is read whole, however long, and never past the end of the file.
BOOST_AUTO_TEST_CASE(the_texts_of_a_table)
{
    std::string const text(5000, 'x');
    bytes::Writer w{6000};
    w.u8('W'), w.u8('D'), w.u8('B'), w.u8('C');
    for (std::uint32_t const word : {1U, 3U, 12U, 5006U, 1U, 5002U, 99999U})
        w.u32(word);
    w.u8(0);
    for (char const c : text)
        w.u8(static_cast<std::uint8_t>(c));
    for (char const c : {'\0', 'e', 'n', 'd'}) // the last one is not ended
        w.u8(static_cast<std::uint8_t>(c));
    w.u8('!');
    auto const bytes = std::move(w).take();
    auto const table = Table::parse(bytes);
    BOOST_TEST_REQUIRE(table.has_value(), (table ? "" : table.error()));
    BOOST_TEST(table->string(0, 0) == text);
    BOOST_TEST(table->string(0, 1).empty());
    BOOST_TEST(table->string(0, 2).empty());
}

// 4 294 967 295 records of no byte; and CharBaseInfo's shape, records of two bytes.
BOOST_AUTO_TEST_CASE(tables_of_a_strange_shape)
{
    Bytes const endless{'W', 'D', 'B', 'C', 255, 255, 255, 255, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    BOOST_TEST(Table::parse(endless).error().contains("damaged"));
    Bytes const two{'W', 'D', 'B', 'C', 1, 0, 0, 0, 2, 0, 0, 0, 2, 0, 0, 0, 1, 0, 0, 0, 1, 1, 0};
    BOOST_TEST_REQUIRE(Table::parse(two).has_value());
    BOOST_TEST(Table::parse(two)->u32(0, 0) == 0U);
}

BOOST_AUTO_TEST_SUITE_END()
