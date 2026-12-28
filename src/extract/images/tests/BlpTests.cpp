// SPDX-License-Identifier: MIT
#include "Pictures.h"

#include "extract/images/Blp.h"

#include <optional>

using namespace cm;
using namespace cm::extract;
using namespace cm::extract::test;

BOOST_AUTO_TEST_SUITE(blp)

namespace
{

Image read(Blp const& blp)
{
    auto image = read_blp(make_blp(blp));
    BOOST_TEST_REQUIRE(image.has_value(), (image ? "" : image.error()));
    BOOST_TEST_REQUIRE((image->width == blp.width && image->height == blp.height));
    BOOST_TEST_REQUIRE(image->pixels.size() == std::size_t{blp.width} * blp.height * 4);
    return std::move(*image);
}

Bytes block(std::uint16_t a, std::uint16_t b, std::uint32_t which, std::optional<std::uint64_t> alphas = {})
{
    bytes::Writer w{16};
    if (alphas)
        w.u64(*alphas);
    w.u16(a), w.u16(b), w.u32(which);
    return std::move(w).take();
}

constexpr std::uint16_t red_565 = 0xF800;
constexpr std::uint16_t blue_565 = 0x001F;

std::string error_of(Bytes const& bytes)
{
    auto const image = read_blp(bytes);
    return image ? "" : image.error();
}

} // namespace

// The first above the second: two colours between them. Pixels from the lowest bits.
BOOST_AUTO_TEST_CASE(dxt1_four_colours)
{
    auto const image = read({2, 1, 0, 4, 4, block(red_565, blue_565, 0b11'10'01'00), {}});
    BOOST_TEST((at(image, 0, 0) == red));
    BOOST_TEST((at(image, 1, 0) == blue));
    BOOST_TEST((at(image, 2, 0) == Rgba{170, 0, 85, 255}));
    BOOST_TEST((at(image, 3, 0) == Rgba{85, 0, 170, 255}));
    BOOST_TEST((at(image, 0, 1) == red));
}

// The first not above: their middle, and black, transparent only in a picture with an alpha.
BOOST_AUTO_TEST_CASE(dxt1_three_colours)
{
    for (std::uint8_t const depth : {std::uint8_t{0}, std::uint8_t{1}})
    {
        auto const image = read({2, depth, 0, 4, 4, block(blue_565, red_565, 0b11'10), {}});
        BOOST_TEST((at(image, 0, 0) == Rgba{127, 0, 127, 255}));
        BOOST_TEST((at(image, 1, 0) == Rgba{0, 0, 0, static_cast<std::uint8_t>(depth == 0 ? 255 : 0)}));
        BOOST_TEST((at(image, 2, 0) == blue));
    }
}

// 6 bits of green, brought to 8.
BOOST_AUTO_TEST_CASE(dxt1_green)
{
    BOOST_TEST((at(read({2, 0, 0, 4, 4, block(0x07E0, 0, 0), {}}), 3, 3) == green));
    BOOST_TEST((at(read({2, 0, 0, 4, 4, block(32 << 5, 0, 0), {}}), 0, 0) == Rgba{0, 130, 0, 255}));
}

BOOST_AUTO_TEST_CASE(dxt3)
{
    // Four bits for each pixel; the colours never become three, even when the first is not above.
    auto const image = read({2, 8, 1, 4, 4, block(blue_565, red_565, 0b11'00, 0x8000'0000'0000'000F), {}});
    BOOST_TEST((at(image, 0, 0) == blue));
    BOOST_TEST((at(image, 1, 0) == Rgba{170, 0, 85, 0}));
    BOOST_TEST((at(image, 3, 3) == Rgba{0, 0, 255, 136}));
}

BOOST_AUTO_TEST_CASE(dxt5)
{
    auto const alphas = [](std::uint64_t a, std::uint64_t b, std::uint64_t which) { return a | (b << 8) | (which << 16); };
    // The first above: six between them.
    auto const eight = read({2, 8, 7, 4, 4, block(red_565, 0, 0, alphas(210, 0, 0b111'010'001'000)), {}});
    BOOST_TEST((at(eight, 0, 0) == Rgba{255, 0, 0, 210}));
    BOOST_TEST(at(eight, 1, 0)[3] == 0);
    BOOST_TEST(at(eight, 2, 0)[3] == 180);
    BOOST_TEST(at(eight, 3, 0)[3] == 30);
    // Not above: four between them, then nothing and all.
    auto const six = read({2, 8, 7, 4, 4, block(red_565, 0, 0, alphas(0, 100, 0b111'110'101'010) | (std::uint64_t{1} << 61)), {}});
    BOOST_TEST(at(six, 0, 0)[3] == 20);
    BOOST_TEST(at(six, 1, 0)[3] == 80);
    BOOST_TEST(at(six, 2, 0)[3] == 0);
    BOOST_TEST(at(six, 3, 0)[3] == 255);
    BOOST_TEST(at(six, 3, 3)[3] == 100); // the last three bits
    auto const equal = read({2, 8, 7, 4, 4, block(red_565, 0, 0, alphas(100, 100, 0b111'110)), {}});
    BOOST_TEST((at(equal, 0, 0)[3] == 0 && at(equal, 1, 0)[3] == 255));
}

// Blocks by rows, and what a block has past the picture is dropped.
BOOST_AUTO_TEST_CASE(dxt_of_any_size)
{
    Bytes data;
    for (auto const color : {red_565, blue_565, std::uint16_t{0x07E0}, std::uint16_t{0xFFFF}})
        for (auto const byte : block(color, 0, 0))
            data.push_back(byte);
    auto const image = read({2, 0, 0, 5, 6, data, {}});
    BOOST_TEST((at(image, 3, 3) == red));
    BOOST_TEST((at(image, 4, 0) == blue));
    BOOST_TEST((at(image, 0, 5) == green));
    BOOST_TEST((at(image, 4, 5) == Rgba{255, 255, 255, 255}));
}

// The alphas come after the colours; the fourth byte of the palette is nothing.
BOOST_AUTO_TEST_CASE(with_a_palette)
{
    Bytes const palette{0, 0, 255, 7, 255, 0, 0, 7}; // red, blue
    Bytes const colors{0, 1, 1, 0};
    auto const with = [&](std::uint8_t depth, Bytes const& alphas) {
        auto data = colors;
        data.insert(data.end(), alphas.begin(), alphas.end());
        return read({1, depth, 8, 2, 2, data, palette});
    };
    auto const none = with(0, {});
    BOOST_TEST((at(none, 0, 0) == red));
    BOOST_TEST((at(none, 1, 0) == blue));
    BOOST_TEST((at(none, 1, 1) == red));
    auto const one = with(1, {0b0110});
    BOOST_TEST(at(one, 0, 0)[3] == 0);
    BOOST_TEST((at(one, 1, 0) == blue));
    BOOST_TEST((at(one, 0, 1) == blue));
    BOOST_TEST(at(one, 1, 1)[3] == 0);
    auto const four = with(4, {0xF1, 0x20});
    BOOST_TEST(at(four, 0, 0)[3] == 17);
    BOOST_TEST(at(four, 1, 0)[3] == 255);
    BOOST_TEST(at(four, 1, 1)[3] == 34);
    auto const eight = with(8, {1, 2, 3, 200});
    BOOST_TEST(at(eight, 0, 0)[3] == 1);
    BOOST_TEST((at(eight, 1, 1) == Rgba{255, 0, 0, 200}));
}

BOOST_AUTO_TEST_CASE(raw)
{
    Bytes const data{1, 2, 3, 4, 5, 6, 7, 8};
    BOOST_TEST((at(read({3, 8, 8, 1, 2, data, {}}), 0, 1) == Rgba{7, 6, 5, 8}));
    BOOST_TEST((at(read({3, 0, 8, 1, 2, data, {}}), 0, 0) == Rgba{3, 2, 1, 255}));
}

// One byte less than needed, for each way a picture is stored: said, before any memory is taken for it.
BOOST_AUTO_TEST_CASE(truncated)
{
    struct Case
    {
        std::uint8_t encoding, depth, kind;
        std::size_t size; // for 8 x 8
    };
    for (auto const& c : {Case{1, 0, 8, 64}, Case{1, 1, 8, 72}, Case{1, 4, 8, 96}, Case{1, 8, 8, 128}, Case{2, 0, 0, 32},
                          Case{2, 8, 1, 64}, Case{2, 8, 7, 64}, Case{3, 8, 8, 256}})
    {
        BOOST_TEST_CONTEXT("encoding " << int{c.encoding} << ", depth " << int{c.depth} << ", kind " << int{c.kind})
        {
            BOOST_TEST(error_of(make_blp({c.encoding, c.depth, c.kind, 8, 8, Bytes(c.size), {}})) == "");
            BOOST_TEST(error_of(make_blp({c.encoding, c.depth, c.kind, 8, 8, Bytes(c.size - 1), {}})) == "BLP: truncated");
        }
    }
    // Its data past the end of the file; its palette too.
    auto file = plain(red, 4, 4);
    file.pop_back();
    BOOST_TEST(error_of(file) == "BLP: truncated");
    auto small = make_blp({1, 0, 8, 1, 1, {}, {}});
    small.resize(148 + 1023);
    small[20] = 148, small[21] = 0; // the data where the palette is
    small[84] = 1;
    BOOST_TEST(error_of(small) == "BLP: truncated");
}

BOOST_AUTO_TEST_CASE(what_is_not_one)
{
    BOOST_TEST(error_of({}).contains("shorter"));
    auto const good = plain(red, 4, 4);
    BOOST_TEST(error_of(Bytes(good.begin(), good.begin() + 147)).contains("shorter"));
    auto const with = [&](std::size_t where, std::uint8_t value) {
        auto file = good;
        file[where] = value;
        return error_of(file);
    };
    BOOST_TEST(with(3, '1').contains("not a BLP2"));
    BOOST_TEST(with(4, 0).contains("not a BLP2"));
    BOOST_TEST(with(8, 4).contains("a way we do not read (4)"));
    BOOST_TEST(with(12, 0).contains("0 x 4"));
    BOOST_TEST(with(18, 1).contains("4 x 65540"));
    BOOST_TEST(error_of(make_blp({2, 8, 3, 4, 4, Bytes(64), {}})).contains("compressed in a way"));
    BOOST_TEST(error_of(make_blp({1, 3, 8, 4, 4, Bytes(64), {}})).contains("3 bits of alpha"));
}

BOOST_AUTO_TEST_SUITE_END()
