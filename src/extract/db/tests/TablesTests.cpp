// SPDX-License-Identifier: MIT
#include "TableFixture.h"

#include "extract/client/ClientFiles.h"
#include "extract/manifest/Manifest.h"

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <format>
#include <set>

using namespace cm;
using cm::extract::lower;
using namespace cm::extract::db;
using namespace cm::extract::db::test;

BOOST_AUTO_TEST_SUITE(client_tables)

namespace
{

Column column(std::string_view table, std::string_view name)
{
    auto const spec = std::ranges::find(tables(), table, &TableSpec::name);
    BOOST_TEST_REQUIRE((spec != tables().end()));
    for (bool const texts : {false, true})
        for (auto const& c : columns_of(*spec, texts))
            if (c.name == name)
                return c;
    BOOST_FAIL("no column " << table << "." << name);
    return {};
}

} // namespace

// In every version, each column is in the record, after the id, and no two are at the same place.
BOOST_AUTO_TEST_CASE(they_hold_together)
{
    for (auto const& spec : tables())
        for (auto const expansion : versions)
            BOOST_TEST_CONTEXT(spec.name << ", " << link::to_string(expansion))
            {
                auto const v = static_cast<std::size_t>(expansion);
                if (spec.size[v] == none)
                    continue;
                std::set<unsigned> taken; // bytes
                if (spec.ids == Ids::in_file)
                    taken = {0, 1, 2, 3};
                std::set<std::string> names{"expansion_mask", "locale", "id"}; // SQLite does not tell the cases apart
                unsigned packed = 0;
                for (bool const texts : {false, true})
                    for (auto const& c : columns_of(spec, texts))
                        BOOST_TEST_CONTEXT(c.name)
                        {
                            BOOST_TEST(names.insert(lower(c.name)).second);
                            if (c.at[v] == none)
                                continue;
                            packed += c.kind == Kind::byte ? 1 : 0;
                            auto const size = texts ? 4U * (languages_of(expansion) + 1U) : c.kind == Kind::byte ? 1U : 4U;
                            BOOST_TEST(c.at[v] + size <= spec.size[v]);
                            for (unsigned at = c.at[v]; at < c.at[v] + size; ++at)
                                BOOST_TEST(taken.insert(at).second);
                        }
                BOOST_TEST(packed <= spec.packed);
                BOOST_TEST((spec.size[v] + 3U * spec.packed) % 4 == 0U);
            }
}

BOOST_AUTO_TEST_CASE(columns_in_a_row)
{
    BOOST_TEST((column("dbc_char_start_outfit", "ItemID_11").at == PerVersion<std::uint16_t>{52, 52, 52}));
    BOOST_TEST((column("dbc_char_start_outfit", "ItemID_12").at == PerVersion<std::uint16_t>{none, none, 56}));
    BOOST_TEST((column("dbc_char_start_outfit", "InventoryType_23").at == PerVersion<std::uint16_t>{none, none, 292}));
    BOOST_TEST((column("dbc_item_display_info", "InventoryIcon_1").at == PerVersion<std::uint16_t>{none, 24, 24}));
    BOOST_TEST(column("dbc_item_display_info", "InventoryIcon_1").nullable);
    BOOST_TEST(!column("dbc_item_display_info", "InventoryIcon_0").nullable);
    // Not in 1.12.1, which has not the table: never NULL.
    BOOST_TEST(!column("dbc_item_random_suffix", "Enchantment_0").nullable);
    BOOST_TEST(column("dbc_item_random_suffix", "Enchantment_3").nullable);
}

// Every name and every place, checked on real clients of the three versions. What changes them changes this number, and
// must be checked again; the format of the part goes up with it, or a client.db made before would be taken for a good one.
BOOST_AUTO_TEST_CASE(the_places)
{
    std::string all;
    for (auto const& spec : tables())
    {
        all += std::string{spec.name} + " " + std::string{spec.file} + (spec.ids == Ids::row_number ? " by row" : "");
        for (auto const size : spec.size)
            all += " " + std::to_string(size);
        all += "\n";
        for (bool const texts : {false, true})
            for (auto const& c : columns_of(spec, texts))
            {
                all += c.name + " " + std::to_string(static_cast<int>(c.kind));
                for (auto const at : c.at)
                    all += " " + std::to_string(at);
                all += "\n";
            }
    }
    auto const digest = link::sha256(all);
    BOOST_TEST(std::format("format {}: {:02x}{:02x}{:02x}{:02x}", cm::extract::parts::database.format, digest[0], digest[1], digest[2], digest[3]) ==
               "format 3: 63c23b09");
}

BOOST_AUTO_TEST_SUITE_END()
