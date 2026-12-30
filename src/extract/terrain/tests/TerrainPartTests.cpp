// SPDX-License-Identifier: MIT
// The part made from a whole client, by the program's own way.
#include "extract/terrain/Terrain.h"
#include "extract/terrain/tests/WorldFixture.h"
#include "extract/tests/Bench.h"
#include "terrain/Terrains.h"

#include <boost/test/unit_test.hpp>

#include <sstream>

using namespace cm;
using namespace cm::extract;
using namespace cm::extract::test;
using terrain::chunk_at;
using terrain::Terrain;

namespace
{

struct TerrainBench : Bench
{
    TerrainBench() { parts = {{extract::parts::terrain, make_terrain}}; }
    [[nodiscard]] std::uint32_t area(Expansion e, terrain::Chunk chunk) const
    {
        auto const t = Terrain::open(made(e) / "terrain/0.cmt", e, 0);
        BOOST_TEST_REQUIRE(t.has_value(), (t ? "" : t.error()));
        return t->area(chunk);
    }
};

} // namespace

BOOST_AUTO_TEST_SUITE(terrain_part)

BOOST_AUTO_TEST_CASE(what_it_makes)
{
    for (auto const e : all_versions)
        BOOST_TEST_CONTEXT(link::to_string(e))
        {
            TerrainBench b;
            b.write(world_client(e));
            auto const done = b.good();
            BOOST_TEST((done.version == e));
            BOOST_TEST(!done.up_to_date);
            BOOST_TEST(done.files == 7U); // the ground and what stands on it of three maps, the models
            BOOST_TEST_REQUIRE(done.notes.size() == 2U);
            says(done.notes[0], "25 ScottTest");
            says(done.notes[1], "1 buildings could not be read, where they stand nothing is known: \"world\\\\wmo\\\\jail.wmo\"");
            BOOST_TEST(b.area(e, chunk_at(49, 32, 5, 3)) == 87U);
            BOOST_TEST(b.area(e, chunk_at(49, 32, 3, 5)) == 12U);
            BOOST_TEST(b.area(e, chunk_at(49, 32, 6, 3)) == 0U); // one AreaTable has not
            BOOST_TEST(b.area(e, chunk_at(49, 31, 5, 3)) == 12U);
            BOOST_TEST(b.area(e, chunk_at(31, 49, 5, 3)) == 0U); // not the rows for the columns
            BOOST_TEST(!fs::exists(b.made(e) / "terrain/25.cmt"));
            BOOST_TEST(!fs::exists(b.made(e) / "terrain.new"));

            // As a server reads it.
            auto const all = terrain::Terrains::open(b.dir / "out", e);
            BOOST_TEST(all.maps() == 3U);
            BOOST_TEST(all.said().empty());
            BOOST_TEST_REQUIRE(all.map(34) != nullptr);
            BOOST_TEST(all.map(34)->tiles() == 0U);
            BOOST_TEST(all.map(34)->one_building());
            BOOST_TEST(all.at(34, 0, 0, 0).zone == 717U);
            BOOST_TEST(all.at(1, 11500, 6200, 0).zone == 14U);

            // Again: nothing to do, and nothing written.
            auto const before = picture(b.dir / "out");
            auto const when = fs::last_write_time(b.made(e) / "terrain/0.cmt");
            auto const again = b.good();
            BOOST_TEST(again.up_to_date);
            BOOST_TEST(again.files == done.files);
            BOOST_TEST(again.bytes == done.bytes);
            BOOST_TEST(again.notes == done.notes);
            BOOST_TEST((picture(b.dir / "out") == before));
            BOOST_TEST((fs::last_write_time(b.made(e) / "terrain/0.cmt") == when));
        }
}

// The ground, the water, a hole and a building, from the archives of the client to the answer.
BOOST_AUTO_TEST_CASE(from_the_client_to_the_answer)
{
    for (auto const e : all_versions)
        BOOST_TEST_CONTEXT(link::to_string(e))
        {
            TerrainBench b;
            auto client = world_client(e);
            auto source = all_of(12);
            source.areas[5 * 16 + 4] = 9; // of Goldshire, itself of Elwynn
            source.bases.fill(50);
            source.heights[5 * 16 + 4].fill(1.5F);
            source.holes[5 * 16 + 5] = 0xFFFF;
            source.old_water[5 * 16 + 4][0].levels.fill(60);
            // The tile (49, 32): x from -9066.67 down, y from 0 down. In it, a box of 20 yards by 40.
            constexpr float edge = 100.0F / 3;
            constexpr float x = 17 * -1600.0F / 3;
            constexpr float middle = 51200.0F / 3;
            source.buildings = {{middle + 300, 40, middle - x + 200, middle + 340, 70, middle - x + 220}};
            if (e == Expansion::wotlk)
                source.new_water = {{.chunk = 7, .type = 2, .shape = 2, .least = 55}};
            client.put(client.patch, std::string{east_tile}, make_adt(source));
            b.write(client);
            static_cast<void>(b.good());
            auto const read = Terrain::open(b.made(e) / "terrain/0.cmt", e, 0);
            BOOST_TEST_REQUIRE(read.has_value(), (read ? "" : read.error()));

            auto const pool = read->at(x - 5.5F * edge, -4.5F * edge, 58);
            BOOST_TEST((pool.ground == terrain::Ground::known));
            BOOST_TEST(pool.height == 51.5F);
            BOOST_TEST_REQUIRE(pool.water.has_value());
            BOOST_TEST(pool.water->above == 2.0F);
            BOOST_TEST(pool.water->depth.value() == 8.5F);
            BOOST_TEST(pool.area == 9U);
            BOOST_TEST(pool.zone == 12U);
            BOOST_TEST((read->at(x - 5.5F * edge, -5.5F * edge, 58).ground == terrain::Ground::hole));
            BOOST_TEST(read->at(x - 4.5F * edge, -4.5F * edge, 58).height == 50.0F);
            BOOST_TEST((read->at(x - 210, -320, 60).ground == terrain::Ground::building));
            BOOST_TEST((read->at(x - 190, -320, 60).ground == terrain::Ground::known));
            BOOST_TEST((read->at(x - 210, -290, 60).ground == terrain::Ground::known));
            auto const sea = read->at(x - 0.5F * edge, -7.5F * edge, 58).water;
            BOOST_TEST(sea.has_value() == (e == Expansion::wotlk));
            if (sea)
                BOOST_TEST((sea->kind == terrain::Liquid::ocean));
        }
}

BOOST_AUTO_TEST_CASE(the_patches)
{
    for (auto const e : all_versions)
        BOOST_TEST_CONTEXT(link::to_string(e))
        {
            TerrainBench b;
            auto client = world_client(e);
            std::string const west{west_tile};
            std::string const east{east_tile};
            // The last patch wins; one deletes a file the patch before had; and a deletion below a newer file is nothing.
            client.put(client.old_patch, west, make_adt(all_of(14)));
            client.put(client.patch, west, make_adt(all_of(87)));
            client.put(client.old_patch, east, make_adt(all_of(14)));
            client.put(client.patch, east, {}, mpq_flag::deleted);
            client.put(client.old_patch, "World\\Maps\\Kalimdor\\Kalimdor.wdt", {}, mpq_flag::deleted);
            client.put(client.patch, "World\\Maps\\Kalimdor\\Kalimdor.wdt", make_wdt({{10, 20}}));
            // A private server's, that would change everything.
            client.archives["patch-w.mpq"]["World\\Maps\\Azeroth\\Azeroth.wdt"] = {make_wdt({}), 0, 0, false};
            b.write(client);
            auto const done = b.good();
            BOOST_TEST(b.area(e, chunk_at(49, 31, 0, 0)) == 87U);
            BOOST_TEST(b.area(e, chunk_at(49, 32, 5, 3)) == 0U);
            auto const notes = joined(done.notes);
            says(notes, "Data/patch-w.mpq is not of this version's client");
            says(notes, "map 0 (Azeroth): 1 tiles of 2 are not in the client");
        }
}

BOOST_AUTO_TEST_CASE(what_lacks_is_said)
{
    TerrainBench b;
    auto const whole = world_client(Expansion::wotlk);
    for (auto const* const table : {"AreaTable", "Map", "LiquidType", "WMOAreaTable"})
    {
        auto client = whole;
        client.archives[client.tables].erase(std::string{"DBFilesClient\\"} + table + ".dbc");
        b.write(client);
        says(b.bad(), table);
    }
    // Of another version's shape.
    auto client = whole;
    client.table("AreaTable", TableSource{100}.bytes());
    b.write(client);
    says(b.bad(), "AreaTable");
    client = whole;
    client.table("Map", make_maps(Expansion::wotlk, {{0, "Azeroth"}, {0, "Kalimdor"}}));
    b.write(client);
    says(b.bad(), "the map 0 comes twice");

    client = whole;
    client.put(client.world, "World\\Maps\\Kalimdor\\Kalimdor.wdt", {}, mpq_flag::deleted);
    b.write(client);
    says(b.bad(), "the client has none for the map 1");

    // Nothing of all this took the place of a good one.
    BOOST_TEST(!fs::exists(b.made(Expansion::wotlk) / "terrain"));
}

BOOST_AUTO_TEST_CASE(what_is_damaged_is_said)
{
    TerrainBench b;
    auto client = world_client(Expansion::tbc);
    auto cut = make_adt(all_of(12));
    cut.resize(cut.size() / 2);
    client.put(client.world, std::string{west_tile}, cut);
    b.write(client);
    says(b.bad(), "Azeroth_31_49.adt: damaged");
    BOOST_TEST(!fs::exists(b.made(Expansion::tbc) / "terrain"));
}

BOOST_AUTO_TEST_CASE(cut_then_taken_up_again)
{
    TerrainBench b;
    auto const e = Expansion::tbc;
    b.write(world_client(e));
    int left = 2; // tiles: those of the first map
    b.options.stop = [&] { return left-- <= 0; };
    says(b.bad(), "the next run goes on");
    BOOST_TEST(!fs::exists(b.made(e) / "terrain"));
    b.options.stop = {};
    BOOST_TEST(b.good().taken_back == 1U);
    BOOST_TEST(b.good().up_to_date);

    // The same bytes as at once.
    TerrainBench once;
    once.write(world_client(e));
    static_cast<void>(once.good());
    for (auto const* const map : {"terrain/0.cmt", "terrain/1.cmt", "terrain/34.cmt", "terrain/models.cmm", "terrain/0.cmp", "terrain/34.cmp"})
        BOOST_TEST((text_of(once.made(e) / map) == text_of(b.made(e) / map)));

    // A cut one of another client is not taken up.
    fs::remove_all(b.dir / "out");
    left = 2;
    b.options.stop = [&] { return left-- <= 0; };
    static_cast<void>(b.bad());
    auto other = world_client(e);
    other.put(other.patch, std::string{west_tile}, make_adt(all_of(14)));
    b.write(other);
    b.options.stop = {};
    BOOST_TEST(b.good().taken_back == 0U);
    BOOST_TEST(b.area(e, chunk_at(49, 31, 0, 0)) == 14U);
}

BOOST_AUTO_TEST_CASE(what_was_there)
{
    TerrainBench b;
    auto const e = Expansion::classic;
    b.write(world_client(e));
    static_cast<void>(b.good());
    // From another client: made again.
    auto other = world_client(e);
    other.put(other.patch, std::string{west_tile}, make_adt(all_of(14)));
    b.write(other);
    BOOST_TEST(!b.good().up_to_date);
    BOOST_TEST(b.area(e, chunk_at(49, 31, 0, 0)) == 14U);
    // One of its files damaged: the server passes over it, and cm_extract makes it again.
    std::ofstream{b.made(e) / "terrain/0.cmt", std::ios::app} << "more";
    auto const all = terrain::Terrains::open(b.dir / "out", e);
    BOOST_TEST(all.map(0) == nullptr);
    BOOST_TEST(all.map(1) != nullptr);
    says(joined(all.said()), "0.cmt: ");
    BOOST_TEST(!b.good().up_to_date);
    BOOST_TEST(b.area(e, chunk_at(49, 31, 0, 0)) == 14U);
}

BOOST_AUTO_TEST_SUITE_END()
