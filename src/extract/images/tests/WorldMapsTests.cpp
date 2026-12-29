// SPDX-License-Identifier: MIT
#include "Pictures.h"

#include "extract/images/Images.h"

using namespace cm;
using namespace cm::extract;
using namespace cm::extract::test;

BOOST_AUTO_TEST_SUITE(world_maps)

namespace
{

struct Area
{
    std::uint32_t id;
    std::uint32_t map;
    std::uint32_t area;
    std::string name;
    std::array<float, 4> bounds; // left, right, top, bottom
    std::uint32_t floor = 0;     // in 3.3.5a, 0xFFFFFFFF: its surface is shown with its floors
};

void areas(Client& client, std::vector<Area> const& of)
{
    std::vector<std::vector<Word>> records;
    records.reserve(of.size());
    for (auto const& a : of)
        records.push_back({a.id, a.map, a.area, a.name, a.bounds[0], a.bounds[1], a.bounds[2], a.bounds[3], 0xFFFFFFFFU, a.floor});
    std::uint32_t const words = client.expansion == link::Expansion::classic ? 8 : client.expansion == link::Expansion::tbc ? 9 : 11;
    client.table("WorldMapArea", make_table(words, records));
}

struct Part
{
    std::uint32_t id;
    std::uint32_t of;
    std::string name;
    std::uint32_t width;
    std::uint32_t height;
    std::uint32_t x;
    std::uint32_t y;
};

void parts(Client& client, std::vector<Part> const& of)
{
    std::vector<std::vector<Word>> records;
    records.reserve(of.size());
    for (auto const& p : of)
        records.push_back({p.id, p.of, 0U, 0U, 0U, 0U, 0U, 0U, p.name, p.width, p.height, p.x, p.y});
    client.table("WorldMapOverlay", make_table(17, records));
}

struct Floor
{
    std::uint32_t map;
    std::uint32_t floor;
    std::array<float, 4> bounds; // the least and the most of the world's y, then of its x
};

void floors(Client& client, std::vector<Floor> const& of)
{
    std::vector<std::vector<Word>> records;
    records.reserve(of.size());
    for (auto const& f : of)
        records.push_back({1U, f.map, f.floor, f.bounds[0], f.bounds[1], f.bounds[2], f.bounds[3], 0U});
    client.table("DungeonMap", make_table(8, records));
}

void piece(Client& client, std::string const& name, Rgba color, std::string const& of = "Zone")
{
    client.put(client.expansion == link::Expansion::classic ? "interface.MPQ" : "enUS/locale-enUS.MPQ",
               "Interface\\WorldMap\\" + of + "\\" + name + ".blp", plain(color, 256, 256));
}

void tiles(Client& client, std::string const& name, Rgba color, std::string const& of = "Zone")
{
    for (int i = 1; i <= 12; ++i)
        piece(client, name + std::to_string(i), color, of);
}

Client zone(link::Expansion expansion)
{
    Client client{expansion};
    areas(client, {{4, 1, 14, "Zone", {-1962.5F, -7250.0F, 1808.0F, -1716.0F}}});
    parts(client, {});
    if (expansion == link::Expansion::wotlk)
        floors(client, {});
    return client;
}

constexpr WorldMapOptions whole{1.0, 0};

} // namespace

BOOST_AUTO_TEST_CASE(tiles_and_overlays)
{
    for (auto const expansion : {link::Expansion::classic, link::Expansion::tbc, link::Expansion::wotlk})
    {
        auto client = zone(expansion);
        tiles(client, "Zone", red);
        parts(client, {{242, 4, "Piece", 256, 256, 10, 20}, {243, 5, "Other", 256, 256, 500, 500}});
        piece(client, "Piece1", green);
        piece(client, "Other1", blue);
        Making making{client};
        std::vector<std::string> const expected{"worldmap/004.png", "worldmap/index.json"};
        BOOST_TEST(made(make_world_maps(making.context(), {0.5, 16})) == expected, boost::test_tools::per_element());
        BOOST_TEST(making.notes.empty());
        auto const half = read_png(making.out("worldmap/004.png"));
        BOOST_TEST((half.kind == 3 && half.image.width == 501 && half.image.height == 334));
        BOOST_TEST((at(half.image, 4, 10) == red && at(half.image, 5, 10) == green && at(half.image, 132, 137) == green));
        BOOST_TEST((at(half.image, 133, 137) == red && at(half.image, 132, 138) == red && at(half.image, 500, 333) == red));
        BOOST_TEST(read_text(making.out("worldmap/index.json"))
                       .starts_with("{\"maps\":[\n"
                                    R"({"id":4,"map":1,"area":14,"name":"Zone","floor":0,"shown":true,"image":"004.png","width":501,)"
                                    R"("height":334,"world":{"min_x":-1716,"max_x":1808,"min_y":-7250,"max_y":-1962.5},"to_pixel":{)"));
        made(make_world_maps(making.context(), whole));
        auto const full = read_png(making.out("worldmap/004.png"));
        BOOST_TEST((full.kind == 2 && full.image.width == 1002 && full.image.height == 668));
    }
}

// Each tile at its place, by rows of four.
BOOST_AUTO_TEST_CASE(where_the_tiles_go)
{
    auto client = zone(link::Expansion::tbc);
    for (int i = 1; i <= 12; ++i)
        piece(client, "Zone" + std::to_string(i), {static_cast<std::uint8_t>(i * 10), 0, 0, 255});
    Making making{client};
    made(make_world_maps(making.context(), whole));
    auto const map = read_png(making.out("worldmap/004.png")).image;
    for (std::uint32_t i = 0; i < 12; ++i)
    {
        BOOST_TEST(at(map, i % 4 * 256, i / 4 * 256)[0] == (i + 1) * 10);
        BOOST_TEST(at(map, std::min(i % 4 * 256 + 255, 1001U), std::min(i / 4 * 256 + 255, 667U))[0] == (i + 1) * 10);
    }
}

// An overlay larger than a tile is in several, by rows; the last are cut at its size. They go one over the other in the
// order of their numbers, whatever that of the table.
BOOST_AUTO_TEST_CASE(large_overlays)
{
    auto client = zone(link::Expansion::tbc);
    tiles(client, "Zone", red);
    parts(client, {{3, 4, "Over", 10, 10, 100, 100}, {2, 4, "Large", 300, 257, 100, 100}, {4, 4, "", 256, 256, 0, 0},
                   {5, 4, "Zone", 5000, 256, 0, 0}, {6, 4, "Over", 0, 10, 0, 0}, {7, 4, "Over", 10, 10, 0xFFFFFFFB, 0}});
    piece(client, "Large1", {10, 0, 0, 255}), piece(client, "Large2", {20, 0, 0, 255});
    piece(client, "Large3", {30, 0, 0, 255}), piece(client, "Large4", {40, 0, 0, 255});
    piece(client, "Over1", blue);
    Making making{client};
    made(make_world_maps(making.context(), whole));
    auto const map = read_png(making.out("worldmap/004.png")).image;
    BOOST_TEST((at(map, 109, 109) == blue));
    BOOST_TEST(at(map, 110, 109)[0] == 10);
    BOOST_TEST(at(map, 399, 355)[0] == 20);
    BOOST_TEST((at(map, 400, 355) == red));
    BOOST_TEST(at(map, 355, 356)[0] == 30);
    BOOST_TEST(at(map, 399, 356)[0] == 40);
    BOOST_TEST((at(map, 399, 357) == red));
    BOOST_TEST((at(map, 4, 9) == blue && at(map, 5, 9) == red)); // from -5
    BOOST_TEST(making.notes.empty());
}

// A point of the world on the picture: its corners, and its middle.
BOOST_AUTO_TEST_CASE(from_the_world_to_the_picture)
{
    auto client = zone(link::Expansion::tbc);
    areas(client, {{4, 1, 14, "Zone", {1002.0F, 0.0F, 668.0F, 0.0F}}});
    tiles(client, "Zone", red);
    Making making{client};
    made(make_world_maps(making.context()));
    // Left is the largest y, up the largest x.
    BOOST_TEST(read_text(making.out("worldmap/index.json"))
                   .contains(R"("to_pixel":{"x":{"scale":-0.5,"offset":501},"y":{"scale":-0.5,"offset":334}}})"));
}

BOOST_AUTO_TEST_CASE(floors_and_no_bounds)
{
    auto client = zone(link::Expansion::wotlk);
    std::array<float, 4> const area{100, -100, 100, -100};
    areas(client, {{20, 7, 0, "Floors", area}, {21, 0, 0, "NoBounds", {}}, {22, 8, 0, "Both", area}, {23, 9, 0, "Terrain", area, 0xFFFFFFFF},
                   {24, 10, 0, "Unsaid", area}});
    floors(client, {{7, 1, {-10, 20, 30, 40}}, {7, 1, {0, 1, 0, 1}}, {7, 2, {}}, {8, 1, {-10, 20, 30, 40}}, {9, 1, {-10, 20, 30, 40}}});
    for (std::string const level : {"1_", "2_", "4_"}) // no third: the fourth is not looked for
        tiles(client, "Floors" + level, red, "Floors");
    parts(client, {{1, 22, "Piece", 256, 256, 0, 0}});
    piece(client, "Piece1", green, "Both");
    piece(client, "NoBounds1", green, "NoBounds");
    for (std::string const name : {"Both", "Terrain", "Unsaid"})
        tiles(client, name, red, name), tiles(client, name + "1_", blue, name);
    Making making{client};
    std::vector<std::string> const expected{"worldmap/020.png",    "worldmap/020_f2.png", "worldmap/021.png",
                                            "worldmap/022.png",    "worldmap/022_f1.png", "worldmap/023.png",
                                            "worldmap/023_f1.png", "worldmap/024.png",    "worldmap/024_f1.png",
                                            "worldmap/index.json"};
    BOOST_TEST(made(make_world_maps(making.context())) == expected, boost::test_tools::per_element());
    BOOST_TEST((at(read_png(making.out("worldmap/022.png")).image, 0, 0) == green)); // the overlays are of the surface
    BOOST_TEST((at(read_png(making.out("worldmap/022_f1.png")).image, 0, 0) == blue));
    auto const index = read_text(making.out("worldmap/index.json"));
    auto const entry = [&](std::string const& image) {
        auto const from = index.find("\"image\":\"" + image + ".png");
        BOOST_TEST_REQUIRE(from != std::string::npos);
        auto const start = index.rfind('\n', from) + 1;
        return index.substr(start, index.find('\n', from) - start);
    };
    // A floor shows what it says, not what its area does.
    std::string const own = R"("world":{"min_x":30,"max_x":40,"min_y":-10,"max_y":20},"to_pixel":{"x":{"scale":-16.7,"offset":334},)"
                            R"("y":{"scale":-33.4,"offset":1336}}})";
    std::string const of_area = R"("world":{"min_x":-100,"max_x":100,"min_y":-100,"max_y":100})";
    BOOST_TEST(entry("020").contains(own));
    BOOST_TEST(entry("020").contains(R"("floor":1,"shown":true)"));
    BOOST_TEST(entry("020_f2").contains(of_area));
    BOOST_TEST(entry("020_f2").contains(R"("floor":2,"shown":false)"));
    BOOST_TEST(entry("021").contains(R"("world":null,"to_pixel":null)"));
    BOOST_TEST(making.noted("1 of which the client does not say what they show: NoBounds (021)"));
    BOOST_TEST(entry("022").contains(R"("floor":0,"shown":false)"));
    BOOST_TEST(entry("022_f1").contains(own));
    BOOST_TEST(entry("023").contains(R"("floor":0,"shown":true)"));
    BOOST_TEST(entry("023").contains(of_area));
    BOOST_TEST(entry("024").contains(R"("floor":0,"shown":true)"));
    BOOST_TEST(entry("024_f1").contains(R"("floor":1,"shown":false)"));
}

// The squares of a continent, those that follow each other together; what is damaged is of nobody.
BOOST_AUTO_TEST_CASE(whose_land_is_whose)
{
    auto client = zone(link::Expansion::tbc);
    std::array<float, 4> const area{100, -100, 100, -100};
    areas(client, {{13, 1, 0, "Land", area}, {14, 0, 0, "NoGrid", area}, {15, 2, 0, "Short", area}, {4, 1, 14, "Zone", area}});
    for (std::string const name : {"Land", "NoGrid", "Short", "Zone"})
        tiles(client, name, red, name);
    Bytes grid(std::size_t{4} * 128 * 128);
    auto const put = [&](std::size_t row, std::size_t column, std::uint32_t whose) {
        for (std::size_t b = 0; b < 4; ++b)
            grid[4 * (128 * row + column) + b] = static_cast<std::uint8_t>(whose >> (8 * b));
    };
    put(0, 127, 14), put(1, 0, 14), put(1, 1, 3000), put(1, 2, 0x3F800000), put(127, 127, 17);
    client.put("enUS/locale-enUS.MPQ", "Interface\\WorldMap\\Land.zmp", grid);
    client.put("enUS/locale-enUS.MPQ", "Interface\\WorldMap\\Zone.zmp", grid); // not a continent
    client.put("enUS/locale-enUS.MPQ", "Interface\\WorldMap\\Short.zmp", Bytes(100, 1));
    Making making{client};
    made(make_world_maps(making.context()));
    auto const index = read_text(making.out("worldmap/index.json"));
    BOOST_TEST(index.ends_with(R"(],"grids":[)" "\n" R"({"map":1,"side":128,"size":266.6666666666667,"runs":[0,127,14,2,3000,1,0,16253,17,1]})" "\n]}\n"), index);
}

BOOST_AUTO_TEST_CASE(those_not_painted)
{
    auto client = zone(link::Expansion::wotlk);
    areas(client, {{10, 0, 0, "NoBounds", {}}, {11, 1, 0, "NoTiles", {1, 0, 1, 0}}, {12, 1, 0, "", {1, 0, 1, 0}}});
    Making making{client};
    BOOST_TEST(made(make_world_maps(making.context())).size() == 1);
    BOOST_TEST(read_text(making.out("worldmap/index.json")) == "{\"maps\":[\n\n]}\n");
    BOOST_TEST(making.noted("3 not painted in this client: NoBounds (10), NoTiles (11),  (12)"));
}

// A piece that lacks or is damaged leaves its place empty, and is said; a map of which none is good is not made.
BOOST_AUTO_TEST_CASE(damaged_pieces)
{
    auto client = zone(link::Expansion::tbc);
    areas(client, {{4, 1, 14, "Zone", {1, 0, 1, 0}}, {5, 1, 15, "Bad", {1, 0, 1, 0}}});
    piece(client, "Zone1", red);
    client.put("enUS/locale-enUS.MPQ", "Interface\\WorldMap\\Zone\\Zone2.blp", Bytes(200));
    client.put("enUS/locale-enUS.MPQ", "Interface\\WorldMap\\Bad\\Bad1.blp", Bytes(200));
    Making making{client};
    BOOST_TEST(made(make_world_maps(making.context(), whole)).size() == 2);
    auto const map = read_png(making.out("worldmap/004.png"));
    BOOST_TEST(map.kind == 6);
    BOOST_TEST((at(map.image, 255, 255) == red && at(map.image, 256, 0) == Rgba{}));
    BOOST_TEST(making.noted("004: 11 pieces missing or damaged: Interface\\WorldMap\\Zone\\Zone2.blp: BLP: not a BLP2 picture"));
    BOOST_TEST(making.noted("005: 12 pieces missing or damaged"));
    BOOST_TEST(!std::filesystem::exists(making.out("worldmap/005.png")));
}

BOOST_AUTO_TEST_CASE(whatever_the_threads)
{
    auto client = zone(link::Expansion::tbc);
    std::vector<Area> of;
    for (std::uint32_t i = 0; i < 6; ++i)
    {
        of.push_back({40 - i, 1, i, "Zone" + std::to_string(i), {1, 0, 1, 0}});
        piece(client, of.back().name + std::to_string(i + 1), {static_cast<std::uint8_t>(i * 40), 0, 0, 255}, of.back().name);
    }
    areas(client, of);
    Making making{client};
    auto const alone = made(make_world_maps(making.context(1, "one"), {0.1, 256}));
    BOOST_TEST(alone.size() == 7);
    auto const notes = std::exchange(making.notes, {});
    BOOST_TEST(made(make_world_maps(making.context(6, "six"), {0.1, 256})) == alone, boost::test_tools::per_element());
    BOOST_TEST(making.notes == notes, boost::test_tools::per_element());
    BOOST_TEST((all_of(making.dir / "one") == all_of(making.dir / "six")));
}

BOOST_AUTO_TEST_SUITE_END()
