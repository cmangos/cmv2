// SPDX-License-Identifier: MIT
#define BOOST_TEST_MODULE cm_extract_manifest
#include <boost/test/included/unit_test.hpp>

#include "extract/manifest/Manifest.h"

#include <cm/paths/Paths.h>
#include <cm/test/TempDir.h>

#include <fstream>

using namespace cm::extract;
using cm::link::Expansion;
namespace fs = std::filesystem;

namespace
{

Manifest some(PartInfo const& part)
{
    Manifest out;
    out.part = part.name;
    out.format = part.format;
    out.version = "tbc";
    out.build = 8606;
    out.locale = "enUS";
    out.client = "print";
    out.archives = {"12 Data/patch.MPQ"};
    out.notes = {"one thing", "another"};
    out.files[std::string{part.place} + "/a b.png"] = {std::string(64, 'a'), 5};
    out.files[std::string{part.place} + "/c.png"] = {std::string(64, 'b'), 0};
    return out;
}

void put(fs::path const& path, std::string const& text)
{
    fs::create_directories(path.parent_path());
    std::ofstream{path, std::ios::binary} << text;
}

} // namespace

BOOST_AUTO_TEST_CASE(written_then_read)
{
    cm::test::TempDir const root{"cm_extract"};
    auto const path = manifest_path(root, Expansion::tbc, parts::icons);
    BOOST_TEST((path == root / "tbc/icons/manifest.txt"));
    BOOST_TEST((manifest_path(root, Expansion::tbc, parts::database) == root / "tbc/database.txt"));
    auto const text = to_text(some(parts::icons));
    put(path, text);
    auto const back = find_part(root, Expansion::tbc, parts::icons);
    BOOST_TEST_REQUIRE(back.has_value(), (back ? "" : back.error()));
    BOOST_TEST(to_text(*back) == text);
    BOOST_TEST(back->files.at("icons/a b.png").size == 5U);

    // Cut anywhere: never whole.
    for (std::size_t size = 0; size < text.size(); ++size)
    {
        put(path, text.substr(0, size));
        auto const cut = read_manifest(path);
        BOOST_TEST(!(cut && cut->whole), size);
        BOOST_TEST(!find_part(root, Expansion::tbc, parts::icons).has_value(), size);
    }
}

BOOST_AUTO_TEST_CASE(what_a_reader_is_told)
{
    cm::test::TempDir const root{"cm_extract"};
    auto const path = manifest_path(root, Expansion::tbc, parts::icons);
    auto const told = [&](PartInfo const& part = parts::icons) {
        auto const found = find_part(root, Expansion::tbc, part);
        BOOST_TEST_REQUIRE(!found.has_value());
        BOOST_TEST(found.error().contains("run cm_extract --client \"<the folder of your 2.4.3 client>\" --out \"" +
                                          cm::paths::to_utf8(std::filesystem::path{root}) + "\" --only " + std::string{part.name}),
                   found.error());
        return found.error();
    };
    BOOST_TEST(told().contains("the icons of tbc are not there"));
    put(path, "something else\n");
    BOOST_TEST(told().contains("not made by this version of cm_extract"));
    auto manifest = some(parts::icons);
    auto const text = to_text(manifest);
    put(path, text.substr(0, text.find("end ")));
    BOOST_TEST(told().contains("damaged"));
    manifest.version = "wotlk";
    put(path, to_text(manifest));
    BOOST_TEST(told().contains("it holds the icons of wotlk"));

    put(path, text);
    auto newer = parts::icons;
    newer.format = parts::icons.format + 1;
    BOOST_TEST(told(newer).contains("made by an older cm_extract"));
    manifest = some(parts::icons);
    ++manifest.format;
    put(path, to_text(manifest));
    BOOST_TEST(told().contains("made by a newer cm_extract"));

    // The database: its manifest, and the file that is common to the versions.
    put(manifest_path(root, Expansion::tbc, parts::database), [] {
        auto of = some(parts::database);
        of.files.clear();
        return to_text(of);
    }());
    BOOST_TEST(told(parts::database).contains("are not there"));
    put(root / "client.db", "x");
    BOOST_TEST(find_part(root, Expansion::tbc, parts::database).has_value());
}

BOOST_AUTO_TEST_CASE(the_names)
{
    for (auto const* const good : {"icons/Map.png", "icons/a/b c.png", "worldmap/\xC3\xA9.png", "a", "icons/a..b"})
        BOOST_TEST(good_name(good), good);
    for (auto const* const bad : {"", "/", "/a", "a/", "a//b", ".", "..", "icons/../x", "icons/.hidden", "icons\\x", "C:/x", "a\nb", "a ", "a.",
                                  "a/ b", "a?"})
        BOOST_TEST(!good_name(bad), bad);

    // Those of a manifest that would leave its directory are not taken: it is not whole then.
    cm::test::TempDir const root{"cm_extract"};
    auto text = to_text(some(parts::icons));
    text.replace(text.find("icons/c.png"), 11, "../../c.png");
    put(root / "m", text);
    auto const read = read_manifest(root / "m");
    BOOST_TEST_REQUIRE(read.has_value());
    BOOST_TEST(read->files.size() == 1U);
    BOOST_TEST(!read->whole);
}
