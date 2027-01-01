// SPDX-License-Identifier: MIT
// The mailboxes. Where they stand in the original world is not known here yet: a game master puts one down, which whoever comes near may use. Only in
// 3.3.5a could a client be told to open its window; the two others open it for an object of the world alone, that their player clicks.
#include "game/client/packets/Movement.h"
#include "map/world/Chat.h"
#include "map/world/Flights.h"
#include "map/world/Mail.h"
#include "map/world/Shared.h"
#include "map/world/Subjects.h"

#include <cmath>

namespace cm::map::world
{

using client::Field;

namespace
{

constexpr std::uint8_t mailbox_type = 19; // GAMEOBJECT_TYPE: what has a client open the window of the mail
constexpr std::uint32_t friend_of_all = 35; // a FactionTemplate

struct HasMailbox // a game master: the last he put down
{
    EntityRef box;
};

void take_away(MapCopy& m, entt::entity who)
{
    auto const* const its = m.registry().try_get<HasMailbox>(who);
    if (its == nullptr)
        return;
    auto const box = m.find(its->box);
    m.registry().remove<HasMailbox>(who);
    if (box == entt::null)
        return;
    play_its_end(m, box);
    m.remove(box);
}

// .mailbox: one in front of him, until he goes away or asks for another.
void put_mailbox(MapCopy& m, entt::entity who, Arguments& /*none*/)
{
    constexpr float in_front = 2;
    take_away(m, who);
    auto at = m.place(who);
    at.x += in_front * std::cos(at.orientation);
    at.y += in_front * std::sin(at.orientation);
    at.orientation += 3.1415927F; // it faces him
    auto const box = set_object(m, mailbox_kind(m), at, who);
    m.registry().emplace<HasMailbox>(who, HasMailbox{m.ref(box)});
    system_line(m, who, "A mailbox, until you leave this map. Again: another one, in place of this one.");
}

} // namespace

ObjectKind mailbox_kind(MapCopy const& m)
{
    // The number of one of the original world: the clients keep the name and the kind that they are told for it.
    return {.entry = 142075, .type = mailbox_type, .display = static_cast<std::uint32_t>(m.shared().game.of(rules::Rule::mail_box_display)), .name = "Mailbox", .faction = friend_of_all};
}

bool at_mailbox(MapCopy const& m, entt::entity who, std::uint64_t mailbox)
{
    auto const box = m.find(mailbox);
    auto const* const object = box == entt::null ? nullptr : m.registry().try_get<Object>(box);
    return object != nullptr && object->type == mailbox_type && !is_flying(m, who) && m.get(who, Field::UNIT_FIELD_HEALTH) != 0 &&
           (m.get(who, Field::PLAYER_FLAGS) & player_flag::ghost) == 0 && within(m.place(box), m.place(who), yards_of(m, rules::Rule::mail_distance));
}

void mailboxes(Subjects& to)
{
    to.command({"mailbox", &put_mailbox});
    to.departs(&take_away);
    to.leaves(&take_away);
}

} // namespace cm::map::world
