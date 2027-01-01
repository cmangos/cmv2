// SPDX-License-Identifier: MIT
// From the client's table of the displays to what a server is told of each.
#include "extract/terrain/Objects.h"
#include "extract/terrain/tests/ModelFixture.h"
#include "extract/tests/Bench.h"
#include "terrain/Objects.h"

#include <boost/test/unit_test.hpp>

#include <cmath>
#include <map>

using namespace cm;
using namespace cm::extract;
using namespace cm::extract::test;
using terrain::Solid;

namespace
{

struct ObjectsBench : Bench
{
    ObjectsBench() { parts = {{extract::parts::objects, make_objects}}; }
};

GroupSource floor(float z, std::uint8_t flags, std::uint32_t group_flags = 0)
{
    return {.flags = group_flags,
        .box = {{-5, -5, z}, {5, 5, z + 5}},
        .vertices = {{-5, -5, z}, {5, -5, z}, {5, 5, z}},
        .triangles = {{{0, 1, 2}, flags}}};
}

// A door; an effect; one without its file; a damaged one; one of no name; a ship of two floors, a wall never drawn and a group nobody enters,
// with a crate, and a bed in another of its sets; the door by its older name; a raft where nothing stops.
Client harbour(Expansion e)
{
    auto client = world_client(e);
    std::map<std::uint32_t, std::string> const names{{1, "World\\Door.mdx"}, {2, "World\\Smoke.mdx"}, {3, "World\\Gone.mdx"}, {4, "World\\Broken.mdx"}, {5, ""},
        {70, "World\\wmo\\Ship.wmo"}, {71, "WORLD\\DOOR.MDL"}, {72, "World\\wmo\\Raft.wmo"}, {73, "World\\wmo\\Gone.wmo"}, {74, "World\\wmo\\Half.wmo"}};
    TableSource table{e == Expansion::classic ? 48U : e == Expansion::tbc ? 72U : 76U};
    for (auto const& [number, name] : names)
        table.add({{0, number}}, 1, name);
    client.table("GameObjectDisplayInfo", table.bytes());
    client.put(client.world, "World\\Door.m2", make_object(e, {{0, -2, 0}, {0, 2, 0}, {0, 2, 4}}, {0, 1, 2}, {{-0.5F, -2, 0}, {0.5F, 2, 4}}));
    client.put(client.world, "World\\Smoke.m2", make_object(e, {}, {}));
    client.put(client.world, "World\\Broken.m2", Bytes(20));
    client.put(client.world, "World\\Crate.m2", make_object(e, {{-1, -1, 1}, {1, -1, 1}, {1, 1, 1}}, {0, 1, 2}, {{-1, -1, 0}, {1, 1, 1}}));
    client.put(client.world, "World\\Bed.m2", make_object(e, {{-1, -1, 9}, {1, -1, 9}, {1, 1, 9}}, {0, 1, 2}));
    client.put(client.world, "World\\wmo\\Ship.wmo", make_building({.groups = 3,
        .sets = {{{.model = "World\\Crate.mdx", .where = {3, 0, 10}, .turned = {0, 0, 1, 0}, .scale = 2}, {.model = "World\\Lost.mdx"}}, {{.model = "World\\Bed.mdx"}}}}));
    auto deck = floor(10, 0x20);
    deck.objects = {0, 1, 2};
    client.put(client.world, "World\\wmo\\Ship_000.wmo", make_group(deck));
    client.put(client.world, "World\\wmo\\Ship_001.wmo", make_group(floor(0, 0x48)));
    client.put(client.world, "World\\wmo\\Ship_002.wmo", make_group(floor(-50, 0x20, 0x80)));
    client.put(client.world, "World\\wmo\\Raft.wmo", make_building({}));
    client.put(client.world, "World\\wmo\\Raft_000.wmo", make_group(floor(0, 0x24)));
    client.put(client.world, "World\\wmo\\Half.wmo", make_building({.groups = 2}));
    client.put(client.world, "World\\wmo\\Half_000.wmo", make_group(floor(0, 0x20)));
    return client;
}

} // namespace

BOOST_AUTO_TEST_SUITE(objects_part)

BOOST_AUTO_TEST_CASE(what_is_known_of_each_display)
{
    for (auto const e : all_versions)
        BOOST_TEST_CONTEXT(link::to_string(e))
        {
            ObjectsBench b;
            b.write(harbour(e));
            auto const notes = joined(b.good().notes);
            says(notes, "2 models could not be read, nothing is known of them: \"world\\\\broken.m2\"");
            says(notes, "half_001.wmo");
            says(notes, "2 models are not in the client");
            says(notes, "1 models that buildings are furnished with could not be read, one passes through them: \"world\\\\lost.m2\"");
            auto const all = terrain::Objects::of(b.dir / "out", e);
            BOOST_TEST_REQUIRE(all.has_value(), (all ? "" : all.error()));
            BOOST_TEST(all->displays() == 10U);
            BOOST_TEST(all->models() == 2U);
            std::map<std::uint32_t, Solid> const expected{{1, Solid::stops}, {2, Solid::passes}, {3, Solid::lacks}, {4, Solid::damaged}, {5, Solid::nameless}, {70, Solid::stops},
                {71, Solid::stops}, {72, Solid::passes}, {73, Solid::lacks}, {74, Solid::damaged}};
            for (auto const& [number, solid] : expected)
                BOOST_TEST((all->display(number).value().solid == solid), number);
            BOOST_TEST(!all->display(6).has_value());
            BOOST_TEST(!all->model_of(2).has_value());

            auto const door = all->display(1).value();
            BOOST_TEST(door.model == all->display(71)->model);
            BOOST_TEST(door.box.min[0] == -0.5F); // that of its file, the least first
            BOOST_TEST(door.box.max[2] == 4.0F);
            BOOST_TEST(!all->model(door.model).building());

            auto const ship = all->model_of(70).value();
            BOOST_TEST(ship.building());
            BOOST_TEST(ship.groups() == 4U); // its three, the crate
            BOOST_TEST(ship.triangles() == 3U);
            auto const under = [&](double x, double y, double z) {
                auto const touch = ship.meets({x, y, z}, {0, 0, -100}, 1, terrain::Model::What::floors, false);
                return touch ? std::round((z - touch->at * 100) * 100) / 100 : -1;
            };
            BOOST_TEST(under(3.5, 0.9, 20) == 12); // the crate, twice as high, turned half a turn
            BOOST_TEST(under(4.8, 1.2, 20) == 10); // beside it, where it would be if it were not turned
            BOOST_TEST(under(0, -1, 9) == 0);
            BOOST_TEST(under(0, -1, -1) == -1); // not the group nobody enters
            BOOST_TEST(all->display(70)->box.max[2] == 12.0F);
            BOOST_TEST(all->display(70)->box.min[2] == 0.0F);
            BOOST_TEST(b.good().up_to_date);
        }
}

BOOST_AUTO_TEST_SUITE_END()
