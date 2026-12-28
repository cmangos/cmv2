// SPDX-License-Identifier: MIT
#include "game/client/packets/Gossip.h"

#include "game/client/Version.h"
#include "game/client/packets/Texts.h"
#include "game/client/packets/Update.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

namespace cm::client
{

namespace
{

constexpr std::size_t longest_code = 255;

void packed_guid(bytes::Writer& w, std::uint64_t guid)
{
    std::vector<std::uint8_t> packed;
    write_packed_guid(packed, guid);
    w.bytes(packed);
}

// The head of the two packets of a cast: who, which spell, their flags.
void cast_head(bytes::Writer& w, InstantCast const& cast, std::uint32_t flags)
{
    packed_guid(w, cast.caster); // the item it is cast with, or the caster again
    packed_guid(w, cast.caster);
    if (since(Expansion::wotlk))
        w.u8(0); // the client's count of its casts
    w.u32(cast.spell);
    if (since(Expansion::wotlk))
        w.u32(flags);
    else
    {
        // 2.4.3: the count of the casts comes after the spell, in SMSG_SPELL_START alone.
        if (flags < 0x100 && since(Expansion::tbc))
            w.u8(0);
        w.u16(static_cast<std::uint16_t>(flags));
    }
}

void cast_target(bytes::Writer& w, InstantCast const& cast)
{
    constexpr std::uint16_t a_unit = 0x02;
    if (since(Expansion::tbc))
        w.u32(a_unit);
    else
        w.u16(a_unit);
    packed_guid(w, cast.target);
}

} // namespace

std::size_t max_gossip_options() noexcept
{
    return since(Expansion::wotlk) ? 32 : 15;
}

std::size_t max_npc_text() noexcept
{
    return since(Expansion::wotlk) ? 2999 : 1023;
}

cm::expected<std::uint64_t, std::string> read_npc_guid(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const npc = r.u64();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"not the GUID of a creature"});
    return npc;
}

std::vector<std::uint8_t> write_npc_guid(std::uint64_t npc)
{
    bytes::Writer w{8};
    w.u64(npc);
    return std::move(w).take();
}

cm::expected<std::vector<std::uint8_t>, std::string> write_gossip_menu(GossipMenu const& menu)
{
    if (menu.options.size() > max_gossip_options())
        return cm::unexpected("SMSG_GOSSIP_MESSAGE: " + std::to_string(menu.options.size()) + " options in the menu " +
                              std::to_string(menu.menu));
    bytes::Writer w{64 + 64 * menu.options.size()};
    w.u64(menu.npc);
    if (since(Expansion::tbc))
        w.u32(menu.menu);
    w.u32(menu.text);
    w.u32(static_cast<std::uint32_t>(menu.options.size()));
    for (auto const& o : menu.options)
    {
        w.u32(o.number);
        w.u8(o.icon);
        w.u8(o.coded ? 1 : 0);
        if (since(Expansion::tbc))
            w.u32(o.money);
        w.cstring(fit(o.text, max_gossip_option_text));
        if (since(Expansion::tbc))
            w.cstring(fit(o.question, max_gossip_option_text));
    }
    w.u32(0); // quests
    if (!w.ok())
        return cm::unexpected("SMSG_GOSSIP_MESSAGE: the texts of the menu " + std::to_string(menu.menu) +
                              " cannot be written");
    return std::move(w).take();
}

cm::expected<GossipMenu, std::string> read_gossip_menu(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    GossipMenu menu;
    menu.npc = r.u64();
    if (since(Expansion::tbc))
        menu.menu = r.u32();
    menu.text = r.u32();
    auto const count = r.u32();
    if (count > max_gossip_options())
        return cm::unexpected("SMSG_GOSSIP_MESSAGE: " + std::to_string(count) + " options");
    for (std::uint32_t i = 0; i < count && r.ok(); ++i)
    {
        GossipOption o;
        o.number = r.u32();
        o.icon = r.u8();
        o.coded = r.u8() != 0;
        if (since(Expansion::tbc))
            o.money = r.u32();
        o.text = std::string{r.cstring(max_gossip_option_text)};
        if (since(Expansion::tbc))
            o.question = std::string{r.cstring(max_gossip_option_text)};
        menu.options.push_back(std::move(o));
    }
    auto const quests = r.u32();
    if (!r.ok() || !r.at_end() || quests != 0)
        return cm::unexpected(std::string{"SMSG_GOSSIP_MESSAGE: not as written"});
    return menu;
}

cm::expected<GossipChoice, std::string> read_gossip_choice(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    GossipChoice choice;
    choice.npc = r.u64();
    if (since(Expansion::tbc))
        choice.menu = r.u32();
    choice.option = r.u32();
    if (r.ok() && !r.at_end())
        choice.code = std::string{r.cstring(longest_code)};
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_GOSSIP_SELECT_OPTION: not as the client writes it"});
    return choice;
}

std::vector<std::uint8_t> write_gossip_choice(GossipChoice const& choice)
{
    bytes::Writer w{20 + choice.code.size()};
    w.u64(choice.npc);
    if (since(Expansion::tbc))
        w.u32(choice.menu);
    w.u32(choice.option);
    if (!choice.code.empty())
        w.cstring(choice.code);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_gossip_poi(PointOfInterest const& poi)
{
    auto const name = fit(first_string(poi.name), max_poi_name);
    bytes::Writer w{21 + name.size()};
    w.u32(poi.flags);
    w.f32(poi.x);
    w.f32(poi.y);
    w.u32(poi.icon);
    w.u32(poi.importance);
    w.cstring(name);
    return std::move(w).take();
}

cm::expected<NpcTextQuery, std::string> read_npc_text_query(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    NpcTextQuery query;
    query.text = r.u32();
    query.npc = r.u64();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_NPC_TEXT_QUERY: not 12 bytes"});
    return query;
}

std::vector<std::uint8_t> write_npc_text_query(NpcTextQuery const& query)
{
    bytes::Writer w{12};
    w.u32(query.text);
    w.u64(query.npc);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_npc_text(std::uint32_t text, std::array<NpcTextVariant, 8> const& variants)
{
    std::size_t size = 4;
    for (auto const& v : variants)
        size += 34 + v.male.size() + v.female.size();
    bytes::Writer w{size};
    w.u32(text);
    for (auto const& v : variants)
    {
        w.f32(v.probability);
        w.cstring(fit(first_string(v.male), max_npc_text()));
        w.cstring(fit(first_string(v.female), max_npc_text()));
        w.u32(v.language);
        for (auto const& e : v.emotes)
        {
            w.u32(e.delay_ms);
            w.u32(e.emote);
        }
    }
    return std::move(w).take();
}

std::vector<std::uint8_t> write_player_bound(std::uint64_t npc, std::uint32_t area)
{
    bytes::Writer w{12};
    w.u64(npc);
    w.u32(area);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_trainer_bought(std::uint64_t npc, std::uint32_t spell)
{
    return write_player_bound(npc, spell); // the same shape
}

std::vector<std::uint8_t> write_nothing_to_sell(std::uint64_t npc)
{
    bytes::Writer w{10};
    w.u64(npc);
    w.u8(0); // items
    w.u8(0); // why: it has none
    return std::move(w).take();
}

std::vector<std::uint8_t> write_nothing_to_teach(std::uint64_t npc, std::uint32_t kind, std::string_view greeting)
{
    bytes::Writer w{17 + greeting.size()};
    w.u64(npc);
    w.u32(kind);
    w.u32(0); // spells
    w.cstring(greeting);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_spell_start(InstantCast const& cast)
{
    bytes::Writer w{48};
    cast_head(w, cast, since(Expansion::tbc) ? 0x08 : 0x02);
    w.u32(0); // its time
    cast_target(w, cast);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_spell_go(InstantCast const& cast, std::uint32_t now_ms)
{
    bytes::Writer w{56};
    cast_head(w, cast, since(Expansion::tbc) ? 0x108 : 0x100);
    if (since(Expansion::tbc))
        w.u32(now_ms);
    w.u8(1); // hit
    w.u64(cast.target);
    w.u8(0); // missed
    cast_target(w, cast);
    return std::move(w).take();
}

cm::expected<std::uint32_t, std::string> read_area_trigger(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const id = r.u32();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_AREATRIGGER: not 4 bytes"});
    return id;
}

} // namespace cm::client
