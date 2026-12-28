// SPDX-License-Identifier: MIT
#include "ClientFixture.h"

#include <boost/test/unit_test.hpp>

#include <random>

using namespace cm::extract;
using namespace cm::extract::test;

BOOST_AUTO_TEST_SUITE(mpq)

namespace
{

Bytes some(std::size_t size, bool plain)
{
    std::mt19937 draw{7};
    Bytes out(size);
    for (std::size_t i = 0; i < size; ++i)
        out[i] = static_cast<std::uint8_t>(plain ? i / 100 : draw());
    return out;
}

} // namespace

// The names' hashes: known values of the format.
BOOST_AUTO_TEST_CASE(the_hashes)
{
    BOOST_TEST(mpq_crypt::hash("(hash table)", mpq_crypt::Hash::key) == 0xC3AF3770U);
    BOOST_TEST(mpq_crypt::hash("(block table)", mpq_crypt::Hash::key) == 0xEC83B3A3U);
    BOOST_TEST(mpq_crypt::hash("world/A.adt", mpq_crypt::Hash::name_a) ==
               mpq_crypt::hash("World\\a.ADT", mpq_crypt::Hash::name_a));
}

BOOST_AUTO_TEST_CASE(every_way_a_file_is_stored)
{
    using namespace mpq_flag;
    std::map<std::string, Stored> files;
    std::map<std::string, Bytes> expected;
    int n = 0;
    for (std::uint32_t const flags :
         {0U, compressed, encrypted, compressed | encrypted, compressed | encrypted | fixed_key, single_unit,
          single_unit | compressed, single_unit | compressed | encrypted, encrypted | fixed_key})
        for (std::size_t const size : {0U, 1U, 1023U, 1024U, 1025U, 5000U})
            for (bool const plain : {true, false})
            {
                auto const name = "Dir\\file" + std::to_string(n++) + ".x";
                expected[name] = some(size, plain);
                files[name] = {expected[name], flags};
            }
    files["gone"] = {{}, deleted};
    auto const mpq = Mpq::parse(make_mpq(files));
    BOOST_TEST_REQUIRE(mpq.has_value());
    for (auto const& [name, bytes] : expected)
        BOOST_TEST_CONTEXT(name)
        {
            auto const block = mpq->find(name);
            BOOST_TEST_REQUIRE(block.has_value());
            auto const read = mpq->read(*block, name);
            BOOST_TEST_REQUIRE(read.has_value(), (read ? "" : read.error()));
            BOOST_TEST((*read == bytes));
        }
    BOOST_TEST(!mpq->find("Dir\\none").has_value());
    BOOST_TEST_REQUIRE(mpq->find("GONE").has_value());
    BOOST_TEST(mpq->deleted(*mpq->find("GONE")));
    BOOST_TEST(!mpq->read(*mpq->find("gone"), "gone").has_value());
    BOOST_TEST(mpq->names().size() == files.size());
}

// The pictures of 1.12.1 and some patches are compressed with bzip2.
BOOST_AUTO_TEST_CASE(bzip2_as_well)
{
    using namespace mpq_flag;
    auto const bytes = some(5000, true);
    for (std::uint32_t const flags : {compressed, compressed | encrypted, single_unit | compressed})
    {
        auto const packed = make_mpq({{"a", {bytes, flags, 0, true}}});
        BOOST_TEST((packed != make_mpq({{"a", {bytes, flags, 0, false}}})));
        auto const mpq = Mpq::parse(packed);
        BOOST_TEST_REQUIRE(mpq.has_value());
        auto const read = mpq->read(mpq->find("a").value(), "a");
        BOOST_TEST_REQUIRE(read.has_value(), (read ? "" : read.error()));
        BOOST_TEST((*read == bytes));
    }
}

// An entry of another language is read when there is no neutral one, whichever comes first.
BOOST_AUTO_TEST_CASE(the_languages)
{
    auto const read = [](Bytes const& bytes) {
        auto const mpq = Mpq::parse(bytes);
        BOOST_TEST_REQUIRE(mpq.has_value());
        auto const block = mpq->find("a");
        BOOST_TEST_REQUIRE(block.has_value());
        return mpq->read(*block, "a").value();
    };
    BOOST_TEST((read(make_mpq({{"a", {{1}, 0, 0x407}}})) == Bytes{1}));
    // "A" is "a" for the archives: two entries of the same file.
    BOOST_TEST((read(make_mpq({{"A", {{1}, 0, 0x407}}, {"a", {{2}, 0, 0}}})) == Bytes{2}));
    BOOST_TEST((read(make_mpq({{"A", {{2}, 0, 0}}, {"a", {{1}, 0, 0x407}}})) == Bytes{2}));
    BOOST_TEST((read(make_mpq({{"A", {{1}, 0, 0x407}}, {"a", {{2}, 0, 0x40C}}})) == Bytes{1}));
}

// Cut anywhere, or a byte changed anywhere: read or refused, never out of its bounds (the sanitizers), never more memory
// than its size allows.
BOOST_AUTO_TEST_CASE(damaged)
{
    std::map<std::string, Stored> const files{
        {"a", {some(3000, true), mpq_flag::compressed}},
        {"b", {some(2000, true), mpq_flag::compressed | mpq_flag::encrypted}},
        {"c", {some(300, false), 0}},
        {"d", {some(3000, true), mpq_flag::compressed, 0, true}},
    };
    auto const good = make_mpq(files);
    auto const play = [&](Bytes bytes) {
        auto const mpq = Mpq::parse(std::move(bytes));
        if (!mpq)
            return;
        static_cast<void>(mpq->names());
        for (std::uint32_t block = 0; block < 7; ++block)
            for (auto const* const name : {"a", "b", "c", "d"})
                static_cast<void>(mpq->read(block, name));
    };
    for (std::size_t size = 0; size < good.size(); size += 7)
        play({good.begin(), good.begin() + static_cast<std::ptrdiff_t>(size)});
    std::mt19937 draw{11};
    for (int i = 0; i < 3000; ++i)
    {
        auto bytes = good;
        for (int k = 0; k < 3; ++k)
            bytes[draw() % bytes.size()] = static_cast<std::uint8_t>(draw());
        play(std::move(bytes));
    }
    BOOST_TEST(!Mpq::parse({}).has_value());
    BOOST_TEST(!Mpq::parse(Bytes(100)).has_value());
    // Tables said to be larger than the file.
    auto huge = good;
    huge[27] = 0x40; // 2^30 names and more
    BOOST_TEST(!Mpq::parse(huge).has_value());
}

// A byte changed in a compressed file: it is said, or changes nothing; never other bytes for good ones.
BOOST_AUTO_TEST_CASE(a_damaged_file_is_not_taken_for_a_good_one)
{
    auto const plain = some(3000, true);
    for (bool const bzip2 : {false, true})
    {
        auto const good = make_mpq({{"a", {plain, mpq_flag::compressed, 0, bzip2}}}, false);
        auto const tables = Mpq::parse(good)->tables().size();
        std::size_t said = 0;
        for (std::size_t at = 32; at < good.size() - (tables - 32); ++at)
        {
            auto bytes = good;
            bytes[at] ^= 0x10;
            auto const mpq = Mpq::parse(std::move(bytes));
            BOOST_TEST_REQUIRE(mpq.has_value());
            auto const read = mpq->read(0, "a");
            said += read ? 0 : 1;
            BOOST_TEST((!read || *read == plain), at);
        }
        BOOST_TEST(said > 0U);
    }
}

BOOST_AUTO_TEST_SUITE_END()
