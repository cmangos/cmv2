// SPDX-License-Identifier: MIT
#include "game/client/packets/Looks.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

#include <utility>

namespace cm::client
{

cm::expected<std::int32_t, std::string> read_set_title(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const bit = r.i32();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_SET_TITLE: not one i32"});
    return bit;
}

std::vector<std::uint8_t> write_title_earned(std::uint32_t bit, bool earned)
{
    bytes::Writer w{8};
    w.u32(bit);
    w.u32(earned ? 1 : 0);
    return std::move(w).take();
}

cm::expected<bool, std::string> read_showing(std::span<const std::uint8_t> body)
{
    if (body.size() != 1 || body[0] > 1)
        return cm::unexpected(std::string{"a helm or a cloak shown: not 0 or 1"});
    return body[0] != 0;
}

std::vector<std::uint8_t> write_set_title(std::int32_t bit)
{
    bytes::Writer w{4};
    w.i32(bit);
    return std::move(w).take();
}

} // namespace cm::client
