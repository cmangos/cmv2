// SPDX-License-Identifier: MIT
#include "Pictures.h"

#include "extract/images/Images.h"

using namespace cm;
using namespace cm::extract;
using namespace cm::extract::test;

BOOST_AUTO_TEST_SUITE(icons)

namespace
{

// The archive of the pictures of each version.
std::string pictures_of(link::Expansion expansion)
{
    return expansion == link::Expansion::classic ? "interface.MPQ" : "enUS/locale-enUS.MPQ";
}

void tables(Client& client, std::vector<std::string> const& spells, std::vector<std::vector<Word>> const& items)
{
    std::vector<std::vector<Word>> records;
    records.reserve(spells.size());
    for (auto const& spell : spells)
        records.push_back({static_cast<std::uint32_t>(records.size() + 1), spell});
    client.table("SpellIcon", make_table(2, records));
    client.table("ItemDisplayInfo", make_table(client.expansion == link::Expansion::classic ? 23 : 25, items));
}

std::vector<Word> item(std::string const& first, std::string const& second = {})
{
    return {1U, std::string{"model"}, 0U, 0U, 0U, first, second};
}

} // namespace

BOOST_AUTO_TEST_CASE(of_the_spells_and_the_items)
{
    for (auto const expansion : {link::Expansion::classic, link::Expansion::tbc, link::Expansion::wotlk})
    {
        Client client{expansion};
        bool const classic = expansion == link::Expansion::classic;
        tables(client, {"Interface\\Icons\\Spell_Fire_Fire", ""}, {item("INV_Misc_Food_01", "Second_One"), item("")});
        auto const where = pictures_of(expansion);
        client.put(where, "Interface\\Icons\\Spell_Fire_Fire.blp", plain(red, 4, 4));
        client.put(where, "Interface\\Icons\\INV_Misc_Food_01.blp", plain({0, 0, 255, 100}, 8, 4));
        client.put(where, "Interface\\Icons\\Second_One.blp", plain(green, 4, 4));
        client.put(where, "Interface\\Icons\\Not_Named.blp", plain(green, 4, 4));
        Making making{client};
        std::vector<std::string> expected{"icons/inv_misc_food_01.png", "icons/second_one.png", "icons/spell_fire_fire.png",
                                          "icons/index.json"};
        if (classic) // that word is another thing there
            expected.erase(expected.begin() + 1);
        BOOST_TEST(made(make_icons(making.context())) == expected, boost::test_tools::per_element());
        BOOST_TEST(all_of(making.out("")).size() == expected.size());
        BOOST_TEST(making.notes.empty());
        BOOST_TEST(making.said.size() == 1);

        auto const fire = read_png(making.out("icons/spell_fire_fire.png"));
        BOOST_TEST((fire.kind == 3 && fire.image.width == 4 && at(fire.image, 3, 3) == red));
        auto const food = read_png(making.out("icons/inv_misc_food_01.png"));
        BOOST_TEST((food.kind == 6 && food.image.width == 8 && at(food.image, 7, 3) == Rgba{0, 0, 255, 100}));
        auto const index = read_text(making.out("icons/index.json"));
        BOOST_TEST(index.starts_with("{\"icons\":[\n"
                                     R"({"name":"inv_misc_food_01","image":"inv_misc_food_01.png","width":8,"height":4,)"
                                     R"("source":"Interface\\Icons\\INV_Misc_Food_01.blp"},)"
                                     "\n"));
        BOOST_TEST(index.ends_with("Spell_Fire_Fire.blp\"}\n]}\n"));
    }
}

// Paths as the tables write them; a file that is not where they say is looked for with the icons.
BOOST_AUTO_TEST_CASE(where_they_are)
{
    Client client{link::Expansion::tbc};
    tables(client, {" Interface/Icons/Spaces.BLP ", "Spells\\Own", "Spells\\Elsewhere", "Spells\\Both", "Interface\\Icons\\Both", "A.tga"},
           {});
    auto const where = pictures_of(client.expansion);
    client.put(where, "Interface\\Icons\\Spaces.blp", plain(red, 4, 4));
    client.put(where, "Spells\\Own.blp", plain(green, 4, 4));
    client.put(where, "Interface\\Icons\\Own.blp", plain(red, 4, 4));
    client.put(where, "Interface\\Icons\\Elsewhere.blp", plain(blue, 4, 4));
    client.put(where, "Spells\\Both.blp", plain(red, 4, 4));
    client.put(where, "Interface\\Icons\\Both.blp", plain(blue, 4, 4));
    client.put(where, "Interface\\Icons\\A.tga.blp", plain(red, 4, 4));
    Making making{client};
    BOOST_TEST(made(make_icons(making.context())).size() == 6);
    BOOST_TEST((at(read_png(making.out("icons/own.png")).image, 0, 0) == green));
    BOOST_TEST((at(read_png(making.out("icons/elsewhere.png")).image, 0, 0) == blue));
    BOOST_TEST((at(read_png(making.out("icons/both.png")).image, 0, 0) == blue));
    BOOST_TEST(std::filesystem::exists(making.out("icons/spaces.png")));
    BOOST_TEST(std::filesystem::exists(making.out("icons/a_tga.png")));
    BOOST_TEST(making.noted("1 left aside, their name taken or too long: Spells\\Both.blp"));
    BOOST_TEST(read_text(making.out("icons/index.json")).contains(R"(Interface\\Icons\\Elsewhere.blp)"));
}

// Whatever the names, all is written in its directory, under names that every system takes.
BOOST_AUTO_TEST_CASE(names_that_go_out)
{
    Client client{link::Expansion::wotlk};
    std::string const same = "Interface\\Icons\\";
    tables(client, {"..\\..\\..\\evil", same + "..", same + "a:b", same + "NUL", same + "Same", same + "sAME", "\\", same + std::string(300, 'x')},
           {});
    auto const where = pictures_of(client.expansion);
    for (auto const* const name : {"evil", "..", "a:b", "NUL", "Same"})
        client.put(where, same + name + ".blp", plain(red, 4, 4));
    Making making{client};
    std::vector<std::string> const expected{"icons/__.png", "icons/a_b.png", "icons/evil.png", "icons/nul_.png", "icons/same.png",
                                            "icons/index.json"};
    BOOST_TEST(made(make_icons(making.context())) == expected, boost::test_tools::per_element());
    std::size_t files = 0;
    for (auto const& [name, bytes] : all_of(making.dir.path()))
        if (!name.starts_with("client/"))
        {
            ++files;
            BOOST_TEST(name.starts_with("out/icons/"));
        }
    BOOST_TEST(files == expected.size());
    BOOST_TEST(making.noted("2 left aside"));
}

// The faces and the classes, cut out of the pictures where the client has them side by side.
BOOST_AUTO_TEST_CASE(of_the_races_and_the_classes)
{
    std::string const where = "Interface\\Glues\\CharacterCreate\\UI-CharacterCreate-";
    // Each square has its own color: its column, its row; those of `none` are empty.
    auto const sheet = [](std::uint32_t width, std::uint32_t columns, std::vector<std::pair<std::uint32_t, std::uint32_t>> const& none) {
        Blp blp;
        blp.width = width;
        blp.height = 256;
        for (std::uint32_t y = 0; y < 256; ++y)
            for (std::uint32_t x = 0; x < width; ++x)
            {
                bool const drawn = x / 64 < columns && std::ranges::find(none, std::pair{x / 64, y / 64}) == none.end();
                std::uint8_t const alpha = drawn ? 255 : 0;
                blp.data.insert(blp.data.end(), {0, static_cast<std::uint8_t>(y / 64 * 50), static_cast<std::uint8_t>(x / 64 * 50), alpha}); // blue first
            }
        return make_blp(std::move(blp));
    };
    for (bool const old : {true, false})
    {
        Client client{old ? link::Expansion::classic : link::Expansion::tbc};
        tables(client, {}, {});
        client.put(pictures_of(client.expansion), where + "Races.blp", old ? sheet(256, 4, {}) : sheet(512, 5, {}));
        client.put(pictures_of(client.expansion), where + "Classes.blp", sheet(256, 4, {{1, 2}, {2, 2}, {3, 2}}));
        Making making{client};
        auto const files = made(make_icons(making.context()));
        BOOST_TEST(files.size() == (old ? 16U : 20U) + 9U + 1U);
        auto const has = [&](std::string const& name) { return std::ranges::contains(files, "icons/" + name + ".png"); };
        BOOST_TEST(has("player_race_11_1") == !old); // a race of 2.4.3
        BOOST_TEST(!has("player_class_6"));          // a class of 3.3.5a: nothing at its place
        auto const color = [&](std::string const& name) { return at(read_png(making.out("icons/" + name + ".png")).image, 40, 20); };
        BOOST_TEST((color("player_race_1_0") == Rgba{0, 0, 0, 255}));
        BOOST_TEST((color("player_race_4_0") == Rgba{150, 0, 0, 255}));
        BOOST_TEST((color("player_race_2_1") == Rgba{150, 150, 0, 255})); // the last of the last row
        BOOST_TEST((color("player_class_2") == Rgba{0, 100, 0, 255}));
        BOOST_TEST((color("player_class_9") == Rgba{150, 50, 0, 255}));
    }
}

BOOST_AUTO_TEST_CASE(those_that_lack)
{
    Client client{link::Expansion::tbc};
    tables(client, {"Interface\\Icons\\Good", "Interface\\Icons\\Gone", "Interface\\Icons\\Damaged"}, {});
    auto const where = pictures_of(client.expansion);
    client.put(where, "Interface\\Icons\\Good.blp", plain(red, 4, 4));
    client.put(where, "Interface\\Icons\\Damaged.blp", Bytes(200));
    Making making{client};
    BOOST_TEST(made(make_icons(making.context())).size() == 2);
    BOOST_TEST(making.notes.size() == 2);
    BOOST_TEST(making.noted("1 named by the tables, not in the client: Interface\\Icons\\Gone.blp"));
    BOOST_TEST(making.noted("left aside: Interface\\Icons\\Damaged.blp: BLP: not a BLP2 picture"));
}

BOOST_AUTO_TEST_CASE(options)
{
    Client client{link::Expansion::tbc};
    tables(client, {"One"}, {});
    client.put(pictures_of(client.expansion), "Interface\\Icons\\One.blp", plain(red, 8, 4));
    Making making{client};
    made(make_icons(making.context(), {0.5, 0}));
    auto const one = read_png(making.out("icons/one.png"));
    BOOST_TEST((one.kind == 2 && one.image.width == 4 && one.image.height == 2));
    for (auto const& wrong : {IconOptions{0.04, 256}, IconOptions{1.1, 256}, IconOptions{std::nan(""), 256}, IconOptions{1, 1}, IconOptions{1, 257}})
        BOOST_TEST(!make_icons(making.context(), wrong).has_value());
}

BOOST_AUTO_TEST_CASE(what_stops_it)
{
    // 1.12.1 without the archive of its pictures; the other two have none of that name.
    Client client{link::Expansion::classic};
    tables(client, {"One"}, {});
    Making lacking{client};
    BOOST_TEST(make_icons(lacking.context()).error().contains("Data/interface.MPQ is missing"));
    BOOST_TEST(make_world_maps(lacking.context()).error().contains("Data/interface.MPQ is missing"));

    // Tables that are not those we know.
    Making none{Client{link::Expansion::tbc}};
    BOOST_TEST(make_icons(none.context()).error().contains("SpellIcon.dbc"));
    Client other{link::Expansion::tbc};
    tables(other, {"One"}, {});
    other.table("ItemDisplayInfo", make_table(23, {}));
    Making odd{other};
    BOOST_TEST(make_icons(odd.context()).error().contains("records of 92 bytes, not 100"));

    Client good{link::Expansion::tbc};
    tables(good, {"One"}, {});
    good.put(pictures_of(good.expansion), "Interface\\Icons\\One.blp", plain(red, 4, 4));
    Making stopped{good};
    stopped.stop = [] { return true; };
    BOOST_TEST(make_icons(stopped.context()).error() == "stopped");
    BOOST_TEST(!std::filesystem::exists(stopped.out("icons/one.png")));
    // What cannot be written is an error, not a silence.
    stopped.stop = {};
    std::filesystem::create_directories(stopped.out("icons/one.png"));
    BOOST_TEST(make_icons(stopped.context()).error().contains("one.png: cannot write it"));
}

BOOST_AUTO_TEST_CASE(whatever_the_threads)
{
    Client client{link::Expansion::tbc};
    std::vector<std::string> names;
    for (int i = 0; i < 60; ++i)
    {
        names.push_back("Icon_" + std::to_string(i));
        if (i % 7 != 0)
            client.put(pictures_of(client.expansion), "Interface\\Icons\\" + names.back() + ".blp",
                       i % 11 == 0 ? Bytes(150) : plain({static_cast<std::uint8_t>(i), 0, 0, 255}, 4, 4));
    }
    tables(client, names, {});
    Making making{client};
    auto const alone = made(make_icons(making.context(1, "one")));
    auto const notes = std::exchange(making.notes, {});
    BOOST_TEST(made(make_icons(making.context(8, "eight"))) == alone, boost::test_tools::per_element());
    BOOST_TEST(making.notes == notes, boost::test_tools::per_element());
    BOOST_TEST((all_of(making.dir / "one") == all_of(making.dir / "eight")));
}

BOOST_AUTO_TEST_SUITE_END()
