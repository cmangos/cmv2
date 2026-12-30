// SPDX-License-Identifier: MIT
#include "map/world/Reputation.h"

#include "game/client/packets/WorldInfo.h"
#include "map/world/Chat.h"
#include "map/world/Shared.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <optional>
#include <string>
#include <string_view>

namespace cm::map::world
{

namespace gen = link::msg::gen;
namespace flag = gamedata::reputation_flag;
using client::Field;
using client::Opcode;
using gamedata::Faction;

namespace
{

gamedata::Factions const& factions(MapCopy const& m)
{
    return m.shared().tables->factions(m.shared().version);
}

Faction::Start start_of(MapCopy const& m, entt::entity who, Faction const& faction)
{
    auto const& its = m.registry().get<Character>(who).identity;
    return faction.start(its.race, its.class_id);
}

std::uint8_t with_war(std::uint8_t flags, std::int64_t total)
{
    return reputation_rank(total) < unfriendly ? static_cast<std::uint8_t>(flags | flag::at_war) : flags;
}

std::uint8_t changed_bit(std::uint8_t flags, std::uint8_t bit, bool on)
{
    return static_cast<std::uint8_t>(on ? flags | bit : flags & ~bit);
}

// As it began: no row.
void keep(MapCopy& m, entt::entity who, Faction const& faction, Standing const& now)
{
    auto& rows = m.registry().get<Character>(who).rows.character_reputation;
    auto const id = static_cast<std::int32_t>(faction.id);
    auto const row = std::ranges::find(rows, id, &gen::CharacterReputationRow::faction_id);
    auto const start = start_of(m, who, faction);
    if (now.change == 0 && now.flags == with_war(start.flags, start.base))
    {
        if (row != rows.end())
            rows.erase(row);
        return;
    }
    gen::CharacterReputationRow const wanted{.faction_id = id, .standing = now.change, .flags = now.flags};
    if (row != rows.end())
        *row = wanted;
    else
        rows.push_back(wanted);
}

// --- Its player's choices ---

// One of its list; else null, and nothing is said: no real client asks it.
Faction const* chosen(MapCopy const& m, entt::entity who, std::uint32_t index)
{
    auto const* const faction = factions(m).at(index);
    if (faction == nullptr)
        return nullptr;
    auto const flags = standing_with(m, who, *faction).flags;
    return (flags & flag::listed) != 0 && (flags & flag::hidden) == 0 ? faction : nullptr;
}

void on_at_war(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const read = client::read_faction_choice(packet.body);
    auto const* const faction = read ? chosen(m, who, read->index) : nullptr;
    if (faction == nullptr)
        return;
    auto its = standing_with(m, who, *faction);
    if (read->on && (its.flags & flag::peace_forced) != 0)
        return; // its client asks it, and goes back on it by itself
    if (!read->on && reputation_rank(its.total()) < unfriendly)
    {
        // It has made peace on its side already.
        m.send(who, Opcode::SMSG_SET_FACTION_ATWAR, client::write_faction_at_war(read->index, its.flags));
        return;
    }
    its.flags = changed_bit(its.flags, flag::at_war, read->on);
    keep(m, who, *faction, its);
}

void on_inactive(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const read = client::read_faction_choice(packet.body);
    auto const* const faction = read ? chosen(m, who, read->index) : nullptr;
    if (faction == nullptr)
        return;
    auto its = standing_with(m, who, *faction);
    its.flags = changed_bit(its.flags, flag::inactive, read->on);
    keep(m, who, *faction, its);
}

void show_watched(MapCopy& m, entt::entity who)
{
    auto const& sheet = m.registry().get<Character>(who).rows.character_sheet;
    auto const* const faction = sheet && sheet->watched_faction ? factions(m).find(static_cast<std::uint32_t>(*sheet->watched_faction)) : nullptr;
    m.set(who, Field::PLAYER_FIELD_WATCHED_FACTION_INDEX, faction != nullptr ? static_cast<std::uint32_t>(faction->index) : client::no_watched_faction, m.by(who));
}

void on_watched(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const index = client::read_set_watched_faction(packet.body);
    auto& sheet = m.registry().get<Character>(who).rows.character_sheet;
    if (!index || !sheet)
        return;
    if (*index == client::no_watched_faction)
        sheet->watched_faction.reset();
    else if (auto const* const faction = factions(m).at(*index))
        sheet->watched_faction = static_cast<std::int32_t>(faction->id);
    show_watched(m, who);
}

// --- .reputation stormwind 3000 ---

std::string described(MapCopy const& m, entt::entity who, Faction const& faction)
{
    static constexpr std::array<std::string_view, 8> ranks{"hated", "hostile", "unfriendly", "neutral", "friendly", "honoured", "revered", "exalted"};
    auto const its = standing_with(m, who, faction);
    return std::format("{} ({}): {}, {}{}.", faction.name, faction.id, its.total(), ranks.at(reputation_rank(its.total())), (its.flags & flag::at_war) != 0 ? ", at war" : "");
}

template <class T>
std::optional<T> number(std::string_view text)
{
    T value{};
    auto const [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc{} && end == text.data() + text.size() ? std::optional{value} : std::nullopt;
}

void on_command(MapCopy& m, entt::entity who, Arguments& words)
{
    constexpr std::size_t most_told = 12;
    auto const& all = factions(m);
    if (all.empty())
        return system_line(m, who, "The factions are in the client's data, which are not here: cm extract.");
    auto name = words.rest();
    std::optional<std::int64_t> wanted;
    if (auto const space = name.rfind(' '); space != std::string_view::npos)
        if (wanted = number<std::int64_t>(name.substr(space + 1)); wanted)
            name = name.substr(0, name.find_last_not_of(' ', space) + 1);
    if (name.empty())
        return system_line(m, who, ".reputation number or name of a faction [the reputation it is to be]");
    std::vector<Faction const*> found;
    if (auto const id = number<std::uint32_t>(name))
    {
        if (auto const* const one = all.find(*id))
            found.push_back(one);
    }
    else
        found = all.named(name);
    if (found.empty())
        return system_line(m, who, "There is no such faction.");
    if (found.size() == 1 && wanted)
        set_reputation(m, who, *found.front(), *wanted);
    for (std::size_t i = 0; i < std::min(found.size(), most_told); ++i)
        system_line(m, who, described(m, who, *found[i]));
    if (found.size() > most_told)
        system_line(m, who, std::format("... and {} more.", found.size() - most_told));
}

void enter(MapCopy& m, entt::entity who)
{
    if (auto const& sheet = m.registry().get<Character>(who).rows.character_sheet; sheet && sheet->watched_faction)
        show_watched(m, who); // else none is, as it was made
}

void land(MapCopy& m, entt::entity who)
{
    auto const& all = factions(m);
    std::vector<client::FactionStanding> told(all.empty() ? 0 : all.most());
    for (std::uint32_t i = 0; i < told.size(); ++i)
        if (auto const* const faction = all.at(i))
        {
            auto const its = standing_with(m, who, *faction);
            told[i] = {.flags = its.flags, .standing = its.change};
        }
    m.registry().get<Character>(who).factions = std::move(told);
}

} // namespace

std::uint32_t reputation_rank(std::int64_t total) noexcept
{
    static constexpr std::array<std::int64_t, 7> ends{-6000, -3000, 0, 3000, 9000, 21000, 42000};
    return static_cast<std::uint32_t>(std::ranges::upper_bound(ends, total) - ends.begin());
}

Standing standing_with(MapCopy const& m, entt::entity who, Faction const& faction)
{
    auto const start = start_of(m, who, faction);
    Standing out{.base = start.base, .change = 0, .flags = start.flags};
    auto const& rows = m.registry().get<Character>(who).rows.character_reputation;
    if (auto const row = std::ranges::find(rows, static_cast<std::int32_t>(faction.id), &gen::CharacterReputationRow::faction_id); row != rows.end())
    {
        out.change = row->standing;
        out.flags = static_cast<std::uint8_t>(static_cast<std::uint32_t>(row->flags) & 0xFFU);
    }
    out.flags = with_war(out.flags, out.total());
    return out;
}

std::uint32_t faction_rank(MapCopy const& m, entt::entity who, std::uint32_t faction)
{
    if (auto const* const known = factions(m).find(faction))
        return reputation_rank(standing_with(m, who, *known).total());
    auto const& rows = m.registry().get<Character>(who).rows.character_reputation;
    auto const row = std::ranges::find(rows, static_cast<std::int32_t>(faction), &gen::CharacterReputationRow::faction_id);
    return reputation_rank(row == rows.end() ? 0 : row->standing);
}

void set_reputation(MapCopy& m, entt::entity who, Faction const& faction, std::int64_t total)
{
    auto its = standing_with(m, who, faction);
    auto const before = reputation_rank(its.total());
    its.change = static_cast<std::int32_t>(std::clamp(total, least_reputation, most_reputation) - its.base);
    // What its client does to the flags by itself, once told.
    if ((its.flags & (flag::listed | flag::hidden)) == 0)
        its.flags |= flag::listed;
    if (reputation_rank(its.total()) > std::max(before, unfriendly - 1))
        its.flags = changed_bit(its.flags, flag::at_war, false);
    its.flags = with_war(its.flags, its.total());
    keep(m, who, faction, its);
    std::array const told{client::FactionChange{.index = static_cast<std::uint32_t>(faction.index), .standing = its.change}};
    m.send(who, Opcode::SMSG_SET_FACTION_STANDING, client::write_faction_standing(told));
}

void reputation(Subjects& to)
{
    to.packet(Opcode::CMSG_SET_FACTION_ATWAR, &on_at_war);
    to.packet(Opcode::CMSG_SET_FACTION_INACTIVE, &on_inactive);
    to.packet(Opcode::CMSG_SET_WATCHED_FACTION, &on_watched);
    to.command({"reputation", &on_command});
    to.enters(&enter);
    to.lands(&land);
}

} // namespace cm::map::world
