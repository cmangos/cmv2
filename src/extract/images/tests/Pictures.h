// SPDX-License-Identifier: MIT
// Pictures and tables made by the tests, and what they read back of a PNG. Nothing of Blizzard's in them.
#pragma once

#include "extract/Part.h"
#include "extract/client/ClientFiles.h"
#include "extract/client/tests/ClientFixture.h"
#include "extract/images/Image.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>
#include <cm/test/TempDir.h>

#include <boost/test/unit_test.hpp>

#include <zlib.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace cm::extract::test
{

using Rgba = std::array<std::uint8_t, 4>;
inline constexpr Rgba red{255, 0, 0, 255};
inline constexpr Rgba green{0, 255, 0, 255};
inline constexpr Rgba blue{0, 0, 255, 255};

inline Rgba at(Image const& image, std::uint32_t x, std::uint32_t y)
{
    BOOST_TEST_REQUIRE((x < image.width && y < image.height));
    Rgba out{};
    std::copy_n(image.pixels.begin() + static_cast<std::ptrdiff_t>((std::size_t{y} * image.width + x) * 4), 4, out.begin());
    return out;
}

struct Blp
{
    std::uint8_t encoding = 3; // 1: a palette, 2: DXT, 3: raw
    std::uint8_t depth = 8;    // of its alpha
    std::uint8_t kind = 8;     // of DXT
    std::uint32_t width = 4;
    std::uint32_t height = 4;
    Bytes data;
    Bytes palette; // blue, green, red, and what is not an alpha
};

inline Bytes make_blp(Blp blp)
{
    blp.palette.resize(1024);
    bytes::Writer w{1172 + blp.data.size()};
    w.u32(0x32504C42);
    w.u32(1);
    w.u8(blp.encoding), w.u8(blp.depth), w.u8(blp.kind), w.u8(0);
    w.u32(blp.width), w.u32(blp.height);
    w.u32(1172);
    for (int i = 0; i < 15; ++i)
        w.u32(0);
    w.u32(static_cast<std::uint32_t>(blp.data.size()));
    for (int i = 0; i < 15; ++i)
        w.u32(0);
    w.bytes(blp.palette);
    w.bytes(blp.data);
    return std::move(w).take();
}

// All of one colour, raw.
inline Bytes plain(Rgba color, std::uint32_t width, std::uint32_t height)
{
    Blp blp;
    blp.width = width, blp.height = height;
    for (std::size_t i = 0; i < std::size_t{width} * height; ++i)
        blp.data.insert(blp.data.end(), {color[2], color[1], color[0], color[3]});
    return make_blp(blp);
}

// A table of the client: its records, each of `words` words, a text being put with the others.
using Word = std::variant<std::uint32_t, float, std::string>;
inline Bytes make_table(std::uint32_t words, std::vector<std::vector<Word>> const& records)
{
    bytes::Writer body{64};
    Bytes strings{0};
    for (auto const& record : records)
        for (std::uint32_t i = 0; i < words; ++i)
        {
            auto const word = i < record.size() ? record[i] : Word{0U};
            if (auto const* const number = std::get_if<std::uint32_t>(&word))
                body.u32(*number);
            else if (auto const* const real = std::get_if<float>(&word))
                body.f32(*real);
            else
            {
                auto const& text = std::get<std::string>(word);
                body.u32(text.empty() ? 0 : static_cast<std::uint32_t>(strings.size()));
                strings.insert(strings.end(), text.begin(), text.end());
                strings.push_back(0);
            }
        }
    bytes::Writer out{64};
    out.u32(0x43424457);
    out.u32(static_cast<std::uint32_t>(records.size()));
    out.u32(words);
    out.u32(words * 4);
    out.u32(static_cast<std::uint32_t>(strings.size()));
    out.bytes(body.view());
    out.bytes(strings);
    return std::move(out).take();
}

inline std::string read_text(std::filesystem::path const& path)
{
    std::ifstream in{path, std::ios::binary};
    return {std::istreambuf_iterator<char>{in}, {}};
}

// Our own PNG files only: 8 bits, rows as they are. Everything in it is checked.
struct Png
{
    Image image;
    std::uint8_t kind = 0; // 2: colours, 3: a palette, 6: colours and alpha
    std::size_t colors = 0; // of the palette
};
inline Png read_png(std::span<const std::uint8_t> file)
{
    bytes::Reader r{file};
    BOOST_TEST_REQUIRE((r.array<8>() == std::array<std::uint8_t, 8>{0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'}));
    Png out;
    Bytes palette;
    Bytes packed;
    for (std::string name; name != "IEND";)
    {
        auto const size = r.be<std::uint32_t>();
        BOOST_TEST_REQUIRE(r.remaining() >= std::size_t{size} + 8);
        auto const named = r.bytes(std::size_t{size} + 4);
        name.assign(named.begin(), named.begin() + 4);
        BOOST_TEST(r.be<std::uint32_t>() == crc32(0, named.data(), static_cast<uInt>(named.size())));
        auto const body = named.subspan(4);
        if (name == "IHDR")
        {
            bytes::Reader head{body};
            out.image.width = head.be<std::uint32_t>();
            out.image.height = head.be<std::uint32_t>();
            BOOST_TEST(head.u8() == 8);
            out.kind = head.u8();
            BOOST_TEST((head.array<3>() == std::array<std::uint8_t, 3>{}));
            BOOST_TEST(head.at_end());
        }
        else if (name == "PLTE")
            palette.assign(body.begin(), body.end());
        else if (name == "IDAT")
            packed.assign(body.begin(), body.end());
    }
    BOOST_TEST(r.at_end());
    out.colors = palette.size() / 3;
    std::size_t const channels = out.kind == 6 ? 4 : out.kind == 2 ? 3 : 1;
    auto const row = out.image.width * channels + 1;
    Bytes plain_rows(row * out.image.height);
    auto size = static_cast<uLong>(plain_rows.size());
    BOOST_TEST_REQUIRE(uncompress(plain_rows.data(), &size, packed.data(), static_cast<uLong>(packed.size())) == Z_OK);
    BOOST_TEST_REQUIRE(size == plain_rows.size());
    for (std::size_t y = 0; y < out.image.height; ++y)
    {
        BOOST_TEST_REQUIRE(plain_rows[y * row] == 0);
        for (std::size_t x = 0; x < out.image.width; ++x)
        {
            auto const* from = &plain_rows[y * row + 1 + x * channels];
            if (out.kind == 3)
            {
                BOOST_TEST_REQUIRE(*from < out.colors);
                from = &palette[std::size_t{*from} * 3];
            }
            out.image.pixels.insert(out.image.pixels.end(), {from[0], from[1], from[2], channels == 4 ? from[3] : std::uint8_t{255}});
        }
    }
    return out;
}
inline Png read_png(std::filesystem::path const& path)
{
    BOOST_TEST_REQUIRE(std::filesystem::is_regular_file(path), path.string());
    auto const text = read_text(path);
    return read_png(Bytes{text.begin(), text.end()});
}

// A client written on the disk and opened, and where its pictures go.
struct Making
{
    cm::test::TempDir dir{"cm_extract_images"};
    ClientFiles client;
    std::vector<std::string> notes;
    std::vector<std::string> said;
    std::function<bool()> stop;

    explicit Making(Client const& from) : client{opened(from, dir / "client")} {}

    [[nodiscard]] PartContext context(unsigned threads = 2, std::string const& to = "out")
    {
        return {client, dir / to, dir / "shared", threads, [this](std::string const& line) { said.push_back(line); }, stop,
                [this](std::string note) { notes.push_back(std::move(note)); }};
    }
    [[nodiscard]] bool noted(std::string_view what) const
    {
        return std::ranges::any_of(notes, [&](auto const& note) { return note.contains(what); });
    }
    [[nodiscard]] std::filesystem::path out(std::string const& name) const { return dir.path() / "out" / name; }

private:
    static ClientFiles opened(Client const& from, std::filesystem::path const& to)
    {
        from.write(to);
        auto files = ClientFiles::open(to);
        BOOST_TEST_REQUIRE(files.has_value(), (files ? "" : files.error()));
        return std::move(*files);
    }
};

inline std::vector<std::string> made(PartResult const& result)
{
    BOOST_TEST_REQUIRE(result.has_value(), (result ? "" : result.error()));
    return *result;
}

// Every file under a directory, by its name in it.
inline std::map<std::string, std::string> all_of(std::filesystem::path const& dir)
{
    std::map<std::string, std::string> out;
    for (auto const& entry : std::filesystem::recursive_directory_iterator{dir})
        if (entry.is_regular_file())
            out[entry.path().lexically_relative(dir).generic_string()] = read_text(entry.path());
    return out;
}

} // namespace cm::extract::test
