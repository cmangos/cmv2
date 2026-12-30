// SPDX-License-Identifier: MIT
#include "extract/manifest/Manifest.h"
#include "terrain/SceneryFile.h"
#include "terrain/TerrainFile.h"
#include "terrain/Terrains.h"

#include <cm/test/TempDir.h>

#include <boost/test/unit_test.hpp>

#include <array>
#include <fstream>

using namespace cm;
using link::Expansion;
using namespace cm::terrain;
namespace fs = std::filesystem;

namespace
{

struct Root
{
    test::TempDir dir{"cm_terrains"};

    void write(std::uint32_t map, float height, bool cut = false) const
    {
        Tile tile;
        tile.heights.resize(chunk_count);
        for (auto& chunk : tile.heights)
            chunk.fill(height);
        TerrainFile file{Expansion::classic, map};
        file.tile(32, 32, encode(tile));
        auto const bytes = file.bytes();
        fs::create_directories(dir / "classic/terrain");
        std::ofstream{dir / "classic/terrain" / file_name(map), std::ios::binary}.write(
            reinterpret_cast<char const*>(bytes.data()), static_cast<std::streamsize>(cut ? bytes.size() / 2 : bytes.size()));
    }
    void manifest(std::vector<std::uint32_t> const& maps, std::uint32_t format = extract::parts::terrain.format) const
    {
        extract::Manifest out;
        out.part = extract::parts::terrain.name;
        out.format = format;
        out.version = "classic";
        for (auto const map : maps)
            out.files["terrain/" + file_name(map)] = {std::string(64, '0'), 1};
        auto const path = extract::manifest_path(dir.path(), Expansion::classic, extract::parts::terrain);
        std::ofstream{path, std::ios::binary} << extract::to_text(out);
    }
    [[nodiscard]] Terrains open(std::vector<std::uint32_t> const& maps = {}) const { return Terrains::open(dir.path(), Expansion::classic, maps); }
};

bool nothing(Place const& place)
{
    return place.ground == Ground::none && !place.water && place.zone == 0 && place.area == 0 && !place.building;
}

} // namespace

BOOST_AUTO_TEST_SUITE(terrains)

BOOST_AUTO_TEST_CASE(without_any)
{
    Root const root;
    auto const none = root.open();
    BOOST_TEST(none.maps() == 0U);
    BOOST_TEST_REQUIRE(none.said().size() == 1U);
    BOOST_TEST_MESSAGE(none.said()[0]);
    BOOST_TEST(none.said()[0].contains("are not known"));
    BOOST_TEST(none.said()[0].contains("--only terrain"));
    BOOST_TEST(nothing(none.at(0, -1, -1, 5)));
    BOOST_TEST(none.map(0) == nullptr);
}

BOOST_AUTO_TEST_CASE(what_is_good_is_used_and_the_rest_said)
{
    Root const root;
    root.write(0, 10);
    root.write(1, 20, true);
    root.write(30, 30);
    root.manifest({0, 1, 30, 369});
    auto const all = root.open();
    BOOST_TEST(all.maps() == 2U);
    BOOST_TEST(all.size() == all.map(0)->size() + all.map(30)->size());
    BOOST_TEST(all.at(0, -1, -1, 5).height == 10.0F);
    BOOST_TEST(all.at(30, -1, -1, 5).height == 30.0F);
    BOOST_TEST(nothing(all.at(1, -1, -1, 5)));
    BOOST_TEST_REQUIRE(all.said().size() == 3U);
    BOOST_TEST_MESSAGE(all.said()[0]);
    BOOST_TEST(all.said()[0].contains("no buildings, one sees through the walls")); // said once, whatever the maps
    BOOST_TEST(all.said()[0].contains("models.cmm: "));
    BOOST_TEST(all.said()[1].contains("no terrain for the map 1,"));
    BOOST_TEST(all.said()[1].contains("1.cmt: "));
    BOOST_TEST(all.said()[1].contains("--only terrain"));
    BOOST_TEST(all.said()[2].contains("no terrain for the map 369,"));
    BOOST_TEST(all.sees(0, {-1, -1, 15}, {-9, -9, 15}));
    BOOST_TEST(!all.sees(0, {-1, -1, 15}, {-9, -9, 5}));
    BOOST_TEST(all.sees(1, {-1, -1, 15}, {-9, -9, 5}));

    // Only those asked for.
    auto const some = root.open({30, 571});
    BOOST_TEST(some.maps() == 1U);
    BOOST_TEST(some.map(0) == nullptr);
    BOOST_TEST_REQUIRE(some.said().size() == 2U);
    BOOST_TEST(some.said()[1].contains("no terrain for the map 571,"));
}

BOOST_AUTO_TEST_CASE(with_the_buildings_of_some_maps)
{
    Root const root;
    ModelSource roof{.building = true, .groups = {{.flags = 0, .box = {}, .vertices = {{0, 0, 0}, {9, 0, 0}, {0, 9, 0}}, .triangles = {{{0, 1, 2}, false}}}}};
    auto const models = models_bytes(Expansion::classic, {encode(roof)});
    Placement one{.where = {-20, -20, 40}, .box = {}, .model = 0};
    one.box = box_of(one, roof.box().value());
    auto const put = [&](std::string const& name, std::vector<std::uint8_t> const& bytes) {
        std::ofstream{root.dir / "classic/terrain" / name, std::ios::binary}.write(reinterpret_cast<char const*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    };
    for (std::uint32_t const map : {0U, 1U, 30U})
        root.write(map, 10);
    put(std::string{models_file}, models);
    put(scenery_name(0), scenery_bytes(Expansion::classic, 0, print_of(models), {&one, 1}, {}));
    put(scenery_name(1), scenery_bytes(Expansion::classic, 1, print_of(models) + 1, {&one, 1}, {})); // of another run
    root.manifest({0, 1, 30});
    auto const all = root.open();
    BOOST_TEST(all.maps() == 3U);
    BOOST_TEST(all.at(0, -18, -18, 50).height == 40.0F);
    BOOST_TEST(!all.sees(0, {-18, -18, 50}, {-18, -18, 30}));
    BOOST_TEST(all.at(1, -18, -18, 50).height == 10.0F);
    BOOST_TEST(all.sees(1, {-18, -18, 50}, {-18, -18, 30}));
    BOOST_TEST_REQUIRE(all.said().size() == 2U);
    BOOST_TEST(all.said()[0].contains("no buildings for the map 1,"));
    BOOST_TEST(all.said()[0].contains("other models"));
    BOOST_TEST(all.said()[1].contains("no buildings for the map 30,"));
    BOOST_TEST(all.said()[1].contains("--only terrain"));
}

BOOST_AUTO_TEST_CASE(of_another_cm_extract)
{
    Root const root;
    root.write(0, 10);
    root.manifest({0}, extract::parts::terrain.format + 1);
    auto const newer = root.open();
    BOOST_TEST(newer.maps() == 0U);
    BOOST_TEST_REQUIRE(newer.said().size() == 1U);
    BOOST_TEST(newer.said()[0].contains("newer cm_extract"));
}

BOOST_AUTO_TEST_SUITE_END()
