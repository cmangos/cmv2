// SPDX-License-Identifier: MIT
// Each part alone: made, kept, replaced without the others. The parts are the tests' own.
#include "Bench.h"

#include <atomic>
#include <thread>

using namespace cm;
using namespace cm::extract;
using namespace cm::extract::test;

namespace
{

// A tree of files, some of them in the manner of the client: spaces, directories. `runs` counts the times it is made.
Part tree_part(PartInfo info, std::vector<std::string> names, int& runs)
{
    return {info, [info, names = std::move(names), &runs](PartContext const& context) -> PartResult {
                ++runs;
                std::vector<std::string> files;
                for (auto const& name : names)
                {
                    if (context.stop())
                        return cm::unexpected(std::string{"cut"});
                    files.push_back(std::string{info.place} + "/" + name);
                    write_file(context.dir / files.back(), {static_cast<std::uint8_t>(context.client.build())});
                }
                return files;
            }};
}

// One file for all the versions: a line for each.
Part shared_part(int& runs)
{
    return {parts::database, [&runs](PartContext const& context) -> PartResult {
                ++runs;
                auto const file = context.shared / "client.db";
                auto text = text_of(file);
                auto const line = std::string{to_string(context.client.expansion())} + "\n";
                if (!text.contains(line))
                    text += line;
                std::ofstream{file, std::ios::binary} << text;
                if (context.stop())
                    return cm::unexpected(std::string{"cut"});
                return std::vector<std::string>{};
            }};
}

struct Parts : Bench
{
    int icons = 0;
    int maps = 0;
    int database = 0;

    Parts()
    {
        parts.push_back(shared_part(database));
        parts.push_back(tree_part(parts::icons, {"INV Misc.png", "deep/er/one.png", "\xC3\xA9t\xC3\xA9.png"}, icons));
        parts.push_back(tree_part(parts::maps, {"Azeroth/1.png", "Azeroth/2.png", "Kalimdor/1.png"}, maps));
    }
    PartDone only(std::string const& name)
    {
        options.only = {name};
        auto const done = good();
        options.only.clear();
        BOOST_TEST(done.part == name);
        return done;
    }
    void put_client(std::string const& name, Client const& client) { client.write(dir / name); }
};

} // namespace

BOOST_AUTO_TEST_SUITE(the_parts)

BOOST_AUTO_TEST_CASE(one_alone_leaves_the_others)
{
    Parts b;
    auto const e = Expansion::wotlk;
    b.write(whole_client(e));
    auto done = b.all_good();
    BOOST_TEST_REQUIRE(done.size() == 4U);
    BOOST_TEST(b.icons + b.maps + b.database == 3);
    BOOST_TEST(fs::exists(b.made(e) / cm::paths::from_utf8("icons/\xC3\xA9t\xC3\xA9.png")));
    BOOST_TEST(fs::exists(b.made(e) / "icons/deep/er/one.png"));
    BOOST_TEST(text_of(b.dir / "out/client.db") == "wotlk\n");
    auto const whole = picture(b.dir / "out");

    // Whole: nothing to do, all or one.
    for (auto const& one : b.all_good())
        BOOST_TEST(one.up_to_date, one.part);
    BOOST_TEST(b.only("icons").up_to_date);
    BOOST_TEST(b.icons + b.maps + b.database == 3);
    BOOST_TEST((picture(b.dir / "out") == whole));

    // One of them lost: it alone is made again, and all is as it was.
    fs::remove(b.made(e) / "icons/deep/er/one.png");
    BOOST_TEST(!b.only("icons").up_to_date);
    BOOST_TEST(b.icons == 2);
    BOOST_TEST(b.maps + b.database == 2);
    BOOST_TEST((picture(b.dir / "out") == whole));

    // Another client, one part asked: the others keep what they have, and are made when they are asked.
    auto other = whole_client(e);
    other.put(other.patch, "DBFilesClient\\AreaTable.dbc", areas(e, 14));
    b.write(other);
    BOOST_TEST(!b.only("maps").up_to_date);
    BOOST_TEST(text_of(b.made(e) / "copies/AreaTable.dbc") == text_of(areas(e, 12)));
    BOOST_TEST(!fs::exists(b.made(e) / "worldmap.old"));
    done = b.all_good();
    for (auto const& one : done)
        BOOST_TEST(one.up_to_date == (one.part == "maps"), one.part);
    BOOST_TEST(text_of(b.made(e) / "copies/AreaTable.dbc") == text_of(areas(e, 14)));
}

// A directory of a part replaced by a link to the user's own files: they stay, though the same as ours.
BOOST_AUTO_TEST_CASE(a_link_deep_in_a_part)
{
    if (!links_allowed())
        return;
    Parts b;
    auto const e = Expansion::tbc;
    b.write(whole_client(e));
    static_cast<void>(b.only("maps"));
    fs::rename(b.made(e) / "worldmap/Azeroth", b.dir / "mine");
    fs::create_directory_symlink(b.dir / "mine", b.made(e) / "worldmap/Azeroth");
    auto const before = picture(b.dir / "mine");
    ++b.parts.at(3).info.format;
    says(joined(b.only("maps").notes), "is kept, for what is not cm_extract's in it");
    BOOST_TEST((picture(b.dir / "mine") == before));
    BOOST_TEST(fs::is_symlink(b.made(e) / "worldmap.old/Azeroth"));
    BOOST_TEST(!fs::exists(b.made(e) / "worldmap.old/Kalimdor"));
    BOOST_TEST(!fs::is_symlink(b.made(e) / "worldmap/Azeroth"));
}

BOOST_AUTO_TEST_CASE(the_format_of_a_part)
{
    Parts b;
    b.write(whole_client(Expansion::tbc));
    static_cast<void>(b.all_good());
    ++b.parts.at(2).info.format; // icons
    auto const done = b.all_good();
    for (auto const& one : done)
        BOOST_TEST(one.up_to_date == (one.part != "icons"), one.part);
    BOOST_TEST(b.icons == 2);
    says(text_of(b.made(Expansion::tbc) / "icons/manifest.txt"), std::format("\nformat {}\n", parts::icons.format + 1));
}

BOOST_AUTO_TEST_CASE(a_part_that_fails_does_not_stop_the_others)
{
    Parts b;
    auto const e = Expansion::tbc;
    b.write(whole_client(e));
    static_cast<void>(b.all_good());
    auto const before = picture(b.made(e) / "icons");
    ++b.parts.at(2).info.format;
    ++b.parts.at(3).info.format;
    b.parts.at(2).make = [](PartContext const& context) -> PartResult {
        write_file(context.dir / "icons/half.png", {1});
        return cm::unexpected(std::string{"no icons there"});
    };
    auto const done = b.run();
    BOOST_TEST_REQUIRE(done.has_value());
    BOOST_TEST_REQUIRE(done->size() == 4U);
    BOOST_TEST(done->at(2).error.value_or("") == "no icons there");
    BOOST_TEST(!done->at(3).error.has_value());
    BOOST_TEST(!done->at(3).up_to_date);
    BOOST_TEST((picture(b.made(e) / "icons") == before)); // what was there is as it was

    // One that throws, one that says what it has not made, or a name that leaves its directory.
    b.options.only = {"icons"};
    b.parts.at(2).make = [](PartContext const&) -> PartResult { throw std::runtime_error{"thrown"}; };
    says(b.bad(), "thrown");
    for (auto const* const name : {"icons/none.png", "icons/../copies/x", "copies/AreaTable.dbc", "icons/manifest.txt", "/etc/passwd", ""})
        BOOST_TEST_CONTEXT(name)
        {
            b.parts.at(2).make = [&](PartContext const&) -> PartResult { return std::vector<std::string>{name}; };
            static_cast<void>(b.bad());
        }
    BOOST_TEST((picture(b.made(e) / "icons") == before));
}

// A part cut: those before it are in their place; it goes on if it says its files, and begins again if it does not.
BOOST_AUTO_TEST_CASE(a_part_cut)
{
    Parts b;
    auto const e = Expansion::tbc;
    b.write(whole_client(e));
    static_cast<void>(b.only("copies"));
    b.stop_after(2);
    b.options.only = {"maps"};
    says(b.bad(), "the next run goes on");
    BOOST_TEST(fs::exists(b.made(e) / "worldmap.new/worldmap/Azeroth/2.png"));
    BOOST_TEST(fs::exists(b.made(e) / "copies/manifest.txt"));
    b.options.stop = {};
    b.parts.at(3).make = [](PartContext const& context) -> PartResult {
        BOOST_TEST(!fs::exists(context.dir / "worldmap")); // as new
        write_file(context.dir / "worldmap/Kalimdor/1.png", {1});
        write_file(context.dir / "worldmap/Azeroth/forgotten.png", {1}); // which it does not answer: not kept
        return std::vector<std::string>{"worldmap/Kalimdor/1.png"};
    };
    BOOST_TEST(b.good().taken_back == 0U);
    BOOST_TEST(!fs::exists(b.made(e) / "worldmap/Azeroth"));
    BOOST_TEST(fs::exists(b.made(e) / "worldmap/Kalimdor/1.png"));

    // From several threads, a file each.
    std::atomic<int> written{0};
    b.options.only = {"icons"};
    b.parts.at(2).make = [&](PartContext const& context) -> PartResult {
        std::vector<std::string> files;
        for (int i = 0; i < 64; ++i)
            files.push_back("icons/" + std::to_string(i) + ".png");
        std::vector<std::thread> threads;
        fs::create_directories(context.dir / "icons");
        for (std::size_t t = 0; t < 4; ++t)
            threads.emplace_back([&, t] {
                for (std::size_t i = t; i < files.size() && !context.stop(); i += 4)
                {
                    if (context.made(files[i]))
                        continue;
                    write_file(context.dir / files[i], {static_cast<std::uint8_t>(i)});
                    ++written;
                    context.note("one more");
                    context.done(files[i]);
                }
            });
        for (auto& thread : threads)
            thread.join();
        if (context.stop())
            return cm::unexpected(std::string{"cut"});
        return files;
    };
    std::atomic<int> left{30};
    b.options.stop = [&] { return --left < 0; };
    static_cast<void>(b.bad());
    b.options.stop = {};
    int const first = written;
    BOOST_TEST(first > 0);
    BOOST_TEST(first < 64);
    auto const done = b.good();
    BOOST_TEST(done.taken_back == static_cast<std::size_t>(first));
    BOOST_TEST(written == 64);
    BOOST_TEST(done.files == 64U);
    BOOST_TEST(done.notes.size() == 1U);
}

// client.db: one for the versions, each with its manifest.
BOOST_AUTO_TEST_CASE(what_the_versions_share)
{
    Parts b;
    b.put_client("a", whole_client(Expansion::classic));
    b.put_client("b", whole_client(Expansion::tbc));
    b.options.clients = {b.dir / "b", b.dir / "a"};
    auto const file = b.dir / "out/client.db";
    BOOST_TEST(b.all_good().size() == 8U);
    BOOST_TEST(text_of(file) == "classic\ntbc\n");
    BOOST_TEST(b.database == 2);
    BOOST_TEST(!fs::exists(b.made(Expansion::tbc) / "database.new"));

    // Lost, then made again for one version: the other knows it is not in it any more.
    fs::remove(file);
    b.options.clients = {b.dir / "a"};
    b.options.only = {"database"};
    BOOST_TEST(!b.good().up_to_date);
    BOOST_TEST(text_of(file) == "classic\n");
    BOOST_TEST(!find_part(b.dir / "out", Expansion::tbc, parts::database).has_value());
    BOOST_TEST(find_part(b.dir / "out", Expansion::classic, parts::database).has_value());
    b.options.clients = {b.dir / "a", b.dir / "b"};
    static_cast<void>(b.all_good());
    BOOST_TEST(text_of(file) == "classic\ntbc\n");
    BOOST_TEST(b.database == 4);

    // Cut while it is written: nothing says it is whole.
    ++b.parts.at(1).info.format;
    b.options.clients = {b.dir / "a"};
    b.stop_after(0);
    says(b.bad(), "stopped");
    BOOST_TEST(!find_part(b.dir / "out", Expansion::classic, parts::database).has_value());
    BOOST_TEST(find_part(b.dir / "out", Expansion::tbc, parts::database).has_value());
    b.options.stop = {};
    BOOST_TEST(!b.good().up_to_date);

    // Something else there.
    fs::remove(file);
    fs::create_directory(file);
    says(b.bad(), "not a file");
}

BOOST_AUTO_TEST_CASE(several_clients)
{
    Parts b;
    b.put_client("a", whole_client(Expansion::classic));
    b.put_client("b", whole_client(Expansion::classic));
    b.options.clients = {b.dir / "a", b.dir / "b"};
    says(b.bad(), "a second client of the same version, classic");
    // One that cannot be read: said before anything is made of the others.
    b.options.clients = {b.dir / "a", b.dir / "none"};
    says(b.bad(), "not a client's directory");
    BOOST_TEST(!fs::exists(b.dir / "out"));
    b.options.clients = {b.dir / "a"};
    b.options.only = {"terrain"};
    says(b.bad(), "no part terrain (there are: copies, database, icons, maps)");
}

// Those of the program, in their order: what the server needs first.
BOOST_AUTO_TEST_CASE(the_parts_there_are)
{
    std::vector<std::string> names;
    for (auto const& part : all_parts())
    {
        names.emplace_back(part.info.name);
        BOOST_TEST(static_cast<bool>(part.make));
    }
    BOOST_TEST(names == (std::vector<std::string>{"database", "icons", "maps", "terrain", "objects"}), boost::test_tools::per_element());
}

BOOST_AUTO_TEST_SUITE_END()
