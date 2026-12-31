// SPDX-License-Identifier: MIT
#include "map/world/ComboPoints.h"

#include "game/client/packets/Spells.h"
#include "game/spells/Attributes.h"
#include "map/world/AuraRules.h"
#include "map/world/Auras.h"
#include "map/world/Book.h"
#include "map/world/Effects.h"
#include "map/world/Happenings.h"
#include "map/world/Subjects.h"

#include <algorithm>
#include <chrono>
#include <vector>

namespace cm::map::world
{

using client::Field;
using client::Opcode;
using namespace std::chrono_literals;

namespace
{

constexpr std::int32_t most_points = 5; // the clients show no more
constexpr std::uint8_t warrior = 1;
constexpr auto time_to_overpower = 5s; // measured in 2.4.x

struct Combo
{
    EntityRef on; // nobody: none
    std::uint8_t points = 0;
    std::uint64_t deadline = 0; // of a warrior's
};

void tell(MapCopy& m, entt::entity who, Combo const& its)
{
    if (client::since(link::Expansion::tbc))
    {
        if (auto const body = client::write_combo_points(its.on.guid, its.points))
            m.send(who, Opcode::SMSG_UPDATE_COMBO_POINTS, *body);
        return;
    }
    constexpr std::uint32_t points = 0x0000FF00;
    m.set_guid(who, Field::PLAYER_FIELD_COMBO_TARGET, its.on.guid, m.by(who));
    m.set(who, Field::PLAYER_FIELD_BYTES, (m.get(who, Field::PLAYER_FIELD_BYTES) & ~points) | std::uint32_t{its.points} << 8U, m.by(who));
}

// They are no more those that were given for a time.
void end_the_time(MapCopy& m, entt::entity who)
{
    std::vector<std::uint32_t> out;
    for (auto const& aura : m.registry().get<Auras>(who).all)
        if (auto const* const spell = spell_of(m, aura.spell); spell != nullptr && spells::has_aura(*spell, aura_kind::keeps_points))
            out.push_back(aura.id);
    for (auto const id : out)
        remove_aura(m, who, id);
    if (!out.empty())
        settle(m, who);
}

void set_points(MapCopy& m, entt::entity who, entt::entity on, std::int32_t count)
{
    auto& its = m.registry().get_or_emplace<Combo>(who);
    its = {};
    if (count > 0)
        its = {.on = m.ref(on), .points = static_cast<std::uint8_t>(std::min(count, most_points)), .deadline = 0};
    tell(m, who, its);
}

void too_late(MapCopy& m, entt::entity who, Deadline const& deadline)
{
    if (auto const* const its = m.registry().try_get<Combo>(who); its != nullptr && its->deadline == deadline.number)
        lose_combo_points(m, who);
}

void struck(MapCopy& m, Struck const& it)
{
    if (it.hit.missed != client::Miss::dodged || !it.hit.direct())
        return;
    auto const who = m.find(it.by);
    auto const on = m.find(it.on);
    if (who == entt::null || on == entt::null || !m.registry().all_of<Player>(who) || m.registry().get<Character>(who).identity.class_id != warrior)
        return;
    set_points(m, who, on, 1);
    m.registry().get<Combo>(who).deadline = m.later(m.now() + time_to_overpower, who, &too_late);
}

void lose_all_on(MapCopy& m, entt::entity whom)
{
    std::vector<entt::entity> out;
    for (auto&& [who, its] : m.registry().view<Combo>().each())
        if (its.points != 0 && m.find(its.on) == whom)
            out.push_back(who);
    for (auto const who : out)
        lose_combo_points(m, who);
}

void leave(MapCopy& m, entt::entity who)
{
    lose_combo_points(m, who);
    lose_all_on(m, who);
}
void died(MapCopy& m, Died const& it)
{
    if (auto const who = m.find(it.who); who != entt::null)
        leave(m, who);
}

void time_is_over(MapCopy& m, AuraGone const& it)
{
    auto const* const spell = it.why == Ending::over ? spell_of(m, it.spell) : nullptr;
    auto const who = spell != nullptr && spells::has_aura(*spell, aura_kind::keeps_points) ? m.find(it.on) : entt::null;
    auto const* const its = who == entt::null ? nullptr : m.registry().try_get<Combo>(who);
    if (its == nullptr || its->points == 0)
        return;
    std::int32_t given = 0;
    for (std::size_t i = 0; i < 3; ++i)
        if (spell->effect.at(i) == spell_effect::combo_points)
            given += spells::amount(*spell, i, {}).at(0);
    if (auto const on = m.find(its->on); on != entt::null)
        set_points(m, who, on, its->points - given);
}

} // namespace

std::uint8_t combo_points(MapCopy const& m, entt::entity who, entt::entity on)
{
    auto const* const its = m.registry().try_get<Combo>(who);
    return its == nullptr || (on != entt::null && m.find(its->on) != on) ? std::uint8_t{0} : its->points;
}

void win_combo_points(MapCopy& m, entt::entity who, entt::entity on, std::int32_t count, gamedata::Spell const& by)
{
    if (count <= 0)
        return;
    auto const before = combo_points(m, who, on);
    if (!spells::has_aura(by, aura_kind::keeps_points))
        end_the_time(m, who);
    set_points(m, who, on, before + count);
}

void lose_combo_points(MapCopy& m, entt::entity who)
{
    if (combo_points(m, who) == 0)
        return;
    set_points(m, who, entt::null, 0);
    end_the_time(m, who);
}

bool is_finishing(gamedata::Spell const& spell) noexcept
{
    return (spell.attributes_ex & spells::attribute_ex::finishing) != 0;
}

void combo(Subjects& to)
{
    to.hears<Struck>(&struck);
    to.hears<Died>(&died);
    to.hears<AuraGone>(&time_is_over);
    to.departs(&leave);
    to.leaves(&leave);
}

} // namespace cm::map::world
