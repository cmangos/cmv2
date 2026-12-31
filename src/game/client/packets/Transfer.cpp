// SPDX-License-Identifier: MIT
#include "game/client/packets/Transfer.h"

#include "game/client/Version.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

#include <utility>

namespace cm::client
{

std::vector<std::uint8_t> write_transfer_pending(std::uint32_t map, std::optional<ByShip> const& by)
{
    bytes::Writer w{12};
    w.u32(map);
    if (by)
    {
        w.u32(by->ship);
        w.u32(by->from);
    }
    return std::move(w).take();
}

std::vector<std::uint8_t> write_new_world(WorldPosition const& to)
{
    return write_login_verify_world(to); // the same five values
}

std::vector<std::uint8_t> write_transfer_aborted(std::uint32_t map, TransferAborted why)
{
    bool const wotlk = since(Expansion::wotlk);
    bytes::Writer w{6};
    if (since(Expansion::tbc))
        w.u32(map);
    w.u8(static_cast<std::uint8_t>(static_cast<std::uint8_t>(why) + (wotlk ? 1 : 0)));
    if (wotlk)
        w.u8(0);
    return std::move(w).take();
}

cm::expected<Pending, std::string> read_transfer(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    Pending out{.map = r.u32(), .by = {}};
    if (r.ok() && !r.at_end())
    {
        auto const ship = r.u32();
        out.by = ByShip{.ship = ship, .from = r.u32()};
    }
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"SMSG_TRANSFER_PENDING: neither 4 bytes nor 12"});
    return out;
}

cm::expected<std::uint32_t, std::string> read_transfer_pending(std::span<const std::uint8_t> body)
{
    auto const read = read_transfer(body);
    if (!read || read->by)
        return cm::unexpected(std::string{"SMSG_TRANSFER_PENDING: not a map alone"});
    return read->map;
}

cm::expected<WorldPosition, std::string> read_new_world(std::span<const std::uint8_t> body)
{
    auto const to = read_login_verify_world(body);
    if (!to)
        return cm::unexpected(std::string{"SMSG_NEW_WORLD: not 20 bytes"});
    return *to;
}

cm::expected<TransferAborted, std::string> read_transfer_aborted(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    if (since(Expansion::tbc))
        r.u32();
    auto const why = r.u8();
    if (since(Expansion::wotlk))
        r.u8();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"SMSG_TRANSFER_ABORTED: not the size of this version"});
    return static_cast<TransferAborted>(why - (since(Expansion::wotlk) ? 1 : 0));
}

} // namespace cm::client
