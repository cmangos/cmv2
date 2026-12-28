// SPDX-License-Identifier: MIT
// An extraction of small clients made by the test, and what is on the disk before and after.
#pragma once

#include "extract/Extract.h"
#include "extract/client/tests/ClientFixture.h"
#include "extract/Parts.h"
#include "extract/db/Tables.h"

#include <cm/bytes/Writer.h>
#include <cm/paths/Paths.h>
#include <cm/test/TempDir.h>

#include <boost/test/unit_test.hpp>

#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace cm::extract::test
{

namespace fs = std::filesystem;
using link::Expansion;

inline constexpr std::array all_versions{Expansion::classic, Expansion::tbc, Expansion::wotlk};

struct TableShape
{
    std::uint32_t fields = 0; // 0: this version has not the table
    std::uint32_t record_size = 0;
};

// `records` of nothing but their number, from `first` on.
inline Bytes make_table(TableShape shape, std::uint32_t records = 0, std::uint32_t first = 1)
{
    bytes::Writer w{64};
    w.u32(0x43424457); // "WDBC"
    w.u32(records);
    w.u32(shape.fields);
    w.u32(shape.record_size);
    w.u32(1);
    for (std::uint32_t r = 0; r < records; ++r)
        for (std::uint32_t at = 0; at < shape.record_size; at += 4)
            w.u32(at == 0 ? first + r : 0);
    w.u8(0);
    return std::move(w).take();
}

inline TableShape shape_of(db::TableSpec const& table, Expansion e)
{
    auto const size = table.size.at(static_cast<std::size_t>(e));
    return size == db::none ? TableShape{} : TableShape{table.declared_fields(e), size};
}

inline TableShape shape_of(std::string_view name, Expansion e)
{
    for (auto const& table : db::tables())
        if (table.file == name)
            return shape_of(table, e);
    return {};
}

// AreaTable, its first area told by its number.
inline Bytes areas(Expansion e, std::uint32_t first)
{
    return make_table(shape_of("AreaTable", e), 3, first);
}

// A client with every table client.db takes, and one it does not.
inline Client whole_client(Expansion e)
{
    Client client{e};
    for (auto const& table : db::tables())
        if (auto const shape = shape_of(table, e); shape.fields != 0)
            client.table(std::string{table.file}, make_table(shape));
    client.table("AreaTable", areas(e, 12));
    client.table("Unknown", make_table({2, 8}));
    return client;
}

inline std::string text_of(fs::path const& path)
{
    std::ifstream in{path, std::ios::binary};
    return {std::istreambuf_iterator<char>{in}, {}};
}

inline std::string text_of(Bytes const& bytes)
{
    return {bytes.begin(), bytes.end()};
}

// All there is under a directory, by path: a link's target, a file's bytes.
inline std::map<std::string, std::string> picture(fs::path const& root)
{
    std::map<std::string, std::string> out;
    for (auto const& entry : fs::recursive_directory_iterator{root})
        out[cm::paths::to_utf8(entry.path())] = entry.is_symlink()     ? "-> " + cm::paths::to_utf8(fs::read_symlink(entry.path()))
                                                : entry.is_directory() ? "dir"
                                                                       : text_of(entry.path());
    return out;
}

inline bool says(std::string const& text, std::string const& what)
{
    BOOST_TEST_CONTEXT(text) BOOST_TEST(text.contains(what), what);
    return text.contains(what);
}

inline std::string joined(std::vector<std::string> const& lines)
{
    std::string out;
    for (auto const& line : lines)
        out += line + "\n";
    return out;
}

// Windows lets only some users make links.
inline bool links_allowed()
{
    cm::test::TempDir const dir{"cm_extract_links"};
    std::error_code error;
    fs::create_directory(dir / "a");
    fs::create_directory_symlink(dir / "a", dir / "b", error);
    if (error)
        BOOST_TEST_MESSAGE("this user may not make links: passed over");
    return !error;
}

// A part of many files, whose work can be followed: the client's tables, copied as they are.
inline constexpr PartInfo copies{.name = "copies", .format = 1, .place = "copies"};

inline PartResult make_copies(PartContext const& context)
{
    constexpr std::string_view in_client = "DBFilesClient\\";
    std::vector<std::string> files;
    for (auto const& name : context.client.names(in_client))
    {
        auto file = std::string{copies.place} + "/" + name.substr(in_client.size());
        if (!context.made(file))
        {
            if (context.stop())
                return cm::unexpected(std::string{"stopped"});
            auto const bytes = context.client.read(name);
            if (!bytes)
                return cm::unexpected(bytes.error());
            write_file(context.dir / file, *bytes);
            context.done(file);
        }
        files.push_back(std::move(file));
    }
    return files;
}

struct Bench
{
    cm::test::TempDir dir{"cm_extract"};
    ExtractOptions options;
    std::vector<Part> parts{{copies, make_copies}};

    Bench()
    {
        options.clients = {dir / "client"};
        options.out = dir / "out";
    }
    void write(Client const& client) const
    {
        fs::remove_all(dir / "client");
        client.write(dir / "client");
    }
    [[nodiscard]] cm::expected<std::vector<PartDone>, std::string> run() const { return extract::extract(options, parts); }
    // Every part made.
    [[nodiscard]] std::vector<PartDone> all_good() const
    {
        auto done = run();
        BOOST_TEST_REQUIRE(done.has_value(), (done ? "" : done.error()));
        for (auto const& one : *done)
            BOOST_TEST_REQUIRE(!one.error.has_value(), one.part + ": " + one.error.value_or(""));
        return std::move(*done);
    }
    PartDone good() const // the only one
    {
        auto done = all_good();
        BOOST_TEST_REQUIRE(done.size() == 1U);
        return std::move(done.front());
    }
    // Refused at once, or the only part not made: why.
    std::string bad() const
    {
        auto const done = run();
        if (!done)
            return done.error();
        BOOST_TEST_REQUIRE(done->size() == 1U);
        BOOST_TEST_REQUIRE(done->front().error.has_value());
        return *done->front().error;
    }
    [[nodiscard]] fs::path made(Expansion e) const { return dir / "out" / std::string{link::to_string(e)}; }
    // Stops after `files` questions.
    void stop_after(int files)
    {
        options.stop = [left = files]() mutable { return left-- <= 0; };
    }
};

} // namespace cm::extract::test
