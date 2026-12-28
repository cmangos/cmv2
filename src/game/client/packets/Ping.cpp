// SPDX-License-Identifier: MIT
#include "game/client/packets/Ping.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

namespace cm::client
{

cm::expected<Ping, std::string> read_ping(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    Ping ping;
    ping.sequence = r.u32();
    ping.latency = r.u32();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_PING: not two u32"});
    return ping;
}

std::vector<std::uint8_t> write(Ping const& ping)
{
    bytes::Writer w{8};
    w.u32(ping.sequence);
    w.u32(ping.latency);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_pong(std::uint32_t sequence)
{
    bytes::Writer w{4};
    w.u32(sequence);
    return std::move(w).take();
}

cm::expected<std::uint32_t, std::string> read_pong(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const sequence = r.u32();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"SMSG_PONG: not one u32"});
    return sequence;
}

} // namespace cm::client
