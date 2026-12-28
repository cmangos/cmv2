// SPDX-License-Identifier: MIT
#include <boost/test/unit_test.hpp>

#include <cm/paths/Private.h>
#include <cm/test/TempDir.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

using namespace cm::paths;
namespace fs = std::filesystem;

BOOST_AUTO_TEST_SUITE(private_files)

BOOST_AUTO_TEST_CASE(written_whole_for_their_owner)
{
    cm::test::TempDir const place{"cm_private"};
    auto const dir = place / "a";
    BOOST_REQUIRE(make_private_dir(dir / "b").has_value());
    BOOST_TEST(make_private_dir(dir / "b").has_value()); // already there
    BOOST_TEST(!open_to_others(dir));
    BOOST_TEST(!open_to_others(dir / "b"));
    auto const file = dir / "b" / "secret";
    for (std::string const text : {"one\n", "another, longer\n", ""})
    {
        BOOST_REQUIRE(write_private(file, text).has_value());
        BOOST_TEST(!open_to_others(file));
        auto const back = read_private(file, 100);
        BOOST_REQUIRE(back.has_value());
        BOOST_TEST(*back == text);
    }
    BOOST_TEST(std::distance(fs::directory_iterator{dir / "b"}, {}) == 1); // no temporary file left
    BOOST_TEST(!write_private(dir / "nowhere" / "secret", "x").has_value());
    BOOST_TEST(!make_private_dir(file / "under a file").has_value());
}

BOOST_AUTO_TEST_CASE(read_only_when_nobody_else_can)
{
    cm::test::TempDir const place{"cm_private"};
    auto const file = place / "key";
    BOOST_REQUIRE(write_private(file, "abc").has_value());
    BOOST_TEST(read_private(file, 3).value() == "abc");
    BOOST_TEST(!read_private(file, 2).has_value()); // too long
    BOOST_TEST(!read_private(place / "missing", 100).has_value());
    BOOST_TEST(!read_private(place.path(), 100).has_value()); // a folder
#ifndef _WIN32 // there, a new file has the rights of its folder
    fs::permissions(file, fs::perms::group_read, fs::perm_options::add);
    BOOST_TEST(open_to_others(file));
    auto const refused = read_private(file, 100);
    BOOST_REQUIRE(!refused.has_value());
    BOOST_TEST(refused.error().find("other users") != std::string::npos, refused.error());
#endif
    BOOST_REQUIRE(make_private(file).has_value());
    BOOST_TEST(!open_to_others(file));
    BOOST_TEST(read_private(file, 100).value() == "abc");
    BOOST_REQUIRE(make_private(place.path()).has_value());
    BOOST_TEST(read_private(file, 100).value() == "abc"); // a folder made private can still be entered
    BOOST_TEST(!make_private(place / "missing").has_value());
}

BOOST_AUTO_TEST_CASE(a_new_one_never_replaces_another)
{
    cm::test::TempDir const place{"cm_private"};
    auto const file = place / "key";
    BOOST_TEST(create_private(file, "first").value());
    BOOST_TEST(!create_private(file, "second").value());
    BOOST_TEST(read_private(file, 100).value() == "first");

    // Many at once: one wins, and what it wrote stays.
    for (int round = 0; round < 20; ++round)
    {
        auto const wanted = place / ("race" + std::to_string(round));
        std::atomic<int> winner{-1};
        std::atomic<int> winners{0};
        {
            std::vector<std::thread> threads;
            for (int i = 0; i < 6; ++i)
                threads.emplace_back([&, i] {
                    if (auto const made = create_private(wanted, std::to_string(i)); made && *made)
                    {
                        winner = i;
                        ++winners;
                    }
                });
            for (auto& thread : threads)
                thread.join();
        }
        BOOST_TEST(winners == 1);
        BOOST_TEST(read_private(wanted, 100).value() == std::to_string(winner));
    }
    BOOST_TEST(std::distance(fs::directory_iterator{place.path()}, {}) == 21); // no temporary file left
}

BOOST_AUTO_TEST_CASE(one_folder_for_the_programs_of_a_user)
{
    auto const dir = shared_dir();
    BOOST_REQUIRE_MESSAGE(dir.has_value(), (dir ? std::string{} : dir.error()));
    BOOST_TEST(fs::is_directory(*dir));
    BOOST_TEST(!open_to_others(*dir));
    BOOST_TEST(shared_dir().value() == *dir);
    BOOST_TEST(dir->u8string().size() < 80U); // the name of a socket fits after it
}

BOOST_AUTO_TEST_SUITE_END()
