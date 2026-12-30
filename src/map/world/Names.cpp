// SPDX-License-Identifier: MIT
#include "map/world/Names.h"

#include "game/client/packets/World.h"
#include "map/world/Shared.h"

namespace cm::map::world
{

using client::Opcode;

namespace
{

constexpr std::size_t max_questions = 10'000; // not answered

void on_name(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const guid = client::read_name_query(packet.body);
    if (!guid || *guid > link::limits::max_character)
        return;
    auto const wanted = static_cast<Guid>(*guid);
    auto& names = m.shared().names;
    auto const known = names.known.find(wanted);
    if (known == names.known.end())
    {
        // A friend that is not there, a member of its guild. Its client waits for the name, and the whole list with it.
        auto const& ask = m.shared().handlers.who_is;
        if (wanted == 0 || !ask || (names.questions.size() >= max_questions && !names.questions.contains(wanted)))
            return;
        if (auto& askers = names.questions[wanted]; askers.insert(static_cast<Guid>(m.ref(who).guid)).second && askers.size() == 1)
            ask(wanted);
        return;
    }
    auto const& its = known->second;
    if (auto answer = client::write_name_query_response(
            {.guid = wanted, .name = its.name, .race = its.race, .gender = its.gender, .class_id = its.class_id, .declined_names = its.declined_names}))
        m.send(who, Opcode::SMSG_NAME_QUERY_RESPONSE, std::move(*answer));
}

} // namespace

void answer_name(Shared& shared, client::NameAnswer const& who)
{
    auto const at = shared.names.questions.find(static_cast<Guid>(who.guid));
    if (at == shared.names.questions.end())
        return;
    std::vector<std::uint64_t> to;
    for (auto const asker : at->second)
        if (auto const session = shared.session_of(asker))
            to.push_back(*session);
    shared.names.questions.erase(at);
    if (auto answer = client::write_name_query_response(who))
        shared.send(std::move(to), Opcode::SMSG_NAME_QUERY_RESPONSE, std::move(*answer));
}

void names(Subjects& to)
{
    to.packet(Opcode::CMSG_NAME_QUERY, &on_name, On::the_road_too); // it goes on reading its chat
}

} // namespace cm::map::world
