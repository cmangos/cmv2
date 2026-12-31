// SPDX-License-Identifier: MIT
#include "game/client/packets/Dispels.h"

#include "game/client/Version.h"
#include "game/client/packets/Update.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

namespace cm::client
{

namespace
{

void put_guid(bytes::Writer& w, std::uint64_t guid)
{
    std::vector<std::uint8_t> packed;
    write_packed_guid(packed, guid);
    w.bytes(packed);
}

cm::unexpected<std::string> wrong(char const* name)
{
    return cm::unexpected(std::string{name} + ": not its size, or not what a server sends");
}

std::size_t size_of_one() noexcept
{
    return since(Expansion::tbc) ? 5 : 4;
}

} // namespace

std::vector<std::uint8_t> write_dispelled(Dispelled const& dispelled)
{
    bytes::Writer w{27 + (5 * dispelled.auras.size())};
    put_guid(w, dispelled.target);
    put_guid(w, dispelled.caster);
    if (since(Expansion::tbc))
    {
        w.u32(dispelled.spell);
        w.u8(0);
    }
    w.u32(static_cast<std::uint32_t>(dispelled.auras.size()));
    for (auto const& one : dispelled.auras)
    {
        w.u32(one.spell);
        if (since(Expansion::tbc))
            w.u8(one.harmful ? 1 : 0);
    }
    return std::move(w).take();
}

std::vector<std::uint8_t> write_not_dispelled(NotDispelled const& failed)
{
    bytes::Writer w{20 + (4 * failed.auras.size())};
    w.u64(failed.caster);
    w.u64(failed.target);
    if (since(Expansion::tbc))
        w.u32(failed.spell);
    for (auto const spell : failed.auras)
        w.u32(spell);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_immune(Immune const& immune)
{
    bytes::Writer w{21};
    w.u64(immune.caster);
    w.u64(immune.target);
    w.u32(immune.spell);
    w.u8(immune.tick ? 1 : 0);
    return std::move(w).take();
}

cm::expected<Dispelled, std::string> read_dispelled(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    Dispelled out;
    out.target = read_packed_guid(r);
    out.caster = read_packed_guid(r);
    if (since(Expansion::tbc))
    {
        out.spell = r.u32();
        (void)r.u8();
    }
    std::size_t const count = r.u32();
    if (!r.ok() || count == 0 || count != r.remaining() / size_of_one())
        return wrong("SMSG_SPELLDISPELLOG");
    out.auras.reserve(count);
    for (std::size_t i = 0; i < count; ++i)
    {
        auto const spell = r.u32();
        out.auras.push_back({.spell = spell, .harmful = since(Expansion::tbc) && r.u8() != 0});
    }
    if (!r.at_end())
        return wrong("SMSG_SPELLDISPELLOG");
    return out;
}

cm::expected<NotDispelled, std::string> read_not_dispelled(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    NotDispelled out;
    out.caster = r.u64();
    out.target = r.u64();
    if (since(Expansion::tbc))
        out.spell = r.u32();
    while (r.ok() && !r.at_end())
        out.auras.push_back(r.u32());
    if (!r.ok() || out.auras.empty())
        return wrong("SMSG_DISPEL_FAILED");
    return out;
}

cm::expected<Immune, std::string> read_immune(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    Immune out;
    out.caster = r.u64();
    out.target = r.u64();
    out.spell = r.u32();
    auto const tick = r.u8();
    if (!r.at_end() || tick > 1)
        return wrong("SMSG_SPELLORDAMAGE_IMMUNE");
    out.tick = tick != 0;
    return out;
}

} // namespace cm::client
