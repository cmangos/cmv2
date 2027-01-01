// SPDX-License-Identifier: MIT
// A player as its client and the others know it: the values it is made of, and what its client is told before it is made.
// The order is that of the official servers: the spells and the bar before the player. The clock comes after it: Clocks.h.
#pragma once

#include "game/client/packets/Movement.h"
#include "game/client/packets/Update.h"
#include "game/client/packets/Vitals.h"
#include "game/client/packets/World.h"
#include "game/client/packets/WorldInfo.h"
#include "game/client/tables/gen/Tables.h"
#include "map/Tables.h"
#include "rules/Rules.h"

#include <cm/link/msg/StoreData.h>

#include <cm/bytes/Expected.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace cm::map
{

using Bytes = std::vector<std::uint8_t>;

// The values of a player, by their place in its client's version.
class Fields
{
public:
    // A field its version does not have is not kept.
    // False: it was so already.
    bool set(client::Field field, std::uint32_t value, std::uint16_t offset = 0);
    void set_float(client::Field field, float value);
    void set_guid(client::Field field, std::uint64_t guid, std::uint16_t offset = 0);
    void take(std::span<const client::IndexedValue> values); // seen by all
    [[nodiscard]] std::uint32_t get(client::Field field, std::uint16_t offset = 0) const;

    [[nodiscard]] bool changed() const noexcept { return !m_changed.empty(); }
    [[nodiscard]] bool changed_for_others() const;
    void told() { m_changed.clear(); }
    // What goes in a block; `mine`: its own client's, else only what others see.
    [[nodiscard]] std::vector<client::IndexedValue> all(bool mine) const;
    [[nodiscard]] std::vector<client::IndexedValue> changes(bool mine) const;

private:
    struct Value
    {
        std::uint32_t value = 0;
        bool shown = false; // to the others
    };
    std::map<std::uint16_t, Value> m_values;
    std::set<std::uint16_t> m_changed;
};

// Its rows as the store gave them, and who it is.
struct Character
{
    link::msg::CharacterIdentity identity;
    link::msg::gen::CharacterPlaceRow place;
    link::msg::gen::CharacterProgressRow progress;
    // Everything else that is kept of it: its sheet (always there), its spells, its items... Keep it with the character, whole: what
    // is missing here when it is saved is gone from the disk. Its place and its progress are the ones above, not those in here.
    // While it plays, its spells, its skills, its bar and its home are in here as they are now; the rest is as it was given (to.saves()).
    link::msg::gen::CharacterRows rows{};
    // How long it was out of the world, as it came in. Nothing: it never played, or nobody knows (its map fell).
    std::optional<std::chrono::seconds> absent{};
    // The weapons and the armours its spells let it use, a bit for each kind: for its client, no row.
    std::uint32_t weapons = 0;
    std::uint32_t armours = 0;
    // Its reputations by their place in its client's list, as they are when it comes to a map: for its client, no row.
    std::vector<client::FactionStanding> factions{};
};

// Its first 128 skills, that its client shows: f(the place, the row).
template <class F>
void each_shown_skill(link::msg::gen::CharacterRows const& rows, F const& f)
{
    constexpr std::uint16_t places = 128; // PLAYER_SKILL_INFO_1_1
    std::uint16_t place = 0;
    for (auto const& row : rows.character_skill)
        if (place < places && row.skill_id > 0 && row.skill_id <= 0xFFFF)
            f(place++, row);
}

// But the size of its body: world/AuraDisplay.h.
[[nodiscard]] Fields make_fields(Character const& character, Race const& race, std::optional<gamedata::StartStat> const& stats, rules::Rules const& game);

using Tell = std::function<void(client::Opcode, Bytes const&)>;
// `film`: its client plays it in place of the end of its loading screen; 0: none. The weather is told unless it is fine: its client begins so.
// `found`: the place where it is, when it did not know it.
void tell_before(Character const& character, client::Weather const& weather, std::uint32_t film,
    std::optional<client::Discovery> const& found, std::chrono::system_clock::time_point now, Tell const& tell);
// When it comes from another map: its client kept what is not of the world. Its place in its rows is an older one. The spells and the bar again
// all the same, before the player: else its book and its bar are made again from those it was told first.
void tell_before_again(Character const& character, client::WorldPosition const& at, std::uint32_t zone, client::Weather const& weather,
    std::optional<client::Discovery> const& found, std::chrono::system_clock::time_point now, Tell const& tell);
void tell_zone(std::uint32_t map, std::uint32_t zone, Tell const& tell);

// The buttons of the set of talents in use.
[[nodiscard]] std::vector<client::ActionButton> bar_of(link::msg::gen::CharacterRows const& rows);
// Those it learned, and lacks the talent for now.
[[nodiscard]] std::vector<std::uint32_t> spells_aside(link::msg::gen::CharacterRows const& rows);
// SMSG_TALENT_UPDATE: all of its talents and of its glyphs. An error before 3.3.5a.
[[nodiscard]] cm::expected<Bytes, std::string> talents_told(Character const& character);

// The languages a race speaks, as bits (client::languages).
[[nodiscard]] std::uint32_t languages_of(std::uint8_t race);

} // namespace cm::map
