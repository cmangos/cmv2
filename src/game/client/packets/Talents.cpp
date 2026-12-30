// SPDX-License-Identifier: MIT
#include "game/client/packets/Talents.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

#include <utility>

namespace cm::client
{

cm::expected<TalentWanted, std::string> read_learn_talent(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    TalentWanted out;
    out.talent = r.u32();
    out.rank = r.u32();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_LEARN_TALENT: not 8 bytes"});
    return out;
}

cm::expected<std::vector<TalentWanted>, std::string> read_learn_talents(std::span<const std::uint8_t> body)
{
    constexpr std::size_t each = 8;
    bytes::Reader r{body};
    auto const count = r.u32();
    if (!r.ok() || body.size() - 4 != std::uint64_t{count} * each) // before any room is made for them
        return cm::unexpected("CMSG_LEARN_TALENT_GROUP: " + std::to_string(body.size()) + " bytes for " + std::to_string(count) + " talents");
    std::vector<TalentWanted> out(count);
    for (auto& one : out)
    {
        one.talent = r.u32();
        one.rank = r.u32();
    }
    return out;
}

cm::expected<std::uint32_t, std::string> read_remove_glyph(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const socket = r.u32();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_REMOVE_GLYPH: not 4 bytes"});
    return socket;
}

std::vector<std::uint8_t> write_learn_talent(TalentWanted const& wanted)
{
    bytes::Writer w{8};
    w.u32(wanted.talent);
    w.u32(wanted.rank);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_learn_talents(std::span<const TalentWanted> wanted)
{
    bytes::Writer w{4 + (8 * wanted.size())};
    w.u32(static_cast<std::uint32_t>(wanted.size()));
    for (auto const& one : wanted)
    {
        w.u32(one.talent);
        w.u32(one.rank);
    }
    return std::move(w).take();
}

std::vector<std::uint8_t> write_remove_glyph(std::uint32_t socket)
{
    bytes::Writer w{4};
    w.u32(socket);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_talent_wipe_confirm(std::uint64_t trainer, std::uint32_t copper)
{
    bytes::Writer w{12};
    w.u64(trainer);
    w.u32(copper);
    return std::move(w).take();
}

cm::expected<std::uint64_t, std::string> read_talent_wipe_confirm(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const trainer = r.u64();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"MSG_TALENT_WIPE_CONFIRM: not 8 bytes"});
    return trainer;
}

} // namespace cm::client
