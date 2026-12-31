// SPDX-License-Identifier: MIT
#include "game/client/packets/Taxi.h"

#include "game/client/Version.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

#include <utility>

namespace cm::client
{

namespace
{

std::uint32_t mask_words() noexcept // of 32 nodes each
{
    return since(Expansion::wotlk) ? TaxiNodes::last / 32 : 8;
}

} // namespace

std::vector<std::uint8_t> write_taxi_map(TaxiMap const& map)
{
    bytes::Writer w{72};
    w.u32(1);
    w.u64(map.master);
    w.u32(map.node);
    for (std::uint32_t word = 0; word < mask_words(); ++word)
    {
        std::uint32_t bits = 0;
        for (std::uint32_t bit = 0; bit < 32; ++bit)
            bits |= map.known.has(word * 32 + bit + 1) ? 1U << bit : 0U;
        w.u32(bits);
    }
    return std::move(w).take();
}

cm::expected<TaxiMap, std::string> read_taxi_map(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    TaxiMap out;
    auto const shown = r.u32();
    out.master = r.u64();
    out.node = r.u32();
    for (std::uint32_t word = 0; word < mask_words(); ++word)
    {
        auto const bits = r.u32();
        for (std::uint32_t bit = 0; bit < 32; ++bit)
            if ((bits >> bit & 1U) != 0)
                out.known.add(word * 32 + bit + 1);
    }
    if (!r.ok() || !r.at_end() || shown != 1)
        return cm::unexpected(std::string{"SMSG_SHOWTAXINODES: not a map of this version"});
    return out;
}

std::vector<std::uint8_t> write_taxi_status(TaxiStatus const& status)
{
    bytes::Writer w{9};
    w.u64(status.master);
    w.u8(status.known ? 1 : 0);
    return std::move(w).take();
}

cm::expected<TaxiStatus, std::string> read_taxi_status(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    TaxiStatus out;
    out.master = r.u64();
    out.known = r.u8() != 0;
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"SMSG_TAXINODE_STATUS: not a GUID and a byte"});
    return out;
}

cm::expected<std::uint64_t, std::string> read_taxi_master(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const master = r.u64();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"the question to a flight master: not a GUID"});
    return master;
}

cm::expected<TaxiRequest, std::string> read_activate_taxi(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    TaxiRequest out;
    out.master = r.u64();
    auto const from = r.u32();
    auto const to = r.u32();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_ACTIVATETAXI: not a GUID and two nodes"});
    out.nodes = {from, to};
    return out;
}

cm::expected<TaxiRequest, std::string> read_activate_taxi_express(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    TaxiRequest out;
    out.master = r.u64();
    if (before(Expansion::wotlk))
        out.said_price = r.u32();
    auto const count = r.u32();
    if (!r.ok() || count < 2 || count > most_taxi_nodes || r.remaining() != std::size_t{count} * 4)
        return cm::unexpected(std::string{"CMSG_ACTIVATETAXIEXPRESS: not the nodes it says"});
    out.nodes.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i)
        out.nodes.push_back(r.u32());
    return out;
}

std::vector<std::uint8_t> write_activate_taxi(TaxiRequest const& request)
{
    bytes::Writer w{16};
    w.u64(request.master);
    w.u32(request.nodes.at(0));
    w.u32(request.nodes.at(1));
    return std::move(w).take();
}

std::vector<std::uint8_t> write_activate_taxi_express(TaxiRequest const& request)
{
    bytes::Writer w{16 + 4 * request.nodes.size()};
    w.u64(request.master);
    if (before(Expansion::wotlk))
        w.u32(request.said_price.value_or(0));
    w.u32(static_cast<std::uint32_t>(request.nodes.size()));
    for (auto const node : request.nodes)
        w.u32(node);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_taxi_reply(TaxiReply reply)
{
    bytes::Writer w{4};
    w.u32(std::to_underlying(reply));
    return std::move(w).take();
}

cm::expected<TaxiReply, std::string> read_taxi_reply(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const reply = r.u32();
    if (!r.ok() || !r.at_end() || reply > std::to_underlying(TaxiReply::not_standing))
        return cm::unexpected(std::string{"SMSG_ACTIVATETAXIREPLY: not one of its answers"});
    return static_cast<TaxiReply>(reply);
}

} // namespace cm::client
