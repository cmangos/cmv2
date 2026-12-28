// SPDX-License-Identifier: MIT
// The header encryption (the server's side read by a client's, both ways), the framing (every size, a header decrypted once
// however its bytes come, bounds), the updates of objects compressed.
#include "game/client/crypt/HeaderCrypt.h"
#include "game/client/packets/Compress.h"
#include "game/client/packets/Frame.h"
#include "game/client/testing/ScopedVersion.h"
#include "game/client/tests/Bytes.h"

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

using namespace cm::client;
using testing::from_hex;
using testing::ScopedVersion;
using testing::session_key;

BOOST_AUTO_TEST_SUITE(framing)

BOOST_AUTO_TEST_CASE(the_server_and_the_client_read_each_others_headers_in_every_version)
{
    for (auto const version : testing::all_versions)
    {
        ScopedVersion scope{version};
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
        {
            auto server = HeaderCrypt::make(session_key(), CryptSide::server).value();
            auto client = HeaderCrypt::make(session_key(), CryptSide::client).value();
            for (int round = 0; round < 50; ++round)
            {
                std::vector<std::uint8_t> header{0x00, 0x08, 0xEE, 0x01, static_cast<std::uint8_t>(round)};
                auto sent = header;
                server.encrypt(sent);
                BOOST_TEST(sent != header);
                client.decrypt(sent);
                BOOST_TEST(sent == header);
                auto back = header;
                client.encrypt(back);
                server.decrypt(back);
                BOOST_TEST(back == header);
            }
            BOOST_TEST(!HeaderCrypt::make({}, CryptSide::server).has_value());
        }
    }
}

// The same bytes encrypted by another program (Python's own HMAC, and the steps written apart): the two sides above would
// agree on the same mistake.
BOOST_AUTO_TEST_CASE(the_headers_are_encrypted_as_computed_elsewhere)
{
    struct Known
    {
        Expansion version;
        std::string_view server; // what the server sends
        std::string_view client; // what the client sends
    };
    constexpr std::string_view classic =
        "070bf2fd0808ebfa092524374a625d748b9f96b1ccdccfee0d39082b4e7641688fb37aa5d0f0b3e2e9edd4dfeaf7";
    constexpr std::string_view tbc =
        "ab8d756c35f6bc7dd9ac41e3270b603ab3ab450db89a82794203c98ae6b94ef034186d47c0b8521ac5a78f864f1b";
    std::vector<std::uint8_t> plain; // longer than any key
    for (int i = 0; i < 11; ++i)
        plain.insert(plain.end(), {0x00, 0x0C, 0xEE, 0x01});
    plain.insert(plain.end(), {0x00, 0x01});
    for (auto const& known :
         {Known{Expansion::classic, classic, classic}, Known{Expansion::tbc, tbc, tbc},
          Known{Expansion::wotlk,
                "fca7886339f7195e52b8e8ccd225a2cca9e987a229accc6f9c0e3c65ae90b524ad8eb6077c8ade36511324cdc2fe",
                "babad22d44e709e776535368c456d54bc5159dc407a61dbc3453febfcbab4d8cd3c1060ef5c6ab68fbe2957a3452"}})
        BOOST_TEST_CONTEXT(cm::link::to_string(known.version))
        {
            ScopedVersion const scope{known.version};
            auto server = HeaderCrypt::make(session_key(), CryptSide::server).value();
            auto sent = plain;
            server.encrypt(sent);
            BOOST_TEST(sent == from_hex(known.server), boost::test_tools::per_element());
            auto received = from_hex(known.client);
            server.decrypt(received);
            BOOST_TEST(received == plain, boost::test_tools::per_element());
        }
}

BOOST_AUTO_TEST_CASE(a_stream_of_packets_is_read_whatever_its_cuts)
{
    for (auto const version : testing::all_versions)
    {
        ScopedVersion scope{version};
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
        {
            auto client = HeaderCrypt::make(session_key(), CryptSide::client).value();
            auto server = HeaderCrypt::make(session_key(), CryptSide::server).value();
            std::vector<std::uint8_t> stream;
            std::vector<std::uint8_t> const big(0x9000, 0x5A); // a three-byte size
            for (auto const* body : {&big, &big})
            {
                auto const packet = client_packet(Opcode::CMSG_PING, *body, &client).value();
                stream.insert(stream.end(), packet.begin(), packet.end());
            }
            auto const empty = client_packet(Opcode::CMSG_CHAR_ENUM, {}, &client).value();
            BOOST_TEST(empty.size() == 6U);
            stream.insert(stream.end(), empty.begin(), empty.end());
            // Byte by byte: each header is decrypted once.
            Decoder decoder{Sender::client, 0x10000};
            decoder.set_crypt(&server);
            std::vector<Packet> read;
            for (auto const byte : stream)
            {
                decoder.feed(std::span{&byte, 1});
                auto packet = decoder.next();
                BOOST_TEST_REQUIRE(packet.has_value(), packet.error());
                if (*packet)
                    read.push_back(std::move(**packet));
            }
            BOOST_TEST_REQUIRE(read.size() == 3U);
            BOOST_TEST(read[0].opcode == *wire(Opcode::CMSG_PING));
            BOOST_TEST((read[1].body == big));
            BOOST_TEST(read[2].opcode == *wire(Opcode::CMSG_CHAR_ENUM));
            BOOST_TEST(read[2].body.empty());
            BOOST_TEST(decoder.pending() == 0U);
        }
    }
}

BOOST_AUTO_TEST_CASE(a_size_out_of_bounds_is_refused)
{
    ScopedVersion scope{Expansion::tbc};
    Decoder decoder{Sender::client, 100};
    auto const too_big = client_packet(Opcode::CMSG_PING, std::vector<std::uint8_t>(101), nullptr).value();
    decoder.feed(std::span{too_big}.first(6));
    BOOST_TEST(!decoder.next().has_value());
    Decoder tiny{Sender::client, 100};
    std::vector<std::uint8_t> const below{0x00, 0x02, 0xDC, 0x01, 0x00, 0x00};
    tiny.feed(below);
    BOOST_TEST(!tiny.next().has_value());
    // The server's large header, in every version (the three clients read it).
    for (auto const version : testing::all_versions)
    {
        ScopedVersion each{version};
        auto const large = server_packet(Opcode::SMSG_PONG, std::vector<std::uint8_t>(0x8000), nullptr).value();
        BOOST_TEST(large.size() == 0x8000U + 5U);
        BOOST_TEST((large[0] & 0x80) != 0);
        BOOST_TEST(server_header(Opcode::SMSG_PONG, 0x8000, nullptr).value().size == 5U);
        Decoder reader{Sender::server, 0x10000};
        reader.feed(large);
        auto const packet = reader.next();
        BOOST_TEST_REQUIRE((packet.has_value() && packet->has_value()));
        BOOST_TEST((*packet)->body.size() == 0x8000U);
    }
}

// A body sent after a header of its own (one gathered write): the same bytes as the whole packet, the
// header encrypted in the same order.
BOOST_AUTO_TEST_CASE(a_header_alone_then_its_body_is_the_whole_packet)
{
    ScopedVersion scope{Expansion::tbc};
    auto whole_crypt = HeaderCrypt::make(session_key(), CryptSide::server).value();
    auto split_crypt = HeaderCrypt::make(session_key(), CryptSide::server).value();
    for (std::size_t size : {0u, 5u, 0x7FFDu, 0x9000u})
    {
        BOOST_TEST_CONTEXT(size)
        {
            std::vector<std::uint8_t> const body(size, 0x5A);
            auto const whole = server_packet(Opcode::SMSG_UPDATE_OBJECT, body, &whole_crypt).value();
            auto const header = server_header(Opcode::SMSG_UPDATE_OBJECT, body.size(), &split_crypt).value();
            std::vector<std::uint8_t> split(header.bytes.begin(), header.bytes.begin() + header.size);
            split.insert(split.end(), body.begin(), body.end());
            BOOST_TEST(split == whole, boost::test_tools::per_element());
        }
    }
}

// Official packets of a capture of each version (1.12.1, 2.4.1, 3.3.5a): read, and written again the same way (the
// stream's header says the window and the level; its bytes are not compared: they are the zlib library's).
BOOST_AUTO_TEST_CASE(an_official_compressed_update_is_read_and_written_in_each_version)
{
    struct Sample
    {
        Expansion version;
        std::size_t plain;
        std::string_view hex;
    };
    constexpr Sample samples[]{
        {Expansion::classic, 97,
         "61000000780163620081efd1b5a90799183fb031303808804560440384610da4526062df8f66a6e1551d85a41a0085550b33"},
        {Expansion::tbc, 109,
         "6d000000780163620081df7bd48b7619397ce500f318982114230383008405270bba191866cc626090949496fe0f040cbf776a147c7787e8"
         "84ea862b4661983ee1610000e8be1115"},
        {Expansion::wotlk, 102,
         "66000000780163620082dbd364ff451b7c64e5007180400e4241c81806068e3573ec18180ed8e78530308030c3ed99a46900007e081146"},
    };
    for (auto const& sample : samples)
    {
        ScopedVersion const scope{sample.version};
        BOOST_TEST(wire(Opcode::SMSG_COMPRESSED_UPDATE_OBJECT).value() == 0x1F6);
        std::vector<std::uint8_t> official;
        for (std::size_t i = 0; i < sample.hex.size(); i += 2)
            official.push_back(static_cast<std::uint8_t>(std::stoul(std::string{sample.hex.substr(i, 2)}, nullptr, 16)));
        auto const plain = read_compressed_update(official, 1u << 20);
        BOOST_TEST_REQUIRE(plain.has_value(), (plain ? std::string{} : plain.error()));
        BOOST_TEST(plain->size() == sample.plain);
        BOOST_TEST((plain->at(0) != 0 && plain->at(1) == 0 && plain->at(2) == 0 && plain->at(3) == 0)); // its blocks
        UpdateCompressor compressor;
        auto const ours = compressor.compress(*plain);
        BOOST_TEST_REQUIRE(ours.has_value());
        BOOST_TEST(std::ranges::equal(ours->first(6), std::span{official}.first(6)));
        auto const back = read_compressed_update(*ours, 1u << 20);
        BOOST_TEST_REQUIRE(back.has_value());
        BOOST_TEST(*back == *plain, boost::test_tools::per_element());
    }
}

BOOST_AUTO_TEST_CASE(updates_go_compressed_from_96_bytes_and_nothing_else_does)
{
    BOOST_TEST(!goes_compressed(Opcode::SMSG_UPDATE_OBJECT, 95));
    BOOST_TEST(goes_compressed(Opcode::SMSG_UPDATE_OBJECT, 96));
    BOOST_TEST(!goes_compressed(Opcode::SMSG_INITIAL_SPELLS, 4096));
}

// Each packet is a stream of its own, though one state makes them all: the same bytes whatever came before; what does
// not compress still goes; the counters.
BOOST_AUTO_TEST_CASE(one_state_compresses_every_packet)
{
    std::uint32_t seed = 1;
    auto const noise = [&](std::size_t size) {
        std::vector<std::uint8_t> out(size);
        for (auto& byte : out)
            byte = static_cast<std::uint8_t>((seed = seed * 1664525u + 1013904223u) >> 24);
        return out;
    };
    UpdateCompressor one;
    std::uint64_t in = 0;
    std::uint64_t out = 0;
    std::size_t count = 0;
    for (std::size_t const size : {96u, 5000u, 96u, 1u << 20, 100u, 70000u, 200u})
    {
        for (auto const& body : {noise(size), std::vector<std::uint8_t>(size, 7)})
        {
            UpdateCompressor fresh;
            auto const a = one.compress(body);
            auto const b = fresh.compress(body);
            BOOST_TEST_REQUIRE((a.has_value() && b.has_value()));
            BOOST_TEST(std::ranges::equal(*a, *b));
            auto const back = read_compressed_update(*a, 1u << 20);
            BOOST_TEST_REQUIRE(back.has_value());
            BOOST_TEST((*back == body));
            in += size;
            out += a->size();
            ++count;
        }
    }
    BOOST_TEST(one.counters().packets == count);
    BOOST_TEST(one.counters().bytes_in == in);
    BOOST_TEST(one.counters().bytes_out == out);
    BOOST_TEST((one.counters().time >= one.counters().longest && one.counters().longest.count() > 0));
}

BOOST_AUTO_TEST_CASE(a_compressed_update_that_lies_is_refused)
{
    UpdateCompressor compressor;
    std::vector<std::uint8_t> const plain(500, 3);
    auto const made = compressor.compress(plain);
    BOOST_TEST_REQUIRE(made.has_value());
    std::vector<std::uint8_t> const good(made->begin(), made->end());
    BOOST_TEST(read_compressed_update(good, 500).has_value());
    BOOST_TEST(!read_compressed_update(good, 499).has_value());
    for (std::size_t size = 0; size < good.size(); ++size)
        BOOST_TEST(!read_compressed_update(std::span{good}.first(size), 500).has_value());
    auto longer = good;
    longer.push_back(0);
    BOOST_TEST(!read_compressed_update(longer, 500).has_value());
    for (int const change : {-1, 1})
    {
        auto lying = good;
        lying[0] = static_cast<std::uint8_t>(lying[0] + change);
        BOOST_TEST(!read_compressed_update(lying, 1000).has_value());
    }
}

BOOST_AUTO_TEST_SUITE_END()
