// SPDX-License-Identifier: MIT
#define BOOST_TEST_MODULE cm_paths
#include <boost/test/included/unit_test.hpp>

#include <cm/paths/Paths.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

#ifdef _WIN32
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace
{

// Folders of its own, and another current folder.
struct Places
{
    Places()
        : before(fs::current_path()),
          root(fs::canonical(fs::temp_directory_path()) / ("cm_paths_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())))
    {
        fs::create_directories(root / "here");
        fs::create_directories(root / "conf");
        fs::current_path(root / "here");
    }
    ~Places()
    {
        std::error_code ec;
        fs::current_path(before, ec);
        fs::remove_all(root, ec);
    }
    static void make(fs::path const& file) { std::ofstream{file} << "x"; }
    fs::path before;
    fs::path root;
};

} // namespace

BOOST_AUTO_TEST_CASE(the_program_that_runs)
{
    Places const places;
    BOOST_TEST(cm::paths::executable().is_absolute());
    BOOST_TEST(cm::paths::executable().stem() == "cm_paths_tests");
    BOOST_TEST(fs::exists(cm::paths::executable()));
    BOOST_TEST(cm::paths::executable_dir() == cm::paths::executable().parent_path());
}

BOOST_AUTO_TEST_CASE(the_first_that_exists)
{
    Places const places;
    auto const conf = places.root / "conf";
    std::string const name = places.root.filename().string() + ".conf"; // nobody else's
    auto const mine = cm::paths::executable_dir() / name;

    BOOST_TEST(cm::paths::find(name, conf) == name); // nowhere: as given
    Places::make(mine);
    BOOST_TEST(cm::paths::find(name, conf) == mine);
    BOOST_TEST(cm::paths::find(fs::path{"no such folder"} / name, conf) == fs::path{"no such folder"} / name);
    BOOST_TEST(cm::paths::find(fs::path{".."} / cm::paths::executable_dir().filename() / name) == mine);
    Places::make(conf / name);
    BOOST_TEST(cm::paths::find(name, conf) == conf / name);
    BOOST_TEST(cm::paths::find(fs::path{"../etc"} / name, conf) == conf / name);
    BOOST_TEST(cm::paths::find(name) == mine);
    Places::make(name);
    BOOST_TEST(cm::paths::find(name, conf) == name);
    fs::remove(mine);

    auto const missing = places.root / "missing" / name;
    BOOST_TEST(cm::paths::find(missing, conf) == missing); // absolute: that one or none
    BOOST_TEST(cm::paths::find({}, conf).empty());
    fs::create_directories(conf / "modules");
    BOOST_TEST(cm::paths::find("modules", conf) == conf / "modules"); // a folder too
}

BOOST_AUTO_TEST_CASE(paths_travel_as_utf8)
{
    std::filesystem::path const path{u8"/srv/Sébastien/данные/été.db"};
    BOOST_TEST(cm::paths::to_utf8(path) == "/srv/S\xc3\xa9" "bastien/\xd0\xb4\xd0\xb0\xd0\xbd\xd0\xbd\xd1\x8b\xd0\xb5/\xc3\xa9t\xc3\xa9.db");
    BOOST_TEST((cm::paths::from_utf8(cm::paths::to_utf8(path)) == path));
    BOOST_TEST(cm::paths::from_utf8("").empty());
}

#ifdef _WIN32
// Else the messages of the system, in the language of the machine, would be read as broken UTF-8 (cmake/utf8.manifest).
BOOST_AUTO_TEST_CASE(texts_are_utf8)
{
    BOOST_TEST(::GetACP() == static_cast<unsigned>(CP_UTF8));
}
#endif
