// SPDX-License-Identifier: MIT
#include "map/world/Titles.h"

#include "game/client/packets/Looks.h"
#include "gamedata/Named.h"
#include "map/world/Chat.h"
#include "map/world/Shared.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <string>
#include <string_view>
#include <vector>

namespace cm::map::world
{

using client::Field;
using client::Opcode;
using gamedata::Title;

namespace
{

gamedata::Table<Title> const& all_titles(MapCopy const& m)
{
    return m.shared().tables->titles(m.shared().version);
}

std::vector<std::uint8_t> const* known(MapCopy const& m, entt::entity who)
{
    auto const& bits = m.registry().get<Character>(who).rows.character_bits;
    return bits ? &bits->known_titles : nullptr;
}

// Its client's words for it are there; nobody knows without the client's data, and what it has came from there.
bool may_bear(MapCopy const& m, entt::entity who, std::uint32_t bit)
{
    auto const all = all_titles(m).rows();
    return has_title(m, who, bit) && (all.empty() || std::ranges::contains(all, bit, &Title::bit));
}

void show_known(MapCopy& m, entt::entity who)
{
    static constexpr std::array fields{Field::PLAYER__FIELD_KNOWN_TITLES, Field::PLAYER__FIELD_KNOWN_TITLES1, Field::PLAYER__FIELD_KNOWN_TITLES2}; // two words each
    auto const* const bits = known(m, who);
    for (std::size_t word = 0; word < 2 * fields.size(); ++word)
    {
        std::uint32_t value = 0;
        for (std::size_t i = 0; i < 4; ++i)
            if (auto const at = (4 * word) + i; bits != nullptr && at < bits->size())
                value |= std::uint32_t{(*bits)[at]} << (8 * i);
        m.set(who, fields.at(word / 2), value, m.by(who), static_cast<std::uint16_t>(word % 2));
    }
}

void bear(MapCopy& m, entt::entity who, std::uint32_t bit)
{
    m.set(who, Field::PLAYER_CHOSEN_TITLE, bit, m.by(who));
}

void enter(MapCopy& m, entt::entity who)
{
    show_known(m, who);
    auto const& sheet = m.registry().get<Character>(who).rows.character_sheet;
    if (sheet && sheet->chosen_title > 0 && may_bear(m, who, static_cast<std::uint32_t>(sheet->chosen_title)))
        bear(m, who, static_cast<std::uint32_t>(sheet->chosen_title));
}

void on_choice(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const read = client::read_set_title(packet.body);
    auto& sheet = m.registry().get<Character>(who).rows.character_sheet;
    if (!read || !sheet)
        return;
    auto const bit = std::max(*read, 0);
    if (bit != 0 && !may_bear(m, who, static_cast<std::uint32_t>(bit)))
        return;
    sheet->chosen_title = bit;
    bear(m, who, static_cast<std::uint32_t>(bit));
}

// "Player the Explorer"
std::string with_its_name(MapCopy const& m, entt::entity who, Title const& title)
{
    auto const& its = m.registry().get<Character>(who).identity;
    std::string out{its.gender != 0 && !title.name_of_a_woman.empty() ? title.name_of_a_woman : title.name};
    if (auto const at = out.find("%s"); at != std::string::npos)
        out.replace(at, 2, its.name);
    return out;
}

// .title explorer, .title remove 78
void on_command(MapCopy& m, entt::entity who, Arguments& words)
{
    constexpr std::size_t most_told = 12;
    if (client::before(link::Expansion::tbc))
        return system_line(m, who, "This version of the game has no titles but the ranks of its honour.");
    auto const& all = all_titles(m);
    if (all.size() == 0)
        return system_line(m, who, "The titles are in the client's data, which are not here: cm extract.");
    auto name = words.rest();
    bool const gives = !name.starts_with("remove ");
    if (!gives)
    {
        words.word();
        name = words.rest();
    }
    if (name.empty())
        return system_line(m, who, ".title [remove] number or name of a title");
    std::vector<Title const*> found;
    std::uint32_t id = 0;
    if (auto const [end, error] = std::from_chars(name.data(), name.data() + name.size(), id); error == std::errc{} && end == name.data() + name.size())
    {
        if (auto const* const one = all.find(id))
            found.push_back(one);
    }
    else
        found = gamedata::named(all, name);
    if (found.empty())
        return system_line(m, who, "There is no such title.");
    if (found.size() == 1)
    {
        auto const& title = *found.front();
        bool const changed = set_title(m, who, title, gives);
        return system_line(m, who, std::format("{} ({}): {}.", with_its_name(m, who, title), title.id,
            gives ? (changed ? "yours" : "yours already") : (changed ? "yours no more" : "it was not yours")));
    }
    system_line(m, who, "Which one?");
    for (std::size_t i = 0; i < std::min(found.size(), most_told); ++i)
        system_line(m, who, std::format("{} ({})", with_its_name(m, who, *found[i]), found[i]->id));
    if (found.size() > most_told)
        system_line(m, who, std::format("... and {} more.", found.size() - most_told));
}

} // namespace

bool has_title(MapCopy const& m, entt::entity who, std::uint32_t bit)
{
    auto const* const bits = known(m, who);
    return bits != nullptr && bit / 8 < bits->size() && ((*bits)[bit / 8] >> (bit % 8) & 1U) != 0;
}

bool set_title(MapCopy& m, entt::entity who, Title const& title, bool has)
{
    constexpr std::uint32_t most_bits = 6 * 32; // of the fields of 3.3.5a, the longest
    if (title.bit >= most_bits || has_title(m, who, title.bit) == has)
        return false;
    auto& rows = m.registry().get<Character>(who).rows;
    if (!rows.character_bits)
        rows.character_bits.emplace();
    auto& bits = rows.character_bits->known_titles;
    bits.resize(std::max<std::size_t>(bits.size(), (title.bit / 8) + 1));
    bits[title.bit / 8] = static_cast<std::uint8_t>(bits[title.bit / 8] ^ 1U << (title.bit % 8));
    while (!bits.empty() && bits.back() == 0) // so they are kept
        bits.pop_back();
    show_known(m, who);
    if (auto& sheet = rows.character_sheet; !has && sheet && sheet->chosen_title == static_cast<std::int32_t>(title.bit))
    {
        sheet->chosen_title = 0;
        bear(m, who, 0);
    }
    m.send(who, Opcode::SMSG_TITLE_EARNED, client::write_title_earned(title.bit, has));
    return true;
}

void titles(Subjects& to)
{
    to.packet(Opcode::CMSG_SET_TITLE, &on_choice);
    to.command({"title", &on_command});
    to.enters(&enter);
}

} // namespace cm::map::world
