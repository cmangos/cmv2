// SPDX-License-Identifier: MIT
#include "Pictures.h"

#include "extract/images/Making.h"
#include "extract/images/Png.h"

#include <atomic>
#include <cstdlib>
#include <stdexcept>

using namespace cm;
using namespace cm::extract;
using namespace cm::extract::test;

BOOST_AUTO_TEST_SUITE(image)

namespace
{

Image filled(Rgba color, std::uint32_t width, std::uint32_t height)
{
    Image out{width, height};
    for (std::size_t i = 0; i < out.pixels.size(); ++i)
        out.pixels[i] = color[i % 4];
    return out;
}

void set(Image& image, std::uint32_t x, std::uint32_t y, Rgba color)
{
    std::ranges::copy(color, image.pixels.begin() + static_cast<std::ptrdiff_t>((std::size_t{y} * image.width + x) * 4));
}

Png through_png(Image const& image, std::uint32_t colors)
{
    auto const png = to_png(image, colors);
    BOOST_TEST_REQUIRE(png.has_value());
    return read_png(*png);
}

} // namespace

BOOST_AUTO_TEST_CASE(laid_on_another)
{
    auto under = filled(red, 4, 4);
    auto over = filled(blue, 3, 3);
    set(over, 1, 0, {0, 255, 0, 0}); // transparent: nothing
    set(over, 0, 1, {0, 0, 255, 51});
    lay(under, over, 2, 2, 1, 2);
    BOOST_TEST((at(under, 1, 2) == blue));
    BOOST_TEST((at(under, 2, 2) == red));
    BOOST_TEST((at(under, 1, 3) == Rgba{204, 0, 51, 255}));
    BOOST_TEST((at(under, 3, 2) == red)); // past the 2 x 2 taken of it
    Image nothing{1, 1};
    lay(nothing, filled({1, 2, 3, 100}, 1, 1), 1, 1, 0, 0);
    BOOST_TEST((at(nothing, 0, 0) == Rgba{1, 2, 3, 100}));
    lay(nothing, filled({1, 2, 3, 100}, 1, 1), 1, 1, 0, 0);
    BOOST_TEST(at(nothing, 0, 0)[3] == 161);
}

BOOST_AUTO_TEST_CASE(laid_out_of_it)
{
    auto under = filled(red, 4, 4);
    auto const over = filled(blue, 3, 3);
    lay(under, over, 3, 3, -2, -2);
    lay(under, over, 3, 3, 3, 3);
    constexpr std::int64_t away = std::int64_t{1} << 32;
    for (auto const x : {-away, std::int64_t{-3}, std::int64_t{4}, away})
        lay(under, over, 3, 3, x, 0), lay(under, over, 3, 3, 0, x);
    int blues = 0;
    for (std::uint32_t i = 0; i < 16; ++i)
        blues += at(under, i % 4, i / 4) == blue ? 1 : 0;
    BOOST_TEST(blues == 2);
    BOOST_TEST((at(under, 0, 0) == blue && at(under, 3, 3) == blue));
}

BOOST_AUTO_TEST_CASE(made_smaller)
{
    // 3 to 2: the middle one goes half to each side.
    Image three{3, 1};
    set(three, 0, 0, {90, 0, 0, 255}), set(three, 1, 0, {30, 0, 0, 255}), set(three, 2, 0, {0, 0, 60, 255});
    auto const two = reduced(three, 2, 1);
    BOOST_TEST((at(two, 0, 0) == Rgba{70, 0, 0, 255}));
    BOOST_TEST((at(two, 1, 0) == Rgba{10, 0, 40, 255}));
    // The colour of what is transparent does not count.
    Image pair{1, 2};
    set(pair, 0, 0, {200, 100, 0, 255}), set(pair, 0, 1, {0, 0, 255, 0});
    BOOST_TEST((at(reduced(pair, 1, 1), 0, 0) == Rgba{200, 100, 0, 128}));
    BOOST_TEST((at(reduced(filled({9, 9, 9, 0}, 4, 4), 2, 2), 1, 1) == Rgba{}));

    auto const small = scaled(filled(green, 5, 3), 0.5);
    BOOST_TEST((small.width == 3 && small.height == 2));
    BOOST_TEST((at(small, 2, 1) == green));
    auto const one = scaled(filled(green, 5, 3), 0.05);
    BOOST_TEST((one.width == 1 && one.height == 1));
    BOOST_TEST((scaled(three, 1.0).pixels == three.pixels));
}

BOOST_AUTO_TEST_CASE(its_corner)
{
    auto whole = filled(red, 3, 3);
    set(whole, 1, 1, blue), set(whole, 2, 1, green);
    auto const corner = cropped(whole, 2, 2);
    BOOST_TEST((corner.width == 2 && corner.height == 2 && corner.pixels.size() == 16));
    BOOST_TEST((at(corner, 0, 1) == red && at(corner, 1, 1) == blue));
}

BOOST_AUTO_TEST_CASE(few_colours)
{
    // Those that fit stay as they are.
    auto flag = filled(red, 3, 1);
    set(flag, 1, 0, green), set(flag, 2, 0, blue);
    auto const same = indexed(flag, 3);
    BOOST_TEST(same.palette.size() == 9);
    BOOST_TEST((through_png(flag, 3).image.pixels == flag.pixels));

    // Too many: cut where they vary the most, in halves of as many pixels.
    Image greys{4, 1};
    for (std::uint32_t x = 0; x < 4; ++x)
    {
        auto const v = std::array<std::uint8_t, 4>{0, 16, 200, 248}[x];
        set(greys, x, 0, {10, v, 10, 255});
    }
    auto const two = through_png(greys, 2);
    BOOST_TEST(two.colors == 2);
    BOOST_TEST((at(two.image, 0, 0) == Rgba{10, 8, 10, 255} && at(two.image, 1, 0) == Rgba{10, 8, 10, 255}));
    BOOST_TEST((at(two.image, 2, 0) == Rgba{10, 224, 10, 255} && at(two.image, 3, 0) == Rgba{10, 224, 10, 255}));

    // One that is nearly all of the picture is alone, the others are together.
    Image spot = filled({0, 0, 0, 255}, 10, 1);
    set(spot, 8, 0, {200, 0, 0, 255}), set(spot, 9, 0, {240, 0, 0, 255});
    BOOST_TEST((at(through_png(spot, 2).image, 9, 0) == Rgba{220, 0, 0, 255}));

    // 4096 of them: no more than asked, and near.
    Image all{64, 64};
    for (std::uint32_t i = 0; i < 4096; ++i)
        set(all, i % 64, i / 64, {static_cast<std::uint8_t>(i % 16 * 17), static_cast<std::uint8_t>(i / 16 % 16 * 17),
                                  static_cast<std::uint8_t>(i / 256 * 17), 255});
    auto const close = through_png(all, 256);
    BOOST_TEST(close.kind == 3);
    BOOST_TEST(close.colors == 256);
    int farthest = 0;
    for (std::size_t i = 0; i < all.pixels.size(); ++i)
        farthest = std::max(farthest, std::abs(int{all.pixels[i]} - int{close.image.pixels[i]}));
    BOOST_TEST(farthest <= 48);
}

BOOST_AUTO_TEST_CASE(as_png)
{
    auto picture = filled(red, 3, 2);
    set(picture, 1, 1, {1, 2, 3, 255});
    auto const colors = through_png(picture, 0);
    BOOST_TEST(colors.kind == 2);
    BOOST_TEST((colors.image.width == 3 && colors.image.height == 2));
    BOOST_TEST((colors.image.pixels == picture.pixels));
    BOOST_TEST(through_png(picture, 256).kind == 3);
    set(picture, 2, 0, {4, 5, 6, 254});
    auto const alpha = through_png(picture, 256);
    BOOST_TEST(alpha.kind == 6);
    BOOST_TEST((alpha.image.pixels == picture.pixels));
    BOOST_TEST(!to_png(Image{}, 256).has_value());
}

BOOST_AUTO_TEST_CASE(names_of_files)
{
    BOOST_TEST(file_name("Spell_Fire-01") == "spell_fire-01");
    BOOST_TEST(file_name("..\\../a b.c:d\xC3\xA9") == "______a_b_c_d__");
    BOOST_TEST(file_name("") == "");
    for (auto const* const kept : {"CON", "prn", "Aux", "nul", "COM1", "lpt9", "com0"})
        BOOST_TEST(file_name(kept) == lower(kept) + "_");
    for (auto const* const free : {"console", "com", "com10", "coma", "lpt"})
        BOOST_TEST(file_name(free) == free);
    BOOST_TEST(file_name(std::string(200, 'a')).size() == 200);
    BOOST_TEST(file_name(std::string(201, 'a')) == "");
}

BOOST_AUTO_TEST_CASE(texts)
{
    std::string const written = R"("a\"b\\c\u000a\u007f?")"; // Visual Studio: not inside the macro
    BOOST_TEST(json_text("a\"b\\c\n\x7F\xE9") == written);
    BOOST_TEST(some_of({"a", "b"}) == "a, b");
    BOOST_TEST(some_of(std::vector<std::string>(23, "x")).ends_with("x and 3 more"));
}

BOOST_AUTO_TEST_CASE(work_shared)
{
    Making making{Client{link::Expansion::tbc}};
    for (unsigned const threads : {0U, 1U, 4U, 1000U})
    {
        std::vector<std::atomic<int>> times(100);
        auto const done = share(making.context(threads), times.size(), [&](std::size_t i) -> Done {
            ++times[i];
            return {};
        });
        BOOST_TEST(done.has_value());
        BOOST_TEST(std::ranges::all_of(times, [](auto const& n) { return n == 1; }));
    }
    BOOST_TEST(share(making.context(), 0, [](std::size_t) -> Done { return cm::unexpected(std::string{"called"}); }).has_value());

    std::atomic<int> after{0};
    auto const failed = share(making.context(4), 100000, [&](std::size_t i) -> Done {
        if (i == 10)
            return cm::unexpected(std::string{"disk full"});
        ++after;
        return {};
    });
    BOOST_TEST(failed.error() == "disk full");
    BOOST_TEST(after < 99999);
    BOOST_CHECK_THROW(static_cast<void>(share(making.context(4), 100, [](std::size_t i) -> Done {
                          if (i == 50)
                              throw std::runtime_error{"no memory"};
                          return {};
                      })),
                      std::runtime_error);

    int asked = 0;
    making.stop = [&] { return ++asked == 3; };
    std::atomic<int> worked{0};
    auto const stopped = share(making.context(4), 100, [&](std::size_t) -> Done {
        ++worked;
        return {};
    });
    BOOST_TEST(stopped.error() == "stopped");
    BOOST_TEST(worked == 2);
}

BOOST_AUTO_TEST_SUITE_END()
