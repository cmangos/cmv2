// SPDX-License-Identifier: MIT
// A spell that lasts as long as its caster holds it: how it is told, shown and ended. And what a blow does to one that is held, or cast.
#include "game/spells/Attributes.h"
#include "map/world/Aboard.h"
#include "map/world/Auras.h"
#include "map/world/Book.h"
#include "map/world/Casts.h"
#include "map/world/Ground.h"
#include "map/world/Sight.h"
#include "map/world/Subjects.h"

#include <algorithm>
#include <chrono>
#include <utility>

namespace cm::map::world
{

using client::Field;
using client::Opcode;
using link::Expansion;
using std::chrono::milliseconds;

namespace
{

// 1.12.1's packets of a channel say nobody's name: for its own client alone.
void tell_channel(MapCopy const& m, entt::entity who, Opcode opcode, Bytes const& body)
{
    if (client::since(Expansion::tbc))
        m.send(watchers(m, who, true), opcode, body);
    else
        m.send(who, opcode, body);
}

void show_channel(MapCopy& m, entt::entity who, std::uint64_t object, std::uint32_t spell)
{
    m.set(who, Field::UNIT_FIELD_CHANNEL_OBJECT, static_cast<std::uint32_t>(object), m.by(who));
    m.set(who, Field::UNIT_FIELD_CHANNEL_OBJECT, static_cast<std::uint32_t>(object >> 32U), m.by(who), 1);
    m.set(who, Field::UNIT_CHANNEL_SPELL, spell, m.by(who));
    m.set(who, Field::UNIT_FIELD_CHANNEL_SPELL, spell, m.by(who)); // the same, in 3.3.5a
}

void channel_over(MapCopy& m, entt::entity who, Deadline const& deadline)
{
    if (auto const* const cast = m.registry().try_get<Cast>(who); cast != nullptr && cast->channels && cast->deadline == deadline.number)
        end_channel(m, who);
}

void on_cancel_channel(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const asked = client::read_cancel_spell(packet.body);
    if (auto const* const cast = m.registry().try_get<Cast>(who); asked && cast != nullptr && cast->channels && cast->spell == *asked)
        end_channel(m, who);
}

} // namespace

void begin_channel(MapCopy& m, entt::entity who, Cast cast, std::uint32_t ms)
{
    auto const guid = m.ref(who).guid;
    auto const object = cast.on ? cast.on.guid : guid;
    auto const spell = cast.spell;
    cast.channels = true;
    cast.since = m.now();
    cast.until = m.now() + milliseconds{ms};
    cast.from = footing(m, who);
    cast.deadline = m.later(cast.until, who, &channel_over);
    m.registry().emplace_or_replace<Cast>(who, std::move(cast));
    show_channel(m, who, object, spell);
    tell_channel(m, who, Opcode::MSG_CHANNEL_START, client::write_channel_start(guid, spell, ms));
}

void end_channel(MapCopy& m, entt::entity who)
{
    auto const cast = m.registry().get<Cast>(who);
    m.registry().remove<Cast>(who);
    auto const guid = m.ref(who).guid;
    tell_channel(m, who, Opcode::MSG_CHANNEL_UPDATE, client::write_channel_update(guid, 0));
    show_channel(m, who, 0, 0);
    if (cast.until <= m.now())
        return; // its time was over: so is that of what it held
    lift(m, who, cast.spell);
    std::vector<entt::entity> all{who};
    if (auto const on = cast.on ? m.find(cast.on) : entt::null; on != entt::null && on != who)
        all.push_back(on);
    for (auto const on : all)
    {
        std::vector<std::uint32_t> held;
        for (auto const& aura : m.registry().get<Auras>(on).all)
            if (aura.origin == Aura::Origin::cast && aura.spell == cast.spell && aura.caster == guid)
                held.push_back(aura.id);
        for (auto const id : held)
            remove_aura(m, on, id);
        if (!held.empty())
            settle(m, on);
    }
}

void push_channel_back(MapCopy& m, entt::entity who)
{
    auto& cast = m.registry().get<Cast>(who);
    auto const* const spell = spell_of(m, cast.spell);
    if (spell == nullptr || (spell->channel_interrupt_flags & 0x4000U) == 0 || (client::since(Expansion::wotlk) && cast.pushed >= 2))
        return;
    auto const all = std::chrono::duration_cast<milliseconds>(cast.until - cast.since);
    auto const less = client::since(Expansion::wotlk) ? all / 4 : milliseconds{blow_before_wotlk(cast.pushed)};
    ++cast.pushed;
    cast.until = std::max(cast.until - less, m.now());
    // What it holds ends with it.
    shorten_aura(m, who, cast.spell, m.ref(who).guid, less);
    shorten_ground(m, who, cast.spell, less);
    if (auto const on = cast.on ? m.find(cast.on) : entt::null; on != entt::null && on != who)
        shorten_aura(m, on, cast.spell, m.ref(who).guid, less);
    cast.deadline = m.later(cast.until, who, &channel_over);
    auto const left = static_cast<std::uint32_t>(std::chrono::duration_cast<milliseconds>(cast.until - m.now()).count());
    tell_channel(m, who, Opcode::MSG_CHANNEL_UPDATE, client::write_channel_update(m.ref(who).guid, left));
}

Clock::duration put_back(MapCopy& m, entt::entity who, Cast& cast)
{
    bool const wotlk = client::since(Expansion::wotlk);
    if (wotlk && cast.pushed >= 2)
        return {}; // twice at most
    // Never longer than it was at first.
    auto const more = std::min<Clock::duration>(milliseconds{wotlk ? 500 : blow_before_wotlk(cast.pushed)}, m.now() - cast.since);
    ++cast.pushed;
    cast.since += more;
    cast.until += more;
    m.send(watchers(m, who, true), Opcode::SMSG_SPELL_DELAYED,
        client::write_spell_delayed(m.ref(who).guid, static_cast<std::uint32_t>(std::chrono::duration_cast<milliseconds>(more).count())));
    return more;
}

void channels(Subjects& to)
{
    to.packet(Opcode::CMSG_CANCEL_CHANNELLING, &on_cancel_channel);
}

} // namespace cm::map::world
